#ifndef RR7_OWNER_TIMELINE_H
#define RR7_OWNER_TIMELINE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
enum rr7_owner_phase {
    RR7_O_KICK_WAIT, RR7_O_MESSAGES, RR7_O_CALLBACK, RR7_O_DRAIN,
    RR7_O_FIFO_LOCK, RR7_O_VALIDATION, RR7_O_COHERENT_COPY_BE,
    RR7_O_DISPATCH_PACKET, RR7_O_COMPLETION, RR7_O_PRESENT, RR7_O_PHASES
};
enum rr7_owner_counter {
    RR7_OC_HEADER_HIT, RR7_OC_HEADER_MISS, RR7_OC_PARAMETER_HIT,
    RR7_OC_PARAMETER_UNCACHED, RR7_OC_FILL_REQUEST_BYTES, RR7_OC_FILL_RETAINED_BYTES,
    RR7_OC_FLOW_CLIP, RR7_OC_FEAD_CLIP, RR7_OC_UNKNOWN_CLIP,
    RR7_OC_UNCACHED_RUNS, RR7_OC_IO_SPANS, RR7_OC_VALIDATE_BYTES,
    RR7_OC_QUERY_CALLS, RR7_OC_QUERY_FAILED, RR7_OC_COH_ATTEMPTS,
    RR7_OC_COH_SUCCESS_BYTES, RR7_OC_LOOKAHEAD, RR7_OC_LINK_FETCH,
    RR7_OC_ACQUIRE_BLOCKED, RR7_OC_ACQUIRE_RESUMED,
    RR7_OC_WAIT_SIGNALED, RR7_OC_WAIT_TIMEOUT, RR7_OC_WAIT_OTHER,
    RR7_OC_MESSAGE_COUNT, RR7_OC_TICKS, RR7_OC_MAX_DUE_LATENESS_MS,
    RR7_OC_CALLBACK_VBLANK, RR7_OC_CALLBACK_FLIP, RR7_OC_CALLBACK_USER,
    RR7_OC_PACKET_METHODS, RR7_OC_FLOW_RESET, RR7_OC_RETIRED_FLIP,
    RR7_OC_COUNTERS
};
enum rr7_owner_kick_kind { RR7_OK_LABEL_STORE, RR7_OK_REFERENCE_DRY, RR7_OK_KINDS };
typedef struct { uint64_t start; uint32_t phase; uint32_t valid; } rr7_owner_scope;
void rr7_owner_init(void); /* once, on the real frame_clock owner */
void rr7_owner_outer_begin(void);
void rr7_owner_outer_end(void);
rr7_owner_scope rr7_owner_begin(unsigned phase);
void rr7_owner_end(rr7_owner_scope scope);
void rr7_owner_count(unsigned counter, uint64_t delta);
void rr7_owner_max(unsigned counter, uint64_t value);
void rr7_owner_kick(unsigned kind, int succeeded);
void rr7_owner_drain_stop(const char* existing_reason, uint32_t get, uint32_t put,
                          uint32_t actual_flip_serial);
#ifdef __cplusplus
}
#endif
#endif
