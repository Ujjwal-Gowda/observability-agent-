#define _DEFAULT_SOURCE
#include "agent.h"
#include <stdio.h>
#include <unistd.h>

int main(void) {
    Config cfg;
    if (load_config("../agent.example.json", &cfg) != 0) return 1;
    Event m;
    collect_host_metrics(&m);
    while (1) {
        poll_logs_once(&cfg);
        if (collect_host_metrics(&m) == 0) {
            printf("[metric] cpu=%.2f%% mem=%llu/%llu\n",
                   m.cpu_percent,
                   (unsigned long long)m.mem_used_bytes,
                   (unsigned long long)m.mem_total_bytes);
        }
        sleep(2);
    }
    return 0;
}
