#include "scenarios.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

static void reset_with_demo(SimSession *sess) {
    sys_reset(sess, NULL, 0);
    sys_init_demo_processes(sess);
}

static void prep_buffer_overflow(SimSession *sess, ScenarioStep *steps, int *count) {
    reset_with_demo(sess);
    steps[0] = (ScenarioStep){
        "Process 1 (WebBrowser) allocates a buffer in its Data segment at virtual address 0x2000.",
        1, 0x2000, ACCESS_WRITE
    };
    steps[1] = (ScenarioStep){
        "Attacker injects an oversized 16KB payload without bounds checking, trying to overflow past Process 1's address space into Process 2's memory (address 0x9000).",
        1, 0x9000, ACCESS_WRITE
    };
    *count = 2;
}

static void prep_write_code(SimSession *sess, ScenarioStep *steps, int *count) {
    reset_with_demo(sess);
    steps[0] = (ScenarioStep){
        "Process 1 executes a valid instruction fetch from its Code segment at address 0x1000 (VPN 1, R-X).",
        1, 0x1000, ACCESS_READ
    };
    steps[1] = (ScenarioStep){
        "Malware attempts to modify the machine code at 0x1000 by issuing a WRITE instruction.",
        1, 0x1000, ACCESS_WRITE
    };
    *count = 2;
}

static void prep_nx_stack(SimSession *sess, ScenarioStep *steps, int *count) {
    reset_with_demo(sess);
    steps[0] = (ScenarioStep){
        "Exploit writes binary shellcode payload onto the stack buffer at address 0x5000 (VPN 5, RW-).",
        1, 0x5000, ACCESS_WRITE
    };
    steps[1] = (ScenarioStep){
        "Exploit overwrites the function return pointer to branch CPU instruction fetch to the stack address 0x5000.",
        1, 0x5000, ACCESS_EXECUTE
    };
    *count = 2;
}

static void prep_read_kernel(SimSession *sess, ScenarioStep *steps, int *count) {
    reset_with_demo(sess);
    Process *proc1 = sys_find_process(sess, 1);
    if (proc1) {
        PageTableEntry kpte = pte_default();
        kpte.frame = 0;
        kpte.valid = true;
        kpte.present = true;
        kpte.read = true;
        kpte.write = true;
        kpte.execute = true;
        kpte.user = false;
        kpte.region = REGION_KERNEL;
        pt_set_entry(&proc1->page_table, 6, &kpte);
    }
    steps[0] = (ScenarioStep){
        "User application attempts to read OS Kernel encryption keys mapped at virtual address 0x6000 (VPN 6, U=0).",
        1, 0x6000, ACCESS_READ
    };
    *count = 1;
}

static void prep_null_dereference(SimSession *sess, ScenarioStep *steps, int *count) {
    reset_with_demo(sess);
    steps[0] = (ScenarioStep){
        "Application calls a function returning a NULL pointer: int *config = NULL; int val = config->id (offset 0x0004).",
        1, 0x0004, ACCESS_READ
    };
    *count = 1;
}

static void prep_stack_overflow(SimSession *sess, ScenarioStep *steps, int *count) {
    reset_with_demo(sess);
    steps[0] = (ScenarioStep){
        "Application pushes local variables onto its allocated stack page at address 0x5FF0 (VPN 5, Stack).",
        1, 0x5FF0, ACCESS_WRITE
    };
    steps[1] = (ScenarioStep){
        "Infinite recursion exhausts the stack page; CPU attempts to push the next stack frame into the unmapped Guard Page at 0x4FF0 (VPN 4).",
        1, 0x4FF0, ACCESS_WRITE
    };
    *count = 2;
}

static void prep_shared_misuse(SimSession *sess, ScenarioStep *steps, int *count) {
    reset_with_demo(sess);
    Process *proc1 = sys_find_process(sess, 1);
    Process *proc2 = sys_find_process(sess, 2);

    const int shared_frame = 10;
    pm_allocate_specific_frame(&sess->pm, shared_frame, 1, 4, false, "Shared IPC Buffer");
    pm_share_frame(&sess->pm, shared_frame, 2);

    if (proc1) {
        PageTableEntry p1 = pte_default();
        p1.frame = shared_frame;
        p1.valid = true;
        p1.present = true;
        p1.read = true;
        p1.write = true;
        p1.execute = false;
        p1.user = true;
        p1.is_shared = true;
        p1.region = REGION_SHARED_RW;
        pt_set_entry(&proc1->page_table, 4, &p1);
    }
    if (proc2) {
        PageTableEntry p2 = pte_default();
        p2.frame = shared_frame;
        p2.valid = true;
        p2.present = true;
        p2.read = true;
        p2.write = false;
        p2.execute = false;
        p2.user = true;
        p2.is_shared = true;
        p2.region = REGION_SHARED_RO;
        pt_set_entry(&proc2->page_table, 4, &p2);
    }

    steps[0] = (ScenarioStep){
        "Process 1 (Producer, RW-) writes data into shared memory at address 0x4000 (Frame 10).",
        1, 0x4000, ACCESS_WRITE
    };
    steps[1] = (ScenarioStep){
        "Process 2 (Consumer, Read-Only) reads the data from shared memory at address 0x4000 (Frame 10).",
        2, 0x4000, ACCESS_READ
    };
    steps[2] = (ScenarioStep){
        "Process 2 attempts an illegal WRITE to the shared buffer at address 0x4000 (Violating its R-only permission).",
        2, 0x4000, ACCESS_WRITE
    };
    *count = 3;
}

static const ScenarioDef SCENARIOS[SCENARIO_COUNT] = {
    {
        "buffer_overflow",
        "1. Buffer Overflow into Another Process",
        "Process Isolation",
        "Process A attempts to write past its buffer into memory owned by Process B.",
        "Virtual Address Space Isolation & Hardware Bounds Checking",
        "In physical memory, Process A and B reside in adjacent RAM frames. However, Process A only possesses virtual addresses mapped in its own Page Table. An overflowed pointer in Process A cannot address Process B because Process A's page table has no mapping for Process B's physical frames. The MMU immediately traps the out-of-bounds access with SIGSEGV.",
        prep_buffer_overflow
    },
    {
        "write_code",
        "2. Write to Code Segment (Self-Modifying Code / Text Overwrite)",
        "W^X Protection",
        "A rogue thread attempts to overwrite machine instructions in the Text segment (R-X).",
        "Code Integrity & Read-Only Text Pages",
        "Compiled program code is loaded into pages flagged as Read-Execute (R-X). When malware tries to patch instructions in memory (e.g. flipping an authorization check), the MMU checks the W permission bit. Seeing W=0, the MMU asserts a PROTECTION_VIOLATION trap and the OS terminates the process with SIGSEGV.",
        prep_write_code
    },
    {
        "nx_stack",
        "3. Execute from Stack/Data (NX Bit / DEP)",
        "Exploit Mitigation",
        "An attacker injects shellcode onto the stack and attempts to execute it.",
        "No-Execute (NX / XD) Bit & Data Execution Prevention (DEP)",
        "The NX (No-Execute) hardware bit prevents instructions from executing out of writable data segments (like the Stack or Heap). When shellcode branches to the stack (0x5000), the MMU flags a PROTECTION_VIOLATION because the execute bit is 0. Toggling NX off simulates legacy architectures where stack shellcode was executable.",
        prep_nx_stack
    },
    {
        "read_kernel",
        "4. User Reads Kernel Memory (Meltdown / Privilege Violation)",
        "Ring 0 vs Ring 3",
        "A user-mode process attempts to read confidential OS supervisor data.",
        "CPU Privilege Rings & User/Supervisor (U/S) Bit",
        "Operating systems map kernel structures into high memory or low frames with the User/Supervisor bit set to Supervisor (U=0). When user code (Ring 3) attempts to dereference a kernel page, the hardware MMU checks CPU privilege level. Because the process is in user mode, the MMU triggers a PRIVILEGE_VIOLATION exception, stopping the read before data reaches registers.",
        prep_read_kernel
    },
    {
        "null_dereference",
        "5. Null Pointer Dereference",
        "Fault Trapping",
        "Software dereferences a NULL pointer (address 0x0000).",
        "Unmapped Virtual Page 0 & Immediate Exception Trapping",
        "Modern operating systems deliberately leave the first virtual page (0x0000 - 0x0FFF) completely unmapped (valid = 0). When a program attempts to read or write *ptr where ptr == NULL (or offset from null), the MMU detects valid=0 and raises an INVALID_PAGE fault. This instantly catches null pointer bugs instead of silently reading or corrupting low memory.",
        prep_null_dereference
    },
    {
        "stack_overflow",
        "6. Stack Overflow (Guard Page Breach)",
        "Memory Boundaries",
        "Uncontrolled recursion forces the stack to grow past its allocated boundary into the guard page.",
        "Stack Guard Pages & Out-of-Bounds Detection",
        "The stack grows downwards in memory. The OS leaves an unmapped Guard Page immediately below the stack. If infinite recursion (e.g. recursive factorial with no base case) pushes stack frames beyond the allocated stack page (VPN 5) into the unallocated guard page (VPN 4), the MMU triggers an INVALID_PAGE / OUT_OF_BOUNDS exception before the stack can corrupt heap data.",
        prep_stack_overflow
    },
    {
        "shared_misuse",
        "7. Shared Page Misuse (Violating Read-Only Sharing)",
        "Inter-Process Sharing",
        "A read-only consumer of a shared memory region attempts to write to the shared frame.",
        "Independent Per-Process Page Table Permissions on Shared Frames",
        "Physical memory allows two processes to map the exact same physical frame. However, each process has its OWN Page Table Entry! Process 1 can have Read-Write (RW-) permissions while Process 2 has Read-Only (R--). When Process 2 attempts to write to the shared memory, its private PTE blocks the write with PROTECTION_VIOLATION, safeguarding Process 1's shared data.",
        prep_shared_misuse
    }
};

const ScenarioDef *scenarios_all(int *out_count) {
    if (out_count) *out_count = SCENARIO_COUNT;
    return SCENARIOS;
}

static bool contains_ci(const char *haystack, const char *needle) {
    if (!haystack || !needle || !*needle) return false;
    size_t nlen = strlen(needle);
    for (const char *h = haystack; *h; h++) {
        size_t i = 0;
        while (i < nlen && h[i] && tolower((unsigned char)h[i]) == tolower((unsigned char)needle[i])) {
            i++;
        }
        if (i == nlen) return true;
    }
    return false;
}

static bool equals_ci(const char *a, const char *b) {
    if (!a || !b) return false;
    while (*a && *b) {
        if (tolower((unsigned char)*a) != tolower((unsigned char)*b)) return false;
        a++;
        b++;
    }
    return *a == *b;
}

const ScenarioDef *scenario_find(const char *selector) {
    if (!selector || selector[0] == '\0') return NULL;
    char *end = NULL;
    long num = strtol(selector, &end, 10);
    if (*end == '\0' && num >= 1 && num <= SCENARIO_COUNT) {
        return &SCENARIOS[num - 1];
    }
    for (int i = 0; i < SCENARIO_COUNT; i++) {
        if (equals_ci(SCENARIOS[i].id, selector) || contains_ci(SCENARIOS[i].title, selector)) {
            return &SCENARIOS[i];
        }
    }
    return NULL;
}
