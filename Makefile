CC      := cc
CFLAGS  := -std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 -Iinclude
LDFLAGS := -lm

CORE_SRCS := $(wildcard src/core/*.c)
CLI_SRCS  := $(wildcard src/cli/*.c)
CORE_OBJS := $(patsubst src/%.c, build/%.o, $(CORE_SRCS))
CLI_OBJS  := $(patsubst src/%.c, build/%.o, $(CLI_SRCS))

.PHONY: all core test clean

all: memsim

core: $(CORE_OBJS)

build/%.o: src/%.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

memsim: $(CORE_OBJS) $(CLI_OBJS)
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)

test_core: tests/test_core.c $(CORE_OBJS)
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)

test_cli: tests/test_cli.c $(filter-out build/cli/main.o, $(CLI_OBJS)) $(CORE_OBJS)
	$(CC) $(CFLAGS) $^ -o $@ $(LDFLAGS)

test: test_core test_cli
	./test_core
	./test_cli

clean:
	rm -rf build memsim test_core test_cli
