#pragma once
/* Immutable snapshots outlive all dispatchers. Address and size only select a
 * candidate. Reuse always requires an exact comparison with all source bytes. */
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

enum { RR7_IMAGE_SLOTS = 64, RR7_IMAGE_PROBES = 8, RR7_MAX_IMAGE_BYTES = 96 * 1024 };

typedef struct {
    uintptr_t source;
    size_t size;
    uint64_t fingerprint;
    unsigned char bytes[];
} rr7_image_snapshot;

typedef struct {
    _Atomic(rr7_image_snapshot*) slots[RR7_IMAGE_SLOTS];
} rr7_image_table;

static uint64_t rr7_cached_fingerprint(rr7_image_table* table, const unsigned char* bytes,
                                       size_t size, int* hit)
{
    *hit = 0;
    if (!size || size > RR7_MAX_IMAGE_BYTES)
        return spu_workload_fingerprint(bytes, size);
    const uintptr_t address = (uintptr_t)bytes;
    const unsigned first = (unsigned)((address >> 7) ^ (address >> 16));
    for (unsigned probe = 0; probe < RR7_IMAGE_PROBES; ++probe) {
        const unsigned index = (first + probe) % RR7_IMAGE_SLOTS;
        rr7_image_snapshot* saved = atomic_load_explicit(&table->slots[index], memory_order_acquire);
        if (saved) {
            if (saved->source != address || saved->size != size) continue;
            if (memcmp(bytes, saved->bytes, size) == 0) {
                *hit = 1;
                return saved->fingerprint;
            }
            break;
        }
        rr7_image_snapshot* fresh = malloc(sizeof(*fresh) + size);
        if (!fresh) break;
        fresh->source = address;
        fresh->size = size;
        memcpy(fresh->bytes, bytes, size);
        const uint64_t fp = spu_workload_fingerprint(fresh->bytes, size);
        fresh->fingerprint = fp;
        if (memcmp(bytes, fresh->bytes, size) != 0) {
            free(fresh);
            break;
        }
        if (!atomic_compare_exchange_strong_explicit(&table->slots[index], &saved, fresh,
                                                      memory_order_release, memory_order_relaxed))
            free(fresh);
        return fp;
    }
    return spu_workload_fingerprint(bytes, size);
}
