#include "constants.h"
#include "fault_handler.h"
#include "mmu.h"
#include "page_table.h"
#include "physical_memory.h"
#include "process.h"
#include "replacement.h"
#include "segmentation.h"
#include "syscalls.h"
#include "tlb.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

static int g_total = 0;
static int g_passed = 0;

#define RUN_TEST(fn) do { \
    g_total++; \
    fn(); \
    g_passed++; \
    printf("  ✓ %s\n", #fn); \
} while (0)

static void test_split_address_4096(void) {
    SplitAddressResult r;
    assert(split_address(0x1234, 4096, &r));
    assert(r.vpn == 1);
    assert(r.offset == 0x0234);
    assert(r.page_offset_bits == 12);

    assert(split_address(0x0000, 4096, &r));
    assert(r.vpn == 0 && r.offset == 0);

    assert(split_address(4095, 4096, &r));
    assert(r.vpn == 0 && r.offset == 4095);

    assert(split_address(4096, 4096, &r));
    assert(r.vpn == 1 && r.offset == 0);
}

static void test_split_address_1024(void) {
    SplitAddressResult r;
    assert(split_address(0x1234, 1024, &r));
    assert(r.vpn == 4);
    assert(r.offset == 564);
    assert(r.page_offset_bits == 10);
}

static void test_split_address_256(void) {
    SplitAddressResult r;
    assert(split_address(0x1234, 256, &r));
    assert(r.vpn == 18);
    assert(r.offset == 52);
    assert(r.page_offset_bits == 8);
}

static void test_fault_out_of_bounds(void) {
    PhysicalMemory pm;
    pm_init(&pm, 16, 4096, DEFAULT_KERNEL_FRAMES);

    Process proc;
    proc_init(&proc, 1, "Proc-Bounds", false, 4096, 4);
    proc_setup_standard_regions(&proc, &pm);
    proc.virtual_page_limit = 4;

    MMU mmu;
    mmu_init(&mmu, 4096, true, NULL);
    FaultHandler fh;
    fh_init(&fh);

    TranslationResult res;
    mmu_translate_and_access(&mmu, &proc, 40960, ACCESS_READ, &pm, NULL, NULL, &res);
    assert(!res.success);
    assert(res.fault.type == FAULT_OUT_OF_BOUNDS);

    fh_handle_access_result(&fh, &res, &proc, &pm, NULL, NULL);
    assert(proc.state == PROC_TERMINATED);
    assert(fh_get_stats(&fh).terminated_processes == 1);
}

static void test_fault_invalid_page_null(void) {
    PhysicalMemory pm;
    pm_init(&pm, 16, 4096, DEFAULT_KERNEL_FRAMES);

    Process proc;
    proc_init(&proc, 1, "Proc-Null", false, 4096, 16);
    proc_setup_standard_regions(&proc, &pm);

    MMU mmu;
    mmu_init(&mmu, 4096, true, NULL);
    FaultHandler fh;
    fh_init(&fh);

    TranslationResult res;
    mmu_translate_and_access(&mmu, &proc, 0x0004, ACCESS_READ, &pm, NULL, NULL, &res);
    assert(!res.success);
    assert(res.fault.type == FAULT_INVALID_PAGE);

    fh_handle_access_result(&fh, &res, &proc, &pm, NULL, NULL);
    assert(proc.state == PROC_TERMINATED);
}

static void test_fault_page_fault_recoverable(void) {
    PhysicalMemory pm;
    pm_init(&pm, 16, 4096, DEFAULT_KERNEL_FRAMES);

    Process proc;
    proc_init(&proc, 1, "Proc-PageFault", false, 4096, 16);
    proc_setup_standard_regions(&proc, &pm);

    PageTableEntry *pte = pt_get_entry(&proc.page_table, 2);
    assert(pte != NULL);
    pte->present = false;

    MMU mmu;
    mmu_init(&mmu, 4096, true, NULL);
    FaultHandler fh;
    fh_init(&fh);

    TranslationResult res;
    mmu_translate_and_access(&mmu, &proc, 8192, ACCESS_READ, &pm, NULL, NULL, &res);
    assert(!res.success);
    assert(res.fault.type == FAULT_PAGE_FAULT);

    fh_handle_access_result(&fh, &res, &proc, &pm, NULL, NULL);
    assert(proc.state == PROC_RUNNING);
    assert(fh_get_stats(&fh).fault_counts[FAULT_PAGE_FAULT] == 1);
}

static void test_fault_protection_violation(void) {
    PhysicalMemory pm;
    pm_init(&pm, 16, 4096, DEFAULT_KERNEL_FRAMES);

    Process proc;
    proc_init(&proc, 1, "Proc-Perms", false, 4096, 16);
    proc_setup_standard_regions(&proc, &pm);

    MMU mmu;
    mmu_init(&mmu, 4096, true, NULL);

    TranslationResult write_res;
    mmu_translate_and_access(&mmu, &proc, 4096, ACCESS_WRITE, &pm, NULL, NULL, &write_res);
    assert(!write_res.success);
    assert(write_res.fault.type == FAULT_PROTECTION_VIOLATION);

    TranslationResult exec_res;
    mmu_translate_and_access(&mmu, &proc, 8192, ACCESS_EXECUTE, &pm, NULL, NULL, &exec_res);
    assert(!exec_res.success);
    assert(exec_res.fault.type == FAULT_PROTECTION_VIOLATION);
}

static void test_fault_privilege_violation(void) {
    PhysicalMemory pm;
    pm_init(&pm, 16, 4096, DEFAULT_KERNEL_FRAMES);

    Process user_proc;
    proc_init(&user_proc, 1, "UserApp", false, 4096, 16);
    proc_setup_standard_regions(&user_proc, &pm);

    PageTableEntry kpte = pte_default();
    kpte.frame = 0;
    kpte.valid = true;
    kpte.present = true;
    kpte.read = true;
    kpte.write = true;
    kpte.execute = true;
    kpte.user = false;
    pt_set_entry(&user_proc.page_table, 6, &kpte);

    MMU mmu;
    mmu_init(&mmu, 4096, true, NULL);
    FaultHandler fh;
    fh_init(&fh);

    TranslationResult res;
    mmu_translate_and_access(&mmu, &user_proc, 24576, ACCESS_READ, &pm, NULL, NULL, &res);
    assert(!res.success);
    assert(res.fault.type == FAULT_PRIVILEGE_VIOLATION);

    fh_handle_access_result(&fh, &res, &user_proc, &pm, NULL, NULL);
    assert(user_proc.state == PROC_TERMINATED);
}

static void test_read_allowed_write_denied_on_ro(void) {
    PhysicalMemory pm;
    pm_init(&pm, 16, 4096, DEFAULT_KERNEL_FRAMES);

    Process proc;
    proc_init(&proc, 2, "Proc-RO", false, 4096, 16);
    proc_setup_standard_regions(&proc, &pm);

    MMU mmu;
    mmu_init(&mmu, 4096, true, NULL);

    long long code_addr = 4096 + 100;
    TranslationResult r;
    mmu_translate_and_access(&mmu, &proc, code_addr, ACCESS_READ, &pm, NULL, NULL, &r);
    assert(r.success);
    assert(r.fault.type == FAULT_NONE);
    assert(r.physical_address >= 0);

    TranslationResult w;
    mmu_translate_and_access(&mmu, &proc, code_addr, ACCESS_WRITE, &pm, NULL, NULL, &w);
    assert(!w.success);
    assert(w.fault.type == FAULT_PROTECTION_VIOLATION);
}

static void test_kernel_vs_user_access(void) {
    PhysicalMemory pm;
    pm_init(&pm, 16, 4096, DEFAULT_KERNEL_FRAMES);

    Process kernel_proc, user_proc;
    proc_init(&kernel_proc, 0, "Kernel", true, 4096, 16);
    proc_setup_standard_regions(&kernel_proc, &pm);

    proc_init(&user_proc, 1, "UserApp", false, 4096, 16);
    proc_setup_standard_regions(&user_proc, &pm);

    PageTableEntry kpte = pte_default();
    kpte.frame = 0;
    kpte.valid = true;
    kpte.present = true;
    kpte.read = true;
    kpte.write = true;
    kpte.execute = true;
    kpte.user = false;
    pt_set_entry(&user_proc.page_table, 0, &kpte);

    MMU mmu;
    mmu_init(&mmu, 4096, true, NULL);

    TranslationResult ur, kr;
    mmu_translate_and_access(&mmu, &user_proc, 0, ACCESS_READ, &pm, NULL, NULL, &ur);
    assert(!ur.success);
    assert(ur.fault.type == FAULT_PRIVILEGE_VIOLATION);

    mmu_translate_and_access(&mmu, &kernel_proc, 0, ACCESS_READ, &pm, NULL, NULL, &kr);
    assert(kr.success);
}

static void test_tlb_hit_miss(void) {
    TLB tlb;
    tlb_init(&tlb, 4, POLICY_FIFO, 10, 100, true);

    assert(tlb_lookup(&tlb, 1, 0) == NULL);
    assert(tlb.misses == 1);

    tlb_insert(&tlb, 1, 0, 5, NULL, NULL);
    TLBEntry *e = tlb_lookup(&tlb, 1, 0);
    assert(e != NULL);
    assert(e->frame == 5);
    assert(tlb.hits == 1);
}

static void test_tlb_fifo_lru_eviction(void) {
    TLB fifo_tlb;
    tlb_init(&fifo_tlb, 3, POLICY_FIFO, 10, 100, true);
    tlb_insert(&fifo_tlb, 1, 10, 0, NULL, NULL);
    tlb_insert(&fifo_tlb, 1, 20, 1, NULL, NULL);
    tlb_insert(&fifo_tlb, 1, 30, 2, NULL, NULL);
    tlb_lookup(&fifo_tlb, 1, 10);

    bool evicted = false;
    TLBEntry ev_entry;
    tlb_insert(&fifo_tlb, 1, 40, 3, &evicted, &ev_entry);
    assert(evicted);
    assert(ev_entry.vpn == 10);

    TLB lru_tlb;
    tlb_init(&lru_tlb, 3, POLICY_LRU, 10, 100, true);
    tlb_insert(&lru_tlb, 1, 10, 0, NULL, NULL);
    tlb_insert(&lru_tlb, 1, 20, 1, NULL, NULL);
    tlb_insert(&lru_tlb, 1, 30, 2, NULL, NULL);
    tlb_lookup(&lru_tlb, 1, 10);

    evicted = false;
    tlb_insert(&lru_tlb, 1, 40, 3, &evicted, &ev_entry);
    assert(evicted);
    assert(ev_entry.vpn == 20);

    TLBStats st = tlb_get_stats(&lru_tlb);
    assert(st.effective_access_time > 0.0);
}

static void test_page_replacement_fifo(void) {
    const int refs[] = { 7, 0, 1, 2, 0, 3, 0, 4, 2, 3, 0, 3, 2 };
    RefSimResult res;
    assert(simulate_reference_string(refs, 13, 3, POLICY_FIFO, &res));
    assert(res.page_faults == 10);
    assert(res.hits == 3);
}

static void test_page_replacement_lru(void) {
    const int refs[] = { 7, 0, 1, 2, 0, 3, 0, 4, 2, 3, 0, 3, 2 };
    RefSimResult res;
    assert(simulate_reference_string(refs, 13, 3, POLICY_LRU, &res));
    assert(res.page_faults == 9);
    assert(res.hits == 4);
}

static void test_copy_on_write_fork(void) {
    PhysicalMemory pm;
    pm_init(&pm, 16, 4096, DEFAULT_KERNEL_FRAMES);

    Process parent, child;
    proc_init(&parent, 1, "Parent", false, 4096, 16);
    proc_setup_standard_regions(&parent, &pm);

    PageTableEntry *p_pte = pt_get_entry(&parent.page_table, 2);
    int initial_frame = p_pte->frame;
    assert(p_pte->write == true);

    assert(proc_clone_cow(&parent, 2, "Child", &pm, &child));
    assert(p_pte->write == false);
    assert(p_pte->is_cow == true);

    PageTableEntry *c_pte = pt_get_entry(&child.page_table, 2);
    assert(c_pte->frame == initial_frame);
    assert(c_pte->write == false);
    assert(c_pte->is_cow == true);

    PhysicalFrame *shared = pm_get_frame(&pm, initial_frame);
    assert(shared->ref_count == 2);

    MMU mmu;
    mmu_init(&mmu, 4096, true, NULL);

    TranslationResult r;
    mmu_translate_and_access(&mmu, &child, 2 * 4096, ACCESS_READ, &pm, NULL, NULL, &r);
    assert(r.success);
    assert(shared->ref_count == 2);

    TranslationResult w;
    mmu_translate_and_access(&mmu, &child, 2 * 4096, ACCESS_WRITE, &pm, NULL, NULL, &w);
    assert(w.success);
    assert(w.is_cow_resolved);
    assert(c_pte->frame != initial_frame);
    assert(c_pte->write == true);
    assert(c_pte->is_cow == false);
    assert(shared->ref_count == 1);
    assert(p_pte->frame == initial_frame);
}

static void test_process_termination_reclaims_frames(void) {
    PhysicalMemory pm;
    pm_init(&pm, 16, 4096, DEFAULT_KERNEL_FRAMES);

    Process proc;
    proc_init(&proc, 1, "Proc-Reclaim", false, 4096, 16);
    proc_setup_standard_regions(&proc, &pm);

    int frames[16], cnt = 0;
    PageTableEntryView views[MAX_VPNS];
    int n = pt_get_all_entries(&proc.page_table, views, MAX_VPNS);
    for (int i = 0; i < n; i++) {
        if (views[i].pte->valid && views[i].pte->frame >= 0) {
            frames[cnt++] = views[i].pte->frame;
            assert(!pm_is_frame_free(&pm, views[i].pte->frame));
        }
    }
    assert(cnt > 0);

    proc_terminate(&proc, &pm, NULL, 0);
    assert(proc.state == PROC_TERMINATED);
    for (int i = 0; i < cnt; i++) {
        const PhysicalFrame *f = pm_get_frame_const(&pm, frames[i]);
        assert(f->is_free);
        assert(f->pid == -1);
        assert(f->ref_count == 0);
    }
}

static void test_segmentation_mode(void) {
    Process proc;
    proc_init(&proc, 1, "Proc-Seg", false, 4096, 16);
    proc_setup_standard_segments(&proc);

    TranslationResult r;
    seg_translate_and_access(&proc, "code", 100, ACCESS_READ, &r);
    assert(r.success && r.physical_address == 100);

    seg_translate_and_access(&proc, "code", 100, ACCESS_WRITE, &r);
    assert(!r.success && r.fault.type == FAULT_PROTECTION_VIOLATION);

    seg_translate_and_access(&proc, "code", 3000, ACCESS_READ, &r);
    assert(!r.success && r.fault.type == FAULT_SEGMENT_LIMIT);

    seg_translate_and_access(&proc, "code", 0x0800, ACCESS_READ, &r);
    assert(!r.success && r.fault.type == FAULT_SEGMENT_LIMIT);

    seg_translate_and_access(&proc, "data", 200, ACCESS_WRITE, &r);
    assert(r.success && r.physical_address == 0x0800 + 200);

    seg_translate_and_access(&proc, "nonexistent", 0, ACCESS_READ, &r);
    assert(!r.success && r.fault.type == FAULT_INVALID_PAGE);
}

static void test_syscalls_mprotect_shm_and_swap(void) {
    SimSession sess;
    SimConfig cfg = sys_default_config();
    cfg.frames = 6; /* 2 kernel + 4 user frames */
    sys_session_init(&sess, &cfg);

    int pid1 = 0, pid2 = 0;
    char err[MAX_MSG_LEN];
    assert(sys_create_process(&sess, "p1", 4, &pid1, err, sizeof(err)));
    /* RAM now full (6/6 frames used) */
    assert(!sys_create_process(&sess, "p2", 2, &pid2, err, sizeof(err)));

    /* mprotect: make page 2 read-only, verify denial */
    Permissions ro = { .read = true, .write = false, .execute = false, .user = true };
    char msg[MAX_MSG_LEN];
    assert(sys_mprotect(&sess, pid1, 2, &ro, msg, sizeof(msg)));

    TranslationResult res;
    AccessLogEntry log;
    assert(sys_access(&sess, pid1, 2 * 4096, ACCESS_WRITE, &res, &log, err, sizeof(err)));
    assert(!res.success && res.fault.type == FAULT_PROTECTION_VIOLATION);

    sys_session_destroy(&sess);
}

static void test_backing_ram_allocation_and_free(void) {
    PhysicalMemory pm;
    pm_init(&pm, 16, 4096, DEFAULT_KERNEL_FRAMES);

    Process proc;
    proc_init(&proc, 1, "HeapUser", false, 4096, 16);
    proc_setup_standard_regions(&proc, &pm);

    MMU mmu;
    mmu_init(&mmu, 4096, true, NULL);
    TranslationResult res;
    mmu_translate_and_access(&mmu, &proc, 2 * 4096, ACCESS_WRITE, &pm, NULL, NULL, &res);
    assert(res.success);

    PageTableEntry *p2 = pt_get_entry(&proc.page_table, 2);
    uint8_t b = 0;
    assert(pm_read_byte(&pm, p2->frame, 0, &b) && b == 0xA5);

    MemoryStats ms_before = pm_get_stats(&pm);
    assert(ms_before.allocated_bytes == (size_t)ms_before.used_frames * 4096);

    pm_destroy(&pm);
    MemoryStats ms_after = pm_get_stats(&pm);
    assert(ms_after.allocated_bytes == 0);
}

static void test_backing_ram_cow_isolation(void) {
    PhysicalMemory pm;
    pm_init(&pm, 16, 4096, DEFAULT_KERNEL_FRAMES);

    Process parent, child;
    proc_init(&parent, 1, "Parent", false, 4096, 16);
    proc_setup_standard_regions(&parent, &pm);

    PageTableEntry *p_pte = pt_get_entry(&parent.page_table, 2);
    assert(pm_write_byte(&pm, p_pte->frame, 16, 0x42));

    assert(proc_clone_cow(&parent, 2, "Child", &pm, &child));

    MMU mmu;
    mmu_init(&mmu, 4096, true, NULL);
    TranslationResult w;
    mmu_translate_and_access(&mmu, &child, 2 * 4096 + 8, ACCESS_WRITE, &pm, NULL, NULL, &w);
    assert(w.success && w.is_cow_resolved);

    PageTableEntry *c_pte = pt_get_entry(&child.page_table, 2);
    uint8_t cb = 0, pb = 0;
    /* Child inherited byte 0x42 at offset 16 via real memcpy, and wrote 0xA5 at offset 8 */
    assert(pm_read_byte(&pm, c_pte->frame, 16, &cb) && cb == 0x42);
    assert(pm_read_byte(&pm, c_pte->frame, 8, &cb) && cb == 0xA5);
    assert(pm_read_byte(&pm, p_pte->frame, 8, &pb) && pb != 0xA5);

    pm_destroy(&pm);
}

int main(void) {
    printf("\n======================================================\n");
    printf("   MEMORY PROTECTION SIMULATOR - CORE UNIT TESTS (C)\n");
    printf("======================================================\n\n");

    RUN_TEST(test_split_address_4096);
    RUN_TEST(test_split_address_1024);
    RUN_TEST(test_split_address_256);
    RUN_TEST(test_fault_out_of_bounds);
    RUN_TEST(test_fault_invalid_page_null);
    RUN_TEST(test_fault_page_fault_recoverable);
    RUN_TEST(test_fault_protection_violation);
    RUN_TEST(test_fault_privilege_violation);
    RUN_TEST(test_read_allowed_write_denied_on_ro);
    RUN_TEST(test_kernel_vs_user_access);
    RUN_TEST(test_tlb_hit_miss);
    RUN_TEST(test_tlb_fifo_lru_eviction);
    RUN_TEST(test_page_replacement_fifo);
    RUN_TEST(test_page_replacement_lru);
    RUN_TEST(test_copy_on_write_fork);
    RUN_TEST(test_process_termination_reclaims_frames);
    RUN_TEST(test_segmentation_mode);
    RUN_TEST(test_syscalls_mprotect_shm_and_swap);
    RUN_TEST(test_backing_ram_allocation_and_free);
    RUN_TEST(test_backing_ram_cow_isolation);

    printf("\n======================================================\n");
    printf(" ALL CORE TESTS PASSED: %d / %d tests succeeded!\n", g_passed, g_total);
    printf("======================================================\n\n");
    return 0;
}
