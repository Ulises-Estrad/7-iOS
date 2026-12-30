#ifndef PS3RECOMP_AUDIO_PERIOD_OBSERVER_H
#define PS3RECOMP_AUDIO_PERIOD_OBSERVER_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
/* Optional read-only observer, installed before audio/PPU workers start.
 * NULL is the default. The callbacks may not modify guest/native audio state,
 * wait, invoke guest code, or log from the audio/queue hot path. */
typedef struct audio_period_observation {
    uint64_t mix_sequence, wake_sequence, batch_index;
    uint64_t mix_qpc, wake_qpc, preceding_notification_qpc;
    uint64_t native_read_index;
    uint32_t port, ring_ea, index_ea, slot, channels, blocks;
    int32_t backend_room;
    uint32_t backend_capacity;
    uint32_t backend_wait_result; /* Win32 WAIT_*; UINT32_MAX = no event wait */
} audio_period_observation;
extern void (*cellAudio_period_observer_init)(void);
extern uint32_t (*cellAudio_period_observer_begin)(const audio_period_observation*);
extern void (*cellAudio_period_observer_end)(uint32_t token);
#ifdef __cplusplus
}
#endif
#endif
