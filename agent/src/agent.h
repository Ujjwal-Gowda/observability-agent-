#ifndef AGENT_H
#define AGENT_H

#include <stddef.h>
#include <stdint.h>

#define MAX_GLOBS 16
#define MAX_DISKS 16
#define MAX_NETS 16
#define MAX_CHECKPOINTS 128
#define MAX_LINE_BYTES 4096
#define MAX_QUEUED_EVENTS 1000

typedef struct {
  char agent_id[128];
  char receiver_url[512];
  char tls_ca_file[512];
  char token[256];
  char log_globs[MAX_GLOBS][512];
  int glob_count;
  int poll_interval_ms;
  int metrics_interval_sec;
  int batch_max_events;
  int batch_max_wait_sec;
  char checkpoint_file[512];
  char buffer_dir[512];
  long long buffer_max_bytes;
} Config;

typedef struct {
  char mount[128];
  uint64_t used_bytes;
  uint64_t total_bytes;
} DiskMetric;

typedef struct {
  char iface[64];
  uint64_t rx_bytes;
  uint64_t tx_bytes;
} NetMetric;

typedef struct {

  int is_metric;
  char timestamp[64];
  char file_path[512];
  char *message;

  long long end_offset;
  char file_id[64];

  double cpu_percent;
  uint64_t mem_used_bytes;
  uint64_t mem_total_bytes;
  DiskMetric disks[MAX_DISKS];
  int disk_count;
  NetMetric nets[MAX_NETS];
  int net_count;
} Event;

typedef struct {

  Event *items;
  int count;
  int capacity;
} EventQueue;

typedef struct {

  char path[512];
  long long committed_offset;
  long long read_offset;
  char committed_id[64];
  char read_id[64];
} FileCheckpoint;

typedef struct {
  FileCheckpoint entries[MAX_CHECKPOINTS];
  int count;
  char checkpoint_file[512];
  char globs[MAX_GLOBS][512];
  int glob_count;
} Tailer;

int load_config(const char *path, Config *cfg);
char *read_entire_file(const char *path);
int write_file_atomic(const char *path, const char *data);
void get_iso_timestamp(char *buf, size_t size);
void get_host_name(char *buf, size_t size);
void free_events(Event *events, int count);
int queue_push(EventQueue *q, Event ev);

int tailer_init(Tailer *t, const Config *cfg);
int tailer_poll(Tailer *t, EventQueue *q);
void tailer_commit(Tailer *t, const Event *events, int count);

int collect_host_metrics(Event *ev);

char *build_batch_json(const char *batch_id, const char *agent_id,
                       const char *hostname, const Event *events, int count);
int send_json_https(const Config *cfg, const char *json_str);
int backoff_ms(int attempt);
int ship_with_retry(const Config *cfg, const char *json_str, int max_attempts);
int buffer_save(const Config *cfg, const char *json_str);
void buffer_drain(const Config *cfg);

#endif
