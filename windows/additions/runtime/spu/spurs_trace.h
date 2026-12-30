/* Routine SPURS/task-event diagnostics: default off; SPURS_TRACE=1 restores them.
 * Environment is read once per translation unit before steady-state work.
 * Errors, explicit native audits, and bounded startup samples are independent. */
#ifndef PS3RECOMP_SPURS_TRACE_H
#define PS3RECOMP_SPURS_TRACE_H
#include <stdatomic.h>
#include <stdlib.h>

static inline int spurs_trace_enabled(void)
{
    static atomic_int cached = ATOMIC_VAR_INIT(-1);
    int value = atomic_load_explicit(&cached, memory_order_acquire);
    if (value < 0) {
        const char* env = getenv("SPURS_TRACE");
        int selected = env && *env && atoi(env) != 0;
        int expected = -1;
        if (!atomic_compare_exchange_strong_explicit(&cached, &expected, selected,
                memory_order_release, memory_order_acquire)) selected = expected;
        value = selected;
    }
    return value;
}

/* Saturating first-three sample counter: after startup, only a relaxed load.
 * Concurrent callers cannot exceed the cap or wrap it back to zero. */
static inline int spurs_trace_first(atomic_uint* samples)
{
    unsigned count = atomic_load_explicit(samples, memory_order_relaxed);
    while (count < 3) {
        if (atomic_compare_exchange_weak_explicit(samples, &count, count + 1,
                memory_order_relaxed, memory_order_relaxed)) return 1;
    }
    return 0;
}
#endif
