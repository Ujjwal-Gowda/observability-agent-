#define _DEFAULT_SOURCE
#include "agent.h"
#include "../third_party/cJSON.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

int load_config(const char *path, Config *cfg) {
    memset(cfg, 0, sizeof(*cfg));
    cfg->metrics_interval_sec = 5;
    FILE *f = fopen(path, "rb");
    if (!f) return -1;
    fseek(f, 0, SEEK_END);
    long len = ftell(f);
    rewind(f);
    char *raw = malloc((size_t)len + 1);
    fread(raw, 1, (size_t)len, f);
    raw[len] = '\0';
    fclose(f);

    cJSON *root = cJSON_Parse(raw);
    free(raw);
    if (!root) return -1;
    cJSON *id = cJSON_GetObjectItemCaseSensitive(root, "agent_id");
    if (cJSON_IsString(id)) snprintf(cfg->agent_id, sizeof(cfg->agent_id), "%s", id->valuestring);
    cJSON *globs = cJSON_GetObjectItemCaseSensitive(root, "log_globs");
    cJSON *g = NULL;
    cJSON_ArrayForEach(g, globs) {
        if (cJSON_IsString(g) && cfg->glob_count < MAX_GLOBS) {
            snprintf(cfg->log_globs[cfg->glob_count++], 512, "%s", g->valuestring);
        }
    }
    cJSON_Delete(root);
    return 0;
}

void get_iso_timestamp(char *buf, size_t size) {
    time_t now = time(NULL);
    struct tm tm_utc;
    gmtime_r(&now, &tm_utc);
    strftime(buf, size, "%Y-%m-%dT%H:%M:%SZ", &tm_utc);
}
