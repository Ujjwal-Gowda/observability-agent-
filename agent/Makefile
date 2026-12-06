CC ?= gcc
CFLAGS = -Wall -Wextra -O2 -std=c11
SRC = src/config.c src/tailer.c src/metrics.c third_party/cJSON.c

mini-agent: src/main.c $(SRC) src/agent.h
	$(CC) $(CFLAGS) -o mini-agent src/main.c $(SRC)

clean:
	rm -f mini-agent
