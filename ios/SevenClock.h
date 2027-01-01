#pragma once
#include <stdint.h>
#include <time.h>

// All game deadlines are monotonic. Keep the guest at exactly 60 Hz even
// on a faster display and when two or three callbacks become due together.
static inline uint64_t seven_now_ns(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (uint64_t)t.tv_sec*1000000000ull+(uint64_t)t.tv_nsec;
}
static inline uint64_t seven_next_tick(uint64_t tick,unsigned *phase) {
    *phase=(*phase+1)%3;
    return tick+16666666u+(*phase!=0);
}
static inline long seven_poll_ns(uint64_t now,uint64_t deadline) {
    if (deadline<=now) return 0;
    uint64_t left=deadline-now;
    return left<2000000u ? (long)left : 2000000L;
}
