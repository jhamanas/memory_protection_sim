#include "constants.h"
#include <stdio.h>

bool is_valid_page_size(int page_size) {
    return page_size == 256 || page_size == 1024 || page_size == 4096;
}

bool split_address(long long virtual_address, int page_size, SplitAddressResult *out) {
    if (!out || virtual_address < 0 || !is_valid_page_size(page_size)) {
        return false;
    }

    int bits = 12;
    if (page_size == 256) bits = 8;
    else if (page_size == 1024) bits = 10;

    out->offset = (int)(virtual_address % page_size);
    out->vpn = (int)(virtual_address / page_size);
    out->page_offset_bits = bits;
    return true;
}

void format_hex(long long val, int width, char *buf, size_t buf_size) {
    if (!buf || buf_size == 0) return;
    if (val < 0) {
        snprintf(buf, buf_size, "N/A");
        return;
    }
    if (width < 1) width = 1;
    snprintf(buf, buf_size, "0x%0*llX", width, (unsigned long long)val);
}

void format_permissions(const Permissions *p, char *buf, size_t buf_size) {
    if (!buf || buf_size == 0) return;
    if (!p) {
        snprintf(buf, buf_size, "----");
        return;
    }
    snprintf(buf, buf_size, "%c%c%c %c",
             p->read ? 'R' : '-',
             p->write ? 'W' : '-',
             p->execute ? 'X' : '-',
             p->user ? 'U' : 'K');
}

Permissions default_region_permissions(RegionType region) {
    switch (region) {
        case REGION_CODE:
            return (Permissions){ .read = true, .write = false, .execute = true, .user = true };
        case REGION_DATA:
        case REGION_HEAP:
        case REGION_STACK:
            return (Permissions){ .read = true, .write = true, .execute = false, .user = true };
        case REGION_KERNEL:
            return (Permissions){ .read = true, .write = true, .execute = true, .user = false };
        default:
            return (Permissions){ .read = true, .write = false, .execute = false, .user = true };
    }
}

const char *access_type_str(AccessType type) {
    switch (type) {
        case ACCESS_READ:    return "READ";
        case ACCESS_WRITE:   return "WRITE";
        case ACCESS_EXECUTE: return "EXECUTE";
        default:             return "UNKNOWN";
    }
}

const char *fault_type_str(FaultType type) {
    switch (type) {
        case FAULT_NONE:                 return "NONE";
        case FAULT_OUT_OF_BOUNDS:        return "OUT_OF_BOUNDS";
        case FAULT_INVALID_PAGE:         return "INVALID_PAGE";
        case FAULT_PAGE_FAULT:           return "PAGE_FAULT";
        case FAULT_PROTECTION_VIOLATION: return "PROTECTION_VIOLATION";
        case FAULT_PRIVILEGE_VIOLATION:  return "PRIVILEGE_VIOLATION";
        case FAULT_SEGMENT_LIMIT:        return "SEGMENT_LIMIT";
        case FAULT_MANUAL_TERMINATION:   return "MANUAL_TERMINATION";
        default:                         return "FAULT";
    }
}

const char *process_state_str(ProcessState state) {
    return state == PROC_TERMINATED ? "Terminated" : "Running";
}

const char *region_type_str(RegionType region) {
    switch (region) {
        case REGION_CODE:       return "code";
        case REGION_DATA:       return "data";
        case REGION_HEAP:       return "heap";
        case REGION_STACK:      return "stack";
        case REGION_KERNEL:     return "kernel";
        case REGION_NULL_TRAP:  return "null_trap";
        case REGION_SHARED_RW:  return "shared_rw";
        case REGION_SHARED_RO:  return "shared_ro";
        case REGION_SHARED_IPC: return "shared_ipc";
        default:                return "custom";
    }
}

const char *sim_mode_str(SimMode mode) {
    return mode == MODE_SEGMENTATION ? "SEGMENTATION" : "PAGING";
}

const char *replace_policy_str(ReplacePolicy policy) {
    return policy == POLICY_FIFO ? "FIFO" : "LRU";
}
