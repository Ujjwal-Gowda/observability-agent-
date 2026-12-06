#define _DEFAULT_SOURCE
#include "agent.h"

#include <curl/curl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t keep_running = 1;
static int batch_seq = 0;

static void handle_signal(int sig) {
  (void)sig;
  keep_running = 0;
}

static void make_batch_id(char *buf, size_t size) {
  snprintf(buf, size, "%ld-%d", (long)time(NULL), ++batch_seq);
}

static void flush_queue(const Config *cfg, Tailer *tailer, EventQueue *q,
                        const char *hostname, int attempts) {
  if (q->count == 0)
    return;

  char batch_id[64];
  make_batch_id(batch_id, sizeof(batch_id));

  char *json =
      build_batch_json(batch_id, cfg->agent_id, hostname, q->items, q->count);
  if (!json) {
    fprintf(stderr, "failed to build batch json\n");
    return;
  }

  buffer_drain(cfg);
  int res = ship_with_retry(cfg, json, attempts);

  int handled = 0;
  if (res == 0) {
    fprintf(stderr, "[agent] shipped batch %s (%d events)\n", batch_id,
            q->count);
    tailer_commit(tailer, q->items, q->count);
    handled = 1;
  } else if (res < 0 && buffer_save(cfg, json) == 0) {
    fprintf(stderr,
            "[agent] receiver down; buffered batch %s (%d events) on disk\n",
            batch_id, q->count);
    tailer_commit(tailer, q->items, q->count);
    handled = 1;
  } else if (res > 0) {

    fprintf(stderr, "[agent] discarding permanently rejected batch %s\n",
            batch_id);
    tailer_commit(tailer, q->items, q->count);
    handled = 1;
  }

  free(json);
  if (!handled) {

    return;
  }

  free_events(q->items, q->count);
  q->count = 0;
}

int main(int argc, char **argv) {
  const char *config_path = "../agent.example.json";
  for (int i = 1; i + 1 < argc; i++) {
    if (strcmp(argv[i], "-config") == 0) {
      config_path = argv[i + 1];
    }
  }

  srand((unsigned int)time(NULL));
  curl_global_init(CURL_GLOBAL_DEFAULT);

  Config cfg;
  if (load_config(config_path, &cfg) != 0) {
    curl_global_cleanup();
    return 1;
  }

  char hostname[128];
  get_host_name(hostname, sizeof(hostname));

  Tailer tailer;
  tailer_init(&tailer, &cfg);

  Event warm;
  collect_host_metrics(&warm);

  signal(SIGINT, handle_signal);
  signal(SIGTERM, handle_signal);

  fprintf(stderr, "[agent] started id=%s host=%s receiver=%s\n", cfg.agent_id,
          hostname, cfg.receiver_url);

  buffer_drain(&cfg);

  EventQueue queue = {0};
  time_t last_metrics = time(NULL);
  time_t last_flush = time(NULL);

  while (keep_running) {
    tailer_poll(&tailer, &queue);

    time_t now = time(NULL);
    if (now - last_metrics >= cfg.metrics_interval_sec) {
      Event m;
      if (collect_host_metrics(&m) == 0) {
        queue_push(&queue, m);
      }
      last_metrics = now;
    }

    int batch_is_full =
        queue.count >= cfg.batch_max_events || queue.count >= MAX_QUEUED_EVENTS;
    int batch_waited_long_enough =
        queue.count > 0 && now - last_flush >= cfg.batch_max_wait_sec;

    if (batch_is_full || batch_waited_long_enough) {
      flush_queue(&cfg, &tailer, &queue, hostname, 3);
      last_flush = now;
    }

    buffer_drain(&cfg);
    sleep(1);
  }

  fprintf(stderr, "[agent] shutdown signal received; flushing %d events...\n",
          queue.count);
  flush_queue(&cfg, &tailer, &queue, hostname, 1);

  free(queue.items);
  curl_global_cleanup();
  fprintf(stderr, "[agent] exited cleanly\n");
  return 0;
}
