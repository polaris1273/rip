#include "types.h"

void neighbor_init(neighbor_table_t *nt)
{
    memset(nt, 0, sizeof(*nt));
}

int neighbor_find_by_addr(neighbor_table_t *nt, struct sockaddr *addr,
                          socklen_t len)
{
    for (int i = 0; i < nt->count; i++)
    {
        if (nt->entries[i].addr_len != len)
            continue;
        if (memcmp(&nt->entries[i].addr, addr, len) == 0)
            return i;
    }
    return -1;
}

int neighbor_find_by_id(neighbor_table_t *nt, int id)
{
    for (int i = 0; i < nt->count; i++)
    {
        if (nt->entries[i].id == id)
            return i;
    }
    return -1;
}

int neighbor_check_timeout(neighbor_table_t *nt, routing_table_t *rt,
                           time_t now)
{
    int changed = 0;
    for (int i = 0; i < nt->count; i++)
    {
        neighbor_entry_t *nb = &nt->entries[i];
        if (!nb->active)
            continue;
        if (now - nb->last_recv_time >= NEIGHBOR_TIMEOUT)
        {
            printf("[LOG] Neighbor %d timeout (180s), marking as down\n", nb->id);
            nb->active = 0;
            route_invalidate_by_neighbor(rt, nb->id);
            changed = 1;
        }
    }
    return changed;
}

void neighbor_link_down(neighbor_table_t *nt, routing_table_t *rt, int id)
{
    int idx = neighbor_find_by_id(nt, id);
    if (idx < 0)
    {
        printf("Neighbor %d not found\n", id);
        return;
    }
    nt->entries[idx].active = 0;
    route_invalidate_by_neighbor(rt, id);
    printf("[LOG] link down neighbor %d, routes invalidated\n", id);
}

void neighbor_link_up(neighbor_table_t *nt, int id)
{
    int idx = neighbor_find_by_id(nt, id);
    if (idx < 0)
    {
        printf("Neighbor %d not found\n", id);
        return;
    }
    nt->entries[idx].active = 1;
    nt->entries[idx].last_recv_time = time(NULL);
    printf("[LOG] link up neighbor %d\n", id);
}

void neighbor_print(neighbor_table_t *nt)
{
    printf("%-8s %-24s %-8s %-10s\n", "ID", "Address", "Status", "LastSeen");
    printf("--------------------------------------------------------\n");
    time_t now = time(NULL);
    for (int i = 0; i < nt->count; i++)
    {
        neighbor_entry_t *nb = &nt->entries[i];
        char addr_str[64];
        // 将二进制转化为可读的IP地址字符串
        getnameinfo((struct sockaddr *)&nb->addr, nb->addr_len,
                    addr_str, sizeof(addr_str), NULL, 0, NI_NUMERICHOST);
        printf("%-8d %-24s %-8s %lds ago\n",
               nb->id, addr_str,
               nb->active ? "up" : "DOWN",
               (long)(now - nb->last_recv_time));
    }
}
