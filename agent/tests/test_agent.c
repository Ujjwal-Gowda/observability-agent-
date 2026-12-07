#define _DEFAULT_SOURCE
#include "../src/agent.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static void write_file(const char *path, const char *data, size_t len) {
    FILE *f = fopen(path, "wb");
    assert(f != NULL);
    fwrite(data, 1, len, f);
    fclose(f);
}

static void test_tailer_and_checkpoints(void) {
    char dir[] = "/tmp/c_agent_t1_XXXXXX";
    assert(mkdtemp(dir) != NULL);

    char log_path[512], cp_path[512];
    snprintf(log_path, sizeof(log_path), "%s/app.log", dir);
    snprintf(cp_path, sizeof(cp_path), "%s/cp.json", dir);
    write_file(log_path, "line 1\nline 2\n", 14);

    Config cfg = {0};
    snprintf(cfg.checkpoint_file, sizeof(cfg.checkpoint_file), "%s", cp_path);
    snprintf(cfg.log_globs[0], sizeof(cfg.log_globs[0]), "%s/*.log", dir);
    cfg.glob_count = 1;

    Tailer t;
    assert(tailer_init(&t, &cfg) == 0);

    EventQueue q = {0};
    tailer_poll(&t, &q);
    assert(q.count == 2);
    assert(strcmp(q.items[0].message, "line 1") == 0);
    assert(strcmp(q.items[1].message, "line 2") == 0);
    tailer_commit(&t, q.items, q.count);
    free_events(q.items, q.count);
    free(q.items);

    write_file(log_path, "line 1\nline 2\nline 3\n", 21);
    Tailer t2;
    assert(tailer_init(&t2, &cfg) == 0);
    EventQueue q2 = {0};
    tailer_poll(&t2, &q2);
    assert(q2.count == 1);
    assert(strcmp(q2.items[0].message, "line 3") == 0);
    free_events(q2.items, q2.count);
    free(q2.items);

    unlink(log_path);
    unlink(cp_path);
    rmdir(dir);
    printf("PASS: test_tailer_and_checkpoints\n");
}

static void test_rename_and_copytruncate_rotation(void) {
    char dir[] = "/tmp/c_agent_t2_XXXXXX";
    assert(mkdtemp(dir) != NULL);

    char log_path[512], rot_path[512], cp_path[512];
    snprintf(log_path, sizeof(log_path), "%s/app.log", dir);
    snprintf(rot_path, sizeof(rot_path), "%s/app.log.1", dir);
    snprintf(cp_path, sizeof(cp_path), "%s/cp.json", dir);
    write_file(log_path, "old line A\nold line B\n", 22);

    Config cfg = {0};
    snprintf(cfg.checkpoint_file, sizeof(cfg.checkpoint_file), "%s", cp_path);
    snprintf(cfg.log_globs[0], sizeof(cfg.log_globs[0]), "%s", log_path);
    cfg.glob_count = 1;

    Tailer t;
    tailer_init(&t, &cfg);
    EventQueue q = {0};
    tailer_poll(&t, &q);
    assert(q.count == 2);
    tailer_commit(&t, q.items, q.count);
    free_events(q.items, q.count);
    q.count = 0;

    assert(rename(log_path, rot_path) == 0);
    write_file(log_path, "rotated-new-line-longer-text\n", 29);
    tailer_poll(&t, &q);
    assert(q.count == 1);
    assert(strcmp(q.items[0].message, "rotated-new-line-longer-text") == 0);
    free_events(q.items, q.count);
    q.count = 0;

    write_file(log_path, "fresh\n", 6);
    tailer_poll(&t, &q);
    assert(q.count == 1);
    assert(strcmp(q.items[0].message, "fresh") == 0);

    free_events(q.items, q.count);
    free(q.items);
    unlink(log_path);
    unlink(rot_path);
    unlink(cp_path);
    rmdir(dir);
    printf("PASS: test_rename_and_copytruncate_rotation\n");
}

static void test_bad_input_and_buffer_limit(void) {
    char dir[] = "/tmp/c_agent_t3_XXXXXX";
    assert(mkdtemp(dir) != NULL);

    char log_path[512], cp_path[512], buf_dir[512];
    snprintf(log_path, sizeof(log_path), "%s/bad.log", dir);
    snprintf(cp_path, sizeof(cp_path), "%s/cp.json", dir);
    snprintf(buf_dir, sizeof(buf_dir), "%s/buf", dir);

    char bad_bytes[] = {'a', '\0', 0x01, 'b', '\n'};
    write_file(log_path, bad_bytes, sizeof(bad_bytes));

    Config cfg = {0};
    snprintf(cfg.checkpoint_file, sizeof(cfg.checkpoint_file), "%s", cp_path);
    snprintf(cfg.log_globs[0], sizeof(cfg.log_globs[0]), "%s", log_path);
    snprintf(cfg.buffer_dir, sizeof(cfg.buffer_dir), "%s", buf_dir);
    cfg.glob_count = 1;
    cfg.buffer_max_bytes = 50;

    Tailer t;
    tailer_init(&t, &cfg);
    EventQueue q = {0};
    tailer_poll(&t, &q);
    assert(q.count == 1);
    assert(strcmp(q.items[0].message, "a??b") == 0);
    free_events(q.items, q.count);
    free(q.items);

    assert(buffer_save(&cfg, "{\"ok\":1}") == 0);
    char big[128];
    memset(big, 'x', sizeof(big) - 1);
    big[sizeof(big) - 1] = '\0';
    assert(buffer_save(&cfg, big) == -1);

    int b0 = backoff_ms(0);
    assert(b0 >= 250 && b0 <= 500);
    int b10 = backoff_ms(10);
    assert(b10 >= 5000 && b10 <= 10000);

    unlink(log_path);
    printf("PASS: test_bad_input_and_buffer_limit\n");
}

int main(void) {
    srand(42);
    test_tailer_and_checkpoints();
    test_rename_and_copytruncate_rotation();
    test_bad_input_and_buffer_limit();
    printf("All C unit tests passed!\n");
    return 0;
}
