#pragma once
#include <stdint.h>

// Matches the Windows BDD94 submission rule. The caller has already
// checked the due tick and read the guest label. Only the main PPU
// thread's completed draw bank may bypass the extra guest delay.
static inline int seven_ready_label(uint64_t thread, uint64_t address, uint64_t value) {
    return thread==1 && address==0x20000800u && value==1;
}
