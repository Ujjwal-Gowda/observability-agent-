CC ?= gcc
CFLAGS = -Wall -Wextra -O2 -std=c11
LDFLAGS = -lcurl

SRC = src/config.c src/tailer.c src/metrics.c src/shipper.c third_party/cJSON.c
TARGET = mini-agent

all: $(TARGET)

$(TARGET): src/main.c $(SRC) src/agent.h
	$(CC) $(CFLAGS) -o $(TARGET) src/main.c $(SRC) $(LDFLAGS)

test: tests/test_agent.c $(SRC) src/agent.h
	$(CC) $(CFLAGS) -o /tmp/test_c_agent tests/test_agent.c $(SRC) $(LDFLAGS)
	/tmp/test_c_agent
	rm -f /tmp/test_c_agent

clean:
	rm -f $(TARGET) /tmp/test_c_agent
