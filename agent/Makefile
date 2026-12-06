CC ?= gcc
CFLAGS = -Wall -Wextra -O2 -std=c11
LDFLAGS = -lcurl
SRC = src/config.c src/tailer.c src/metrics.c src/shipper.c third_party/cJSON.c

mini-agent: src/main.c $(SRC) src/agent.h
	$(CC) $(CFLAGS) -o mini-agent src/main.c $(SRC) $(LDFLAGS)

clean:
	rm -f mini-agent
