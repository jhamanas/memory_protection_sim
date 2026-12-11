# Memory Protection Simulator (CLI)
**Interactive Operating Systems Simulator for Hardware MMU, Page Tables, OS Syscalls, and Kernel Traps**

A zero-dependency **C11** command-line simulator demonstrating how modern operating systems and hardware Memory Management Units (MMUs) enforce memory protection, isolate process address spaces, allocate real heap-backed RAM frames (`calloc`/`free`/`memcpy`), handle page faults and Copy-On-Write (`fork`), and trap illegal accesses (`SIGSEGV`).

> **Note:** The previous Node.js/JavaScript implementation is preserved on the [`js-version`](../../tree/js-version) branch. See [GUIDE.md](GUIDE.md) for a full walkthrough and [MEMORY.md](MEMORY.md) for internal architecture specs.

---

## Quickstart (Native C11)

Build and run with a C11 compiler (`cc`/`gcc`/`clang`) and GNU `make` (macOS, Linux, WSL, or Alpine Linux):

```bash
# Build memsim binary
make

# 1. Interactive REPL Mode (prompt: memsim>)
./memsim

# 2. Run Inline Commands (-c)
./memsim -c "create editor 4; trace 1 0x1000 w"

# 3. Run the Full Automated Demonstration Script (--script)
./memsim --script cli/scripts/full_demo.msim

# 4. Run All Unit & Integration Tests (35 tests: 20 core + 15 CLI)
make test
```

### Makefile Targets
| Target | Description |
|---|---|
| `make` / `make all` | Compiles `memsim` (`-std=c11 -D_POSIX_C_SOURCE=200809L -Wall -Wextra -Werror -O2`) |
| `make core` | Compiles core OS & hardware object files into `build/` |
| `make test` | Builds and runs both `test_core` (20 tests) and `test_cli` (15 tests) |
| `make test_core` | Builds the core OS unit test binary (`./test_core`) |
| `make test_cli` | Builds the CLI unit/integration test binary (`./test_cli`) |
| `make clean` | Removes `build/`, `memsim`, `test_core`, and `test_cli` |

### Windows Native Build (`build.bat` / PowerShell + `gcc`)
If you are on Windows with MinGW/MSYS2 `gcc` (no WSL or `make` required):
```powershell
# Build memsim.exe and run all 35 tests (test_core.exe + test_cli.exe)
.\build.bat test

# Or build only memsim.exe
.\build.bat

# Run the interactive CLI, inline commands, or batch scripts
.\memsim.exe
.\memsim.exe --no-color --quiet -c "config; create editor 4; pt 1"
.\memsim.exe --script cli/scripts/full_demo.msim

# Clean Windows .exe binaries
.\build.bat clean
```

---

## Run in Alpine Linux Container (Docker)

The multi-stage [Dockerfile](Dockerfile) compiles and verifies `make test` inside `alpine:3.20` (`musl libc`) and produces a minimal runtime image where each active frame allocates real `page_size` backing bytes:

```bash
# Build the Alpine image (also runs make clean && make && make test)
docker build -t memsim-alpine .

# Interactive REPL inside Alpine Linux
docker run -it --rm memsim-alpine

# Run a batch script inside the container
docker run --rm memsim-alpine --script cli/scripts/full_demo.msim

# Run inline commands
docker run --rm memsim-alpine -c "create alpine_app 4; mem; trace 1 0x2000 w"
```

---

## CLI Options & Exit Codes

```text
./memsim [options]
./memsim -c "<command1>; <command2>"
./memsim --script <file.msim>
```

| Flag | Description |
|---|---|
| `--frames <n>` | Set physical RAM frame count (`4` to `256`, default `16`) |
| `--pagesize <n>` | Set page size in bytes (`256`, `1024`, or `4096`, default `4096`) |
| `--mode <mode>` | Translation architecture: `paging` (default) or `segmentation` |
| `--json` | Print machine-readable JSON per command |
| `--no-color` | Disable ANSI colors (also auto-disabled when piped or `NO_COLOR` is set) |
| `--quiet`, `-q` | Suppress startup banner and multi-command echoes |
| `-c "<cmd>"` | Execute one or more `;`-separated commands and exit |
| `--script <file>` | Execute a `.msim` batch script (skips blank lines and `#` comments) |
| `-h`, `--help` | Show CLI usage information |

**Exit Codes:**
- `0` — Normal completion (simulated OS denials like `SIGSEGV` are expected outcomes, not CLI errors).
- `1` — Fatal runtime/allocation error.
- `2` — Unknown or invalid command syntax (prints `"Did you mean '...'?"` via Levenshtein distance $\le 2$).
- `3` — Script file not found or unreadable.

---

## Project Structure

```text
memory_protection_sim/
├── Makefile                    # Builds memsim, test_core, test_cli (-std=c11 -Wall -Wextra -Werror)
├── Dockerfile                  # Multi-stage Alpine 3.20 container image
├── .dockerignore               # Excludes build/, .git/, docs from Docker build context
├── README.md                   # Quickstart, CLI flags, commands, and scripts
├── GUIDE.md                    # Detailed build, syscall, and walkthrough guide
├── MEMORY.md                   # Complete architecture & specification reference
├── include/                    # Public C headers
│   ├── constants.h             # Page sizes, fault types, permissions, split/format helpers
│   ├── physical_memory.h       # Frame table & real heap-backed frame allocation (calloc/free)
│   ├── page_table.h            # PageTableEntry (PTE) & per-process PageTable
│   ├── process.h               # Process model (code, data, heap, stack, kernel, COW)
│   ├── mmu.h                   # 9-stage hardware MMU translation pipeline
│   ├── segmentation.h          # Base/Limit segmentation translation
│   ├── tlb.h                   # Hardware TLB cache (FIFO & LRU, EAT calculation)
│   ├── replacement.h           # Page replacement algorithms (FIFO & LRU)
│   ├── fault_handler.h         # Fault classification, SIGSEGV termination & audit logs
│   ├── syscalls.h              # OS system-call & trap boundary (fork, mprotect, shm, etc.)
│   ├── scenarios.h             # 7 attack & bug demonstration scenarios
│   ├── parser.h                # Tokenizer, hex/dec addresses, rwx permissions, Levenshtein
│   ├── render.h                # UTF-8/ANSI tables, trace box, bar chart
│   └── commands.h              # Command registry & dispatcher
├── src/
│   ├── core/                   # Core OS & hardware simulation modules (11 .c files)
│   └── cli/                    # CLI entry point, parser, renderer, command handlers (4 .c files)
├── cli/scripts/                # 8 .msim demo scripts (scenarios 1-7 + full_demo.msim)
└── tests/
    ├── test_core.c             # Core OS engine unit tests (20 tests)
    └── test_cli.c              # CLI parser, renderer & session tests (15 tests)
```

---

## Command Reference

Addresses accept hexadecimal (`0x...`, e.g. `0x1000`) or decimal (`4096`). Permissions use 3-character masks (`rwx`, `r-x`, `rw-`, `r--`, `---`).

### Setup & Hardware Configuration
| Command | Meaning |
|---|---|
| `help [command]` | List all commands or view detailed usage of a specific command |
| `config` | Display current hardware configuration |
| `config set frames <n>` | Set physical RAM frame count (`4` to `256`; requires `reset` if user processes exist) |
| `config set pagesize <n>` | Set page size in bytes (`256`, `1024`, `4096`; requires `reset` if user processes exist) |
| `config set mode <paging\|segmentation>` | Switch translation mode (requires `reset` if user processes exist) |
| `config set tlb <on\|off>` | Enable or disable hardware TLB cache |
| `config set tlbsize <n>` | Set TLB associative cache size (`1` to `64` entries) |
| `config set tlbpolicy <fifo\|lru>` | Set TLB eviction policy (`fifo` or `lru`) |
| `config set replace <fifo\|lru>` | Set page replacement policy (`fifo` or `lru`) |
| `config set nx <on\|off>` | Toggle No-Execute (NX / DEP) bit enforcement |
| `reset` | Reinitialize physical RAM, backing allocations, and subsystems to clean state |

### Process & Memory Syscalls
| Command | Meaning |
|---|---|
| `create <name> <pages>` | Create a process (`sys_create_process`) with allocated regions & real backing RAM |
| `kill <pid>` | Terminate a user process (`sys_kill`) and reclaim its physical frames |
| `ps` | Display table of all processes, state, page count, and active frame count |
| `fork <pid>` | Fork process using Copy-On-Write (`sys_fork`); clones backing frame via `memcpy` on first write |
| `protect <pid> <page> <perms>` | Change a page's permission bits (`sys_mprotect`) and flush TLB |
| `share <pidA> <pageA> <pidB> <pageB> <permsB>` | Map Process A's physical frame into Process B (`sys_shm_map`) with independent permissions |

### Memory Access & Hardware Tracing
| Command | Meaning |
|---|---|
| `read <pid> <addr>` | Issue `READ` access |
| `write <pid> <addr>` | Issue `WRITE` access |
| `exec <pid> <addr>` | Issue `EXECUTE` access |
| `access <pid> <addr> <r\|w\|x>` | Generic memory access with explicit type (`r`, `w`, or `x`) |
| `trace <pid> <addr> <r\|w\|x>` | Execute memory access and render the full 9-stage hardware MMU step table |

### Hardware Inspection & Audit
| Command | Meaning |
|---|---|
| `pt <pid>` | View Page Table (`VPN`, `Frame`, `V`, `P`, `R W X`, `U`, `D`, `Ref`, `[COW]` / `[SHM]`) |
| `seg <pid>` | View Segment Table in Segmentation mode (`Base`, `Limit`, `R W X`, `Range`) |
| `mem` | View physical frame map, owner PIDs, and `Backing RAM allocated` byte total |
| `tlb [flush]` | View TLB cache slots, hit ratio, and Effective Access Time (`EAT`), or flush all entries |
| `log [n \| clear]` | View last `n` audit log entries (default `10`) or clear history |
| `stats` | View fault distribution bar chart, hit ratio, EAT, RAM utilization, and terminated count |

### Scenarios, Scripts, Export & Utilities
| Command | Meaning |
|---|---|
| `scenario list` | List all 7 built-in attack/bug demonstration scenarios |
| `scenario run <number\|name>` | Reset to demo state and run a scenario with step-by-step narration |
| `run <file.msim>` | Execute commands from a `.msim` batch script inside the current session |
| `export log <file.csv>` | Export access audit log to CSV |
| `export stats <file.json>` | Export hardware/fault statistics to JSON |
| `history` | Show commands executed in the current CLI session |
| `clear` | Clear the terminal screen |
| `exit` / `quit` | Exit the simulator CLI |

---

## Batch Scripts (`cli/scripts/`)

All 8 `.msim` demonstration scripts are included and work identically via `--script` (native or Docker) or `run` inside the interactive REPL:

| Script | Purpose | Fault / Concept Demonstrated |
|---|---|---|
| [`cli/scripts/full_demo.msim`](cli/scripts/full_demo.msim) | End-to-end showcase | Config, TLB hit/miss, `R-X` trap, COW `fork`, `protect`, scenarios 1, 3, 4, 5, `stats`, `log` |
| [`cli/scripts/scenario1_buffer_overflow.msim`](cli/scripts/scenario1_buffer_overflow.msim) | Buffer Overflow into Another Process | `OUT_OF_BOUNDS` (`SIGSEGV`) |
| [`cli/scripts/scenario2_write_code.msim`](cli/scripts/scenario2_write_code.msim) | Write to Code Segment (`R-X`) | `PROTECTION_VIOLATION` |
| [`cli/scripts/scenario3_nx_stack.msim`](cli/scripts/scenario3_nx_stack.msim) | Execute from Stack (NX Bit / DEP) | `PROTECTION_VIOLATION` |
| [`cli/scripts/scenario4_read_kernel.msim`](cli/scripts/scenario4_read_kernel.msim) | User Reads Kernel Memory (`U=0`) | `PRIVILEGE_VIOLATION` |
| [`cli/scripts/scenario5_null_ptr.msim`](cli/scripts/scenario5_null_ptr.msim) | Null Pointer Dereference (`0x0004`) | `INVALID_PAGE` |
| [`cli/scripts/scenario6_stack_overflow.msim`](cli/scripts/scenario6_stack_overflow.msim) | Stack Overflow into Guard Page | `INVALID_PAGE` |
| [`cli/scripts/scenario7_shared_misuse.msim`](cli/scripts/scenario7_shared_misuse.msim) | Shared Page Read-Only Write Misuse | `PROTECTION_VIOLATION` |

Run a specific scenario script directly:
```bash
./memsim --script cli/scripts/scenario1_buffer_overflow.msim
```
