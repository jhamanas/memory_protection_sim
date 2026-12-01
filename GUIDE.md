# Memory Protection Simulator — Detailed Project, Usage & Preparation Guide

This guide explains how the **Memory Protection Simulator** (`memsim`) works internally, how to use every feature and command, and how to prepare, build, test, and containerize the entire project from scratch on macOS, Linux, or Alpine Docker.

---

## 1. What This Project Is

`memsim` is a zero-dependency **C11** command-line operating-systems simulator that models how a CPU's **Memory Management Unit (MMU)** and an **OS Kernel** isolate processes, enforce memory protection, manage virtual-to-physical translation, and trap illegal memory accesses (`SIGSEGV`).

Unlike purely abstract simulators, each allocated physical frame in `memsim` backs its simulated memory with **actual heap memory** (`calloc(1, page_size)` / `free`) so creating processes, triggering Copy-On-Write (`fork`), reading/writing bytes, and terminating processes allocate and reclaim real RAM inside the host or Alpine Linux container.

### Core OS & Hardware Concepts Demonstrated
1. **Virtual-to-Physical Address Translation (Paging):** Splitting a virtual address into `VPN` and `Offset` (`256B`, `1024B`, or `4096B` pages) and walking per-process page tables.
2. **Hardware Protection Bits (`R / W / X / U`):**
   - `R-X U` for **Code** (stops self-modifying code / text overwrites).
   - `RW- U` for **Data**, **Heap**, and **Stack** (with **NX / No-Execute** enforcement stopping shellcode execution).
   - `RWX K` (`U=0`) for **Kernel** frames (Frames `0` and `1` reserved for PID `0`).
3. **Null-Pointer & Guard-Page Trapping:**
   - Virtual Page `0` (`0x0000`) is intentionally unmapped (`valid = 0`) to catch `NULL` dereferences (`INVALID_PAGE`).
   - Standard process layouts leave an unmapped guard page between Heap and Stack to catch stack overflows.
4. **Recoverable Page Faults vs. Fatal `SIGSEGV`:**
   - `PAGE_FAULT` (`valid = 1, present = 0`) is recoverable: the OS swaps in a frame (evicting a victim via **FIFO** or **LRU** if RAM is full, never evicting kernel frames) and keeps the process `Running`.
   - `OUT_OF_BOUNDS`, `INVALID_PAGE`, `PROTECTION_VIOLATION`, `PRIVILEGE_VIOLATION`, and `SEGMENT_LIMIT` are fatal: the OS delivers `SIGSEGV`, terminates the process, and reclaims its frames.
5. **Translation Lookaside Buffer (TLB):** Configurable associative cache (`1..64` slots, FIFO or LRU) with Hit Ratio and **Effective Access Time (EAT)** calculation (`T_tlb = 10ns`, `T_mem = 100ns`).
6. **Copy-On-Write (`fork`) & Shared Memory (`share`):**
   - `fork` shares physical frames between parent and child with `W = 0, is_cow = 1`; the first write allocates a private frame and copies the parent's bytes (`memcpy`).
   - `share` maps the same physical frame into two processes with independent per-process permissions (e.g., `rw-` producer, `r--` consumer).
7. **Base/Limit Segmentation Mode:** Alternative translation mode dividing memory into variable-sized `code`, `data`, `heap`, and `stack` segments with hardware `base` and `limit` bounds.

---

## 2. Architecture & Code Layout

```text
memory_protection_sim/
├── Makefile                    # Builds ./memsim, test_core, test_cli (-std=c11 -Wall -Wextra -Werror)
├── Dockerfile                  # Multi-stage Alpine 3.20 build + minimal runtime image
├── .dockerignore               # Excludes build/, .git/, docs from Docker build context
├── MEMORY.md                   # Exact specification of constants, structs, and CLI formats
├── README.md                   # Quickstart and command summary
├── GUIDE.md                    # This detailed guide
├── include/                    # Public C headers
│   ├── constants.h             # Defaults, enums, split_address, hex/permission formatting
│   ├── physical_memory.h       # Frame table & real heap backing allocation (calloc/free)
│   ├── page_table.h            # PageTableEntry (PTE) and per-process PageTable
│   ├── process.h               # Process Control Block (PCB), regions, segments, COW fork
│   ├── tlb.h                   # TLB cache & EAT telemetry
│   ├── replacement.h           # Runtime FIFO/LRU victim manager + reference-string simulator
│   ├── mmu.h                   # 9-stage hardware MMU translation pipeline
│   ├── segmentation.h          # Base/Limit segmentation unit
│   ├── fault_handler.h         # Trap classification, SIGSEGV termination, audit log
│   ├── syscalls.h              # OS system-call boundary & SimSession state
│   ├── scenarios.h             # 7 built-in attack/bug demonstration scenarios
│   ├── parser.h                # Tokenizer, hex/dec/perm parsers, Levenshtein distance
│   ├── render.h                # UTF-8/ANSI tables, 9-stage trace box, bar charts
│   └── commands.h              # Command registry & dispatcher
├── src/
│   ├── core/                   # Standalone OS & hardware simulation engine (11 .c files)
│   └── cli/                    # CLI entry, parser, renderer, command handlers (4 .c files)
├── cli/scripts/                # 8 .msim batch scripts (full_demo + scenarios 1..7)
└── tests/
    ├── test_core.c             # 20 unit tests for core OS/MMU/backing RAM
    └── test_cli.c              # 15 unit & integration tests for CLI/render/commands
```

### Explicit OS System-Call Layer ([syscalls.h](include/syscalls.h) / [syscalls.c](src/core/syscalls.c))

| Simulated OS Operation | Function | Behavior |
|---|---|---|
| Process creation (`exec`) | `sys_create_process` | Allocates PCB, sets VPN `0` as unmapped `null_trap`, maps VPN `1..pages` round-robin (`code`, `data`, `heap`, `stack`) with real `calloc` backing frames. |
| Process duplication (`fork`) | `sys_fork` | Clones parent page table, marks writable pages `W=0, is_cow=1`, increments frame `ref_count`. |
| Termination (`exit`/`kill`) | `sys_kill` | Terminates user process (protects PID `0`), frees/decrements frames, flushes process TLB entries. |
| Permission update (`mprotect`) | `sys_mprotect` | Updates `R/W/X` bits on a mapped PTE and flushes process TLB entries. |
| Shared memory (`shmget`/`shmat`) | `sys_shm_map` | Maps PID A's physical frame into PID B's page table with independent permissions. |
| Memory cycle + trap handler | `sys_access` | Runs 9-stage MMU (Paging) or Base/Limit check (Segmentation), resolves `PAGE_FAULT` / COW, or triggers `SIGSEGV` termination. |

---

## 3. Preparing & Building from Scratch

### 3.1 Prerequisites
- **Native Build:** A C11 compiler (`clang` or `gcc`) and GNU `make`.
  - macOS: `xcode-select --install`
  - Debian/Ubuntu: `sudo apt-get install build-essential`
  - Alpine Linux: `apk add --no-cache build-base`
- **Container Build (Optional):** Docker (`docker` CLI + running Docker daemon).

### 3.2 Building and Testing Locally

```bash
# 1. Clean any prior build artifacts
make clean

# 2. Compile the simulator binary (./memsim) with strict C11 warnings
make

# 3. Compile and run all 35 unit & integration tests (20 core + 15 CLI)
make test
```

Compiler flags used in [Makefile](Makefile):
```text
-std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2 -Iinclude
```
`-D_POSIX_C_SOURCE=200809L` ensures `localtime_r`, `gmtime_r`, `isatty`, and `sigaction` are exposed cleanly on both macOS and Alpine Linux (musl libc).

### 3.3 Preparing & Running the Alpine Linux Container

The [Dockerfile](Dockerfile) uses a two-stage build:
1. **`builder` (`alpine:3.20`):** Installs `build-base`, copies `Makefile`, `include/`, `src/`, and `tests/`, and runs `make clean && make && make test` so every image build verifies all 35 tests under musl libc.
2. **Runtime (`alpine:3.20`):** Copies only `/build/memsim` to `/usr/local/bin/memsim` and `cli/scripts/` to `/app/cli/scripts/`, setting `ENTRYPOINT ["memsim"]`.

```bash
# Build the Alpine image
docker build -t memsim-alpine .

# Launch interactive REPL inside Alpine Linux
docker run -it --rm memsim-alpine

# Run the full demo script inside the container
docker run --rm memsim-alpine --script cli/scripts/full_demo.msim

# Run inline commands inside the container
docker run --rm memsim-alpine -c "create app 4; mem; trace 1 0x2000 w"
```

---

## 4. Usage Guide

### 4.1 CLI Execution Modes & Flags

```text
./memsim [options]
./memsim -c "<command1>; <command2>"
./memsim --script <file.msim>
```

| Flag | Description |
|---|---|
| `--frames <n>` | Set physical RAM frame count (`4` to `256`, default `16`) |
| `--pagesize <n>` | Set page size in bytes (`256`, `1024`, or `4096`, default `4096`) |
| `--mode <mode>` | `paging` (default) or `segmentation` |
| `--json` | Emit machine-readable JSON per command |
| `--no-color` | Disable ANSI colors (also auto-disabled when piped or `NO_COLOR` is set) |
| `--quiet`, `-q` | Suppress startup banner and batch command echoes |
| `-c "<cmd>"` | Execute one or more `;`-separated commands and exit |
| `--script <file>` | Execute a `.msim` batch script (skips blank lines and `#` comments) |
| `-h`, `--help` | Print CLI usage |

**Exit Codes:**
- `0` — Normal completion (simulated OS denials like `SIGSEGV` are expected simulation outcomes, not CLI failures).
- `1` — Fatal runtime/allocation error.
- `2` — Unknown or malformed CLI command (triggers Levenshtein `"Did you mean '...'?"` suggestions).
- `3` — Script file not found or unreadable.

### 4.2 Interactive Walkthrough (Step-by-Step)

Start the REPL (`./memsim` or `docker run -it --rm memsim-alpine`):

1. **Inspect configuration and create a process:**
   ```text
   config
   create WebApp 4
   ps
   pt 1
   mem
   ```
   `mem` displays frame ownership (`K` for Kernel PID `0`, `1` for `WebApp`, `-` for free) and real backing heap bytes (`Backing RAM allocated: 24576 bytes (6 active frames)`).

2. **Trace the 9-stage MMU pipeline & TLB caching:**
   ```text
   trace 1 0x1000 r
   read 1 0x1010
   tlb
   ```
   The first read misses the TLB and walks the page table; the second read to the same page (`VPN 1`) hits the TLB, lowering Effective Access Time (EAT).

3. **Test Copy-On-Write (`fork`):**
   ```text
   create Worker 4
   fork 2
   pt 2
   pt 3
   mem
   write 3 0x2000
   pt 3
   mem
   ```
   `fork 2` marks writable pages `[COW]` without allocating new frames. Writing to `0x2000` in PID `3` triggers COW duplication (`memcpy` to a new private frame) and increases `Backing RAM allocated` by `4096` bytes.

4. **Test `mprotect` (`protect`), `share`, and `SIGSEGV` reclamation:**
   ```text
   share 2 3 3 5 r--
   read 3 0x5000
   write 3 0x5000
   protect 2 2 r--
   write 2 0x2000
   mem
   ```
   Illegal writes trap with `PROTECTION_VIOLATION`, terminate the offending process with `SIGSEGV`, and immediately free its private frames.

5. **Run built-in scenarios & inspect telemetry:**
   ```text
   scenario list
   scenario run 1
   scenario run 3
   stats
   log 10
   ```
   `stats` renders a 6-category fault distribution bar chart, TLB hit ratio / EAT, and RAM utilization.

6. **Export audit logs & statistics:**
   ```text
   export log audit.csv
   export stats metrics.json
   ```

7. **Test Base/Limit Segmentation mode:**
   ```text
   reset
   config set mode segmentation
   create SegApp 4
   seg 1
   trace 1 0x0100 r
   write 1 0x0100
   ```
   Note: `frames`, `pagesize`, and `mode` can only be changed when no active user processes exist (`reset` first).

---

## 5. Built-In Scenarios & Scripts (`cli/scripts/`)

| # | Script | Scenario | Fault Demonstrated |
|---|---|---|---|
| 1 | [scenario1_buffer_overflow.msim](cli/scripts/scenario1_buffer_overflow.msim) | Buffer Overflow into Another Process | `OUT_OF_BOUNDS` |
| 2 | [scenario2_write_code.msim](cli/scripts/scenario2_write_code.msim) | Write to Code Segment (`R-X`) | `PROTECTION_VIOLATION` |
| 3 | [scenario3_nx_stack.msim](cli/scripts/scenario3_nx_stack.msim) | Execute from Stack (NX Bit / DEP) | `PROTECTION_VIOLATION` |
| 4 | [scenario4_read_kernel.msim](cli/scripts/scenario4_read_kernel.msim) | User Reads Kernel Memory (`U=0`) | `PRIVILEGE_VIOLATION` |
| 5 | [scenario5_null_ptr.msim](cli/scripts/scenario5_null_ptr.msim) | Null Pointer Dereference (`0x0004`) | `INVALID_PAGE` |
| 6 | [scenario6_stack_overflow.msim](cli/scripts/scenario6_stack_overflow.msim) | Stack Overflow into Guard Page | `INVALID_PAGE` |
| 7 | [scenario7_shared_misuse.msim](cli/scripts/scenario7_shared_misuse.msim) | Shared Page Read-Only Write Misuse | `PROTECTION_VIOLATION` |
| — | [full_demo.msim](cli/scripts/full_demo.msim) | End-to-End Automated Walkthrough | Multiple |

Run all scripts at once to verify end-to-end behavior:
```bash
for s in cli/scripts/*.msim; do
  ./memsim --script "$s" >/dev/null && echo "PASS: $s"
done
```
