#define _DEFAULT_SOURCE
#include "agent.h"
#include "../third_party/cJSON.h"
#include <curl/curl.h>
#include <stdio.h>
#include <stdlib.h>

char *build_batch_json(const char *batch_id, const char *agent_id, const char *hostname,
                       const Event *events, int count) {
    cJSON *root = cJSON_CreateObject();
    cJSON_AddStringToObject(root, "batch_id", batch_id);
    cJSON_AddStringToObject(root, "agent_id", agent_id);
    cJSON_AddStringToObject(root, "hostname", hostname);
    cJSON *arr = cJSON_AddArrayToObject(root, "events");
    for (int i = 0; i < count; i++) {
        const Event *e = &events[i];
        cJSON *obj = cJSON_CreateObject();
        cJSON_AddStringToObject(obj, "type", e->is_metric ? "metric" : "log");
        cJSON_AddStringToObject(obj, "timestamp", e->timestamp);
        if (!e->is_metric) {
            cJSON_AddStringToObject(obj, "file_path", e->file_path);
            cJSON_AddStringToObject(obj, "message", e->message ? e->message : "");
        } else {
            cJSON *m = cJSON_AddObjectToObject(obj, "metrics");
            cJSON_AddNumberToObject(m, "cpu_percent", e->cpu_percent);
            cJSON_AddNumberToObject(m, "mem_used_bytes", (double)e->mem_used_bytes);
            cJSON_AddNumberToObject(m, "mem_total_bytes", (double)e->mem_total_bytes);
        }
        cJSON_AddItemToArray(arr, obj);
    }
    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return out;
}

int send_json_https(const Config *cfg, const char *json_str) {
    CURL *curl = curl_easy_init();
    if (!curl) return -1;
    struct curl_slist *headers = curl_slist_append(NULL, "Content-Type: application/json");
    curl_easy_setopt(curl, CURLOPT_URL, cfg->receiver_url);
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_POSTFIELDS, json_str);
    long status = -1;
    if (curl_easy_perform(curl) == CURLE_OK) curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);
    return (int)status;
}

int backoff_ms(int attempt) { return 500 * (attempt + 1); }
int ship_with_retry(const Config *cfg, const char *json_str, int max_attempts) {
    (void)max_attempts;
    int code = send_json_https(cfg, json_str);
    return (code >= 200 && code < 300) ? 0 : -1;
}
int buffer_save(const Config *cfg, const char *json_str) { (void)cfg; (void)json_str; return -1; }
void buffer_drain(const Config *cfg) { (void)cfg; }
