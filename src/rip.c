#include "types.h"

int rip_build_dv(routing_table_t *rt, rip_entry_t *entries,
                 int max_entries, int for_neighbor_id) {
    int count = 0;
    for (int i = 0; i < rt->count && count < max_entries; i++) {
        route_entry_t *r = &rt->entries[i];

        rip_entry_t *e = &entries[count];
        e->dest     = htonl(r->dest);
        e->next_hop = htonl(r->next_hop);

        /* 水平分割：从该邻居学到的路由，通告 cost=16 */
        if (r->source_neighbor == for_neighbor_id && !r->is_local) {
            e->cost = INFINITY_HOPS;
        } else {
            e->cost = r->cost;
        }
        memset(e->padding, 0, sizeof(e->padding));
        count++;
    }
    return count;
}

int rip_send_dv(int udp_fd, routing_table_t *rt, neighbor_entry_t *neighbor,
                 int for_neighbor_id) {
    uint8_t buf[RIP_MSG_MAX_SIZE];
    rip_msg_header_t *hdr = (rip_msg_header_t *)buf;
    rip_entry_t *entries = (rip_entry_t *)(buf + sizeof(rip_msg_header_t));

    hdr->command = RIP_CMD_RESPONSE;
    hdr->version = 1;

    int count = rip_build_dv(rt, entries, RIP_MAX_ENTRIES, for_neighbor_id);
    hdr->entry_count = htons(count);

    size_t msg_size = sizeof(rip_msg_header_t) + count * sizeof(rip_entry_t);
    ssize_t sent = sendto(udp_fd, buf, msg_size, 0,
                          (struct sockaddr *)&neighbor->addr,
                          neighbor->addr_len);
    if (sent < 0) {
        perror("sendto");
        return -1;
    }
    return 0;
}

void rip_periodic_send(int udp_fd, routing_table_t *rt, neighbor_table_t *nt) {
    for (int i = 0; i < nt->count; i++) {
        if (!nt->entries[i].active) continue;
        rip_send_dv(udp_fd, rt, &nt->entries[i], nt->entries[i].id);
    }
    printf("[LOG] Periodic update sent to all active neighbors\n");
}

void rip_triggered_update(int udp_fd, routing_table_t *rt,
                          neighbor_table_t *nt) {
    for (int i = 0; i < nt->count; i++) {
        if (!nt->entries[i].active) continue;
        rip_send_dv(udp_fd, rt, &nt->entries[i], nt->entries[i].id);
    }
    printf("[LOG] Triggered update sent\n");
}

int rip_process_update(routing_table_t *rt, neighbor_table_t *nt,
                        int neighbor_idx, rip_entry_t *entries, int count) {
    int changed = 0;
    neighbor_entry_t *nb = &nt->entries[neighbor_idx];
    int my_cost_to_nb = nb->cost;

    for (int i = 0; i < count; i++) {
        uint32_t dest = ntohl(entries[i].dest);
        uint8_t  cost = entries[i].cost;

        int new_cost = my_cost_to_nb + cost;
        if (new_cost > INFINITY_HOPS) new_cost = INFINITY_HOPS;

        if ((int)dest == 0) continue;

        if (route_update(rt, dest, nb->id, new_cost, nb->id)) {
            changed = 1;
            printf("[LOG] Route updated: dest=%u via=%d cost=%u\n",
                   (unsigned)dest, nb->id, (unsigned)new_cost);
        }
    }
    return changed;
}
