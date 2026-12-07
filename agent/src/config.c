#define _DEFAULT_SOURCE
#include "agent.h"
#include "../third_party/cJSON.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static void ensure_parent_dir(const char *filepath) {
    if (!filepath || filepath[0] == '\0') return;

    char tmp[512];
    snprintf(tmp, sizeof(tmp), "%s", filepath);

    for (int i = 1; tmp[i] != '\0'; i++) {
        if (tmp[i] == '/') {
            tmp[i] = '\0';
            mkdir(tmp, 0755);
            tmp[i] = '/';
        }
    }
}

char *read_entire_file(const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) {
        fclose(f);
        return NULL;
    }

    long len = ftell(f);
    if (len < 0) {
        fclose(f);
        return NULL;
    }
    rewind(f);

    char *buf = malloc((size_t)len + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    size_t n = fread(buf, 1, (size_t)len, f);
    buf[n] = '\0';
    fclose(f);
    return buf;
}

int write_file_atomic(const char *path, const char *data) {
    ensure_parent_dir(path);

    char tmp[520];
    snprintf(tmp, sizeof(tmp), "%s.tmp", path);

    FILE *f = fopen(tmp, "wb");
    if (!f) return -1;
    fwrite(data, 1, strlen(data), f);
    fclose(f);

    return rename(tmp, path);
}

static void copy_str(cJSON *obj, const char *key, char *dst, size_t dst_size) {
    cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsString(item) && item->valuestring) {
        snprintf(dst, dst_size, "%s", item->valuestring);
    }
}

static int read_int(cJSON *obj, const char *key, int fallback) {
    cJSON *item = cJSON_GetObjectItemCaseSensitive(obj, key);
    if (cJSON_IsNumber(item)) {
        return item->valueint;
    }
    return fallback;
}

int load_config(const char *path, Config *cfg) {
    memset(cfg, 0, sizeof(*cfg));

    char *raw = read_entire_file(path);
    if (!raw) {
        fprintf(stderr, "[config] cannot read %s\n", path);
        return -1;
    }

    cJSON *root = cJSON_Parse(raw);
    free(raw);
    if (!root) {
        fprintf(stderr, "[config] invalid JSON in %s\n", path);
        return -1;
    }

    copy_str(root, "agent_id", cfg->agent_id, sizeof(cfg->agent_id));
    copy_str(root, "receiver_url", cfg->receiver_url, sizeof(cfg->receiver_url));
    copy_str(root, "tls_ca_file", cfg->tls_ca_file, sizeof(cfg->tls_ca_file));
    copy_str(root, "checkpoint_file", cfg->checkpoint_file, sizeof(cfg->checkpoint_file));
    copy_str(root, "buffer_dir", cfg->buffer_dir, sizeof(cfg->buffer_dir));

    cfg->poll_interval_ms = read_int(root, "poll_interval_ms", 1000);
    cfg->metrics_interval_sec = read_int(root, "metrics_interval_sec", 10);
    cfg->batch_max_events = read_int(root, "batch_max_events", 20);
    cfg->batch_max_wait_sec = read_int(root, "batch_max_wait_sec", 5);

    cJSON *bmax = cJSON_GetObjectItemCaseSensitive(root, "buffer_max_bytes");
    if (cJSON_IsNumber(bmax)) {
        cfg->buffer_max_bytes = (long long)bmax->valuedouble;
    } else {
        cfg->buffer_max_bytes = 5 * 1024 * 1024;
    }

    cJSON *globs = cJSON_GetObjectItemCaseSensitive(root, "log_globs");
    if (cJSON_IsArray(globs)) {
        cJSON *g = NULL;
        cJSON_ArrayForEach(g, globs) {
            if (cJSON_IsString(g) && g->valuestring && cfg->glob_count < MAX_GLOBS) {
                snprintf(cfg->log_globs[cfg->glob_count], 512, "%s", g->valuestring);
                cfg->glob_count++;
            }
        }
    }
    cJSON_Delete(root);

    const char *token = getenv("AGENT_TOKEN");
    if (!token || token[0] == '\0') {
        fprintf(stderr, "[config] AGENT_TOKEN environment variable is required\n");
        return -1;
    }
    snprintf(cfg->token, sizeof(cfg->token), "%s", token);

    if (cfg->agent_id[0] == '\0' || cfg->receiver_url[0] == '\0') {
        fprintf(stderr, "[config] agent_id and receiver_url are required\n");
        return -1;
    }
    return 0;
}

void get_iso_timestamp(char *buf, size_t size) {
    time_t now = time(NULL);
    struct tm tm_utc;
    gmtime_r(&now, &tm_utc);
    strftime(buf, size, "%Y-%m-%dT%H:%M:%SZ", &tm_utc);
}

void get_host_name(char *buf, size_t size) {
    if (gethostname(buf, size) != 0) {
        snprintf(buf, size, "unknown-host");
    }
    buf[size - 1] = '\0';
}

void free_events(Event *events, int count) {
    for (int i = 0; i < count; i++) {
        free(events[i].message);
        events[i].message = NULL;
    }
}

int queue_push(EventQueue *q, Event ev) {
    if (q->count >= q->capacity) {
        int new_cap = (q->capacity == 0) ? 64 : q->capacity * 2;
        Event *grown = realloc(q->items, (size_t)new_cap * sizeof(Event));
        if (!grown) return -1;
        q->items = grown;
        q->capacity = new_cap;
    }
    q->items[q->count] = ev;
    q->count++;
    return 0;
}
