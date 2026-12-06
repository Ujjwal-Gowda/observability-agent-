#define _DEFAULT_SOURCE
#include "agent.h"
#include "../third_party/cJSON.h"

#include <errno.h>
#include <glob.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static FileCheckpoint *find_or_create_cp(Tailer *t, const char *path) {
    for (int i = 0; i < t->count; i++) {
        if (strcmp(t->entries[i].path, path) == 0) {
            return &t->entries[i];
        }
    }
    if (t->count >= MAX_CHECKPOINTS) return NULL;

    FileCheckpoint *cp = &t->entries[t->count];
    t->count++;
    memset(cp, 0, sizeof(*cp));
    snprintf(cp->path, sizeof(cp->path), "%s", path);
    return cp;
}

int tailer_init(Tailer *t, const Config *cfg) {
    memset(t, 0, sizeof(*t));
    snprintf(t->checkpoint_file, sizeof(t->checkpoint_file), "%s", cfg->checkpoint_file);
    t->glob_count = cfg->glob_count;
    for (int i = 0; i < cfg->glob_count; i++) {
        snprintf(t->globs[i], sizeof(t->globs[i]), "%s", cfg->log_globs[i]);
    }

    char *raw = read_entire_file(t->checkpoint_file);
    if (!raw) return 0;

    cJSON *root = cJSON_Parse(raw);
    free(raw);
    if (!root) return 0;

    cJSON *entry = NULL;
    cJSON_ArrayForEach(entry, root) {
        if (!entry->string) continue;
        FileCheckpoint *cp = find_or_create_cp(t, entry->string);
        if (!cp) continue;

        cJSON *off = cJSON_GetObjectItemCaseSensitive(entry, "offset");
        cJSON *fid = cJSON_GetObjectItemCaseSensitive(entry, "file_id");
        if (cJSON_IsNumber(off)) {
            cp->committed_offset = (long long)off->valuedouble;
            cp->read_offset = cp->committed_offset;
        }
        if (cJSON_IsString(fid) && fid->valuestring) {
            snprintf(cp->committed_id, sizeof(cp->committed_id), "%s", fid->valuestring);
            snprintf(cp->read_id, sizeof(cp->read_id), "%s", fid->valuestring);
        }
    }
    cJSON_Delete(root);
    return 0;
}

void tailer_commit(Tailer *t, const Event *events, int count) {
    int changed = 0;
    for (int i = 0; i < count; i++) {
        if (events[i].is_metric || events[i].file_path[0] == '\0') continue;
        FileCheckpoint *cp = find_or_create_cp(t, events[i].file_path);
        if (!cp) continue;

        cp->committed_offset = events[i].end_offset;
        snprintf(cp->committed_id, sizeof(cp->committed_id), "%s", events[i].file_id);
        changed = 1;
    }
    if (!changed || t->checkpoint_file[0] == '\0') return;

    cJSON *root = cJSON_CreateObject();
    for (int i = 0; i < t->count; i++) {
        cJSON *obj = cJSON_CreateObject();
        cJSON_AddNumberToObject(obj, "offset", (double)t->entries[i].committed_offset);
        cJSON_AddStringToObject(obj, "file_id", t->entries[i].committed_id);
        cJSON_AddItemToObject(root, t->entries[i].path, obj);
    }

    char *json = cJSON_Print(root);
    cJSON_Delete(root);
    if (json) {
        write_file_atomic(t->checkpoint_file, json);
        free(json);
    }
}

static int read_one_line(FILE *f, char *out, int max_len) {
    int len = 0;
    int truncated = 0;
    int ch;

    while ((ch = fgetc(f)) != EOF) {
        if (ch == '\n') {
            while (len > 0 && out[len - 1] == '\r') {
                len--;
            }
            if (truncated) {
                snprintf(out + len, 20, " ... [truncated]");
            } else {
                out[len] = '\0';
            }
            return 1;
        }

        if (len < max_len) {

            if (ch == 0 || (ch < 32 && ch != '\t')) {
                out[len] = '?';
            } else {
                out[len] = (char)ch;
            }
            len++;
        } else {
            truncated = 1;
        }
    }
    return 0;
}

static void tail_single_file(Tailer *t, const char *path, EventQueue *q) {
    struct stat st;
    if (stat(path, &st) != 0 || S_ISDIR(st.st_mode)) return;

    char current_id[64];
    snprintf(current_id, sizeof(current_id), "%llu:%llu",
             (unsigned long long)st.st_dev, (unsigned long long)st.st_ino);

    FileCheckpoint *cp = find_or_create_cp(t, path);
    if (!cp) return;

    int renamed = (cp->read_id[0] != '\0' && strcmp(cp->read_id, current_id) != 0);
    int truncated = ((long long)st.st_size < cp->read_offset);
    if (renamed || truncated) {
        fprintf(stderr, "[tailer] rotation detected on %s, resetting offset to 0\n", path);
        cp->read_offset = 0;
    }

    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "[tailer] cannot open %s: %s\n", path, strerror(errno));
        return;
    }
    if (fseek(f, (long)cp->read_offset, SEEK_SET) != 0) {
        fclose(f);
        return;
    }

    long long offset = cp->read_offset;
    char line[MAX_LINE_BYTES + 32];

    while (read_one_line(f, line, MAX_LINE_BYTES) == 1) {
        offset = ftell(f);

        Event ev = {0};
        get_iso_timestamp(ev.timestamp, sizeof(ev.timestamp));
        snprintf(ev.file_path, sizeof(ev.file_path), "%s", path);
        ev.message = strdup(line);
        ev.end_offset = offset;
        snprintf(ev.file_id, sizeof(ev.file_id), "%s", current_id);

        if (ev.message && queue_push(q, ev) != 0) {
            free(ev.message);
        }
    }

    fclose(f);
    cp->read_offset = offset;
    snprintf(cp->read_id, sizeof(cp->read_id), "%s", current_id);
}

int tailer_poll(Tailer *t, EventQueue *q) {
    int before = q->count;
    for (int i = 0; i < t->glob_count; i++) {
        glob_t g;
        if (glob(t->globs[i], 0, NULL, &g) == 0) {
            for (size_t j = 0; j < g.gl_pathc; j++) {
                char resolved[512];
                const char *path = g.gl_pathv[j];
                if (realpath(g.gl_pathv[j], resolved)) {
                    path = resolved;
                }
                tail_single_file(t, path, q);
            }
            globfree(&g);
        }
    }
    return q->count - before;
}
