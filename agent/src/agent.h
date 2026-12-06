#ifndef AGENT_H
#define AGENT_H

#include <stddef.h>
#include <stdint.h>

#define MAX_GLOBS 16
#define MAX_DISKS 16
#define MAX_NETS 16
#define MAX_LINE_BYTES 4096

typedef struct {
    char agent_id[128];
    char log_globs[MAX_GLOBS][512];
    int glob_count;
    int metrics_interval_sec;
} Config;

typedef struct {
    char mount[128];
    uint64_t used_bytes;
    uint64_t total_bytes;
} DiskMetric;

typedef struct {
    char iface[64];
    uint64_t rx_bytes;
    uint64_t tx_bytes;
} NetMetric;

typedef struct {
    int is_metric;
    char timestamp[64];
    char file_path[512];
    char *message;
    double cpu_percent;
    uint64_t mem_used_bytes;
    uint64_t mem_total_bytes;
    DiskMetric disks[MAX_DISKS];
    int disk_count;
    NetMetric nets[MAX_NETS];
    int net_count;
} Event;

int load_config(const char *path, Config *cfg);
void get_iso_timestamp(char *buf, size_t size);
int collect_host_metrics(Event *ev);
void poll_logs_once(const Config *cfg);

#endif
