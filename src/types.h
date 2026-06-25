#ifndef TYPES_H
#define TYPES_H

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <time.h>
#include <errno.h>
#include <ctype.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/epoll.h>
#include <netdb.h>
#include <arpa/inet.h>
#include <netinet/in.h>

/* ============================================================
 * config — INI-style config parser
 * ============================================================ */
#define MAX_NEIGHBORS     16
#define MAX_LINE_LEN      256
#define NEIGHBOR_ADDR_LEN 128

typedef struct {
    int  router_id;
    int  udp_port;
    int  tcp_port;
    struct {
        char addr_str[NEIGHBOR_ADDR_LEN];
        int  cost;
        int  id;
    } neighbors[MAX_NEIGHBORS];
    int  neighbor_count;
} config_t;

/* ============================================================
 * route — routing table (distance vector / Bellman-Ford)
 * ============================================================ */
#define MAX_ROUTES        128
#define INFINITY_HOPS     16
#define ROUTE_GC_TIMEOUT  120

typedef struct {
    uint32_t dest;
    uint32_t next_hop;
    uint8_t  cost;
    time_t   last_updated;
    int      source_neighbor;
    int      is_local;
} route_entry_t;

typedef struct {
    route_entry_t entries[MAX_ROUTES];
    int           count;
} routing_table_t;

/* ============================================================
 * neighbor — neighbor table and timeout detection
 * ============================================================ */
#define NEIGHBOR_TIMEOUT 180

typedef struct {
    int                     id;
    struct sockaddr_storage addr;
    socklen_t               addr_len;
    int                     cost;
    int                     active;
    time_t                  last_recv_time;
} neighbor_entry_t;

typedef struct {
    neighbor_entry_t entries[MAX_NEIGHBORS];
    int              count;
} neighbor_table_t;

/* ============================================================
 * rip — RIP message format and protocol operations
 * ============================================================ */
#define RIP_CMD_REQUEST          1
#define RIP_CMD_RESPONSE         2
#define RIP_CMD_TRIGGERED_UPDATE 3
#define RIP_MAX_ENTRIES          25

typedef struct __attribute__((packed)) {
    uint32_t dest;
    uint32_t next_hop;
    uint8_t  cost;
    uint8_t  padding[3];
} rip_entry_t;

typedef struct __attribute__((packed)) {
    uint8_t  command;
    uint8_t  version;
    uint16_t entry_count;
} rip_msg_header_t;

#define RIP_MSG_MAX_SIZE \
    (sizeof(rip_msg_header_t) + RIP_MAX_ENTRIES * sizeof(rip_entry_t))

/* ============================================================
 * init — router lifecycle
 * ============================================================ */
typedef struct {
    int       router_id;
    int       udp_fd;
    int       tcp_listen_fd;
    uint16_t  udp_port;
    uint16_t  tcp_port;
    int       epoll_fd;
    int       running;
    time_t    last_periodic_send;
    routing_table_t rt;
    neighbor_table_t nt;
} router_t;

/* ============================================================
 * Public function declarations
 * ============================================================ */

/* config.c */
int  load_config(const char *path, config_t *cfg);

/* route.c */
void    route_init(routing_table_t *rt, int my_id);
int     route_update(routing_table_t *rt, uint32_t dest, uint32_t next_hop,
                     uint8_t cost, int source_neighbor);
int     route_find(routing_table_t *rt, uint32_t dest);
uint8_t route_get_cost(routing_table_t *rt, uint32_t dest);
void    route_delete(routing_table_t *rt, int index);
void    route_invalidate_by_neighbor(routing_table_t *rt, int neighbor_id);
void    route_cleanup_timeout(routing_table_t *rt);
void    route_print(routing_table_t *rt);

/* neighbor.c */
void neighbor_init(neighbor_table_t *nt);
int  neighbor_find_by_addr(neighbor_table_t *nt, struct sockaddr *addr,
                           socklen_t len);
int  neighbor_find_by_id(neighbor_table_t *nt, int id);
int  neighbor_check_timeout(neighbor_table_t *nt, routing_table_t *rt,
                            time_t now);
void neighbor_link_down(neighbor_table_t *nt, routing_table_t *rt, int id);
void neighbor_link_up(neighbor_table_t *nt, int id);
void neighbor_print(neighbor_table_t *nt);

/* rip.c */
int  rip_build_dv(routing_table_t *rt, rip_entry_t *entries,
                  int max_entries, int for_neighbor_id);
int  rip_send_dv(int udp_fd, routing_table_t *rt, neighbor_entry_t *neighbor,
                 int for_neighbor_id);
void rip_periodic_send(int udp_fd, routing_table_t *rt, neighbor_table_t *nt);
void rip_triggered_update(int udp_fd, routing_table_t *rt, neighbor_table_t *nt);
int  rip_process_update(routing_table_t *rt, neighbor_table_t *nt,
                        int neighbor_idx, rip_entry_t *entries, int count);

/* console.c */
int  console_process_command(int fd, routing_table_t *rt, neighbor_table_t *nt,
                             int my_id, const char *cmd);

/* init.c */
int  init_router(router_t *r, const char *config_path);
void router_cleanup(router_t *r);

#endif /* TYPES_H */
