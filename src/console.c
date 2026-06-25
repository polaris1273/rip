#include "types.h"

static void route_id_str(uint32_t id, int my_id, char *buf, size_t size) {
    if (id == 0) {
        snprintf(buf, size, "-");
    } else if ((int)id == my_id) {
        snprintf(buf, size, "local");
    } else {
        snprintf(buf, size, "router-%u", (unsigned)id);
    }
}

int console_process_command(int fd, routing_table_t *rt, neighbor_table_t *nt,
                             int my_id, const char *cmd) {
    if (strcmp(cmd, "help") == 0) {
        dprintf(fd, "\r\nCommands:\r\n");
        dprintf(fd, "  show route       - Display routing table\r\n");
        dprintf(fd, "  show neighbors   - Display neighbor status\r\n");
        dprintf(fd, "  link down <id>   - Manually disable link to neighbor\r\n");
        dprintf(fd, "  link up <id>     - Manually restore link to neighbor\r\n");
        dprintf(fd, "  quit/exit        - Disconnect\r\n");
        return 0;
    }
    else if (strcmp(cmd, "show route") == 0) {
        dprintf(fd, "\r\n%-10s %-10s %-8s %-10s %-10s\r\n",
                "Dest", "NextHop", "Cost", "Source", "Local");
        dprintf(fd, "--------------------------------------------------------\r\n");
        for (int i = 0; i < rt->count; i++) {
            route_entry_t *r = &rt->entries[i];
            char dest_str[32], next_str[32];
            route_id_str(r->dest, my_id, dest_str, sizeof(dest_str));
            route_id_str(r->next_hop, my_id, next_str, sizeof(next_str));

            char src[16];
            if (r->source_neighbor == 0) snprintf(src, sizeof(src), "-");
            else snprintf(src, sizeof(src), "router-%d", r->source_neighbor);

            dprintf(fd, "%-10s %-10s %-8u %-10s %-10s\r\n",
                    dest_str, next_str, (unsigned)r->cost, src,
                    r->is_local ? "yes" : "no");
        }
        dprintf(fd, "\r\nTotal: %d routes\r\n", rt->count);
        return 0;
    }
    else if (strcmp(cmd, "show neighbors") == 0) {
        dprintf(fd, "\r\n%-8s %-22s %-8s %-10s\r\n",
                "ID", "Address", "Status", "LastSeen");
        dprintf(fd, "--------------------------------------------------------\r\n");
        time_t now = time(NULL);
        for (int i = 0; i < nt->count; i++) {
            neighbor_entry_t *nb = &nt->entries[i];
            char addr_str[64];
            getnameinfo((struct sockaddr *)&nb->addr, nb->addr_len,
                        addr_str, sizeof(addr_str), NULL, 0, NI_NUMERICHOST);
            dprintf(fd, "%-8d %-22s %-8s %lds\r\n",
                    nb->id, addr_str,
                    nb->active ? "up" : "DOWN",
                    (long)(now - nb->last_recv_time));
        }
        return 0;
    }
    else if (strncmp(cmd, "link down ", 10) == 0) {
        int nid = atoi(cmd + 10);
        neighbor_link_down(nt, rt, nid);
        dprintf(fd, "Link to neighbor %d set to DOWN.\r\n", nid);
        return 1;  /* routing table changed */
    }
    else if (strncmp(cmd, "link up ", 8) == 0) {
        int nid = atoi(cmd + 8);
        neighbor_link_up(nt, nid);
        dprintf(fd, "Link to neighbor %d set to UP.\r\n", nid);
        return 0;
    }
    else {
        dprintf(fd, "Unknown command: %s\r\n", cmd);
        return 0;
    }
}
