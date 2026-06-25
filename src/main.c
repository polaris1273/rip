#include "types.h"

#define MAX_EVENTS    64
#define MAX_CLIENTS   16
#define PERIODIC_INTERVAL 30

typedef struct {
    int   fd;
    char  rbuf[256];
    int   rpos;
} client_t;

static router_t g_router;
static client_t g_clients[MAX_CLIENTS];

static client_t *client_find(int fd) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (g_clients[i].fd == fd) return &g_clients[i];
    }
    return NULL;
}

static client_t *client_alloc(void) {
    for (int i = 0; i < MAX_CLIENTS; i++) {
        if (g_clients[i].fd <= 0) return &g_clients[i];
    }
    return NULL;
}

static void handle_udp_packet(router_t *r) {
    uint8_t buf[RIP_MSG_MAX_SIZE];
    struct sockaddr_storage from;
    socklen_t from_len = sizeof(from);

    ssize_t n = recvfrom(r->udp_fd, buf, sizeof(buf), 0,
                         (struct sockaddr *)&from, &from_len);
    if (n <= 0) return;

    rip_msg_header_t *hdr = (rip_msg_header_t *)buf;
    if ((size_t)n < sizeof(rip_msg_header_t)) return;

    int neighbor_idx = neighbor_find_by_addr(&r->nt,
                          (struct sockaddr *)&from, from_len);
    if (neighbor_idx < 0) {
        char addr_str[64];
        getnameinfo((struct sockaddr *)&from, from_len,
                    addr_str, sizeof(addr_str), NULL, 0, NI_NUMERICHOST);
        printf("[LOG] RIP message from unknown neighbor: %s\n", addr_str);
        return;
    }

    neighbor_entry_t *nb = &r->nt.entries[neighbor_idx];
    if (!nb->active) {
        printf("[LOG] Ignored RIP message from inactive neighbor %d\n", nb->id);
        return;
    }

    nb->last_recv_time = time(NULL);

    int entry_count = ntohs(hdr->entry_count);
    if ((size_t)n < sizeof(rip_msg_header_t) +
                     entry_count * sizeof(rip_entry_t)) {
        printf("[LOG] Truncated RIP message from neighbor %d\n", nb->id);
        return;
    }

    rip_entry_t *entries = (rip_entry_t *)(buf + sizeof(rip_msg_header_t));
    int changed = rip_process_update(&r->rt, &r->nt, neighbor_idx,
                                     entries, entry_count);

    if (changed) {
        printf("[LOG] Route table changed, sending triggered update\n");
        rip_triggered_update(r->udp_fd, &r->rt, &r->nt);
    }
}

static void handle_new_client(router_t *r) {
    struct sockaddr_in client_addr;
    socklen_t addr_len = sizeof(client_addr);
    int client_fd = accept(r->tcp_listen_fd,
                           (struct sockaddr *)&client_addr, &addr_len);
    if (client_fd < 0) {
        if (errno != EAGAIN && errno != EWOULDBLOCK)
            perror("accept");
        return;
    }

    client_t *c = client_alloc();
    if (!c) {
        dprintf(client_fd, "Too many connections.\r\n");
        close(client_fd);
        return;
    }

    int flags = fcntl(client_fd, F_GETFL, 0);
    fcntl(client_fd, F_SETFL, flags | O_NONBLOCK);

    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = EPOLLIN;
    ev.data.fd = client_fd;
    epoll_ctl(r->epoll_fd, EPOLL_CTL_ADD, client_fd, &ev);

    memset(c, 0, sizeof(*c));
    c->fd = client_fd;

    char client_ip[64];
    getnameinfo((struct sockaddr *)&client_addr, addr_len,
                client_ip, sizeof(client_ip), NULL, 0, NI_NUMERICHOST);
    printf("[LOG] New console connection from %s\n", client_ip);

    char welcome[128];
    snprintf(welcome, sizeof(welcome),
             "Welcome to Router %d console\r\nType help for commands.\r\n> ",
             r->router_id);
    (void)!write(client_fd, welcome, strlen(welcome));
}

static void handle_client_data(router_t *r, client_t *c) {
    char tmp[256];
    ssize_t n = read(c->fd, tmp, sizeof(tmp));
    if (n <= 0) {
        printf("[LOG] Console client disconnected (fd=%d)\n", c->fd);
        epoll_ctl(r->epoll_fd, EPOLL_CTL_DEL, c->fd, NULL);
        close(c->fd);
        c->fd = -1;
        return;
    }

    for (ssize_t i = 0; i < n; i++) {
        char ch = tmp[i];
        if (ch == '\n' || ch == '\r') {
            if (c->rpos == 0) continue;
            c->rbuf[c->rpos] = '\0';

            if (strcmp(c->rbuf, "quit") == 0 ||
                strcmp(c->rbuf, "exit") == 0) {
                dprintf(c->fd, "Goodbye.\r\n");
                epoll_ctl(r->epoll_fd, EPOLL_CTL_DEL, c->fd, NULL);
                close(c->fd);
                c->fd = -1;
                return;
            }

            int changed = console_process_command(c->fd, &r->rt, &r->nt,
                                                   r->router_id, c->rbuf);
            if (changed) {
                rip_triggered_update(r->udp_fd, &r->rt, &r->nt);
            }

            dprintf(c->fd, "> ");
            c->rpos = 0;
        } else if (ch == '\b' || ch == 0x7f) {
            if (c->rpos > 0) c->rpos--;
        } else if (c->rpos < (int)sizeof(c->rbuf) - 1) {
            c->rbuf[c->rpos++] = ch;
        }
    }
}

static void main_loop(router_t *r) {
    struct epoll_event events[MAX_EVENTS];

    while (r->running) {
        int nfds = epoll_wait(r->epoll_fd, events, MAX_EVENTS, 1000);
        time_t now = time(NULL);

        for (int i = 0; i < nfds; i++) {
            int fd = events[i].data.fd;

            if (fd == r->tcp_listen_fd) {
                handle_new_client(r);
            } else if (fd == r->udp_fd) {
                handle_udp_packet(r);
            } else {
                client_t *c = client_find(fd);
                if (c) handle_client_data(r, c);
            }
        }

        /* 30 秒周期发送 */
        if (now - r->last_periodic_send >= PERIODIC_INTERVAL) {
            rip_periodic_send(r->udp_fd, &r->rt, &r->nt);
            r->last_periodic_send = now;
        }

        /* 邻居超时检查 (180s) */
        if (neighbor_check_timeout(&r->nt, &r->rt, now)) {
            rip_triggered_update(r->udp_fd, &r->rt, &r->nt);
        }

        /* 路由垃圾回收 (120s) */
        route_cleanup_timeout(&r->rt);
    }
}

int main(int argc, char *argv[]) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s <config_file>\n", argv[0]);
        return 1;
    }

    signal(SIGPIPE, SIG_IGN);
    signal(SIGCHLD, SIG_IGN);

    for (int i = 0; i < MAX_CLIENTS; i++) {
        g_clients[i].fd = -1;
    }

    if (init_router(&g_router, argv[1]) < 0) {
        fprintf(stderr, "Router initialization failed\n");
        return 1;
    }

    printf("[LOG] Router %d entering main loop\n", g_router.router_id);
    main_loop(&g_router);

    router_cleanup(&g_router);
    printf("[LOG] Router %d shut down\n", g_router.router_id);
    return 0;
}
