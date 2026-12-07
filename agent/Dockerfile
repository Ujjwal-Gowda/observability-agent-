FROM debian:bookworm-slim AS builder
RUN apt-get update && apt-get install -y --no-install-recommends gcc make libc6-dev libcurl4-openssl-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /build
COPY Makefile ./
COPY src ./src
COPY third_party ./third_party
RUN make clean && make

FROM debian:bookworm-slim
RUN apt-get update && apt-get install -y --no-install-recommends libcurl4 ca-certificates \
    && rm -rf /var/lib/apt/lists/* \
    && useradd --system --create-home --uid 10001 agentuser
WORKDIR /app
COPY --from=builder /build/mini-agent /app/mini-agent
RUN mkdir -p /app/state/buffer /app/demo_logs && chown -R agentuser:agentuser /app
USER agentuser
ENTRYPOINT ["/app/mini-agent"]
CMD ["-config", "/app/agent.json"]
