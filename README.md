# Memory Protection Simulator (CLI)
**Interactive Operating Systems Simulator for Hardware MMU, Page Tables, OS Syscalls, and Kernel Traps**

A zero-dependency **C11** command-line simulator demonstrating how modern operating systems and hardware Memory Management Units (MMUs) enforce memory protection, isolate process address spaces, allocate real backing RAM frames, handle page faults and Copy-On-Write (`fork`), and trap illegal accesses (`SIGSEGV`).

---

## Quickstart (Native C11)

Build and run with standard `cc` and `make`:

```bash
# Build memsim
make

# 1. Interactive REPL Mode (prompt: memsim>)
./memsim

# 2. Run Inline Commands
./memsim -c "create editor 4; trace 1 0x1000 w"

# 3. Run the Full Automated Demonstration Script
./memsim --script cli/scripts/full_demo.msim

# 4. Run All Unit & Integration Tests (35 tests)
make test
```

---

## Run in Alpine Linux Container (Docker)

The multi-stage [Dockerfile](Dockerfile) compiles and tests `memsim` inside `alpine:3.20` (musl libc) and produces a minimal runtime image where each simulated frame allocates real `page_size` backing bytes via `calloc`/`free`:

```bash
# Build the Alpine image (also runs make test inside builder)
docker build -t memsim-alpine .

# Interactive REPL inside Alpine Linux
docker run -it --rm memsim-alpine

# Run a batch script inside the container
docker run --rm memsim-alpine --script cli/scripts/full_demo.msim

# Run inline commands
docker run --rm memsim-alpine -c "create alpine_app 4; mem; trace 1 0x2000 w"
```

---

## Project Structure

```text
memory-protection-sim/
├── Makefile                    # Builds memsim, test_core, test_cli (-std=c11 -Wall -Wextra -Werror)
├── Dockerfile                  # Multi-stage Alpine 3.20 container image
├── MEMORY.md                   # Complete architecture & specification reference
├── include/                    # Public C headers
│   ├── constants.h             # Page sizes, fault types, permissions, split/format helpers
│   ├── physical_memory.h       # Frame table & real heap-backed frame allocation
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
│   ├── core/                   # Core OS & hardware simulation modules
│   └── cli/                    # CLI entry point, parser, renderer, command handlers
├── cli/scripts/                # .msim demo scripts (scenarios 1-7 + full_demo.msim)
└── tests/
    ├── test_core.c             # Core OS engine unit tests (20 tests)
    └── test_cli.c              # CLI parser, renderer & session tests (15 tests)
```

---

## Command Reference

Addresses accept hexadecimal (`0x...`, e.g. `0x1000`) or decimal (`4096`). Permissions use 3-character masks (`r-x`, `rw-`, `r--`, `---`).

### Setup & Configuration
| Command | Meaning |
|---|---|
| `help [command]` | List all commands or view usage of a specific command |
| `config` | Display current hardware configuration |
| `config set frames <n>` | Set physical RAM frame count (`4` to `256`) |
| `config set pagesize <n>` | Set page size in bytes (`256`, `1024`, `4096`) |
| `config set mode <paging\|segmentation>` | Switch translation mode |
| `config set tlb <on\|off>` | Enable or disable hardware TLB cache |
| `config set nx <on\|off>` | Toggle No-Execute (NX / DEP) bit enforcement |
| `reset` | Reinitialize RAM and subsystems to clean state |

### Process & Memory Syscalls
| Command | Meaning |
|---|---|
| `create <name> <pages>` | Create a process with allocated regions & backing RAM |
| `kill <pid>` | Terminate a process and reclaim its physical frames |
| `ps` | Display table of active processes and memory usage |
| `fork <pid>` | Fork process using Copy-On-Write (COW) |
| `protect <pid> <page> <perms>` | Change a page's permissions (`mprotect`) |
| `share <pidA> <pageA> <pidB> <pageB> <permsB>` | Map a physical frame from Process A to Process B |

### Memory Access, Inspection & Scenarios
| Command | Meaning |
|---|---|
| `read <pid> <addr>` / `write <pid> <addr>` / `exec <pid> <addr>` | Issue memory access |
| `trace <pid> <addr> <r\|w\|x>` | Access memory and display full 9-stage hardware MMU trace |
| `pt <pid>` / `seg <pid>` | View page table or segment table |
| `mem` / `tlb [flush]` | View physical frame map & backing RAM bytes, or TLB cache |
| `stats` / `log [n \| clear]` | View fault distribution bar chart or access audit log |
| `scenario list` / `scenario run <1-7>` | List or run the 7 attack/bug scenarios |
| `run <file.msim>` | Run a batch script inside the session |
| `export log <file.csv>` / `export stats <file.json>` | Export audit log or statistics |
| `history` / `clear` / `exit` / `quit` | Session utilities |
