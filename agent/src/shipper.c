#define _DEFAULT_SOURCE
#include "agent.h"
#include "../third_party/cJSON.h"

#include <curl/curl.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static int buf_seq = 0;

static cJSON *event_to_json(const Event *e, const char *agent_id, const char *hostname) {
    cJSON *obj = cJSON_CreateObject();
    cJSON_AddStringToObject(obj, "type", e->is_metric ? "metric" : "log");
    cJSON_AddStringToObject(obj, "timestamp", e->timestamp);
    cJSON_AddStringToObject(obj, "hostname", hostname);
    cJSON_AddStringToObject(obj, "agent_id", agent_id);

    if (!e->is_metric) {
        cJSON_AddStringToObject(obj, "file_path", e->file_path);
        cJSON_AddStringToObject(obj, "message", e->message ? e->message : "");
        return obj;
    }

    cJSON *m = cJSON_AddObjectToObject(obj, "metrics");
    cJSON_AddNumberToObject(m, "cpu_percent", e->cpu_percent);
    cJSON_AddNumberToObject(m, "mem_used_bytes", (double)e->mem_used_bytes);
    cJSON_AddNumberToObject(m, "mem_total_bytes", (double)e->mem_total_bytes);

    cJSON *disks = cJSON_AddArrayToObject(m, "disks");
    for (int d = 0; d < e->disk_count; d++) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "mount", e->disks[d].mount);
        cJSON_AddNumberToObject(item, "used_bytes", (double)e->disks[d].used_bytes);
        cJSON_AddNumberToObject(item, "total_bytes", (double)e->disks[d].total_bytes);
        cJSON_AddItemToArray(disks, item);
    }

    cJSON *nets = cJSON_AddArrayToObject(m, "networks");
    for (int n = 0; n < e->net_count; n++) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddStringToObject(item, "interface", e->nets[n].iface);
        cJSON_AddNumberToObject(item, "rx_bytes", (double)e->nets[n].rx_bytes);
        cJSON_AddNumberToObject(item, "tx_bytes", (double)e->nets[n].tx_bytes);
        cJSON_AddItemToArray(nets, item);
    }
    return obj;
}

char *build_batch_json(const char *batch_id, const char *agent_id, const char *hostname,
                       const Event *events, int count) {
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "batch_id", batch_id);
    cJSON_AddStringToObject(root, "agent_id", agent_id);
    cJSON_AddStringToObject(root, "hostname", hostname);

    cJSON *arr = cJSON_AddArrayToObject(root, "events");
    for (int i = 0; i < count; i++) {
        cJSON_AddItemToArray(arr, event_to_json(&events[i], agent_id, hostname));
    }

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return out;
}

static size_t discard_response(void *ptr, size_t size, size_t nmemb, void *userdata) {
    (void)ptr; (void)userdata;
    return size * nmemb;
}

int send_json_https(const Config *cfg, const char *json_str) {
    CURL *curl = curl_easy_init();
    if (!curl) return -1;

    char auth_hdr[320];
    snprintf(auth_hdr, sizeof(auth_hdr), "Authorization: Bearer %s", cfg->token);
    struct curl_slist *headers = curl_slist_append(NULL, "Content-Type: application/json");
    headers = curl_slist_append(headers, auth_hdr);

    curl_easy_setopt(curl, CURLOPT_URL, cfg->receiver_url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json_str);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, discard_response);
    if (cfg->tls_ca_file[0] != '\0') {
        curl_easy_setopt(curl, CURLOPT_CAINFO, cfg->tls_ca_file);
    }

    long status = -1;
    if (curl_easy_perform(curl) == CURLE_OK) {
        curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    }

    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return (int)status;
}

int backoff_ms(int attempt) {
    int wait = 500;
    for (int i = 0; i < attempt && wait < 10000; i++) {
        wait *= 2;
    }
    if (wait > 10000) wait = 10000;

    int half = wait / 2;
    return half + (rand() % (half + 1));
}

int ship_with_retry(const Config *cfg, const char *json_str, int max_attempts) {
    for (int attempt = 0; attempt < max_attempts; attempt++) {
        int code = send_json_https(cfg, json_str);
        if (code >= 200 && code < 300) return 0;

        if (code >= 400 && code < 500 && code != 429) {
            fprintf(stderr, "[shipper] receiver rejected batch (HTTP %d)\n", code);
            return 1;
        }
        if (attempt < max_attempts - 1) {
            int delay = backoff_ms(attempt);
            fprintf(stderr, "[shipper] send failed (HTTP %d); retrying in %dms\n", code, delay);
            usleep((useconds_t)delay * 1000);
        }
    }
    return -1;
}

static int is_json_file(const struct dirent *ent) {
    size_t n = strlen(ent->d_name);
    return n > 5 && strcmp(ent->d_name + n - 5, ".json") == 0;
}

static long long buffer_total_bytes(const char *dir) {
    DIR *d = opendir(dir);
    if (!d) return 0;

    long long total = 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (!is_json_file(ent)) continue;
        char path[768];
        snprintf(path, sizeof(path), "%s/%s", dir, ent->d_name);
        struct stat st;
        if (stat(path, &st) == 0) total += (long long)st.st_size;
    }
    closedir(d);
    return total;
}

int buffer_save(const Config *cfg, const char *json_str) {
    long long len = (long long)strlen(json_str);
    long long used = buffer_total_bytes(cfg->buffer_dir);
    if (cfg->buffer_max_bytes > 0 && used + len > cfg->buffer_max_bytes) {
        fprintf(stderr, "[buffer] disk buffer full (%lld / %lld bytes)\n", used, cfg->buffer_max_bytes);
        return -1;
    }

    char path[768];
    snprintf(path, sizeof(path), "%s/%012ld_%04d.json", cfg->buffer_dir, (long)time(NULL), ++buf_seq);
    return write_file_atomic(path, json_str);
}

void buffer_drain(const Config *cfg) {
    struct dirent **list = NULL;
    int n = scandir(cfg->buffer_dir, &list, is_json_file, alphasort);
    if (n <= 0) return;

    int receiver_up = 1;
    for (int i = 0; i < n; i++) {
        if (receiver_up) {
            char path[768];
            snprintf(path, sizeof(path), "%s/%s", cfg->buffer_dir, list[i]->d_name);
            char *json = read_entire_file(path);
            if (json) {
                int code = send_json_https(cfg, json);
                free(json);
                if (code >= 200 && code < 300) {
                    remove(path);
                    fprintf(stderr, "[buffer] drained %s\n", list[i]->d_name);
                } else if (code >= 400 && code < 500 && code != 429) {
                    remove(path);
                } else {
                    receiver_up = 0;
                }
            }
        }
        free(list[i]);
    }
    free(list);
}
