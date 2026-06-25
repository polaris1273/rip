#include "types.h"

// 初始化route table
void route_init(routing_table_t *rt, int my_id)
{
    memset(rt, 0, sizeof(*rt));
    rt->entries[0].dest = my_id;
    rt->entries[0].next_hop = 0;
    rt->entries[0].cost = 0;
    rt->entries[0].last_updated = time(NULL);
    rt->entries[0].source_neighbor = 0;
    rt->entries[0].is_local = 1;
    rt->count = 1; // 自己初始化
}

// 根据dest在route table中索引对应的路由条目
int route_find(routing_table_t *rt, uint32_t dest)
{
    for (int i = 0; i < rt->count; i++)
    {
        if (rt->entries[i].dest == dest)
            return i;
    }
    return -1;
}

// 找到路由条目放回cost，没有找到返回INFINITY_HOPS
uint8_t route_get_cost(routing_table_t *rt, uint32_t dest)
{
    int idx = route_find(rt, dest);
    if (idx < 0)
        return INFINITY_HOPS;
    return rt->entries[idx].cost;
}

// 新路由条目处理
int route_update(routing_table_t *rt, uint32_t dest, uint32_t next_hop,
                 uint8_t cost, int source_neighbor)
{
    // 如果路由表中没有该目的地的路由条目，则添加新条目
    int idx = route_find(rt, dest);
    if (idx < 0)
    {
        if (cost >= INFINITY_HOPS)
            return 0;
        idx = rt->count++;
        rt->entries[idx].dest = dest;
        rt->entries[idx].next_hop = next_hop;
        rt->entries[idx].cost = cost;
        rt->entries[idx].last_updated = time(NULL);
        rt->entries[idx].source_neighbor = source_neighbor;
        rt->entries[idx].is_local = 0; // 外部学习路由
        return 1;
    }
    // 如果路由表中已经有该目的地的路由条目，则更新已有条目
    route_entry_t *r = &rt->entries[idx]; // 直接取地址修改
    if (r->next_hop == next_hop)
    {
        if (r->cost != cost)
        {
            r->cost = cost;
            r->last_updated = time(NULL);
            return 1;
        }
    }
    else if (cost < r->cost)
    {
        r->cost = cost;
        r->next_hop = next_hop;
        r->last_updated = time(NULL);
        r->source_neighbor = source_neighbor;
        return 1;
    }
    return 0;
}

// 删除路由条目
void route_delete(routing_table_t *rt, int index)
{
    if (index < 0 || index >= rt->count)
        return;
    // memmove内存迁移函数，参数一是目标地址，参数二是源地址，参数三是要移动的字节数
    memmove(&rt->entries[index], &rt->entries[index + 1],
            (rt->count - index - 1) * sizeof(route_entry_t));
    rt->count--;
}

// 清理died neighbor的路由条目
void route_invalidate_by_neighbor(routing_table_t *rt, int neighbor_id)
{
    for (int i = 0; i < rt->count; i++)
    {
        if (rt->entries[i].is_local)
            continue;
        int match = (rt->entries[i].source_neighbor == neighbor_id) ||
                    (rt->entries[i].next_hop == (uint32_t)neighbor_id);
        if (match && rt->entries[i].cost < INFINITY_HOPS)
        {
            printf("[LOG] Route %u invalidated (neighbor %d down)\n",
                   (unsigned)rt->entries[i].dest, neighbor_id);
            rt->entries[i].cost = INFINITY_HOPS;
            rt->entries[i].last_updated = time(NULL);
        }
    }
}

// 清理超时路由
void route_cleanup_timeout(routing_table_t *rt)
{
    time_t now = time(NULL);
    for (int i = rt->count - 1; i >= 0; i--)
    {
        if (rt->entries[i].cost >= INFINITY_HOPS &&
            now - rt->entries[i].last_updated >= ROUTE_GC_TIMEOUT)
        {
            printf("[LOG] Route %u garbage collected (cost=16 for 120s)\n",
                   (unsigned)rt->entries[i].dest);
            route_delete(rt, i);
        }
    }
}

// 打印路由表
void route_print(routing_table_t *rt)
{
    printf("%-10s %-10s %-8s %-10s %-10s\n",
           "Dest", "NextHop", "Cost", "Source", "Local");
    printf("--------------------------------------------------------\n");
    for (int i = 0; i < rt->count; i++)
    {
        route_entry_t *r = &rt->entries[i];
        printf("%-10u %-10u %-8u %-10d %-10d\n",
               (unsigned)r->dest, (unsigned)r->next_hop,
               (unsigned)r->cost, r->source_neighbor, r->is_local);
    }
}
