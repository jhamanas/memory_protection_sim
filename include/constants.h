#ifndef CONSTANTS_H
#define CONSTANTS_H

#include <stdbool.h>
#include <stddef.h>

/* Supported page sizes and default hardware parameters */
#define DEFAULT_PAGE_SIZE        4096
#define DEFAULT_FRAME_COUNT      16
#define DEFAULT_KERNEL_FRAMES    2
#define DEFAULT_TLB_SIZE         4
#define DEFAULT_TLB_ACCESS_TIME  10
#define DEFAULT_MEMORY_ACCESS_TIME 100

/* Static capacity bounds for clean, leak-free C storage */
#define MIN_FRAMES               4
#define MAX_FRAMES               256
#define MIN_TLB_SIZE             1
#define MAX_TLB_SIZE             64
#define MAX_CREATE_PAGES         128
#define MAX_VPNS                 136
#define MAX_PROCS                128
#define MAX_SEGMENTS             8
#define MAX_REGIONS              16
#define MAX_STEPS                16
#define MAX_LOGS                 512
#define MAX_HISTORY              256
#define MAX_NAME_LEN             64
#define MAX_DATA_LEN             96
#define MAX_MSG_LEN              256

typedef enum {
    ACCESS_READ = 0,
    ACCESS_WRITE,
    ACCESS_EXECUTE
} AccessType;

typedef enum {
    FAULT_NONE = 0,
    FAULT_OUT_OF_BOUNDS,
    FAULT_INVALID_PAGE,
    FAULT_PAGE_FAULT,
    FAULT_PROTECTION_VIOLATION,
    FAULT_PRIVILEGE_VIOLATION,
    FAULT_SEGMENT_LIMIT,
    FAULT_MANUAL_TERMINATION
} FaultType;

typedef enum {
    PROC_RUNNING = 0,
    PROC_TERMINATED
} ProcessState;

typedef enum {
    REGION_CODE = 0,
    REGION_DATA,
    REGION_HEAP,
    REGION_STACK,
    REGION_KERNEL,
    REGION_NULL_TRAP,
    REGION_SHARED_RW,
    REGION_SHARED_RO,
    REGION_SHARED_IPC,
    REGION_CUSTOM
} RegionType;

typedef enum {
    MODE_PAGING = 0,
    MODE_SEGMENTATION
} SimMode;

typedef enum {
    POLICY_FIFO = 0,
    POLICY_LRU
} ReplacePolicy;

typedef struct {
    bool read;
    bool write;
    bool execute;
    bool user; /* true = user accessible, false = kernel supervisor only */
} Permissions;

typedef struct {
    int vpn;
    int offset;
    int page_offset_bits;
} SplitAddressResult;

bool is_valid_page_size(int page_size);
bool split_address(long long virtual_address, int page_size, SplitAddressResult *out);
void format_hex(long long val, int width, char *buf, size_t buf_size);
void format_permissions(const Permissions *p, char *buf, size_t buf_size);
Permissions default_region_permissions(RegionType region);

const char *access_type_str(AccessType type);
const char *fault_type_str(FaultType type);
const char *process_state_str(ProcessState state);
const char *region_type_str(RegionType region);
const char *sim_mode_str(SimMode mode);
const char *replace_policy_str(ReplacePolicy policy);

#endif /* CONSTANTS_H */
