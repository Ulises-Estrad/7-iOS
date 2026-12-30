#ifndef RR7_SPU_MIXER_GATE_H
#define RR7_SPU_MIXER_GATE_H
#include <stdatomic.h>
/* Shared optional test controls. The normal build leaves override=-1 and
 * measure=0. Acquire/release publishes a whole-block mode between threads.
 * Windows clang merges these weak definitions like the existing SPU gates.
 */
#if defined(_MSC_VER)
#define RR7_MIXER_GATE __declspec(selectany)
#else
#define RR7_MIXER_GATE __attribute__((weak))
#endif
RR7_MIXER_GATE _Atomic int g_rr7_dsp_mixer_override=-1;
RR7_MIXER_GATE _Atomic int g_rr7_dsp_mixer_measure=0;
RR7_MIXER_GATE _Atomic unsigned long long g_rr7_dsp_mixer_entries[3]={0,0,0};
static inline void rr7_mixer_record(unsigned kind) {
    if(atomic_load_explicit(&g_rr7_dsp_mixer_measure,memory_order_acquire))
        atomic_fetch_add_explicit(&g_rr7_dsp_mixer_entries[kind],1,memory_order_relaxed);
}
#endif
