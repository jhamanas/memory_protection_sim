# Multi-stage Alpine Linux build for Memory Protection Simulator (C11)
FROM alpine:3.20 AS builder

RUN apk add --no-cache build-base

WORKDIR /build
COPY Makefile ./
COPY include ./include
COPY src ./src
COPY tests ./tests

RUN make clean && make && make test

# Minimal Alpine runtime image
FROM alpine:3.20

WORKDIR /app
COPY --from=builder /build/memsim /usr/local/bin/memsim
COPY cli/scripts ./cli/scripts

ENTRYPOINT ["memsim"]
