# Mini Observability Agent

##  1: The problem

> When a program has a problem, its logs can explain what happened. But checking
> log files on many computers by hand is inconvenient. This project gathers new
> log lines and basic computer measurements and sends them to one place.

The agent currently watches the log files listed in `agent.docker.json` when
running with Docker. It also collects CPU, memory, disk, and network information
from Linux. The receiver stores the incoming information in PostgreSQL so it can
be queried or shown in the dashboard.

---

##  2: The main parts

> There are two containers: the agent that gathers information and the receiver
> that accepts it. The receiver stores that information in my Neon PostgreSQL
> database. Docker Compose starts and connects the containers for me.

| Part | Plain-language job | Project location |
| :--- | :--- | :--- |
| Agent | Reads new log lines and collects system metrics. | `agent/src/` |
| Receiver | Accepts batches from the agent, checks the token and data, then stores the data. | `receiver/src/` |
| Neon PostgreSQL | Keeps the logs and metrics so they can be queried later. | `receiver/src/db.ts` |
| Dashboard and query tool | Let a user view or search the stored data. | `receiver/public/`, `receiver/src/query.ts` |
| Docker Compose | Starts the containers and connects them. | `docker-compose.yml` |

The agent is written in C. The receiver and dashboard are written in
TypeScript. PostgreSQL is the database.

---

##  3: How information travels

> The agent reads log lines and metrics, puts them into a queue, and sends them
> together as a batch. The receiver stores the batch and responds to the agent.

```text
Log files ────────┐
                  ├──> Agent queue ──> HTTPS batch ──> Receiver ──> PostgreSQL
Linux metrics ────┘                         ^             │
                                            └── response ┘
```

1. The agent checks matching log files for complete new lines. It also samples
   system metrics at the configured interval.
2. It places each log line or metrics sample into an `EventQueue`. An event is
   just one collected item.
3. When enough events have collected, or the batch has waited long enough, the
   agent turns them into JSON and sends them to the receiver over HTTPS.
4. The receiver checks the shared token and makes sure the incoming batch has
   the expected basic fields.
5. The receiver writes the batch to PostgreSQL and replies. If it receives the
   same batch again, its batch ID lets it recognize the duplicate.

---

##  4: What happens if the receiver is offline?

> The agent is designed to keep its work when the receiver cannot be reached. It
> retries a few times, then saves the batch on disk if it can. When the receiver
> is reachable again, the saved batches can be sent.

The agent has two useful records of progress:

- The **read position** says how far the current run has read in a log file.
- The **saved checkpoint** says how far it is safe to continue after a restart.

After a batch is delivered or saved to the disk buffer, the agent writes the
checkpoint. If sending fails and the disk buffer is full, it keeps the batch in
memory and tries again later. A permanent rejection from the receiver, such as
an invalid request or bad token, is logged and discarded so it will not block
new batches.

This helps with temporary network problems. It is not a promise that data can
never be lost: for example, stopping the agent while a batch is only in memory
can lose that batch.

---

##  5: How Docker fits in

> Docker packages each program with the software it needs. Compose starts the
> agent and receiver as containers and gives them a private network. The agent
> finds the receiver by the name `receiver`. The receiver connects to Neon using
> the database URL from `.env`.

In `docker-compose.yml`:

- `agent` builds the C program from `agent/Dockerfile`.
- `receiver` builds the TypeScript server from `receiver/Dockerfile` and makes
  port `8443` available on the computer running Docker.
- The receiver connects to the Neon database specified by `DATABASE_URL` in
  the root `.env` file. There is no database container in this Compose setup.

Some files are mounted into containers rather than copied into their images.
The agent receives the demo logs and its configuration. Both programs receive
the certificate they need. The agent's checkpoint and offline buffer are stored
in a Docker volume, so they can survive container replacement.

To start the Docker version, prepare the root `.env` file and generate the
certificate first, then run:

```bash
./scripts/gen_certs.sh
docker compose up --build
```

The certificate script creates a local self-signed certificate for `localhost`
and the Docker service name `receiver`. Compose does not create the certificate
or the `.env` file. The `.env` should contain an `AGENT_TOKEN` shared by the
agent and receiver and a real Neon `DATABASE_URL`. The `.env.example` includes
a placeholder Neon connection string; replace it before starting Compose.
Compose requires both values to be set. Do not share a real token, database
password, or the certificate's private key.

Open `https://localhost:8443/` to use the dashboard. Since the local certificate
is self-signed, the browser will show a certificate warning.

---

##  6: What the C files do

> I split the C agent by job. This makes it easier to find where settings are
> read, where logs are collected, and where network requests are sent.

| File | Responsibility |
| :--- | :--- |
| `agent/src/main.c` | Starts the program and runs the collect-and-send loop. |
| `agent/src/config.c` | Reads settings and provides shared file and memory helpers. |
| `agent/src/tailer.c` | Reads new lines from log files and tracks file positions. |
| `agent/src/metrics.c` | Reads basic metrics from Linux system files. |
| `agent/src/shipper.c` | Builds JSON, sends HTTPS requests, and handles disk-buffered batches. |
| `agent/src/agent.h` | Defines the shared data structures and function declarations. |

In C, a **struct** is a group of related values. `Event` describes one log line
or one metrics sample. `EventQueue` is a growable list of events waiting to be
sent. Log messages use allocated memory; the queue releases that memory after a
batch has been handled.

---

##  7: Security and limits

> The connection uses HTTPS, and the receiver requires a token. The local
> certificate is for development and demonstration. The agent also has some
> limits because it is intentionally small and Linux-focused.

- The agent checks the receiver's certificate using `certs/cert.pem`.
- The receiver checks the `AGENT_TOKEN` sent by the agent.
- The private certificate key should stay private. Each person running the
  project can generate a local certificate with `scripts/gen_certs.sh`.
- The C metrics collector reads Linux files such as `/proc/stat` and
  `/proc/meminfo`. It is Linux-focused.
- Under Docker, those metrics describe the container's view of the system. The
  agent only reads the mounted demo log directory; it does not automatically
  read every log file on the host computer.
- A single shared token is suitable for a local demo. A larger deployment would
  need a better way to assign and manage credentials for each agent.

---

## Closing

> To summarize, the C agent collects logs and basic system metrics. It sends
> them in batches to a TypeScript receiver, which stores them in Neon
> PostgreSQL. Docker Compose makes the two services easy to start together. The project
> demonstrates the full path from collecting information to storing and viewing
> it, while keeping the collector small enough to explore and learn from.

