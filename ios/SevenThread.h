#pragma once
#include <stdint.h>

// Entry is the guest function descriptor, not the translated host address.
// Initialize Thread (OPD 004BCAB8 -> 0003810C) calls 003636C0 on some courses.
// Its 0xBCC0-byte frame alone exceeds the requested 0x4000, leaping over
// the thread's own guard. Reserve headroom before allocating the guarded
// VM stack so the SP, reported bounds and next thread all see the same size.
static inline uint32_t seven_guest_stack_size(uint64_t entry, uint32_t requested) {
    return entry == 0x004BCAB8u && requested < 0x20000u ? 0x20000u : requested;
}
