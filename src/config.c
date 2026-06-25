#include "types.h"

static char *trim(char *s) {
    while (isspace((unsigned char)*s)) s++;
    if (*s == 0) return s;
    char *end = s + strlen(s) - 1;
    while (end > s && isspace((unsigned char)*end)) end--;
    end[1] = 0;
    return s;
}

static int parse_neighbor_line(const char *value, config_t *cfg) {
    if (cfg->neighbor_count >= MAX_NEIGHBORS) return -1;
    char buf[256];
    strncpy(buf, value, sizeof(buf) - 1);
    buf[sizeof(buf) - 1] = 0;

    char *addr_part = strtok(buf, " \t");
    char *cost_part = strtok(NULL, " \t");
    char *id_part   = strtok(NULL, " \t");
    if (!addr_part || !cost_part) return -1;

    strncpy(cfg->neighbors[cfg->neighbor_count].addr_str, addr_part, NEIGHBOR_ADDR_LEN - 1);
    cfg->neighbors[cfg->neighbor_count].addr_str[NEIGHBOR_ADDR_LEN - 1] = 0;
    cfg->neighbors[cfg->neighbor_count].cost = atoi(cost_part);
    cfg->neighbors[cfg->neighbor_count].id   = id_part ? atoi(id_part) : 0;
    cfg->neighbor_count++;
    return 0;
}

int load_config(const char *path, config_t *cfg) {
    FILE *fp = fopen(path, "r");
    if (!fp) {
        perror("fopen");
        return -1;
    }

    memset(cfg, 0, sizeof(*cfg));
    char line[MAX_LINE_LEN];

    while (fgets(line, sizeof(line), fp)) {
        char *p = trim(line);
        if (*p == 0 || *p == '#') continue;

        char *eq = strchr(p, '=');
        if (!eq) continue;

        *eq = 0;
        char *key = trim(p);
        char *value = trim(eq + 1);

        if (strcmp(key, "router_id") == 0) {
            cfg->router_id = atoi(value);
        } else if (strcmp(key, "udp_port") == 0) {
            cfg->udp_port = atoi(value);
        } else if (strcmp(key, "tcp_port") == 0) {
            cfg->tcp_port = atoi(value);
        } else if (strcmp(key, "neighbor") == 0) {
            parse_neighbor_line(value, cfg);
        }
    }

    fclose(fp);
    printf("Config loaded: router_id=%d udp=%d tcp=%d neighbors=%d\n",
           cfg->router_id, cfg->udp_port, cfg->tcp_port, cfg->neighbor_count);
    return 0;
}
