
# 网络路由协议（RIP）模拟程序——开发说明

---

## 1. 项目概述

### 1.1 目标

实现一个 RIP（Routing Information Protocol）模拟器，模拟多台路由器之间通过 UDP 交换距离向量路由信息、使用 Bellman-Ford 算法更新路由表的完整过程。

### 1.2 技术栈

| 项目         | 选型                                                                   |
| ------------ | ---------------------------------------------------------------------- |
| 语言         | C（Linux 环境）                                                        |
| I/O 复用     | **epoll**（同时监听 UDP socket + TCP listen socket）             |
| 周期定时     | epoll 超时机制（`epoll_wait` timeout），**不使用 sleep/alarm** |
| 地址解析     | `getaddrinfo`（支持 IP 地址和主机名）                                |
| TCP 并发模型 | **多进程**（`fork`），每个客户端一个子进程                     |
| 信号处理     | `SIGCHLD`（回收子进程）、`SIGPIPE`（忽略）                         |
| 配置文件     | INI 风格 key = value                                                   |
| RIP 消息     | 自定义二进制格式（网络字节序）                                         |
| 拓扑结构     | 三角形 full mesh                                                       |

### 1.3 制定依据

- RFC 1058（RIP v1）基本原理
- 任务书六大功能模块
- 任务书技术要求(1)~(6)，其中 (2) 已更正为：**使用 select/poll/epoll 的超时机制实现 30 秒周期发送**

---

## 2. 系统架构

### 2.1 进程架构

```
┌──────────────────────────────────────────────────┐
│                   主进程 (Router)                  │
│                                                    │
│  ┌──────────┐  ┌──────────┐  ┌──────────────────┐ │
│  │ UDP收发   │  │ epoll   │  │ TCP listen fd    │ │
│  │ (端口520) │  │ 事件循环 │  │ (端口8080)       │ │
│  └────┬─────┘  └────┬─────┘  └────────┬─────────┘ │
│       │             │                │             │
│       └─────────────┼────────────────┘             │
│                     │ accept()                      │
│                     │ fork()                        │
│           ┌─────────┴──────────┐                   │
│           │    子进程 1         │   子进程 2 ...     │
│           │  处理 telnet 客户端  │                   │
│           └────────────────────┘                   │
│                                                    │
│  ┌──────────────────────────────────────────────┐  │
│  │              共享数据（全局变量）               │  │
│  │  - 路由表 (routing_table)                     │  │
│  │  - 邻居表 (neighbor_table)                    │  │
│  │  - 路由器自身信息 (my_info)                   │  │
│  └──────────────────────────────────────────────┘  │
└──────────────────────────────────────────────────┘
```

- 主进程：epoll 循环，处理 UDP 收包（路由更新）、周期定时器（30s 发送）、TCP accept（新客户端）
- 子进程：处理单个 telnet 客户端交互，通过 `fork` 继承父进程的内存快照访问路由数据

### 2.2 数据流

```
邻居路由器 ──UDP──> epoll_wait ──> 解析RIP消息
                                     │
                                     ▼
                              Bellman-Ford 更新路由表
                                     │
                                     ▼
                              检查是否有变化 ──有──> 触发更新（立即发送）
                                     │
                              无      │
                                     ▼
                              等待下一事件

epoll_wait 超时 ──> 30秒到期 ──> 向所有活跃邻居发送距离向量
```

---

## 3. 配置文件设计

### 3.1 格式

```ini
# router.conf —— 路由器 {id} 的配置文件
# '#' 开头的行为注释，空行忽略

router_id  = 1
udp_port   = 520
tcp_port   = 8080
neighbor   = 127.0.0.1:520 1
neighbor   = 192.168.1.101:520 2
neighbor   = router3.local:520 1
```

字段说明：

| 字段          | 含义                         | 必填   |
| ------------- | ---------------------------- | ------ |
| `router_id` | 路由器唯一标识（正整数）     | 是     |
| `udp_port`  | UDP 监听端口（RIP 协议通信） | 是     |
| `tcp_port`  | TCP 监听端口（管理接口）     | 是     |
| `neighbor`  | 邻居地址`地址:端口 跳数`   | 可多个 |

- 邻居地址支持 IPv4（`127.0.0.1`）、IPv6（`::1`）、主机名（`router2.local`）
- 通过 `getaddrinfo` 统一解析为 `sockaddr` 结构

### 3.2 解析器设计

```
逐行读取:
  1. 去除行首行尾空白
  2. 跳过空行和 '#' 开头的注释
  3. 按 '=' 分割 key 和 value
  4. key 去空白后匹配 router_id / udp_port / tcp_port
  5. neighbor 行按空格分割: neighbor = <地址:端口> <cost>
```

解析函数集中在 `config.c` 中，暴露 `load_config(const char *path)` 一个入口。

### 3.3 三路由器测试拓扑配置

```
        R1 (520/8080)
       /  \
      /    \
  R2(520/8081) ---- R3(520/8082)
```

| 路由器 | 配置文件    | 邻居                                                 |
| ------ | ----------- | ---------------------------------------------------- |
| R1     | `r1.conf` | R2 (127.0.0.1:520 cost 1), R3 (127.0.0.1:520 cost 1) |
| R2     | `r2.conf` | R1 (127.0.0.1:520 cost 1), R3 (127.0.0.1:520 cost 1) |
| R3     | `r3.conf` | R1 (127.0.0.1:520 cost 1), R2 (127.0.0.1:520 cost 1) |

说明：三台路由器在同一台机器上用不同 UDP/TCP 端口模拟，UDP 端口统一 520 时需分 IP（用 loopback 的不同地址如 127.0.0.1/127.0.0.2/127.0.0.3 或不同端口）。**推荐不同端口方案**，配置更简单。

实际测试配置建议（不同端口）：

| 路由器 | UDP  | TCP  |
| ------ | ---- | ---- |
| R1     | 5200 | 8080 |
| R2     | 5201 | 8081 |
| R3     | 5202 | 8082 |

---

## 4. 核心数据结构

### 4.1 路由表条目

```c
#define MAX_ROUTES      128
#define INFINITY_HOPS   16      /* RIP 中 16 表示不可达 */

typedef struct {
    uint32_t dest;              /* 目标（路由器 ID） */
    uint32_t next_hop;          /* 下一跳（路由器 ID），0 表示直连 */
    uint8_t  cost;              /* 跳数，1~16 */
    time_t   last_updated;      /* 本条路由最后更新时间 */
    int      source_neighbor;   /* 从哪个邻居学到这条路由（用于水平分割） */
    int      is_local;          /* 1 = 本路由器直连网络 */
} route_entry_t;

typedef struct {
    route_entry_t entries[MAX_ROUTES];
    int           count;
} routing_table_t;
```

### 4.2 邻居表条目

```c
#define MAX_NEIGHBORS   16
#define NEIGHBOR_TIMEOUT 180   /* 180 秒无更新则失效 */

typedef struct {
    int             id;                 /* 邻居路由器 ID */
    struct sockaddr_storage addr;       /* 邻居地址（getaddrinfo 解析结果） */
    socklen_t       addr_len;
    int             cost;               /* 直连跳数（从配置文件读取） */
    int             active;             /* 1=正常, 0=手动 link down */
    time_t          last_recv_time;     /* 上次收到更新的时间 */
    int             known_routes[MAX_ROUTES]; /* 从该邻居学到的路由索引 */
    int             known_route_count;
} neighbor_entry_t;

typedef struct {
    neighbor_entry_t entries[MAX_NEIGHBORS];
    int              count;
} neighbor_table_t;
```

### 4.3 路由器自身信息

```c
typedef struct {
    int             router_id;
    int             udp_fd;         /* UDP socket fd */
    int             tcp_listen_fd;  /* TCP 监听 socket fd */
    uint16_t        udp_port;
    uint16_t        tcp_port;
    int             running;        /* 主循环运行标志 */
    int             epoll_fd;       /* epoll 实例 fd */
    time_t          last_periodic_send;  /* 上次周期发送时间 */
} router_t;
```

### 4.4 RIP 消息格式（自定义二进制）

```c
#define RIP_CMD_REQUEST          1
#define RIP_CMD_RESPONSE         2
#define RIP_CMD_TRIGGERED_UPDATE 3

/* 每个路由条目 */
typedef struct __attribute__((packed)) {
    uint32_t dest;          /* 目标路由器 ID（网络字节序） */
    uint32_t next_hop;      /* 下一跳 ID（网络字节序） */
    uint8_t  cost;          /* 跳数 */
    uint8_t  padding[3];    /* 对齐填充 */
} rip_entry_t;

/* RIP 消息头 + 负载 */
typedef struct __attribute__((packed)) {
    uint8_t  command;       /* 1=request, 2=response, 3=triggered */
    uint8_t  version;       /* 1 */
    uint16_t entry_count;   /* 后续条目数量（网络字节序） */
    /* 后面紧跟 entry_count 个 rip_entry_t */
} rip_msg_header_t;

#define RIP_MAX_ENTRIES  25
#define RIP_MSG_MAX_SIZE (sizeof(rip_msg_header_t) + \
                           RIP_MAX_ENTRIES * sizeof(rip_entry_t))
```

---

## 5. 模块详细设计

---

### 模块 1：路由器初始化（`init.c`）

#### 5.1 流程

```
main(argc, argv)
  │
  ├─ 1. 检查参数: ./router <config_file>
  │
  ├─ 2. load_config(config_file)
  │     ├─ 读取 router_id, udp_port, tcp_port
  │     └─ 读取所有 neighbor 行
  │
  ├─ 3. 解析邻居地址
  │     for each neighbor:
  │       ├─ 解析 "地址:端口" 字符串
  │       ├─ getaddrinfo(addr_str, port_str, &hints, &res)
  │       │     hints: AF_UNSPEC, SOCK_DGRAM, AI_ADDRCONFIG
  │       ├─ 取 res->ai_addr 拷贝到 neighbor_table
  │       └─ freeaddrinfo(res)
  │
  ├─ 4. 创建 UDP socket
  │     ├─ socket(AF_INET, SOCK_DGRAM, 0)
  │     ├─ setsockopt(SO_REUSEADDR)  ← 允许多实例绑定同一端口
  │     ├─ bind() 到 udp_port
  │     └─ 设为非阻塞
  │
  ├─ 5. 创建 TCP 监听 socket
  │     ├─ socket(AF_INET, SOCK_STREAM, 0)
  │     ├─ setsockopt(SO_REUSEADDR)
  │     ├─ bind() 到 tcp_port
  │     ├─ listen(fd, SOMAXCONN)
  │     └─ 设为非阻塞
  │
  ├─ 6. 初始化 epoll
  │     ├─ epoll_create1(0)
  │     ├─ epoll_ctl 注册 UDP fd (EPOLLIN)
  │     └─ epoll_ctl 注册 TCP listen fd (EPOLLIN)
  │
  ├─ 7. 初始化路由表
  │     ├─ 添加本路由器直连路由 (dest=my_id, cost=0, local=1)
  │     └─ 添加直连邻居路由 (dest=neighbor_id, cost=配置值, local=0)
  │
  ├─ 8. 信号设置
  │     ├─ signal(SIGPIPE, SIG_IGN)    ← 防止 write 断开 socket 崩溃
  │     └─ signal(SIGCHLD, sigchld_handler) ← 回收子进程
  │
  └─ 9. 进入主循环 main_loop()
```

#### 5.2 关键细节

- **`getaddrinfo` hints 配置**：

```c
struct addrinfo hints;
memset(&hints, 0, sizeof(hints));
hints.ai_family   = AF_UNSPEC;    /* 允许 v4 和 v6 */
hints.ai_socktype = SOCK_DGRAM;   /* UDP */
hints.ai_flags    = AI_ADDRCONFIG; /* 只返回本机已配置的地址族 */
```

- **`SO_REUSEADDR`**：允许多个路由器实例在开发时绑定同一 IP 的不同端口，避免 `bind: Address already in use`
- **非阻塞设置**：`fcntl(fd, F_SETFL, O_NONBLOCK)` 或 `SOCK_NONBLOCK`

---

### 模块 2：路由表维护（`route.c`）

#### 5.3 接口函数

```c
/* 初始化路由表 */
void route_init(routing_table_t *rt, int my_id);

/* 添加/更新一条路由，返回 1=路由有变化, 0=无变化 */
int  route_update(routing_table_t *rt, uint32_t dest,
                  uint32_t next_hop, uint8_t cost,
                  int source_neighbor);

/* 查找去往 dest 的路由，返回索引，-1=未找到 */
int  route_find(routing_table_t *rt, uint32_t dest);

/* 获取去往 dest 的当前跳数（不可达返回 INFINITY_HOPS） */
uint8_t route_get_cost(routing_table_t *rt, uint32_t dest);

/* 删除一条路由 */
void route_delete(routing_table_t *rt, int index);

/* 将来自某邻居的所有路由标记为 16（邻居失效时用） */
void route_invalidate_by_neighbor(routing_table_t *rt, int neighbor_id);

/* 清理超时路由（cost=16 且超过 120s） */
void route_cleanup_timeout(routing_table_t *rt);

/* 构建距离向量（用于发送给邻居），跳过从该邻居学到的路由 */
int  route_build_dv(routing_table_t *rt, rip_entry_t *entries,
                    int max_entries, int for_neighbor_id);
```

#### 5.4 Bellman-Ford 更新算法

```c
/*
 * 收到邻居 N 发来的距离向量后，对每个条目 (dest, cost):
 *
 *   new_cost = my_cost_to_N + cost
 *   if new_cost > 16: new_cost = 16
 *
 *   查路由表:
 *     - 如果 dest 不在表中:
 *         if new_cost < 16: 添加 (dest, next_hop=N, cost=new_cost)
 *     - 如果 dest 已在表中且 next_hop == N:
 *         用 new_cost 更新（即使变大）
 *     - 如果 dest 已在表中且 next_hop != N:
 *         if new_cost < current_cost: 更新为 (dest, next_hop=N, cost=new_cost)
 *
 *   记录本次更新涉及的路由，如果有任何变化 → 触发更新
 */
```

详细伪代码：

```
process_rip_update(neighbor_id, entries[], count):
    changed = false
    my_cost_to_neighbor = get_neighbor_cost(neighbor_id)

    for each entry in entries:
        new_cost = min(my_cost_to_neighbor + entry.cost, 16)

        existing_idx = route_find(rt, entry.dest)
        if existing_idx == -1:
            if new_cost < 16:
                route_add(rt, entry.dest, neighbor_id, new_cost, neighbor_id)
                changed = true
        else:
            existing = rt.entries[existing_idx]
            if existing.next_hop == neighbor_id:
                if existing.cost != new_cost:
                    route_update(...)
                    changed = true
            else:
                if new_cost < existing.cost:
                    route_update(...)
                    changed = true

    return changed
```

---

### 模块 3：RIP 协议实现（`rip.c`）

#### 5.5 周期性发送（30 秒）

实现方式：**epoll_wait 超时**。

```c
#define PERIODIC_INTERVAL 30  /* 秒 */

void main_loop(router_t *r, routing_table_t *rt, neighbor_table_t *nt) {
    struct epoll_event events[16];

    while (r->running) {
        /* 关键：超时设为 1000ms，每秒检查一次 timer */
        int nfds = epoll_wait(r->epoll_fd, events, 16, 1000);

        time_t now = time(NULL);

        /* 处理 I/O 事件 */
        for (int i = 0; i < nfds; i++) {
            if (events[i].data.fd == r->tcp_listen_fd) {
                handle_new_client(r);
            } else if (events[i].data.fd == r->udp_fd) {
                handle_udp_packet(r, rt, nt);
            }
        }

        /* 检查周期发送计时器 */
        if (now - r->last_periodic_send >= PERIODIC_INTERVAL) {
            periodic_send(rt, nt);
            r->last_periodic_send = now;
        }

        /* 检查邻居超时（180s） */
        check_neighbor_timeout(rt, nt, now);

        /* 清理过期路由（120s） */
        route_cleanup_timeout(rt);
    }
}
```

为什么 epoll_wait timeout = 1000ms 而不是 30000ms？

- 如果设 30s，那在两次超时之间无法响应 socket 事件（epoll_wait 会一直阻塞）
- 设 1s 可以每秒检查 timer，同时对 I/O 事件响应延迟不超过 1s
- 这是 select/poll/epoll 超时做定时器的标准做法

#### 5.6 接收并处理更新

```c
void handle_udp_packet(router_t *r, routing_table_t *rt, neighbor_table_t *nt) {
    uint8_t buf[RIP_MSG_MAX_SIZE];
    struct sockaddr_storage from;
    socklen_t from_len = sizeof(from);

    ssize_t n = recvfrom(r->udp_fd, buf, sizeof(buf), 0,
                         (struct sockaddr *)&from, &from_len);
    if (n <= 0) return;

    /* 找到发送方邻居 */
    int neighbor_idx = find_neighbor_by_addr(nt, &from);
    if (neighbor_idx < 0) {
        /* 未知邻居发来的包，忽略 */
        return;
    }

    neighbor_entry_t *neighbor = &nt->entries[neighbor_idx];
    if (!neighbor->active) {
        /* 该邻居已被 link down，忽略其包 */
        return;
    }

    /* 解析消息 */
    rip_msg_header_t *hdr = (rip_msg_header_t *)buf;
    if (n < sizeof(rip_msg_header_t)) return;

    int entry_count = ntohs(hdr->entry_count);
    rip_entry_t *entries = (rip_entry_t *)(buf + sizeof(rip_msg_header_t));

    /* 更新邻居最后收包时间 */
    neighbor->last_recv_time = time(NULL);

    /* Bellman-Ford 处理 */
    int changed = process_rip_update(rt, nt, neighbor_idx, entries, entry_count);

    if (changed) {
        /* 触发更新 */
        triggered_update(rt, nt);
    }
}
```

#### 5.7 发送函数

```c
/* 周期发送：向所有活跃邻居发送完整距离向量 */
void periodic_send(routing_table_t *rt, neighbor_table_t *nt) {
    for (int i = 0; i < nt->count; i++) {
        if (!nt->entries[i].active) continue;
        send_dv_to_neighbor(rt, nt, i);
    }
    printf("[LOG] 周期发送完成 (30s)\n");
}

/* 触发更新：路由变化时立即发送，只发给受影响的邻居 */
void triggered_update(routing_table_t *rt, neighbor_table_t *nt) {
    for (int i = 0; i < nt->count; i++) {
        if (!nt->entries[i].active) continue;
        send_dv_to_neighbor(rt, nt, i);
    }
    printf("[LOG] 触发更新已发送\n");
}

/* 发送距离向量给指定邻居（含水平分割处理） */
void send_dv_to_neighbor(routing_table_t *rt, neighbor_table_t *nt,
                         int neighbor_idx) {
    neighbor_entry_t *neighbor = &nt->entries[neighbor_idx];
    uint8_t buf[RIP_MSG_MAX_SIZE];
    rip_msg_header_t *hdr = (rip_msg_header_t *)buf;
    rip_entry_t *entries = (rip_entry_t *)(buf + sizeof(rip_msg_header_t));

    hdr->command = RIP_CMD_RESPONSE;
    hdr->version = 1;

    int count = route_build_dv(rt, entries, RIP_MAX_ENTRIES, neighbor->id);
    hdr->entry_count = htons(count);

    size_t msg_size = sizeof(rip_msg_header_t) + count * sizeof(rip_entry_t);
    sendto(rt_udp_fd, buf, msg_size, 0,
           (struct sockaddr *)&neighbor->addr, neighbor->addr_len);
}
```

---

### 模块 4：邻居失效检测与路由超时（`neighbor.c`）

#### 5.8 方式一：自动超时检测（180s）

```c
void check_neighbor_timeout(routing_table_t *rt, neighbor_table_t *nt,
                            time_t now) {
    for (int i = 0; i < nt->count; i++) {
        neighbor_entry_t *nb = &nt->entries[i];

        if (!nb->active) continue;

        if (now - nb->last_recv_time >= NEIGHBOR_TIMEOUT) {  /* 180s */
            printf("[LOG] 邻居 %d 超时 (180s 未收到更新)，标记为失效\n", nb->id);
            nb->active = 0;

            /* 执行水平分割处理：将来自该邻居的所有路由标为 16 */
            route_invalidate_by_neighbor(rt, nb->id);

            /* 路由变化，触发更新 */
            triggered_update(rt, nt);
        }
    }
}
```

#### 5.9 方式二：手动 link down / link up

```c
void link_down(neighbor_table_t *nt, routing_table_t *rt, int neighbor_id) {
    int idx = find_neighbor_by_id(nt, neighbor_id);
    if (idx < 0) {
        printf("邻居 %d 不存在\n", neighbor_id);
        return;
    }

    nt->entries[idx].active = 0;
    route_invalidate_by_neighbor(rt, neighbor_id);
    printf("已断开与邻居 %d 的链路\n", neighbor_id);
}

void link_up(neighbor_table_t *nt, routing_table_t *rt, int neighbor_id) {
    int idx = find_neighbor_by_id(nt, neighbor_id);
    if (idx < 0) {
        printf("邻居 %d 不存在\n", neighbor_id);
        return;
    }

    nt->entries[idx].active = 1;
    nt->entries[idx].last_recv_time = time(NULL);  /* 重置超时计时器 */
    printf("已恢复与邻居 %d 的链路\n", neighbor_id);
    /* 注意：link up 后暂不主动发送，等待对端发来更新或下次周期发送即可
       恢复的路由将通过正常的 RIP 更新机制重新学习 */
}
```

#### 5.10 路由超时删除（Garbage Collection）

```c
void route_cleanup_timeout(routing_table_t *rt) {
    time_t now = time(NULL);
    for (int i = rt->count - 1; i >= 0; i--) {
        /* 跳数为 16 且已保持 120 秒以上 */
        if (rt->entries[i].cost >= INFINITY_HOPS &&
            now - rt->entries[i].last_updated >= 120) {
            printf("[LOG] 路由 %d 超时删除 (cost=16 超过 120s)\n",
                   rt->entries[i].dest);
            route_delete(rt, i);
        }
    }
}
```

---

### 模块 5：水平分割（集成在 `route.c`）

#### 5.11 实现

水平分割的核心规则：

> 当向邻居 N 发送路由更新时，对于所有**从邻居 N 学到**的路由，将其跳数设为 16（不可达）。

```c
int route_build_dv(routing_table_t *rt, rip_entry_t *entries,
                   int max_entries, int for_neighbor_id) {
    int count = 0;
    for (int i = 0; i < rt->count && count < max_entries; i++) {
        route_entry_t *r = &rt->entries[i];

        /* 跳过本地直连路由？不，本地路由需要通告 */
        rip_entry_t *e = &entries[count];
        e->dest     = htonl(r->dest);
        e->next_hop = htonl(r->next_hop);

        /* 水平分割：如果这条路由是从该邻居学到的，通告 cost=16 */
        if (r->source_neighbor == for_neighbor_id) {
            e->cost = INFINITY_HOPS;
        } else {
            e->cost = r->cost;
        }

        memset(e->padding, 0, sizeof(e->padding));
        count++;
    }
    return count;
}
```

#### 5.12 邻居失效时的辅助处理

```c
void route_invalidate_by_neighbor(routing_table_t *rt, int neighbor_id) {
    for (int i = 0; i < rt->count; i++) {
        if (rt->entries[i].source_neighbor == neighbor_id &&
            rt->entries[i].cost < INFINITY_HOPS) {
            rt->entries[i].cost = INFINITY_HOPS;
            rt->entries[i].last_updated = time(NULL);
        }
    }
}
```

---

### 模块 6：TCP 管理接口（`console.c`）

#### 5.13 命令集

| 命令               | 格式               | 说明                 |
| ------------------ | ------------------ | -------------------- |
| `show route`     | `show route`     | 显示路由表           |
| `show neighbors` | `show neighbors` | 显示邻居状态         |
| `link down`      | `link down <id>` | 手动断开与邻居的链路 |
| `link up`        | `link up <id>`   | 手动恢复与邻居的链路 |
| `quit`           | `quit`           | 断开当前 telnet 连接 |

#### 5.14 子进程处理流程

```c
void sigchld_handler(int sig) {
    /* 回收所有已终止的子进程，防止僵尸进程 */
    while (waitpid(-1, NULL, WNOHANG) > 0)
        ;
}

void handle_new_client(router_t *r) {
    struct sockaddr_in client_addr;
    socklen_t addr_len = sizeof(client_addr);
    int client_fd = accept(r->tcp_listen_fd,
                           (struct sockaddr *)&client_addr, &addr_len);
    if (client_fd < 0) return;

    pid_t pid = fork();
    if (pid < 0) {
        close(client_fd);
        return;
    }

    if (pid == 0) {
        /* 子进程 */
        close(r->udp_fd);          /* 子进程不需要 UDP */
        close(r->tcp_listen_fd);   /* 子进程不需要监听 socket */

        /* 发送欢迎信息 */
        dprintf(client_fd, "Welcome to Router %d console\n", r->router_id);
        dprintf(client_fd, "> ");

        char line[256];
        FILE *fp = fdopen(client_fd, "r+");
        while (fgets(line, sizeof(line), fp)) {
            /* 去除行尾换行符 */
            line[strcspn(line, "\r\n")] = '\0';
            process_command(r, rt, nt, line, client_fd);
            dprintf(client_fd, "> ");
        }

        close(client_fd);
        _exit(0);  /* 子进程退出 */
    }

    /* 父进程关闭 client_fd，继续 epoll 循环 */
    close(client_fd);
}
```

#### 5.15 命令处理

```c
void process_command(router_t *r, routing_table_t *rt, neighbor_table_t *nt,
                     const char *cmd, int fd) {
    if (strcmp(cmd, "show route") == 0) {
        dprintf(fd, "%-10s %-10s %-10s %-10s\n",
                "Dest", "NextHop", "Cost", "Source");
        dprintf(fd, "------------------------------------------\n");
        for (int i = 0; i < rt->count; i++) {
            route_entry_t *re = &rt->entries[i];
            char dest_str[16], next_str[16];
            route_id_to_str(re->dest, dest_str, sizeof(dest_str));
            route_id_to_str(re->next_hop, next_str, sizeof(next_str));

            dprintf(fd, "%-10s %-10s %-10u %-10s\n",
                    dest_str, next_str, re->cost,
                    re->is_local ? "local" : "neighbor");

            /* 路由 ID 转字符串：本路由器显示 "local"，其他显示 "router-N" */
        }
    }
    else if (strcmp(cmd, "show neighbors") == 0) {
        dprintf(fd, "%-10s %-22s %-10s %-10s\n",
                "ID", "Address", "Status", "LastSeen");
        dprintf(fd, "--------------------------------------------------------\n");
        time_t now = time(NULL);
        for (int i = 0; i < nt->count; i++) {
            neighbor_entry_t *nb = &nt->entries[i];
            char addr_str[64];
            getnameinfo((struct sockaddr *)&nb->addr, nb->addr_len,
                        addr_str, sizeof(addr_str), NULL, 0,
                        NI_NUMERICHOST);
            dprintf(fd, "%-10d %-22s %-10s %lds ago\n",
                    nb->id, addr_str,
                    nb->active ? "up" : "down",
                    (long)(now - nb->last_recv_time));
        }
    }
    else if (strncmp(cmd, "link down ", 10) == 0) {
        int neighbor_id = atoi(cmd + 10);
        link_down(nt, rt, neighbor_id);
        dprintf(fd, "Link to neighbor %d set to DOWN\n", neighbor_id);
    }
    else if (strncmp(cmd, "link up ", 8) == 0) {
        int neighbor_id = atoi(cmd + 8);
        link_up(nt, rt, neighbor_id);
        dprintf(fd, "Link to neighbor %d set to UP\n", neighbor_id);
    }
    else if (*cmd != '\0') {
        dprintf(fd, "Unknown command: %s\n", cmd);
        dprintf(fd, "Available: show route | show neighbors | "
                "link down <id> | link up <id> | quit\n");
    }
}
```

#### 5.16 路由 ID 显示转换

```c
void route_id_to_str(uint32_t id, char *buf, size_t size) {
    if (id == 0) {
        snprintf(buf, size, "-");
    } else if (id == my_router_id) {
        snprintf(buf, size, "local");
    } else {
        snprintf(buf, size, "router-%u", id);
    }
}
```

这样 `show route` 的输出类似：

```
Dest       NextHop    Cost       Source
------------------------------------------
local      -          0          local
router-2   router-2   1          neighbor
router-3   router-2   2          neighbor
```

---

## 6. 进程架构与信号处理

### 6.1 SIGCHLD 处理

多进程模型必须处理 SIGCHLD，否则子进程退出后变成僵尸进程。

```c
void sigchld_handler(int sig) {
    int saved_errno = errno;
    while (waitpid(-1, NULL, WNOHANG) > 0)
        ;
    errno = saved_errno;
}
```

注册时机：`epoll` 创建之前，`signal(SIGCHLD, sigchld_handler)`。

### 6.2 SIGPIPE 处理

当向已关闭的 TCP 连接写数据时，系统会发送 SIGPIPE，默认行为是终止进程。必须忽略：

```c
signal(SIGPIPE, SIG_IGN);
```

或者在使用 `send`/`write`/`dprintf` 时检查返回值来处理。

### 6.3 子进程与父进程的数据共享

`fork` 后子进程会继承父进程的内存快照（COW），所以在 `fork` 之前已有的路由表、邻居表在子进程中是可读的。子进程处理 `show route` / `show neighbors` 时读取的是 `fork` 时刻的快照。

**问题**：子进程无法看到父进程之后更新的路由表。

**解决**：实际上 telnet 交互很短（用户输入命令 → 打印结果），且路由表变化通常在 30s 周期内，快照数据在几百毫秒内是足够准确的。如果需要实时数据，可以改用共享内存 + 信号量，但对课设场景不是必须的。**接受轻微的数据延迟**。

---

## 7. epoll 事件循环完整流程

```
main_loop(r, rt, nt):
    while r.running:
        nfds = epoll_wait(r.epoll_fd, events, MAX_EVENTS, 1000 /* 1s */)
        now = time(NULL)

        for i in 0..nfds-1:
            fd = events[i].data.fd
            if fd == r.tcp_listen_fd:
                /* 新 telnet 客户端连接 */
                client = accept(r.tcp_listen_fd, ...)
                pid = fork()
                if pid == 0:
                    handle_client_session(client)
                    _exit(0)
                close(client)  /* parent */

            else if fd == r.udp_fd:
                /* 收到 RIP 消息 */
                n = recvfrom(r.udp_fd, buf, ...)
                neighbor = find_neighbor_by_addr(...)
                update neighbor.last_recv_time
                changed = process_rip_update(...)
                if changed:
                    triggered_update(...)

        /* 定时器检查 */
        if now - r.last_periodic_send >= 30:
            periodic_send(...)
            r.last_periodic_send = now

        /* 邻居超时检查 */
        check_neighbor_timeout(rt, nt, now)

        /* 路由垃圾回收 */
        route_cleanup_timeout(rt)
```

---

## 8. Makefile 结构

```makefile
CC      = gcc
CFLAGS  = -Wall -Wextra -g -O2
LDFLAGS =
TARGET  = router
OBJS    = main.o config.o init.o route.o rip.o neighbor.o console.o

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

%.o: %.c
	$(CC) $(CFLAGS) -c $<

clean:
	rm -f $(TARGET) *.o

.PHONY: all clean
```

---

## 9. 源码文件结构



```
课程实践/
├── main.c          # 入口 + main_loop
├── config.h        # 配置相关声明
├── config.c        # 配置文件解析
├── init.h          # 初始化相关声明
├── init.c          # socket 创建、bind、epoll 初始化
├── route.h         # 路由表数据结构 + 接口声明
├── route.c         # 路由表操作、Bellman-Ford
├── rip.h           # RIP 消息格式 + 接口声明
├── rip.c           # 收发、周期发送、触发更新
├── neighbor.h      # 邻居表数据结构 + 接口声明
├── neighbor.c      # 邻居管理、超时检测、link down/up
├── console.h       # TCP 管理接口声明
├── console.c       # 命令解析、子进程交互
├── r1.conf         # 路由器 1 配置
├── r2.conf         # 路由器 2 配置
├── r3.conf         # 路由器 3 配置
├── Makefile
└── 开发说明.md      # 本文档
```

---

## 10. 测试用例

### 10.1 基本功能测试

| 步骤 | 操作                                        | 预期结果                            |
| ---- | ------------------------------------------- | ----------------------------------- |
| 1    | 依次启动 R1、R2、R3                         | 三个进程正常启动，打印初始化日志    |
| 2    | `telnet localhost 8080` → `show route` | 初始只有 local + 2 个直连邻居       |
| 3    | 等待 30s                                    | 日志显示周期发送                    |
| 4    | 再次`show route`                          | 已学到全部 3 个路由器（含间接路由） |

### 10.2 水平分割测试

| 步骤 | 操作                       | 预期结果                              |
| ---- | -------------------------- | ------------------------------------- |
| 1    | R1 console:`link down 2` | R1-R2 链路断开                        |
| 2    | R1 console:`show route`  | 去往 R2 的路由 cost 变为 16（不可达） |
| 3    | R1 console:`show route`  | 去往 R3 的路由仍在（直连），cost=1    |
| 4    | R1 console:`link up 2`   | R1-R2 链路恢复                        |
| 5    | 等待更新                   | 可以看到 R2 的路由恢复                |

### 10.3 邻居自动失效测试

| 步骤 | 操作                               | 预期结果                 |
| ---- | ---------------------------------- | ------------------------ |
| 1    | 三台路由器运行稳定后，kill R2 进程 |                          |
| 2    | 在 R1 console 观察                 | 约 180s 后检测到 R2 失效 |
| 3    | `show route`                     | 来自 R2 的路由 cost=16   |
| 4    | 再等 120s                          | cost=16 的路由被删除     |

### 10.4 TCP 管理接口测试

| 命令               | 预期                                       |
| ------------------ | ------------------------------------------ |
| `show route`     | 列出所有路由项（Dest/NextHop/Cost/Source） |
| `show neighbors` | 列出所有邻居及状态                         |
| `link down 3`    | 断开与 R3 的链路                           |
| `link up 3`      | 恢复与 R3 的链路                           |
| `quit`           | 断开 telnet 连接                           |

---

## 11. 开发顺序建议

```
第一阶段（Day 1-2）: 骨架
  main.c + config.c + init.c —— 搭好编译框架，完成 UDP socket 创建绑定

第二阶段（Day 2-3）: 核心数据面
  route.c + rip.c —— 路由表 + Bellman-Ford + UDP 收发，两个路由器能交换路由

第三阶段（Day 3-4）: 协议完整性
  neighbor.c —— 超时检测、link down/up、水平分割、路由垃圾回收

第四阶段（Day 4-5）: 管理面
  console.c —— TCP 监听 + 多进程 + 信号处理 + 命令实现

第五阶段（Day 5-6）: 联调测试
  三个路由器完整拓扑测试，对照任务书 3.1~3.5 逐项通过
```

---

## 12. 关键技术点对应的课程知识点

| 实现位置                      | 覆盖知识点                                             |
| ----------------------------- | ------------------------------------------------------ |
| `init.c` socket 创建        | UDP/TCP socket 编程、`SO_REUSEADDR`                  |
| `init.c` getaddrinfo        | 地址解析、`sockaddr_storage`                         |
| `main.c` epoll_wait         | I/O 复用 (epoll)                                       |
| `main.c` timeout 1000ms     | select/poll/epoll 超时实现周期定时（不用 sleep/alarm） |
| `rip.c` `htons`/`htonl` | 网络字节序                                             |
| `console.c` fork + SIGCHLD  | 多进程、信号处理                                       |
| `console.c` SIGPIPE         | 信号处理（异常处理）                                   |
| `route.c` Bellman-Ford      | 路由算法（距离向量）                                   |
| `rip.c` 水平分割            | RIP 协议防环机制                                       |
| `rip.c` 触发更新            | RIP 协议快速收敛                                       |
