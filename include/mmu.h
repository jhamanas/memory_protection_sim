#ifndef MMU_H
#define MMU_H

#include "constants.h"
#include "process.h"
#include "physical_memory.h"
#include "tlb.h"

typedef enum {
    STEP_PASS = 0,
    STEP_FAIL,
    STEP_INFO
} StepResultKind;

typedef struct {
    int step;
    char name[32];
    char description[256];
    StepResultKind result;

    /* Structured metadata used by trace renderer */
    int vpn;
    int offset;
    int limit;
    int frame;
    int page_size;
    int base;
    long long physical_address;
    bool has_frame;
    bool user_bit;
    bool dirty;
    bool referenced;
    char permissions[16];
    int new_frame;
    int old_frame;
} TranslationStep;

typedef struct {
    FaultType type;
    char message[MAX_MSG_LEN];
    int pid;
    long long virtual_address;
    AccessType access_type;
} FaultInfo;

typedef struct {
    bool success;
    int pid;
    long long virtual_address;
    long long physical_address; /* -1 if translation failed */
    int vpn;                    /* -1 if unsplit */
    int offset;                 /* -1 if unsplit */
    int frame;                  /* -1 if none */
    int page_size;
    AccessType access_type;
    bool tlb_hit;
    bool is_cow_resolved;
    char segment_name[32];      /* Non-empty only in segmentation mode */
    FaultInfo fault;
    TranslationStep steps[MAX_STEPS];
    int step_count;
} TranslationResult;

typedef bool (*PageFaultHandlerFn)(Process *proc, int vpn, PageTableEntry *pte, void *user_ctx);

typedef struct {
    int page_size;
    bool nx_enabled;
    TLB *tlb;
} MMU;

void mmu_init(MMU *mmu, int page_size, bool nx_enabled, TLB *tlb);
void mmu_translate_and_access(
    MMU *mmu,
    Process *proc,
    long long virtual_address,
    AccessType access_type,
    PhysicalMemory *pm,
    PageFaultHandlerFn pf_handler,
    void *pf_ctx,
    TranslationResult *out
);

#endif /* MMU_H */
