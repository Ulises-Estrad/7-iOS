#pragma once
#include <stdint.h>
#include <time.h>

// Elapsed wall time includes sleep, synchronization and preemption. Measure
// CPU consumed by the submitting thread separately from that elapsed time.
static inline uint64_t seven_thread_cpu_ns(void) {
#if defined(CLOCK_THREAD_CPUTIME_ID)
    struct timespec now;
    if (clock_gettime(CLOCK_THREAD_CPUTIME_ID,&now)==0)
        return (uint64_t)now.tv_sec*1000000000ull+(uint64_t)now.tv_nsec;
#endif
    return 0;
}

// Matches the Windows BDD94 submission rule. The caller has already
// checked the due tick and read the guest label. Only the main PPU
// thread's completed draw bank may bypass the extra guest delay.
static inline int seven_ready_label(uint64_t thread, uint64_t address, uint64_t value) {
    return thread==1 && address==0x20000800u && value==1;
}
