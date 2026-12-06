#define _DEFAULT_SOURCE
#include "agent.h"

#include <stdio.h>
#include <string.h>
#include <sys/statvfs.h>

static uint64_t prev_total = 0;
static uint64_t prev_idle = 0;
static int has_prev_cpu = 0;

static double read_cpu_percent(void) {
    FILE *f = fopen("/proc/stat", "r");
    if (!f) return 0.0;

    char line[512];
    double pct = 0.0;
    if (fgets(line, sizeof(line), f) && strncmp(line, "cpu ", 4) == 0) {
        unsigned long long u = 0, n = 0, s = 0, idle = 0, iowait = 0, irq = 0, sirq = 0, steal = 0;
        sscanf(line + 4, "%llu %llu %llu %llu %llu %llu %llu %llu",
               &u, &n, &s, &idle, &iowait, &irq, &sirq, &steal);

        uint64_t total = u + n + s + idle + iowait + irq + sirq + steal;
        uint64_t idle_all = idle + iowait;
        if (has_prev_cpu && total > prev_total) {
            uint64_t diff_total = total - prev_total;
            uint64_t diff_idle = idle_all - prev_idle;
            pct = ((double)(diff_total - diff_idle) / (double)diff_total) * 100.0;
        }
        prev_total = total;
        prev_idle = idle_all;
        has_prev_cpu = 1;
    }
    fclose(f);
    return pct;
}

static void read_memory(uint64_t *used, uint64_t *total) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return;

    char key[64], line[256];
    unsigned long long val = 0, mem_total_kb = 0, mem_avail_kb = 0;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%63s %llu", key, &val) == 2) {
            if (strcmp(key, "MemTotal:") == 0) mem_total_kb = val;
            if (strcmp(key, "MemAvailable:") == 0) mem_avail_kb = val;
        }
    }
    fclose(f);

    *total = mem_total_kb * 1024ULL;
    if (mem_total_kb >= mem_avail_kb) {
        *used = (mem_total_kb - mem_avail_kb) * 1024ULL;
    } else {
        *used = 0;
    }
}

static void read_disks(Event *ev) {
    FILE *f = fopen("/proc/mounts", "r");
    if (!f) return;

    char dev[256], mnt[256], fstype[64], line[1024];
    while (fgets(line, sizeof(line), f) && ev->disk_count < MAX_DISKS) {
        if (sscanf(line, "%255s %255s %63s", dev, mnt, fstype) != 3) continue;
        if (strncmp(dev, "/dev/", 5) != 0 || strncmp(dev, "/dev/loop", 9) == 0) continue;
        if (strcmp(fstype, "squashfs") == 0) continue;

        int already_added = 0;
        for (int i = 0; i < ev->disk_count; i++) {
            if (strcmp(ev->disks[i].mount, mnt) == 0) {
                already_added = 1;
                break;
            }
        }
        if (already_added) continue;

        struct statvfs st;
        if (statvfs(mnt, &st) != 0 || st.f_blocks == 0) continue;

        uint64_t tot = (uint64_t)st.f_blocks * (uint64_t)st.f_frsize;
        uint64_t avail = (uint64_t)st.f_bavail * (uint64_t)st.f_frsize;

        DiskMetric *d = &ev->disks[ev->disk_count];
        ev->disk_count++;
        snprintf(d->mount, sizeof(d->mount), "%.127s", mnt);
        d->total_bytes = tot;
        d->used_bytes = (tot >= avail) ? (tot - avail) : 0;
    }
    fclose(f);
}

static void read_nets(Event *ev) {
    FILE *f = fopen("/proc/net/dev", "r");
    if (!f) return;

    char line[512];

    fgets(line, sizeof(line), f);
    fgets(line, sizeof(line), f);

    while (fgets(line, sizeof(line), f) && ev->net_count < MAX_NETS) {
        char *colon = strchr(line, ':');
        if (!colon) continue;
        *colon = '\0';

        char *iface = line;
        while (*iface == ' ') iface++;

        unsigned long long rx = 0, tx = 0, skip = 0;

        if (sscanf(colon + 1, "%llu %llu %llu %llu %llu %llu %llu %llu %llu",
                   &rx, &skip, &skip, &skip, &skip, &skip, &skip, &skip, &tx) == 9) {
            NetMetric *n = &ev->nets[ev->net_count];
            ev->net_count++;
            snprintf(n->iface, sizeof(n->iface), "%.63s", iface);
            n->rx_bytes = rx;
            n->tx_bytes = tx;
        }
    }
    fclose(f);
}

int collect_host_metrics(Event *ev) {
    memset(ev, 0, sizeof(*ev));
    ev->is_metric = 1;
    get_iso_timestamp(ev->timestamp, sizeof(ev->timestamp));
    ev->cpu_percent = read_cpu_percent();
    read_memory(&ev->mem_used_bytes, &ev->mem_total_bytes);
    read_disks(ev);
    read_nets(ev);
    return 0;
}
