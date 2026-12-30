/* Diagnostic native frontend mode. Retain only real prepared command data.
 * Primary model: pinned RPCS3 RSXFIFO.cpp fetch_u32/read_unsafe/set_get.
 * CPU notification performs a memory fetch, never GPU execution/GET updates.
 * Lock order: FIFO -> frontend -> coherent memory; writers notify AFTER unlock.
 */
#include <ps3emu/vm_mutation.h>
#include <errno.h>
enum { GCM_PREPARED_BYTES = 1024 };
static SRWLOCK s_gcm_front_lock = SRWLOCK_INIT;
static u64 s_gcm_map_versions[65536];
static struct {
    u64 generation, cache_version[2];
    u32 io, ea, bytes, words[GCM_PREPARED_BYTES / 4];
    struct {
        int active, ready;
        u64 generation, version, continuation_version, target_version;
        u32 io, continuation, label, expected, old_put;
        u32 ea, word, put, target;
    } acquire;
    int failed;
} s_gcm_front;

static int gcm_prepared_enabled(void)
{
    static atomic_int enabled = -1;
    int value = atomic_load_explicit(&enabled, memory_order_acquire);
    if (value < 0) {
        const char* e = getenv("GCM_FIFO_PREPARED");
        int requested = e && atoi(e) != 0, expected = -1;
        atomic_compare_exchange_strong_explicit(&enabled, &expected, requested,
                                                memory_order_release, memory_order_acquire);
        value = atomic_load_explicit(&enabled, memory_order_acquire);
    }
    return value;
}
static void gcm_prepared_reset(void)
{
    if (!gcm_prepared_enabled()) return;
    AcquireSRWLockExclusive(&s_gcm_front_lock);
    s_gcm_front.generation++;
    s_gcm_front.bytes = 0;
    s_gcm_front.acquire.active = s_gcm_front.acquire.ready = 0;
    s_gcm_front.failed = 0;
    ReleaseSRWLockExclusive(&s_gcm_front_lock);
}
static void gcm_prepared_map_begin(u32 ea, u32 io, u32 bytes, int tracking)
{
    if (!gcm_prepared_enabled()) return;
    AcquireSRWLockExclusive(&s_gcm_front_lock);
    u64 pages = ((u64)bytes + 0xFFFFFu) >> 20;
    u32 first = io >> 20;
    if (pages > 65536u - first) pages = 65536u - first;
    for (u64 n = 0; n < pages; n++) s_gcm_map_versions[first + n]++;
    /* Registration precedes publication of the EA/IO table. No command writer
     * can discover this mapping and take an untracked first-store fast path. */
    if (tracking && pages && spu_coh_track_range(ea & ~0xFFFFFu, pages << 20))
        s_gcm_front.failed = 1;
}
static void gcm_prepared_map_end(void)
{
    if (gcm_prepared_enabled()) ReleaseSRWLockExclusive(&s_gcm_front_lock);
}
/* Called only with s_gcm_front_lock held. Positive physical spans are separate
 * from command-data/map-version retention. Unknown arenas retain fresh queries. */
#ifdef _WIN32
static struct {
    uintptr_t first, end, arena;
    u64 stamp;
} s_gcm_span_cache[16];
static unsigned s_gcm_span_next;
static int gcm_span_cache_enabled(void)
{
    static atomic_int enabled = -1;
    int value = atomic_load_explicit(&enabled, memory_order_acquire);
    if (value < 0) {
        int saved_errno = errno;
        DWORD saved_error = GetLastError();
        const char* setting = getenv("GCM_FIFO_SPAN_CACHE");
        int requested = !setting || atoi(setting) != 0, expected = -1;
        atomic_compare_exchange_strong_explicit(&enabled, &expected, requested,
                                                memory_order_release, memory_order_acquire);
        value = atomic_load_explicit(&enabled, memory_order_acquire);
        errno = saved_errno;
        SetLastError(saved_error);
    }
    return value;
}
#endif

static int gcm_prepared_span_owner_impl(u32 ea, u32 bytes)
{
    if (!vm_base || !bytes || (u64)ea + bytes > 0x100000000ull) return 0;
#ifdef _WIN32
    uintptr_t arena = (uintptr_t)vm_base;
    if (arena > UINTPTR_MAX - UINT64_C(0x100000000)) return 0;
    uintptr_t first = arena + ea, end = first + bytes;
    u64 stamp = gcm_span_cache_enabled() ? ps3_vm_mutation_stamp(arena) : 0;
    if (stamp) {
        for (unsigned n = 0; n < 16; ++n) {
            if (s_gcm_span_cache[n].stamp == stamp &&
                s_gcm_span_cache[n].arena == arena &&
                s_gcm_span_cache[n].first <= first && end <= s_gcm_span_cache[n].end &&
                ps3_vm_mutation_stamp(arena) == stamp) return 1;
        }
    }
    /* Keep the original fresh-query traversal and predicate on every miss. */
    uintptr_t retained_first[16], retained_end[16];
    unsigned retained = 0;
    while (first < end) {
        MEMORY_BASIC_INFORMATION info;
        rr7_owner_count(RR7_OC_QUERY_CALLS,1);
        if (!VirtualQuery((void*)first, &info, sizeof info) || info.State != MEM_COMMIT ||
            (info.Protect & (PAGE_NOACCESS | PAGE_GUARD))) {rr7_owner_count(RR7_OC_QUERY_FAILED,1);return 0;}
        uintptr_t next = (uintptr_t)info.BaseAddress + info.RegionSize;
        if (next <= first) return 0;
        if (stamp && retained < 16) {
            uintptr_t begin = (uintptr_t)info.BaseAddress;
            if (begin < arena) begin = arena;
            uintptr_t limit = arena + UINT64_C(0x100000000);
            if (next < limit) limit = next;
            if (begin <= first && first < limit) {
                retained_first[retained] = begin;
                retained_end[retained++] = limit;
            }
        }
        first = next;
    }
    if (stamp && ps3_vm_mutation_stamp(arena) == stamp) {
        for (unsigned n = 0; n < retained; ++n) {
            unsigned slot = s_gcm_span_next++ & 15u;
            s_gcm_span_cache[slot].first = retained_first[n];
            s_gcm_span_cache[slot].end = retained_end[n];
            s_gcm_span_cache[slot].arena = arena;
            s_gcm_span_cache[slot].stamp = stamp;
        }
    }
#endif
    return 1;
}
static int gcm_prepared_span(u32 ea, u32 bytes)
{
    rr7_owner_scope rr7_ot=rr7_owner_begin(RR7_O_VALIDATION);
    rr7_owner_count(RR7_OC_VALIDATE_BYTES,bytes);
    int rr7_or=gcm_prepared_span_owner_impl(ea, bytes);
    rr7_owner_end(rr7_ot);
    return rr7_or;
}
/* Validate each real contiguous IO-page mapping once for THIS fetch only.
 * Coherent reads retain the original at-most128B transaction boundaries; the
 * frontend lock keeps mappings/epochs stable while this bounded copy runs. */
static int gcm_prepared_words_locked(u32 io, u32 bytes, u32* values)
{
    if (!values || !bytes || ((io | bytes) & 3u) ||
        (u64)io + bytes > 0x100000000ull) return -1;
    for (u32 done = 0; done < bytes;) {
        u32 cursor = io + done;
        u32 span = 0x100000u - (cursor & 0xFFFFFu);
        if (span > bytes - done) span = bytes - done;
        u32 source = gcm_io2ea(cursor);
        if (!source || !gcm_prepared_span(source, span)) return -1;
        rr7_owner_count(RR7_OC_IO_SPANS,1);
        rr7_owner_scope rr7_coh=rr7_owner_begin(RR7_O_COHERENT_COPY_BE);
        u64 rr7_attempts=0,rr7_bytes=0;
        for (u32 copied = 0; copied < span;) {
            u32 count = 128u - ((cursor + copied) & 127u);
            if (count > span - copied) count = span - copied;
            u32* output = values + (done + copied) / 4u;
            ++rr7_attempts;
            if (spu_coh_read_snapshot(source + copied, vm_base + source + copied,
                                      output, count)) {
                rr7_owner_count(RR7_OC_COH_ATTEMPTS,rr7_attempts);
                rr7_owner_count(RR7_OC_COH_SUCCESS_BYTES,rr7_bytes);
                rr7_owner_end(rr7_coh);return -1;
            }
            rr7_bytes+=count;
            for (u32 n = 0; n < count / 4u; n++) output[n] = ps3_bswap32(output[n]);
            copied += count;
        }
        rr7_owner_count(RR7_OC_COH_ATTEMPTS,rr7_attempts);
        rr7_owner_count(RR7_OC_COH_SUCCESS_BYTES,rr7_bytes);
        rr7_owner_end(rr7_coh);
        done += span;
    }
    return 0;
}
static int gcm_prepared_word_locked(u32 io, u32* value)
{
    return gcm_prepared_words_locked(io, 4u, value);
}
static int gcm_prepared_flow(u32 w)
{
    return (w >> 29) == 1 || (w & 3u) == 2 || w == 0x20000u;
}
static int gcm_prepared_fill_locked(u32 io, u32 put, u32 offset)
{
    if ((io & 3u) || io >= put) return -1;
    u32 ea = gcm_io2ea(io);
    u32 bytes = put - io;
    if (bytes > GCM_PREPARED_BYTES) bytes = GCM_PREPARED_BYTES;
    bytes &= ~3u;
    if (!ea || !bytes) return -1;
    rr7_owner_count(RR7_OC_FILL_REQUEST_BYTES,bytes);
    s_gcm_front.io = io; s_gcm_front.ea = ea; s_gcm_front.bytes = bytes;
    s_gcm_front.cache_version[0] = s_gcm_map_versions[io >> 20];
    s_gcm_front.cache_version[1] = s_gcm_map_versions[((io + bytes - 1u) >> 20)];
    if (gcm_prepared_words_locked(io, bytes, s_gcm_front.words)) return -1;
    /* Decode only complete retained packets. A terminal acquire is known
     * BEFORE a preceding GPU completion can let the producer reuse the bank.
     * Interior acquires do not license fetching arbitrary adjacent words. */
    for (u32 off = 0; off < bytes;) {
        u32 w = s_gcm_front.words[off / 4u], type = w >> 29;
        if (gcm_prepared_flow(w) || (w & 0xFFFF0000u) == 0xFEAD0000u) {
            rr7_owner_count(gcm_prepared_flow(w)?RR7_OC_FLOW_CLIP:RR7_OC_FEAD_CLIP,1);
            s_gcm_front.bytes = off + 4u; break;
        }
        if (type != 0 && type != 2) {rr7_owner_count(RR7_OC_UNKNOWN_CLIP,1); s_gcm_front.bytes = off + 4u; break; }
        u32 count = (w >> 18) & 0x7FFu, method = w & 0x1FFCu, subch = (w >> 13) & 7u;
        u32 extent = 4u + count * 4u;
        if (extent > bytes - off) break;
        for (u32 n = 0; n < count && subch == 0; n++) {
            u32 m = type == 0 ? method + n * 4u : method;
            u32 data = s_gcm_front.words[off / 4u + 1u + n];
            if (m == 0x64u) offset = data;
            if (m == 0x68u && n + 1u == count && io + off + extent == put) {
                if (s_gcm_front.acquire.active && s_gcm_front.acquire.io != io + off) return -1;
                if (!s_gcm_front.acquire.active) {
                    s_gcm_front.acquire.active = 1;
                    s_gcm_front.acquire.ready = 0;
                    s_gcm_front.acquire.generation = s_gcm_front.generation;
                    s_gcm_front.acquire.version = s_gcm_map_versions[(io + off) >> 20];
                    s_gcm_front.acquire.continuation_version = s_gcm_map_versions[put >> 20];
                    s_gcm_front.acquire.io = io + off;
                    s_gcm_front.acquire.continuation = put;
                    s_gcm_front.acquire.old_put = put;
                    s_gcm_front.acquire.label = GCM_LABEL_GUEST_BASE + (offset & 0xFFFFu);
                    s_gcm_front.acquire.expected = data;
                }
            }
        }
        off += extent;
    }
    rr7_owner_count(RR7_OC_FILL_RETAINED_BYTES,s_gcm_front.bytes);
    return 0;
}
/* Both the post-store hook and the actual frontend fetch can win this lock.
 * Retain the same real publication in either ordering; in particular, a bank
 * switch can place its continuation above the newly published write head.
 * Returns one only after the actual link and publication are fully validated. */
static int gcm_prepared_capture_locked(void)
{
    if (!s_gcm_front.acquire.active || s_gcm_front.acquire.ready) return 0;
    if (s_gcm_front.acquire.generation != s_gcm_front.generation ||
        s_gcm_front.acquire.version != s_gcm_map_versions[s_gcm_front.acquire.io >> 20] ||
        s_gcm_front.acquire.continuation_version != s_gcm_map_versions[s_gcm_front.acquire.continuation >> 20]) return -1;
    u32 actual = vm_read32(s_gcm_front.acquire.label);
    if (actual != s_gcm_front.acquire.expected) return 0;
    u32 put = vm_read32(GCM_CONTROL_GUEST_ADDR);
    atomic_thread_fence(memory_order_acquire);
    u32 continuation = s_gcm_front.acquire.continuation;
    if (put == continuation || put == s_gcm_front.acquire.old_put) return 0;
    u32 word;
    rr7_owner_count(RR7_OC_LINK_FETCH,1);
    if (gcm_prepared_word_locked(continuation, &word)) return -1;
    u32 target = word & 0x1FFFFFFCu;
    /* Unequal PUT alone never licenses a fetch. The actual mapped JUMP links
     * this terminal continuation to the new, exclusively bounded interval. */
    if ((word >> 29) != 1 || (word & 3u) || target > put || !gcm_io2ea(target)) return -1;
    if (target < put)
        for (u32 page = target >> 20; page <= ((put - 1u) >> 20); page++)
            if (s_ea_address_table[page] == 0xFFFFu) return -1;
    if (vm_read32(GCM_CONTROL_GUEST_ADDR) != put) return 0;
    s_gcm_front.acquire.word = word;
    s_gcm_front.acquire.ea = gcm_io2ea(continuation);
    s_gcm_front.acquire.put = put;
    s_gcm_front.acquire.target = target;
    s_gcm_front.acquire.target_version = s_gcm_map_versions[target >> 20];
    s_gcm_front.acquire.ready = 1;
    if (gcm_sync_trace_enabled())
        gcm_sync_trace_record("prepared-link", continuation, s_gcm_front.acquire.ea,
                              target, s_gcm_front.acquire.label, word, actual, actual, put);
    return 1;
}
static int gcm_prepared_header(u32 io, u32 put, u32* value)
{
    if (!gcm_prepared_enabled()) { *value = vm_read32(gcm_io2ea(io)); return 0; }
    int result = 0;
    AcquireSRWLockExclusive(&s_gcm_front_lock);
    if (s_gcm_front.failed) { result = -1; goto out; }
    if (s_gcm_front.acquire.active && io == s_gcm_front.acquire.continuation) {
        if (s_gcm_front.acquire.generation != s_gcm_front.generation ||
            s_gcm_front.acquire.version != s_gcm_map_versions[s_gcm_front.acquire.io >> 20] ||
            s_gcm_front.acquire.continuation_version != s_gcm_map_versions[io >> 20]) {
            result = -1; goto out;
        }
        if (!s_gcm_front.acquire.ready && gcm_prepared_capture_locked() != 1) {
            /* The retained terminal descriptor must survive a failed or
             * changing publication. Do not fall through to arbitrary bytes. */
            result = -1; goto out;
        }
        if (s_gcm_front.acquire.ready) {
            if (s_gcm_front.acquire.ea != gcm_io2ea(io) ||
                s_gcm_front.acquire.target_version != s_gcm_map_versions[s_gcm_front.acquire.target >> 20]) {
                result = -1; goto out;
            }
            *value = s_gcm_front.acquire.word;
            s_gcm_front.acquire.active = 0;
            s_gcm_front.acquire.ready = 0; goto out;
        }
    }
    if (s_gcm_front.bytes && io >= s_gcm_front.io &&
        (u64)io + 4u <= (u64)s_gcm_front.io + s_gcm_front.bytes) {
        rr7_owner_count(RR7_OC_HEADER_HIT,1);
        if (s_gcm_front.cache_version[(io >> 20) - (s_gcm_front.io >> 20)] != s_gcm_map_versions[io >> 20]) { result = -1; goto out; }
    } else {
        rr7_owner_count(RR7_OC_HEADER_MISS,1);
        if (gcm_prepared_fill_locked(io, put, s_sema_offset)) { result = -1; goto out; }
    }
    *value = s_gcm_front.words[(io - s_gcm_front.io) / 4u];
out:
    ReleaseSRWLockExclusive(&s_gcm_front_lock);
    return result;
}
static int gcm_prepared_packet(u32 io, u32 header, u32 put, u32* args)
{
    if (!gcm_prepared_enabled()) return 0;
    int result = 0;
    u32 count = (header >> 18) & 0x7FFu, method = header & 0x1FFCu;
    u32 type = header >> 29, subch = (header >> 13) & 7u;
    AcquireSRWLockExclusive(&s_gcm_front_lock);
    if (s_gcm_front.failed) { result = -1; goto out; }
    u64 rr7_hits=0,rr7_uncached=0,rr7_runs=0;
    for (u32 n = 0; n < count; n++) {
        u32 cursor = io + 4u + n * 4u;
        if (s_gcm_front.bytes && cursor >= s_gcm_front.io &&
            (u64)cursor + 4u <= (u64)s_gcm_front.io + s_gcm_front.bytes) {
            if (s_gcm_front.cache_version[(cursor >> 20) - (s_gcm_front.io >> 20)] != s_gcm_map_versions[cursor >> 20]) { result = -1; goto out; }
            args[n] = s_gcm_front.words[(cursor - s_gcm_front.io) / 4u];++rr7_hits;
        } else {
            /* Stage the complete uncached run before dispatch. Do not cross a
             * retained cache interval: its already-fetched words stay final. */
            u32 run = count - n;
            if (s_gcm_front.bytes && cursor < s_gcm_front.io &&
                (u64)cursor + run * 4u > s_gcm_front.io)
                run = (s_gcm_front.io - cursor) / 4u;
            ++rr7_runs;rr7_uncached+=run;
            if (!run || gcm_prepared_words_locked(cursor, run * 4u, &args[n])) {
                result = -1; goto out;
            }
            n += run - 1u;
        }
    }
    rr7_owner_count(RR7_OC_PARAMETER_HIT,rr7_hits);
    rr7_owner_count(RR7_OC_PARAMETER_UNCACHED,rr7_uncached);
    rr7_owner_count(RR7_OC_UNCACHED_RUNS,rr7_runs);
    /* Even a maximum8192-byte packet is now wholly staged. Ahead-read from its
     * exact end before an included backend completion can expose reuse. */
    int release = subch == 0 && count != 0 &&
        (type == 0 ? (method <= 0x1D70u &&
                      ((0x1D70u - method) >> 2) < count)
                   : method == 0x1D70u);
    u32 end = io + 4u + count * 4u;
    if (release && end < put && (!s_gcm_front.acquire.active || s_gcm_front.acquire.old_put != put)) {
        rr7_owner_count(RR7_OC_LOOKAHEAD,1);
        if (gcm_prepared_fill_locked(end, put, s_sema_offset)) result = -1;
    }
out:
    ReleaseSRWLockExclusive(&s_gcm_front_lock);
    return result;
}
static void gcm_prepared_notify(u32 ea, u32 bytes)
{
    if (!gcm_prepared_enabled() || !bytes) return;
    AcquireSRWLockExclusive(&s_gcm_front_lock);
    if (!s_gcm_front.acquire.active || s_gcm_front.acquire.ready ||
        (u64)ea >= (u64)s_gcm_front.acquire.label + 4u ||
        (u64)ea + bytes <= s_gcm_front.acquire.label) goto out;
    if (gcm_prepared_capture_locked() < 0) s_gcm_front.failed = 1;
out:
    ReleaseSRWLockExclusive(&s_gcm_front_lock);
}
