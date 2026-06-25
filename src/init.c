#include "types.h"

static int resolve_and_add_neighbor(neighbor_table_t *nt, const char *addr_str,
                                     int cost, int neighbor_id) {
    if (nt->count >= MAX_NEIGHBORS) return -1;

    char buf[128], *port_str;
    strncpy(buf, addr_str, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = '\0';

    char *colon = strrchr(buf, ':');
    if (!colon) {
        fprintf(stderr, "Invalid neighbor address: %s (missing port)\n", addr_str);
        return -1;
    }
    *colon = '\0';
    port_str = colon + 1;
    char *host_str = buf;

    if (host_str[0] == '[') {
        host_str++;
        char *bracket = strrchr(host_str, ']');
        if (bracket) *bracket = '\0';
    }

    struct addrinfo hints, *res;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family   = AF_UNSPEC;   /* 同时支持 IPv4 和 IPv6 */
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_flags    = AI_ADDRCONFIG;

    int ret = getaddrinfo(host_str, port_str, &hints, &res);
    if (ret != 0) {
        fprintf(stderr, "getaddrinfo(%s:%s) failed: %s\n",
                host_str, port_str, gai_strerror(ret));
        return -1;
    }

    neighbor_entry_t *nb = &nt->entries[nt->count];
    nb->id = neighbor_id;
    nb->cost = cost;
    nb->active = 1;
    nb->last_recv_time = time(NULL);
    memcpy(&nb->addr, res->ai_addr, res->ai_addrlen);
    nb->addr_len = res->ai_addrlen;

    char addr_print[64];
    getnameinfo(res->ai_addr, res->ai_addrlen, addr_print, sizeof(addr_print),
                NULL, 0, NI_NUMERICHOST);
    printf("  Neighbor %d: %s port %s cost %d\n",
           nb->id, addr_print, port_str, cost);

    freeaddrinfo(res);
    nt->count++;
    return 0;
}

int init_router(router_t *r, const char *config_path) {
    setvbuf(stdout, NULL, _IONBF, 0);
    memset(r, 0, sizeof(*r));

    config_t cfg;
    if (load_config(config_path, &cfg) < 0) {
        fprintf(stderr, "Failed to load config: %s\n", config_path);
        return -1;
    }

    r->router_id = cfg.router_id;
    r->udp_port  = cfg.udp_port;
    r->tcp_port  = cfg.tcp_port;
    r->running   = 1;

    printf("=== Router %d initializing ===\n", r->router_id);
    printf("UDP port: %d, TCP port: %d\n", r->udp_port, r->tcp_port);

    route_init(&r->rt, r->router_id);
    neighbor_init(&r->nt);

    /* 验证邻居 ID：检查重复和自身冲突 */
    int id_seen[MAX_NEIGHBORS] = {0};
    int id_count = 0;
    for (int i = 0; i < cfg.neighbor_count; i++) {
        int nid = cfg.neighbors[i].id;
        if (nid == 0) {
            nid = i + 1;
            if (nid == r->router_id) nid++;
            cfg.neighbors[i].id = nid;
        }
        if (nid == r->router_id) {
            fprintf(stderr, "ERROR: neighbor id %d conflicts with router_id\n", nid);
            return -1;
        }
        for (int j = 0; j < id_count; j++) {
            if (id_seen[j] == nid) {
                fprintf(stderr, "WARNING: duplicate neighbor id %d\n", nid);
                break;
            }
        }
        id_seen[id_count++] = nid;
    }

    for (int i = 0; i < cfg.neighbor_count; i++) {
        int nid = cfg.neighbors[i].id;
        printf("Adding neighbor: id=%d addr=%s cost=%d\n",
               nid, cfg.neighbors[i].addr_str, cfg.neighbors[i].cost);
        if (resolve_and_add_neighbor(&r->nt, cfg.neighbors[i].addr_str,
                                      cfg.neighbors[i].cost, nid) < 0) {
            fprintf(stderr, "ERROR: Failed to add neighbor %d\n", nid);
        }
        if (cfg.neighbors[i].cost < INFINITY_HOPS) {
            route_update(&r->rt, nid, nid, cfg.neighbors[i].cost, 0);
        }
    }
    printf("Total: %d neighbors, %d routes\n", r->nt.count, r->rt.count);

    /* 创建 UDP socket */
    r->udp_fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (r->udp_fd < 0) { perror("socket(udp)"); return -1; }

    int opt = 1;
    setsockopt(r->udp_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in udp_addr;
    memset(&udp_addr, 0, sizeof(udp_addr));
    udp_addr.sin_family = AF_INET;
    udp_addr.sin_addr.s_addr = INADDR_ANY;
    udp_addr.sin_port = htons(r->udp_port);

    if (bind(r->udp_fd, (struct sockaddr *)&udp_addr, sizeof(udp_addr)) < 0) {
        perror("bind(udp)");
        return -1;
    }

    int flags = fcntl(r->udp_fd, F_GETFL, 0);
    fcntl(r->udp_fd, F_SETFL, flags | O_NONBLOCK);

    /* 创建 TCP 监听 socket */
    r->tcp_listen_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (r->tcp_listen_fd < 0) { perror("socket(tcp)"); return -1; }

    setsockopt(r->tcp_listen_fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    struct sockaddr_in tcp_addr;
    memset(&tcp_addr, 0, sizeof(tcp_addr));
    tcp_addr.sin_family = AF_INET;
    tcp_addr.sin_addr.s_addr = INADDR_ANY;
    tcp_addr.sin_port = htons(r->tcp_port);

    if (bind(r->tcp_listen_fd, (struct sockaddr *)&tcp_addr, sizeof(tcp_addr)) < 0) {
        perror("bind(tcp)");
        return -1;
    }
    if (listen(r->tcp_listen_fd, SOMAXCONN) < 0) {
        perror("listen");
        return -1;
    }

    flags = fcntl(r->tcp_listen_fd, F_GETFL, 0);
    fcntl(r->tcp_listen_fd, F_SETFL, flags | O_NONBLOCK);

    /* 初始化 epoll */
    r->epoll_fd = epoll_create1(0);
    if (r->epoll_fd < 0) { perror("epoll_create1"); return -1; }

    struct epoll_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.events = EPOLLIN;
    ev.data.fd = r->udp_fd;
    epoll_ctl(r->epoll_fd, EPOLL_CTL_ADD, r->udp_fd, &ev);

    ev.data.fd = r->tcp_listen_fd;
    epoll_ctl(r->epoll_fd, EPOLL_CTL_ADD, r->tcp_listen_fd, &ev);

    r->last_periodic_send = time(NULL);

    printf("=== Router %d initialization complete ===\n", r->router_id);
    return 0;
}

void router_cleanup(router_t *r) {
    if (r->udp_fd > 0) close(r->udp_fd);
    if (r->tcp_listen_fd > 0) close(r->tcp_listen_fd);
    if (r->epoll_fd > 0) close(r->epoll_fd);
}
