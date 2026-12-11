#ifndef SYSCALLS_H
#define SYSCALLS_H

#include "constants.h"
#include "fault_handler.h"
#include "mmu.h"
#include "physical_memory.h"
#include "process.h"
#include "replacement.h"
#include "segmentation.h"
#include "tlb.h"

typedef struct {
    int frames;
    int page_size;
    SimMode mode;
    bool tlb;
    int tlb_size;
    ReplacePolicy tlb_policy;
    int tlb_time;
    int mem_time;
    ReplacePolicy replace;
    bool nx;
    bool color;
    bool json;
    bool quiet;
} SimConfig;

typedef struct {
    SimConfig config;
    PhysicalMemory pm;
    TLB tlb;
    MMU mmu;
    FaultHandler fh;
    FrameReplacementManager frm;
    Process processes[MAX_PROCS];
    int process_count;
    int next_pid;
    bool hardware_initialized;
    char history[MAX_HISTORY][256];
    int history_count;
} SimSession;

SimConfig sys_default_config(void);
void sys_session_init(SimSession *sess, const SimConfig *initial_cfg);
void sys_session_destroy(SimSession *sess);
void sys_init_hardware(SimSession *sess);
void sys_init_demo_processes(SimSession *sess);
void sys_reset(SimSession *sess, char *out_msg, size_t msg_sz);

Process *sys_find_process(SimSession *sess, int pid);
const Process *sys_find_process_const(const SimSession *sess, int pid);
bool sys_has_user_processes(const SimSession *sess);

/* OS Configuration & Hardware Syscalls */
bool sys_config_set(SimSession *sess, const char *key, const char *value, char *out_msg, size_t msg_sz);
void sys_tlb_flush(SimSession *sess);

/* Process & Memory Management Syscalls */
bool sys_create_process(SimSession *sess, const char *name, int page_count, int *out_pid, char *out_err, size_t err_sz);
bool sys_kill(
    SimSession *sess,
    int pid,
    int *out_freed,
    int max_freed,
    int *out_freed_count,
    char *out_name,
    size_t name_sz,
    char *out_err,
    size_t err_sz
);
bool sys_fork(
    SimSession *sess,
    int parent_pid,
    int *out_child_pid,
    char *out_child_name,
    size_t name_sz,
    char *out_err,
    size_t err_sz
);
bool sys_mprotect(SimSession *sess, int pid, int vpn, const Permissions *perms, char *out_msg, size_t msg_sz);
bool sys_shm_map(
    SimSession *sess,
    int pid_a,
    int page_a,
    int pid_b,
    int page_b,
    const Permissions *perms_b,
    char *out_msg,
    size_t msg_sz
);

/* CPU Memory Access & Page Fault / SIGSEGV Trap Syscall */
bool sys_access(
    SimSession *sess,
    int pid,
    long long virtual_address,
    AccessType access_type,
    TranslationResult *out_res,
    AccessLogEntry *out_log,
    char *out_err,
    size_t err_sz
);

/* Audit & Telemetry Export */
bool sys_export_log_csv(const SimSession *sess, const char *file_path, int *out_count, char *out_err, size_t err_sz);
bool sys_export_stats_json(const SimSession *sess, const char *file_path, char *out_err, size_t err_sz);

#endif /* SYSCALLS_H */
