#include "types.h"

void route_init(routing_table_t *rt, int my_id) {
    memset(rt, 0, sizeof(*rt));
    rt->entries[0].dest = my_id;
    rt->entries[0].next_hop = 0;
    rt->entries[0].cost = 0;
    rt->entries[0].last_updated = time(NULL);
    rt->entries[0].source_neighbor = 0;
    rt->entries[0].is_local = 1;
    rt->count = 1;
}

int route_find(routing_table_t *rt, uint32_t dest) {
    for (int i = 0; i < rt->count; i++) {
        if (rt->entries[i].dest == dest) return i;
    }
    return -1;
}

uint8_t route_get_cost(routing_table_t *rt, uint32_t dest) {
    int idx = route_find(rt, dest);
    if (idx < 0) return INFINITY_HOPS;
    return rt->entries[idx].cost;
}

int route_update(routing_table_t *rt, uint32_t dest, uint32_t next_hop,
                 uint8_t cost, int source_neighbor) {
    if (cost > INFINITY_HOPS) cost = INFINITY_HOPS;

    int idx = route_find(rt, dest);
    if (idx < 0) {
        if (cost >= INFINITY_HOPS) return 0;
        if (rt->count >= MAX_ROUTES) return 0;
        idx = rt->count++;
        rt->entries[idx].dest = dest;
        rt->entries[idx].next_hop = next_hop;
        rt->entries[idx].cost = cost;
        rt->entries[idx].last_updated = time(NULL);
        rt->entries[idx].source_neighbor = source_neighbor;
        rt->entries[idx].is_local = 0;
        return 1;
    }

    route_entry_t *r = &rt->entries[idx];
    if (r->next_hop == next_hop) {
        if (r->cost != cost) {
            r->cost = cost;
            r->last_updated = time(NULL);
            return 1;
        }
    } else if (cost < r->cost) {
        r->cost = cost;
        r->next_hop = next_hop;
        r->last_updated = time(NULL);
        r->source_neighbor = source_neighbor;
        return 1;
    }
    return 0;
}

void route_delete(routing_table_t *rt, int index) {
    if (index < 0 || index >= rt->count) return;
    memmove(&rt->entries[index], &rt->entries[index + 1],
            (rt->count - index - 1) * sizeof(route_entry_t));
    rt->count--;
}

void route_invalidate_by_neighbor(routing_table_t *rt, int neighbor_id) {
    for (int i = 0; i < rt->count; i++) {
        if (rt->entries[i].is_local) continue;
        int match = (rt->entries[i].source_neighbor == neighbor_id) ||
                    (rt->entries[i].next_hop == (uint32_t)neighbor_id);
        if (match && rt->entries[i].cost < INFINITY_HOPS) {
            printf("[LOG] Route %u invalidated (neighbor %d down)\n",
                   (unsigned)rt->entries[i].dest, neighbor_id);
            rt->entries[i].cost = INFINITY_HOPS;
            rt->entries[i].last_updated = time(NULL);
        }
    }
}

void route_cleanup_timeout(routing_table_t *rt) {
    time_t now = time(NULL);
    for (int i = rt->count - 1; i >= 0; i--) {
        if (rt->entries[i].cost >= INFINITY_HOPS &&
            now - rt->entries[i].last_updated >= ROUTE_GC_TIMEOUT) {
            printf("[LOG] Route %u garbage collected (cost=16 for 120s)\n",
                   (unsigned)rt->entries[i].dest);
            route_delete(rt, i);
        }
    }
}

void route_print(routing_table_t *rt) {
    printf("%-10s %-10s %-8s %-10s %-10s\n",
           "Dest", "NextHop", "Cost", "Source", "Local");
    printf("--------------------------------------------------------\n");
    for (int i = 0; i < rt->count; i++) {
        route_entry_t *r = &rt->entries[i];
        printf("%-10u %-10u %-8u %-10d %-10d\n",
               (unsigned)r->dest, (unsigned)r->next_hop,
               (unsigned)r->cost, r->source_neighbor, r->is_local);
    }
}
