#define _DEFAULT_SOURCE
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static void print_ram(void) {
    FILE *f = fopen("/proc/meminfo", "r");
    if (!f) return;
    char key[64], line[256];
    unsigned long long val = 0, total = 0, avail = 0;
    while (fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%63s %llu", key, &val) == 2) {
            if (strcmp(key, "MemTotal:") == 0) total = val;
            if (strcmp(key, "MemAvailable:") == 0) avail = val;
        }
    }
    fclose(f);
    printf("[metric] mem_used=%lluKB mem_total=%lluKB\n", total - avail, total);
}

int main(void) {
    long offset = 0;
    while (1) {
        FILE *f = fopen("../demo_logs/app.log", "r");
        if (f) {
            fseek(f, offset, SEEK_SET);
            char line[1024];
            while (fgets(line, sizeof(line), f)) {
                printf("[log] %s", line);
                offset = ftell(f);
            }
            fclose(f);
        }
        print_ram();
        sleep(2);
    }
    return 0;
}
