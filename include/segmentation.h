#ifndef SEGMENTATION_H
#define SEGMENTATION_H

#include "constants.h"
#include "mmu.h"
#include "process.h"

void seg_translate_and_access(
    const Process *proc,
    const char *segment_name,
    int offset,
    AccessType access_type,
    TranslationResult *out
);

#endif /* SEGMENTATION_H */
