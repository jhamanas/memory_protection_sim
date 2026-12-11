# Memory Protection Simulator — Complete Feature & Implementation Memory

> **Purpose:** Authoritative technical reference ("memory") of every feature, data model, algorithm, CLI command, rendering format, script, and test case in the current Node.js implementation of `memory_protection_sim`, serving as the specification for refactoring and rewriting the entire simulator in **C**.

---

## 1. Project Overview & Architecture

- **Package Name / Version:** `memory-protection-simulator` v`1.0.0` ([package.json](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/package.json))
- **Runtime (Current):** Pure Node.js 18+ ES Modules (`"type": "module"`), zero external npm dependencies; uses only built-in `node:fs`, `node:readline`, `node:process`, `node:assert`.
- **Entry Point:** `cli/cli.js` (also mapped as `bin.memsim` and launched via [run.bat](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/run.bat)).
- **Layering:**
  1. **Core OS / Hardware Simulation Engine (`js/core/`):** Pure state machines and algorithms with no CLI I/O dependencies.
  2. **CLI & Session Subsystem (`cli/`):** Session coordinator (`session.js`), tokenizer/parsers (`parser.js`), command registry (`commands.js`), ASCII/ANSI renderers (`render.js`), interactive REPL (`repl.js`), and CLI entry/flag/batch runner (`cli.js`).
  3. **Batch Demo Scripts (`cli/scripts/*.msim`):** 8 script files covering full demo and all 7 scenarios.
  4. **Test Suites (`tests/`):** 17 core tests ([core.test.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/tests/core.test.js)) + 18 CLI tests ([cli.test.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/tests/cli.test.js)) = 35 tests total.

---

## 2. Core Constants, Enums, and Address Helpers ([js/core/constants.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/js/core/constants.js))

### 2.1 System Defaults & Limits
| Constant | Value | Notes |
|---|---|---|
| `PAGE_SIZES` | `[256, 1024, 4096]` | Only these 3 byte sizes are valid |
| `DEFAULT_PAGE_SIZE` | `4096` | 12 offset bits (`log2(4096)`) |
| `DEFAULT_FRAME_COUNT` | `16` | Configurable `4..256` via CLI/config |
| `DEFAULT_KERNEL_FRAMES` | `2` | Frames `0` and `1` reserved for OS Kernel (PID `0`) |
| `DEFAULT_TLB_SIZE` | `4` | Configurable `1..64` via `config set tlbsize` |
| `DEFAULT_TLB_ACCESS_TIME` | `10` | Nanoseconds (`T_tlb`) |
| `DEFAULT_MEMORY_ACCESS_TIME` | `100` | Nanoseconds (`T_mem`) |

### 2.2 Enumerations
- **`ACCESS_TYPES`:** `READ`, `WRITE`, `EXECUTE`
- **`FAULT_TYPES`:**
  - `OUT_OF_BOUNDS` — Virtual address / VPN exceeds `process.virtualPageLimit` (or invalid/negative address, or null/terminated process)
  - `INVALID_PAGE` — PTE missing or `valid == false` (e.g., NULL pointer page 0, guard page, or undefined segment in segmentation mode)
  - `PAGE_FAULT` — `valid == true && present == false` (swapped out; **recoverable**)
  - `PROTECTION_VIOLATION` — Missing `R`, `W`, or `X` permission (when NX enabled / COW not applicable)
  - `PRIVILEGE_VIOLATION` — User process (`!process.isKernel`) accesses supervisor page (`!pte.user`)
  - `SEGMENT_LIMIT` — Segment offset `< 0` or `>= segment.limit` in Segmentation mode
- **`PROCESS_STATES`:** `'Running'`, `'Terminated'`
- **`REGION_TYPES`:** `'code'`, `'data'`, `'heap'`, `'stack'`, `'kernel'`
- **`DEFAULT_REGION_PERMISSIONS`:**
  - `code`: `{ read: true, write: false, execute: true, user: true }` (`R-X U`)
  - `data`: `{ read: true, write: true, execute: false, user: true }` (`RW- U`)
  - `heap`: `{ read: true, write: true, execute: false, user: true }` (`RW- U`)
  - `stack`: `{ read: true, write: true, execute: false, user: true }` (`RW- U`)
  - `kernel`: `{ read: true, write: true, execute: true, user: false }` (`RWX K`)
- **`MODES`:** `'PAGING'`, `'SEGMENTATION'`
- **`REPLACEMENT_POLICIES`:** `'FIFO'`, `'LRU'`

### 2.3 Address & Formatting Helpers
- `splitAddress(virtualAddress, pageSize = 4096)`:
  - Rejects non-number, `NaN`, or `< 0`; rejects `pageSize` not in `[256, 1024, 4096]`.
  - Returns `{ vpn: floor(virtualAddress / pageSize), offset: virtualAddress % pageSize, pageOffsetBits: log2(pageSize) }`.
  - Offset bits: `8` for 256B, `10` for 1024B, `12` for 4096B.
- `formatHex(val, width = 4)`: returns `'N/A'` if `null`/`undefined`/`NaN`; otherwise `'0x'` + uppercase hex zero-padded to at least `width` chars.
- `formatPermissions(p)`: returns `'----'` if falsy; otherwise `"[R|-][W|-][X|-] [U|K]"` (e.g., `"R-X U"`, `"RWX K"`).

---

## 3. Core OS & Hardware Subsystems (`js/core/`)

### 3.1 Physical Memory / Frame Table ([physicalMemory.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/js/core/physicalMemory.js))
- **`PhysicalFrame(frameNumber)`:**
  - Fields: `frameNumber`, `pid` (`null`), `vpn` (`null`), `isFree` (`true`), `isKernel` (`false`), `refCount` (`0`), `sharedPids` (`Set<number>`), `data` (`string|null`).
  - `reset()` restores all fields to free/empty state.
- **`PhysicalMemory(frameCount = 16, pageSize = 4096, kernelFrames = 2)`:**
  - `initialize()`: creates `frameCount` frames, then calls `reserveKernelFrames(kernelFramesCount, 0)`.
  - `reserveKernelFrames(count, kernelPid = 0)`: reserves frames `0 .. min(count, frameCount) - 1` with `pid = 0`, `vpn = i`, `isFree = false`, `isKernel = true`, `refCount = 1`, `sharedPids = {0}`, `data = "Kernel Page ${i} (OS Core)"`.
  - `allocateFrame(pid, vpn, isKernel = false, data = null)`: linear scan from `0` to `frameCount - 1` for first `isFree` frame. Sets `isFree = false`, `refCount = 1`, `sharedPids = {pid}`, `data = data || "PID ${pid}: Page ${vpn}"`. Returns frame index or `-1` on OOM.
  - `allocateSpecificFrame(frameNumber, pid, vpn, isKernel = false, data = null)`: bounds-checked, requires `isFree`; returns `boolean`.
  - `shareFrame(frameNumber, newPid)`: if frame exists and `!isFree`, increments `refCount += 1` and adds `newPid` to `sharedPids`. *(Note for C port: `refCount` tracks total references even if a process shares multiple VPNs or already exists in `sharedPids`.)*
  - `decrementRefOrFree(frameNumber, pid)`: removes `pid` from `sharedPids`, decrements `refCount = max(0, refCount - 1)`. If `refCount === 0`, calls `frame.reset()` and returns `true`. Otherwise, if `frame.pid === pid`, reassigns `frame.pid` to the first remaining PID in `sharedPids` (or `null`), returns `false`.
  - `freeFrame(frameNumber)`: resets frame directly.
  - `freeProcessFrames(pid)`: scans all frames where `!isFree && (frame.pid === pid || frame.sharedPids.has(pid))`, calls `decrementRefOrFree(i, pid)`, returns array of affected frame numbers.
  - `getStats()`: returns `{ totalFrames, freeFrames, usedFrames, kernelFrames, userFrames, utilizationPct }` where `utilizationPct = parseFloat(((usedFrames / frameCount) * 100).toFixed(1))`.

### 3.2 Page Table & PTE ([pageTable.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/js/core/pageTable.js))
- **`PageTableEntry`:**
  - Fields & defaults: `frame: null`, `valid: true`, `present: true`, `read: true`, `write: false`, `execute: false`, `user: true`, `dirty: false`, `referenced: false`, `isCow: false`, `isShared: false`, `region: 'custom'`.
  - `clone()`: deep-copies all fields into a new `PageTableEntry`.
  - `getPermissionString()`: same as `formatPermissions` (`"RW- U"` / `"R-X K"`).
- **`PageTable(pid)`:**
  - Stores `Map<vpn, PageTableEntry>`.
  - Methods: `setEntry(vpn, pteOrOptions)`, `getEntry(vpn)` (`null` if missing), `hasEntry(vpn)`, `removeEntry(vpn)`, `getAllEntries()` (sorted ascending by `vpn`), `clear()`, `size()`.

### 3.3 Process Model ([process.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/js/core/process.js))
- **`Process(pid, name, options = {})`:**
  - Fields: `pid`, `name` (default `"Process ${pid}"`), `state` (`'Running'`), `isKernel` (`pid === 0 || options.isKernel || false`), `pageTable`, `segmentTable` (`Map<string, segment>`), `virtualPageLimit` (default `16`), `pageSize` (default `4096`), `regions` (`Array`), `color` (hex string palette by `pid`).
- **Region Allocation (`allocateRegion(name, startVpn, pageCount, permissions, physicalMemory)`):**
  - Allocates `pageCount` contiguous VPNs starting at `startVpn`.
  - Each page requests a physical frame with label `"${this.name} [${name.toUpperCase()} P${i}]"`.
  - **OOM Rollback:** If any frame allocation returns `-1`, frees all previously allocated frames in this call, removes their PTEs, and returns `false`.
  - Updates `virtualPageLimit = startVpn + pageCount + 2` if `startVpn + pageCount > this.virtualPageLimit`.
- **Two Distinct Virtual Layouts (Important Implementation Detail!):**
  1. `process.setupStandardRegions(physicalMemory)` (used by Kernel, `Session.initDemoProcesses()` / scenarios, and `core.test.js`):
     - If `isKernel`: allocates `kernel` region at VPN `0..1` (2 pages) with `RWX K`.
     - If user:
       - VPN `0`: `null_trap` (`valid: false, present: false, frame: null`)
       - VPN `1`: `code` (`R-X U`)
       - VPN `2`: `data` (`RW- U`)
       - VPN `3`: `heap` (`RW- U`)
       - VPN `4`: **unmapped guard page** (no PTE)
       - VPN `5`: `stack` (`RW- U`)
       - `virtualPageLimit = 8` (VPNs `0..7`)
  2. `Session.createProcess(name, pageCount = 4)` (used by CLI `create <name> <pages>` command):
     - Sets `virtualPageLimit = pages + 2`.
     - VPN `0`: `null_trap` (`valid: false, present: false, frame: null`).
     - Loops `i = 1..pages`, cycling round-robin through `[code, data, heap, stack]` via `(i - 1) % 4` (`1=code`, `2=data`, `3=heap`, `4=stack`, `5=code`, ...). **No guard page at VPN 4** in `create`! (E.g., `scenario3_nx_stack.msim` uses `create exploit_demo 4` and accesses `0x4000` for stack, whereas `scenario run 3` uses `initDemoProcesses()` and accesses `0x5000`.)
     - On OOM during `createProcess`, calls `proc.terminate(physicalMemory)` and returns error.
     - Calls `proc.setupStandardSegments()` on created process.
- **`setupStandardSegments()`:**
  - `code`: `base=0x0000`, `limit=0x0800` (2048B), `read=true, write=false, execute=true`
  - `data`: `base=0x0800`, `limit=0x0800` (2048B), `read=true, write=true, execute=false`
  - `heap`: `base=0x1000`, `limit=0x0400` (1024B), `read=true, write=true, execute=false`
  - `stack`: `base=0x1400`, `limit=0x0400` (1024B), `read=true, write=true, execute=false`
- **`terminate(physicalMemory)`:**
  - Sets `state = 'Terminated'`.
  - Calls `physicalMemory.freeProcessFrames(this.pid)`.
  - Sets every PTE in `pageTable` to `valid = false, present = false, frame = null`.
  - Returns `freedFrames`.
- **`cloneForCow(childPid, childName, physicalMemory)`:**
  - Creates child `Process` with same `virtualPageLimit` and `pageSize`, name `childName || "Child of ${this.name}"`.
  - Iterates parent's PTEs:
    - If `!pte.valid || pte.frame === null`: clones PTE as-is to child.
    - Otherwise: if `pte.write === true`, sets `pte.write = false` and `pte.isCow = true` on **both** parent and cloned child PTE; calls `physicalMemory.shareFrame(pte.frame, childPid)`.
  - Deep-copies `regions`.

### 3.4 Hardware MMU 9-Stage Pipeline ([mmu.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/js/core/mmu.js))
`MMU({ pageSize = 4096, nxEnabled = true, tlb = null })`
`translateAndAccess(process, virtualAddress, accessType, context = {})`:
Returns `{ success, virtualAddress, physicalAddress, vpn, offset, frame, accessType, tlbHit, fault, steps, isCowResolved }`.

Pipeline stages recorded in `steps[]` (each step has `{ step, name, description, result: 'pass'|'fail'|'info', data }`):
1. **Step 1 (`SPLIT_ADDRESS`):** Calls `splitAddress(virtualAddress, pageSize)`. Error -> fail + `OUT_OF_BOUNDS`.
2. **Process Check (`PROCESS_STATUS`):** If `!process || process.isTerminated()` -> step 2 fail + `OUT_OF_BOUNDS`.
3. **Step 2 (`BOUNDS_CHECK`):** If `vpn >= process.virtualPageLimit` -> fail + `OUT_OF_BOUNDS`.
4. **Step 3 (`TLB_LOOKUP`):**
   - If `tlb && tlb.enabled`: calls `tlb.lookup(process.pid, vpn)`. Hit -> `result.tlbHit = true`, step `'pass'`. Miss -> step `'info'`.
   - If TLB disabled/absent -> step `'info'`.
   - *Note:* Pipeline continues to Steps 4–7 via `process.pageTable.getEntry(vpn)` even on TLB hit so full permission/validity/COW checks are traced.
5. **Step 4 (`VALID_CHECK`):** `pte = process.pageTable.getEntry(vpn)`. If `!pte || !pte.valid` -> fail + `INVALID_PAGE`.
6. **Step 5 (`PRESENT_CHECK` / `PAGE_FAULT_RESOLVE`):**
   - If `!pte.present`:
     - If `context.pageFaultHandler` function exists: logs `PRESENT_CHECK` (`info`), invokes `pageFaultHandler(process, vpn, pte, context)`. On `true`, logs `PAGE_FAULT_RESOLVE` (`pass`) and continues. On `false`, logs `PRESENT_CHECK` (`fail`) + returns `PAGE_FAULT`.
     - If no handler: logs `PRESENT_CHECK` (`fail`) + returns `PAGE_FAULT`.
   - Else logs `PRESENT_CHECK` (`pass`).
7. **Step 6 (`PRIVILEGE_CHECK`):** If `!pte.user && !process.isKernel` -> fail + `PRIVILEGE_VIOLATION`.
8. **Step 7 (`PERMISSION_CHECK`, `COW_DETECTION`, `COW_RESOLVED`, `NX_OVERRIDE`):**
   - `READ`: requires `pte.read == true`.
   - `WRITE`:
     - If `pte.write`: passes.
     - Else if `pte.isCow && context.physicalMemory`: logs `COW_DETECTION` (`info`).
       - Checks `oldFrame = physicalMemory.getFrame(pte.frame)`.
       - If `oldFrame && oldFrame.refCount > 1`: allocates new private frame (`"${process.name} [Private COW Page ${vpn}]"`); if `-1`, fails with `PROTECTION_VIOLATION` (OOM). Otherwise calls `decrementRefOrFree(pte.frame, process.pid)`, updates `pte.frame = newFrame`, `pte.write = true`, `pte.isCow = false`, `result.isCowResolved = true`, logs `COW_RESOLVED` (`pass`).
       - Else (sole owner, `refCount <= 1`): promotes in-place (`pte.write = true`, `pte.isCow = false`, `result.isCowResolved = true`), logs `COW_RESOLVED` (`pass`).
     - Else: fails with `PROTECTION_VIOLATION`.
   - `EXECUTE`:
     - If `pte.execute`: passes.
     - Else if `!this.nxEnabled`: passes with `NX_OVERRIDE` (`info`).
     - Else: fails with `PROTECTION_VIOLATION`.
9. **Step 8 (`COMPUTE_PHYSICAL_ADDRESS`):** `physicalAddress = (pte.frame * pageSize) + offset`, sets `result.frame = pte.frame`.
10. **Step 9 (`UPDATE_TRACKING_BITS`):** Sets `pte.referenced = true`; if `WRITE`, sets `pte.dirty = true`. If `tlb && tlb.enabled && !tlbHit`, calls `tlb.insert(process.pid, vpn, frame, pte)`. Marks `result.success = true`.

### 3.5 Segmentation Unit ([segmentation.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/js/core/segmentation.js))
- **`SegmentDescriptor(name, base, limit, perms)`** + `getPermissionString()` (`"R-X"`).
- **`SegmentationUnit.translateAndAccess(process, segmentName, offset, accessType)`:**
  1. `SEGMENT_LOOKUP`: checks `process.segmentTable.get(segmentName)`. Missing -> `INVALID_PAGE`.
  2. `LIMIT_CHECK`: `offset < 0 || offset >= segment.limit` -> `SEGMENT_LIMIT`.
  3. `PERMISSION_CHECK`: checks `segment.read` / `segment.write` / `segment.execute` -> `PROTECTION_VIOLATION`.
  4. `COMPUTE_PHYSICAL_ADDRESS`: `physicalAddress = segment.base + offset`.
- **Flat Address -> Segment Mapping in `Session.handleAccess` (when `mode === 'SEGMENTATION'`):**
  - `vaddr < 0x0800`: `'code'`, `offset = vaddr`
  - `0x0800 <= vaddr < 0x1000`: `'data'`, `offset = vaddr - 0x0800`
  - `0x1000 <= vaddr < 0x1400`: `'heap'`, `offset = vaddr - 0x1000`
  - `0x1400 <= vaddr < 0x1800`: `'stack'`, `offset = vaddr - 0x1400`
  - `vaddr >= 0x1800`: `'stack'`, `offset = vaddr - 0x1400` (exceeds `0x0400` limit, triggering `SEGMENT_LIMIT`).
- `SegmentationUnit.getComparisonNote()`: returns structured comparison object contrasting Paging (internal fragmentation, fixed blocks, PT+MMU+TLB) vs Segmentation (external fragmentation, variable blocks, Base+Limit).

### 3.6 TLB Cache ([tlb.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/js/core/tlb.js))
- **`TLBEntry(pid, vpn, frame, pte, timestamp)`:** stores `pid`, `vpn`, `frame`, `pte`, `insertedAt`, `lastUsed`.
- **`TLB({ size = 4, policy = 'LRU', tlbAccessTime = 10, memoryAccessTime = 100, enabled = true })`:**
  - `lookup(pid, vpn)`: returns `null` immediately if `!enabled`. Otherwise increments `logicalClock`; searches by `(pid, vpn)`. Hit: `hits++`, `entry.lastUsed = logicalClock`, returns entry. Miss: `misses++`, returns `null`.
  - `insert(pid, vpn, frame, pte)`: no-op if `!enabled`. Increments `logicalClock`. If `(pid, vpn)` exists, updates `frame`, `pte`, `lastUsed` (keeps `insertedAt`). If `entries.length >= size`, evicts entry with minimum `insertedAt` (`FIFO`) or minimum `lastUsed` (`LRU`). Appends new entry with `insertedAt = lastUsed = logicalClock`. Returns `{ evicted, inserted }`.
  - `flush()`: clears all entries (note: does not reset `hits`/`misses`).
  - `flushProcess(pid)`: filters out entries matching `pid`.
  - `resetStats()`: zeroes `hits`, `misses`, `logicalClock`.
  - `getStats()`:
    - `hitRatio = total > 0 ? parseFloat(((hits / total) * 100).toFixed(1)) : 0` (percentage `0..100`)
    - `EAT = (hitRatioFrac * (tlbAccessTime + memoryAccessTime)) + ((1 - hitRatioFrac) * (tlbAccessTime + 2 * memoryAccessTime))`, formatted via `parseFloat(eat.toFixed(2))`
    - Returns `{ size, policy, enabled, hits, misses, totalLookups, hitRatio, effectiveAccessTime, currentEntries }`.

### 3.7 Page Replacement ([replacement.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/js/core/replacement.js))
- **`PageReplacementSimulator.simulateReferenceString(referenceString, frameCount, policy = 'FIFO')`:**
  - Offline/standalone reference string simulator.
  - Validates array & `frameCount > 0`.
  - Tracks `frames[]`, `fifoQueue[]`, `lruAccessMap` (`Map<page, logicalClock>`).
  - Returns `{ policy, frameCount, referenceString, pageFaults, hits, steps: [{ page, hit, frames, evicted }] }`.
  - Verified test benchmark: `[7, 0, 1, 2, 0, 3, 0, 4, 2, 3, 0, 3, 2]` with `frameCount = 3` yields `FIFO: 10 faults, 3 hits` and `LRU: 9 faults, 4 hits`.
- **`FrameReplacementManager(policy = 'FIFO')`:**
  - Tracks `frameInsertionTimes` and `frameLastAccessTimes` via monotonic `clock`.
  - `recordAllocation(frameNumber)`: sets both insertion & last-access timestamps.
  - `recordAccess(frameNumber)`: updates last-access timestamp.
  - `chooseVictimFrame(physicalMemory)`: filters frames where `!isFree && !isKernel` (kernel frames are **never** evicted); returns frame index with minimum insertion time (FIFO) or last-access time (LRU), or `-1` if none.
  - `forgetFrame(frameNumber)`: deletes timestamps.

### 3.8 Fault Handler & Audit Logger ([faultHandler.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/js/core/faultHandler.js))
- Maintains `logs[]` (newest first via prepend/unshift), `logCounter`, and `stats`:
  - `totalAccesses`, `successfulAccesses`, `totalFaults`, `terminatedProcesses`, `faultCounts` keyed by all 6 `FAULT_TYPES`.
- `handleAccessResult(result, process, physicalMemory)`:
  - Increments `totalAccesses` and `logCounter`.
  - On `result.success`: increments `successfulAccesses`, sets `osAction = 'ACCESS_GRANTED: MMU translation verified and allowed.'`, builds explanation (special message if `isCowResolved`).
  - On failure: increments `totalFaults`, increments `faultCounts[faultType]` if key exists.
  - **Fatal vs Recoverable classification:**
    - `PAGE_FAULT`: `isFatal = false`, `osAction = 'PAGE_FAULT (Recoverable): Page valid but not present in RAM. OS scheduled disk fetch.'` — **does NOT terminate process**.
    - `OUT_OF_BOUNDS`, `INVALID_PAGE`, `PROTECTION_VIOLATION`, `PRIVILEGE_VIOLATION`, `SEGMENT_LIMIT`, or unknown: `isFatal = true` (`SIGSEGV...`). If `process && !process.isTerminated()`, calls `process.terminate(physicalMemory)`, increments `terminatedProcesses`, appends `" Reclaimed frames: [${freedFrames.join(', ') || 'none'}]."`.
  - Note: `Session.killProcess` logs a synthetic failure with `fault.type = 'MANUAL_TERMINATION'` after already calling `proc.terminate(...)`.

### 3.9 Seven Attack & Bug Scenarios ([scenarios.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/js/core/scenarios.js))
All scenarios reset the system and initialize 2 demo processes (`PID 1: WebBrowser`, `PID 2: TextEditor`) using `setupStandardRegions()` + `setupStandardSegments()` (so Page `0` = null trap, `1` = code, `2` = data, `3` = heap, `4` = guard, `5` = stack, `virtualPageLimit = 8`):
1. **`buffer_overflow` (`1. Buffer Overflow into Another Process`):** Write `PID 1` at `0x2000` (OK) -> Write `PID 1` at `0x9000` (VPN 9 >= limit 8 -> `OUT_OF_BOUNDS` + SIGSEGV).
2. **`write_code` (`2. Write to Code Segment`):** Read `PID 1` at `0x1000` (OK) -> Write `PID 1` at `0x1000` (`PROTECTION_VIOLATION` + SIGSEGV).
3. **`nx_stack` (`3. Execute from Stack/Data (NX Bit / DEP)`):** Write `PID 1` at `0x5000` (OK) -> Execute `PID 1` at `0x5000` (`PROTECTION_VIOLATION` + SIGSEGV when NX enabled).
4. **`read_kernel` (`4. User Reads Kernel Memory`):** Maps VPN `6` of `PID 1` to Frame `0` with `user: false`, `region: 'kernel'`, then Read `PID 1` at `0x6000` (`PRIVILEGE_VIOLATION` + SIGSEGV).
5. **`null_dereference` (`5. Null Pointer Dereference`):** Read `PID 1` at `0x0004` (VPN 0, `valid: false` -> `INVALID_PAGE` + SIGSEGV).
6. **`stack_overflow` (`6. Stack Overflow (Guard Page Breach)`):** Write `PID 1` at `0x5FF0` (VPN 5 stack, OK) -> Write `PID 1` at `0x4FF0` (VPN 4 unmapped guard page -> `INVALID_PAGE` + SIGSEGV).
7. **`shared_misuse` (`7. Shared Page Misuse`):** Allocates Frame `10` (`'Shared IPC Buffer'`), shares to `PID 2`. Maps Frame `10` at VPN `4` of `PID 1` (`RW-`, `shared_rw`) and VPN `4` of `PID 2` (`R--`, `shared_ro`). Actions: `PID 1` write `0x4000` (OK) -> `PID 2` read `0x4000` (OK) -> `PID 2` write `0x4000` (`PROTECTION_VIOLATION` + SIGSEGV).

---

## 4. Session State & Lifecycle ([cli/session.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/cli/session.js))

- **Default `Session.config`:**
  - `frames: 16`, `pageSize: 4096`, `mode: 'PAGING'`, `tlb: true`, `tlbSize: 4`, `tlbPolicy: 'LRU'`, `tlbTime: 10`, `memTime: 100`, `replace: 'LRU'`, `nx: true`, `color: true`, `json: false`, `quiet: false`.
- **`initHardware()`:**
  - Creates `PhysicalMemory`, `TLB`, `MMU`, `FaultHandler`, `FrameReplacementManager`.
  - Clears `processes`, creates `PID 0 ('Kernel', isKernel: true, virtualPageLimit: 4)` with PTEs for VPN `0 -> Frame 0` and VPN `1 -> Frame 1` (`RWX`, `user: false`). Sets `nextPid = 1`.
- **`setConfig(key, value)`:**
  - Changing `frames`, `pagesize`, or `mode` is **blocked** if `hasUserProcesses()` is true (any `pid > 0` with `!isTerminated()`), instructing user to run `reset` first.
  - `frames`: int in `[4, 256]`, triggers `initHardware()`.
  - `pagesize`: must be in `[256, 1024, 4096]`, triggers `initHardware()`.
  - `mode`: `'paging'` or `'segmentation'` (case-insensitive).
  - `tlb` / `nx`: truthy if `'on' | 'true' | '1' | 'enabled'` (case-insensitive), anything else disables.
  - `tlbsize`: int in `[1, 64]`.
  - `tlbpolicy` / `replace`: `'fifo'` or `'lru'` (case-insensitive).
- **`handlePageFault(process, vpn, pte, context)`:**
  - Tries `allocateFrame`; if full (`-1`), selects victim via `frameReplacementManager.chooseVictimFrame(physicalMemory)`, marks victim's PTE `present = false, frame = null`, repurposes frame (`data = "${process.name} [Swapped In Page ${vpn}]"`), updates new PTE `frame = victimFrame, present = true`, records allocation.
- **`handleAccess(pid, virtualAddress, accessType)`:**
  - Looks up process (returns `{ ok: false, error }` if missing).
  - In `PAGING`: runs `mmu.translateAndAccess(...)` with `pageFaultHandler`; if `result.frame !== null`, calls `frameReplacementManager.recordAccess(result.frame)`.
  - In `SEGMENTATION`: maps `virtualAddress` to segment + offset and calls `SegmentationUnit.translateAndAccess(...)`.
  - Passes result to `faultHandler.handleAccessResult(...)`.
- **`killProcess(pid)`:** Rejects missing PID, `isKernel` (PID 0), or already terminated. Terminates process, calls `tlb.flushProcess(pid)`, logs `MANUAL_TERMINATION`.
- **`forkProcess(parentPid)`:** Rejects missing, kernel, or terminated parent. Calls `parent.cloneForCow(...)` with `nextPid++`.
- **`protectPage(pid, vpn, perms)`:** Updates `pte.read/write/execute` and calls `tlb.flushProcess(pid)`.
- **`sharePage(pidA, pageA, pidB, pageB, permsB)`:** Verifies both active and `pteA` valid with non-null frame; calls `physicalMemory.shareFrame(frameNum, pidB)` and sets `procB` PTE at `pageB` with `isShared: true, region: 'shared_ipc', user: true`.
- **`exportLog(filePath)`:** Writes CSV with header `ID,Timestamp,PID,Process,AccessType,VirtualAddress,PhysicalAddress,Verdict,FaultType,Explanation` (escapes `"` as `""`).
- **`exportStats(filePath)`:** Writes pretty-printed JSON `{ timestamp, config, faults, tlb, memory }`.

---

## 5. CLI Parsing, Commands, REPL, and Rendering

### 5.1 Command-Line Arguments & Execution Modes ([cli/cli.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/cli/cli.js))
- **Flags:** `--no-color`, `--frames <n>`, `--pagesize <n>`, `--mode <mode>`, `--json`, `--quiet`/`-q`, `-c "<cmd>"`, `--script <file>`, `-h`/`--help`.
- **Auto-color rule:** Enabled iff `!noColor && !json && stdout.isTTY && !NO_COLOR`.
- **Command Mode (`-c`):** Splits commands on `[;\n]`; prints `> cmd` if `>1` commands and not `--json`/`--quiet`; stops and exits with `2` if `!res.ok && res.code === 2`.
- **Script Mode (`--script`):** Reads file (exits `3` if missing/unreadable); skips blank lines and `#` lines; echoes `> line` unless `--json`/`--quiet`; stops and exits `2` on command syntax/unknown error (`code === 2`). Note: simulated memory denials (`SIGSEGV`, etc.) return `ok: true` from `commands.js` so scripts continue and exit `0`.
- **Interactive REPL Mode ([cli/repl.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/cli/repl.js)):**
  - Banner (unless `--quiet` or `--json`):
    - `Memory Protection Simulator Interactive CLI (Type "help" for commands, "exit" to quit)`
    - `Paging Architecture: ${frames} frames x ${pageSize}B | Mode: ${mode}\n`
  - Prompt: `'memsim> '`
  - Tab-completion (`createCompleter`):
    - Token 1: all command keys in `COMMANDS`.
    - `config <subcmd>`: `'set'`; `config set <param>`: `['frames', 'pagesize', 'mode', 'tlb', 'tlbsize', 'tlbpolicy', 'replace', 'nx']`.
    - `scenario <subcmd>`: `['list', 'run']`.
    - `export <subcmd>`: `['log', 'stats']`.
    - PID completion (token 2) for: `['kill', 'pt', 'seg', 'fork', 'read', 'write', 'exec', 'access', 'trace', 'protect']`.
  - Signals: `SIGINT` prints `\nUse "exit" or Ctrl+D to quit.` and re-prompts; EOF (`Ctrl+D`) exits cleanly.

### 5.2 Tokenizer & Parsers ([cli/parser.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/cli/parser.js))
- `tokenize(input)`: supports whitespace splitting, `'...'` and `"..."` quoted strings, `\` backslash character escaping, and `#` inline comments outside quotes.
- `parseAddress(str)`: accepts `0x[0-9a-fA-F]+` (case-insensitive) or `^\d+$` non-negative integers.
- `parsePermissions(str)`: exact 3-char string `[r|-][w|-][x|-]`, case-insensitive, returns `{ ok, read, write, execute, mask }` (lowercase `mask`).
- `parseAccessType(str)`: `'r'|'read'` -> `'READ'`, `'w'|'write'` -> `'WRITE'`, `'x'|'exec'|'execute'` -> `'EXECUTE'`, else `null`.
- `parsePositiveInt(str, min = 0, max = Infinity)`: digits only (`^\d+$`), bounded `[min, max]`.
- `levenshteinDistance(a, b)` + `findClosestCommand(candidate, validCommands, maxDistance = 2)`: suggests closest command on unknown command (`"Unknown command 'X'. Type 'help'. Did you mean 'Y'?"` with exit `code: 2`).

### 5.3 Complete Command Registry ([cli/commands.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/cli/commands.js))
| Command | Syntax | Behavior / Notes |
|---|---|---|
| `help` | `help [command]` | Lists categorized commands or detailed help for one command |
| `config` | `config [set <param> <value>]` | Displays hardware config or updates a setting |
| `reset` | `reset` | Reinitializes RAM, TLB, FaultHandler, PID 0 Kernel |
| `create` | `create <name> <pages>` | `pages` in `1..128`; creates process with null trap + round-robin regions |
| `kill` | `kill <pid>` | Terminates user process, flushes its TLB entries, reclaims frames |
| `ps` | `ps` | Lists processes (`PID`, `Name`, `State`, `Pages`, `Frames`, `Status`) |
| `fork` | `fork <pid>` | COW fork of user process (`pid >= 1`) |
| `protect` | `protect <pid> <page> <perms>` | Updates PTE `r/w/x` and flushes process TLB entries |
| `share` | `share <pidA> <pageA> <pidB> <pageB> <permsB>` | Maps physical frame of A's page into B's page with `permsB` |
| `read` | `read <pid> <addr>` | Short READ access |
| `write` | `write <pid> <addr>` | Short WRITE access |
| `exec` | `exec <pid> <addr>` | Short EXECUTE access |
| `access` | `access <pid> <addr> <r\|w\|x>` | Short generic access |
| `trace` | `trace <pid> <addr> <r\|w\|x>` | Full ASCII box MMU translation trace |
| `pt` | `pt <pid>` | Displays process Page Table |
| `seg` | `seg <pid>` | Displays process Segment Table |
| `mem` | `mem` | Displays physical frame ownership map |
| `tlb` | `tlb [flush]` | Displays TLB cache slots & EAT, or flushes all TLB entries |
| `log` | `log [n \| clear]` | Displays last `n` (default 10) audit entries, or clears logs & fault stats |
| `stats` | `stats` | Displays fault bar chart, totals, TLB/EAT, RAM utilization |
| `scenario` | `scenario <list \| run <number\|name>>` | Lists or runs 1 of the 7 attack scenarios (resets & loads demo processes) |
| `run` | `run <script_file.msim>` | Runs `.msim` script inside current session; stops on `code === 2` |
| `export` | `export <log <file.csv> \| stats <file.json>>` | Exports CSV log or JSON stats |
| `history` | `history` | Prints session command history (every dispatched command line) |
| `clear` | `clear` | Writes `\x1b[2J\x1b[0;0H` to stdout |
| `exit` / `quit` | `exit` / `quit` | Sets `exit: true` to terminate REPL |

### 5.4 ASCII & ANSI Rendering Specifications ([cli/render.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/cli/render.js))
- **ANSI Helpers:** `stripAnsi` (`\x1b\[[0-9;]*m`), `padVisible(text, width, align)` (pads based on visible width ignoring ANSI codes).
- **`renderAccessShort`:**
  - Paging OK: `[OK] pid=1 READ 0x1010 -> page 1, offset 0x010 -> frame 5 -> physical 0x5010 (TLB: HIT|MISS)`
  - Segmentation OK: `[OK] pid=1 READ 0x0100 -> segment 'code', offset 0x100 -> physical 0x0100`
  - Denied: `[DENIED] pid=1 WRITE 0x1000 -> FAULT_TYPE - message\nOS action: ...`
- **`renderTrace`:**
  - Header: `ACCESS  pid=${pid} (${procName})  ${accessType}  vaddr=${formatHex}`
  - Unicode box table with widths `c1 = 4` (`#`), `c2 = 44` (`Step`), `c3 = 8` (`Result`):
    - Borders: `┌────┬────────────────────────────────────────────┬────────┐` etc.
    - Step descriptions formatted concisely via `formatStepDescription` and truncated to `c2 - 2` (`42` chars) with `...` if longer.
    - Result icons: `✔` (green, pass), `✘` (red, fail), `ℹ` (cyan, info).
  - Bottom verdict: `[OK] Translation verified -> Physical Address: 0x.... (Frame N)` or `[DENIED] FAULT_TYPE - msg` (special-cases `PROTECTION_VIOLATION` + `WRITE` to `'write to read-only page'`) + `OS action: ...`.
- **`renderPageTable`:**
  - Header: `Page table of PID ${pid} (${name})` / `VPN  Frame  V P  R W X  U  D Ref`
  - Unmapped (`!valid`): ` 0     -    0 0  - - -  -  -  -`
  - Mapped: shows `vpn`, `frame`, `V`, `P`, `r/w/x` (green if writable, yellow if not), `u/k`, `D`, `Ref`, plus optional ` [COW]` and ` [SHM]` suffixes.
- **`renderSegmentTable`:**
  - Header: `Segment   Base    Limit    R W X  Range`, showing `0xXXXX - 0xYYYY`.
- **`renderMemoryMap`:**
  - `Physical memory (16 frames x 4096 B)  used: 9/16 (56%)`
  - `Frame: 00 01 02 ...`
  - `Owner:  K  K  1 ...` (`-` for free, `K` for kernel, 2-char padded PID for user).
- **`renderStats`:**
  - Horizontal bar chart (`barWidth = 10` using `█` and `░`, scaled relative to `max(1, ...counts)`):
  - Summary lines: `Total accesses`, `Allowed`, `Denied` (`totalFaults - PAGE_FAULT`), `Page faults handled`, `TLB: hits=... misses=... hit ratio=...%   EAT=...ns`, `RAM Utilization: .../.. frames (...%)   Terminated processes: ...`.

---

## 6. Scripts & Test Coverage

### 6.1 Demo Scripts (`cli/scripts/`)
- [full_demo.msim](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/cli/scripts/full_demo.msim): End-to-end walkthrough (config, create, ps/pt/mem, trace+read+tlb, write code violation, COW fork+write, `protect`, scenarios `1, 3, 4, 5`, `stats`, `log 10`).
- [scenario1_buffer_overflow.msim](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/cli/scripts/scenario1_buffer_overflow.msim) through [scenario7_shared_misuse.msim](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/cli/scripts/scenario7_shared_misuse.msim): Standalone reproducible scripts for all 7 scenarios.

### 6.2 Unit & Integration Tests (`tests/`)
- **[tests/core.test.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/tests/core.test.js) (17 tests across 9 suites):**
  1. Address splitting (`4096`, `1024`, `256`, boundary values)
  2. All fault types (`OUT_OF_BOUNDS`, `INVALID_PAGE`, `PAGE_FAULT` keeping state `Running`, `PROTECTION_VIOLATION` for W-on-RX and X-on-NX, `PRIVILEGE_VIOLATION`)
  3. Read allowed / Write denied on `R-X`
  4. User denied / Kernel allowed on kernel page
  5. TLB hit/miss, FIFO & LRU eviction, EAT calculation
  6. `PageReplacementSimulator` FIFO (10 faults, 3 hits) and LRU (9 faults, 4 hits) on `[7,0,1,2,0,3,0,4,2,3,0,3,2]` with 3 frames
  7. COW fork (`cloneForCow`, `refCount == 2`, read keeps shared, first write allocates private frame, restores `write=true`, clears `isCow`, decrements old `refCount` to 1)
  8. `terminate()` reclaims all frames back to free
  9. Segmentation mode bounds (`offset < limit`, `offset == limit` traps, `offset > limit` traps), permissions, undefined segment (`INVALID_PAGE`), and comparison note
- **[tests/cli.test.js](file:///Volumes/NEEL_SSD/Projects/memory_protection_sim/tests/cli.test.js) (18 tests across 4 suites):**
  1. `tokenize`, `parseAddress`, `parsePermissions`, `parseAccessType`, `parsePositiveInt`, `levenshteinDistance` & `findClosestCommand`
  2. `stripAnsi`, `padVisible`, `renderConfig`, `renderTrace` (exact box borders & glyphs), `renderStats` (exact bars & metrics)
  3. `Session` + `dispatchCommand`: `create`/`ps`/`pt`/`mem`, TLB miss->hit, SIGSEGV termination & frame reclamation, unknown command `code: 2` + suggestion, COW fork+write, segmentation mode
  4. `createCompleter` for commands, `config set`, and active PIDs

---

## 7. Notes for Refactoring & Rewriting in C

1. **Data Ownership & Bounds:** Replace dynamic JS `Map`/`Set`/arrays with explicit structs and bounded or dynamically resized arrays (e.g., `MAX_FRAMES = 256`, `MAX_TLB_SIZE = 64`, `MAX_VPNS` per process or dynamic page table, `MAX_PROCESSES`, `MAX_LOGS` ring/dynamic buffer, `MAX_SEGMENTS`).
2. **String & Unicode Handling:** `renderTrace` and `renderStats` rely on UTF-8 box drawing (`┌─┬┐│├┼┤└┴┘`), check/cross/info glyphs (`✔`, `✘`, `ℹ`), and block bars (`█`, `░`). In C, `pad_visible()` must count **UTF-8 display columns / codepoints** (not raw `strlen()` bytes) while skipping ANSI `\x1b[...m` sequences so box borders align cleanly.
3. **Preserve Exact Behavioral Quirks Tested by Suite & Scripts:**
   - `create <name> <pages>` uses round-robin `[code, data, heap, stack]` without a guard page, whereas `setup_standard_regions` (used by `scenario run`) places Stack at VPN 5 with VPN 4 as an unmapped guard page.
   - `PAGE_FAULT` does **not** terminate the process; all other MMU/segment faults trigger `SIGSEGV` termination and frame reclamation.
   - Simulated memory faults are reported as CLI `ok: true` (exit code `0` in `--script` and `-c` modes); only unknown/malformed CLI commands return exit code `2`, and missing script files return exit code `3`.
   - Keep core simulation modules cleanly decoupled from CLI I/O/rendering so unit tests can link directly against `core` (e.g. `src/core/` + `src/cli/` + `tests/` with a `Makefile` / `CMakeLists.txt`).
