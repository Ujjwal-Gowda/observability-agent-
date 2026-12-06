#define _DEFAULT_SOURCE
#include "agent.h"
#include <glob.h>
#include <stdio.h>

void poll_logs_once(const Config *cfg) {
    for (int i = 0; i < cfg->glob_count; i++) {
        glob_t g;
        if (glob(cfg->log_globs[i], 0, NULL, &g) == 0) {
            for (size_t j = 0; j < g.gl_pathc; j++) {
                FILE *f = fopen(g.gl_pathv[j], "r");
                if (!f) continue;
                char line[1024];
                while (fgets(line, sizeof(line), f)) {
                    printf("[log %s] %s", g.gl_pathv[j], line);
                }
                fclose(f);
            }
            globfree(&g);
        }
    }
}
