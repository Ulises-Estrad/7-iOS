/* Default-off, bounded CPU-wall-time observation of existing GPU calls.
 * No GPU/guest state, wakeups, locks or pacing changes. Nested durations overlap.
 * Only the first enabled caller thread records; other callers are skipped. */
#include <stdatomic.h>
#include <errno.h>
#include "rr7_spu_mixer_gate.h"
#include "rr7_draw_env.inc"
#include "rr7_spu_direct_gate.h"
#include "rr7_vm_read32_gate.h"
#ifndef RR7_RSX_TIME_QPC
#define RR7_RSX_TIME_QPC QueryPerformanceCounter
#endif
#ifndef RR7_RSX_TIME_TID
#define RR7_RSX_TIME_TID GetCurrentThreadId
#endif
#ifndef RR7_RSX_TIME_OPEN
#define RR7_RSX_TIME_OPEN fopen
#endif
enum rr7_time_phase {
    RR7_T_RESERVE, RR7_T_BARRIER_SYNC, RR7_T_FULL_RENDER, RR7_T_LEGACY_WAIT,
    RR7_T_VERIFIED, RR7_T_PRECHECK, RR7_T_POSTCHECK, RR7_T_EMPTY_CHECK,
    RR7_T_READBACK, RR7_T_CAPTURE, RR7_T_FRAME_MOVE, RR7_T_SIGNAL,
    RR7_T_SET_EVENT, RR7_T_WAIT, RR7_T_EXECUTE, RR7_T_CLOSE,
    RR7_T_RESET_ALLOC, RR7_T_RESET_LIST, RR7_T_PRESENT,
    RR7_T_SRV_RESOLVE, RR7_T_TEXTURE_TOTAL, RR7_T_TEXTURE_LOOKUP, RR7_T_TEXTURE_CHECKSUM, RR7_T_TEXTURE_ALLOC_DEFAULT, RR7_T_TEXTURE_ALLOC_UPLOAD, RR7_T_TEXTURE_MAP, RR7_T_TEXTURE_DECODE, RR7_T_TEXTURE_COPY_RECORD, RR7_T_SRV_CREATE, RR7_T_VERTEX_UPLOAD, RR7_T_PHASES
};
static const char* const rr7_time_names[RR7_T_PHASES] = {
    "reserve", "barrier_sync", "full_render", "legacy_wait",
    "verified_completion", "render_precheck", "render_postcheck", "empty_check",
    "readback", "capture", "frame_move", "queue_signal",
    "set_event", "wait", "execute", "close", "reset_allocator", "reset_list", "present",
    "srv_resolve_total", "texture_total", "texture_lookup", "texture_checksum", "texture_alloc_default", "texture_alloc_upload", "texture_map", "texture_decode", "texture_copy_record", "srv_create", "vertex_upload"
};
enum { RR7_T_UNKNOWN, RR7_T_OK, RR7_T_FAIL, RR7_T_TIMEOUT };
enum rr7_texture_counter { RR7_C_BUDGET_REFUSED, RR7_C_INVALID_ARGUMENTS, RR7_C_USED_THIS_PASS_HIT, RR7_C_CHECKSUM_MATCH_HIT, RR7_C_CHECKSUM_CHANGED, RR7_C_FORCED_NOCACHE, RR7_C_NO_MATCHING_KEY, RR7_C_CAPACITY_REFUSED, RR7_C_CHECKSUM_SOURCE_SPAN_BYTES, RR7_C_DECODE_FACES, RR7_C_DECODE_SOURCE_LEVEL0_BYTES, RR7_C_DECODE_LOGICAL_DESTINATION_BYTES, RR7_C_COPY_FACES_RECORDED, RR7_C_COPY_PADDED_FOOTPRINT_BYTES, RR7_C_COUNTERS };
static const char* const rr7_texture_counter_names[RR7_C_COUNTERS] = {
    "budget_refused", "invalid_arguments", "used_this_pass_hit", "checksum_match_hit", "checksum_changed", "forced_nocache", "no_matching_key", "capacity_refused", "checksum_source_span_bytes", "decode_faces", "decode_source_level0_bytes", "decode_logical_destination_bytes", "copy_faces_recorded", "copy_padded_footprint_bytes"
};
typedef struct { unsigned long long start; unsigned phase; int valid; } rr7_time_scope;
typedef struct {
    unsigned long long calls, ticks, min_ticks, max_ticks, outcomes[4], histogram[8];
} rr7_time_metric;
static struct {
    _Atomic int init, done;
    _Atomic unsigned owner, foreign_calls;
    int enabled, started, closing, reason;
    unsigned delay_ms, duration_ms, limit, poll, depth, max_depth;
    unsigned coarse_only, vertex_pair, dsp_mixer_pair, env_pair, capacity_pair, vertex_plan_pair, dsp_direct_pair, pair_index;
    unsigned long long capacity_start_entries[2][4];
    unsigned long long vertex_plan_start_entries[2][4];
    unsigned long long mixer_start_entries[3], dsp_direct_start_entries[3];
    unsigned long long env_start_entries[2][RR7_ENV_FLAGS];
    unsigned long long freq, first_qpc, start_qpc, end_qpc, completed;
    char path[512], gate[512], pair_base[512];
    rr7_time_metric metrics[RR7_T_PHASES];
    unsigned long long texture_counters[RR7_C_COUNTERS];
    unsigned texture_counter_overflow;
} rr7_time;
static int rr7_time_filtered(unsigned phase)
{ return rr7_time.coarse_only && phase >= RR7_T_SRV_RESOLVE && phase != RR7_T_VERTEX_UPLOAD; }
static int rr7_time_pair_active(void)
{ return rr7_time.vertex_pair || rr7_time.dsp_mixer_pair || rr7_time.env_pair || rr7_time.capacity_pair || rr7_time.vertex_plan_pair || rr7_time.dsp_direct_pair; }
static int rr7_time_pair_path(void)
{
    int n = snprintf(rr7_time.path, sizeof rr7_time.path, "%s.%u-%s.json",
        rr7_time.pair_base, rr7_time.pair_index,
        (rr7_time.pair_index & 1u) ? "candidate" : "baseline");
    return n > 0 && (size_t)n < sizeof rr7_time.path;
}
static int rr7_time_number(const char* name, unsigned fallback, unsigned lo, unsigned hi, unsigned* out)
{
    const char* s = getenv(name);
    if (!s) { *out = fallback; return 1; }
    if (!*s || *s == '-') return 0;
    char* end = NULL; errno = 0;
    unsigned long long n = strtoull(s, &end, 10);
    if (errno || !end || *end || n < lo || n > hi) return 0;
    *out = (unsigned)n; return 1;
}
static void rr7_time_init(void)
{
    int expected = 0;
    if (!atomic_compare_exchange_strong_explicit(&rr7_time.init, &expected, 1, memory_order_acq_rel, memory_order_acquire)) return;
    const char* path = getenv("RR7_RSX_TIMING_PATH");
    const char* gate = getenv("RR7_RSX_TIMING_GATE");
    if (path && *path && strlen(path) < sizeof rr7_time.path &&
        (!gate || strlen(gate) < sizeof rr7_time.gate) &&
        rr7_time_number("RR7_RSX_TIMING_DELAY_MS", 0, 0, 3600000, &rr7_time.delay_ms) &&
        rr7_time_number("RR7_RSX_TIMING_DURATION_MS", 5000, 1, 60000, &rr7_time.duration_ms) &&
        rr7_time_number("RR7_RSX_TIMING_LIMIT", 65536, 1, 1048576, &rr7_time.limit) &&
        rr7_time_number("RR7_RSX_TIMING_COARSE_ONLY", 0, 0, 1, &rr7_time.coarse_only) &&
        rr7_time_number("RR7_RSX_TIMING_VERTEX_PAIR", 0, 0, 1, &rr7_time.vertex_pair) &&
        rr7_time_number("RR7_RSX_TIMING_DSP_MIXER_PAIR", 0, 0, 1, &rr7_time.dsp_mixer_pair) &&
        rr7_time_number("RR7_RSX_TIMING_ENV_PAIR", 0, 0, 1, &rr7_time.env_pair) &&
        rr7_time_number("RR7_RSX_TIMING_CAPACITY_PAIR", 0, 0, 1, &rr7_time.capacity_pair) &&
        rr7_time_number("RR7_RSX_TIMING_VERTEX_PLAN_PAIR", 0, 0, 1, &rr7_time.vertex_plan_pair) &&
        rr7_time_number("RR7_RSX_TIMING_DSP_DIRECT_PAIR", 0, 0, 1, &rr7_time.dsp_direct_pair) &&
        (!rr7_time.capacity_pair || rr7_vp_storage_large) &&
        (rr7_time.vertex_pair + rr7_time.dsp_mixer_pair + rr7_time.env_pair + rr7_time.capacity_pair + rr7_time.vertex_plan_pair + rr7_time.dsp_direct_pair <= 1) &&
        (!rr7_time_pair_active() || (rr7_time.coarse_only && gate && *gate && strlen(path) < 480))) {
        LARGE_INTEGER f;
        if (QueryPerformanceFrequency(&f) && f.QuadPart > 0) {
            strcpy(rr7_time.path, path); if (gate) strcpy(rr7_time.gate, gate);
            rr7_time.freq = (unsigned long long)f.QuadPart;
            if (rr7_time_pair_active()) strcpy(rr7_time.pair_base, path);
            rr7_time.enabled = !rr7_time_pair_active() || rr7_time_pair_path();
        }
    }
    atomic_store_explicit(&rr7_time.init, 2, memory_order_release);
}
/* Only a token accepted by the existing owner/window may count. No clock,
 * TID, host API, source read or error-state change is introduced here. */
static void rr7_time_count(rr7_time_scope scope, unsigned id, unsigned long long delta)
{
    if (!scope.valid || scope.phase >= RR7_T_PHASES || id >= RR7_C_COUNTERS ||
        atomic_load_explicit(&rr7_time.done, memory_order_acquire)) return;
    unsigned long long* value=&rr7_time.texture_counters[id];
    if (delta > ~0ull - *value) { *value=~0ull; rr7_time.texture_counter_overflow=1; }
    else *value+=delta;
}
static void rr7_time_write(void)
{
    /* This is only reached with no outstanding measured scope. Completion is
     * published before the one exclusive file attempt; no caller can re-open. */
    atomic_store_explicit(&rr7_time.done, 1, memory_order_release);
    if(rr7_time.dsp_direct_pair) {
        rr7_dsp_direct_set_measure(0);
        rr7_dsp_direct_set_mode(-1);
    }
    if(rr7_time.dsp_mixer_pair) {
        atomic_store_explicit(&g_rr7_dsp_mixer_measure,0,memory_order_release);
        atomic_store_explicit(&g_rr7_dsp_mixer_override,-1,memory_order_release);
    }
    if(rr7_time.env_pair) {
        atomic_store_explicit(&rr7_env_measure,0,memory_order_release);
        atomic_store_explicit(&rr7_env_override,-1,memory_order_release);
    }
    if(rr7_time.capacity_pair) {
        atomic_store_explicit(&rr7_vp_capacity_measure,0,memory_order_release);
        atomic_store_explicit(&rr7_vp_capacity_override,-1,memory_order_release);
    }
    FILE* f = RR7_RSX_TIME_OPEN(rr7_time.path, "wbx");
    if (!f) { fprintf(stderr, "[RR7-rsx-timing] exclusive output unavailable errno=%d\n", errno); return; }
    fprintf(f, "{\n\"schema\":1,\"complete\":true,\"units\":\"CPU wall QPC ticks; nested scopes overlap\",\n");
    if(rr7_time.coarse_only) fprintf(f,"\"phase_filter\":\"coarse_existing_ids_0_18_and_vertex_upload\",\n");
    if (rr7_time.vertex_pair)
        fprintf(f, "\"window_index\":%u,\"window_count\":5,\"vertex_variant\":\"%s\",\n",
            rr7_time.pair_index, (rr7_time.pair_index & 1u) ? "candidate" : "baseline");
    if(rr7_time.dsp_mixer_pair) {
        fprintf(f,"\"window_index\":%u,\"window_count\":5,\"dsp_mixer_variant\":\"%s\",\"mixer_entries_reference_direct_reserved_fallback\":[",
            rr7_time.pair_index,(rr7_time.pair_index&1u)?"candidate":"baseline");
        for(unsigned i=0;i<3;i++) {
            unsigned long long end=atomic_load_explicit(&g_rr7_dsp_mixer_entries[i],memory_order_acquire);
            fprintf(f,"%s%llu",i?",":"",end-rr7_time.mixer_start_entries[i]);
        }
        fprintf(f,"] ,\n");
    }
    if(rr7_time.env_pair) {
        fprintf(f,"\"window_index\":%u,\"window_count\":5,\"env_cache_variant\":\"%s\",\"env_flags_no_alphatest_fixproj_constbuf_zero\":[%d,%d,%d],\n\"env_entries_reference_cached\":[",
            rr7_time.pair_index,(rr7_time.pair_index&1u)?"candidate":"baseline",
            rr7_env_flags[0],rr7_env_flags[1],rr7_env_flags[2]);
        for(unsigned path=0;path<2;path++) {
            fprintf(f,"%s[",path?",":"");
            for(unsigned i=0;i<RR7_ENV_FLAGS;i++) {
                unsigned long long end=atomic_load_explicit(&rr7_env_entries[path][i],memory_order_acquire);
                fprintf(f,"%s%llu",i?",":"",end-rr7_time.env_start_entries[path][i]);
            }
            fprintf(f,"]");
        }
        fprintf(f,"],\n");
    }
    if(rr7_time.dsp_direct_pair) {
        fprintf(f,"\"window_index\":%u,\"window_count\":5,\"dsp_direct_variant\":\"%s\",\"dsp_direct_unavailable\":%d,\"vm_read32_mode\":%d,\"vm_read32_measure\":%d,\"vm_read32_diagnostics\":%d,\"vp_capacity_bytes\":%llu,\"draw_capacity_records\":%u,\n\"dsp_direct_entries_reference_direct_reserved\":[",
            rr7_time.pair_index,(rr7_time.pair_index&1u)?"candidate":"baseline",
            rr7_dsp_direct_unavailable(),rr7_vm_read32_get_mode(),rr7_vm_read32_is_measuring(),rr7_vm_read32_diagnostics_active(),(unsigned long long)rr7_vp_segment_bytes(),rr7_draw_segment_records());
        for(unsigned i=0;i<3;i++)
            fprintf(f,"%s%llu",i?",":"",rr7_dsp_direct_get_entries(i)-rr7_time.dsp_direct_start_entries[i]);
        fprintf(f,"],\n");
    }
    if(rr7_time.vertex_plan_pair) {
        fprintf(f,"\"window_index\":%u,\"window_count\":5,\"vertex_plan_variant\":\"%s\",\"vp_capacity_bytes\":%llu,\"draw_capacity_records\":%u,\n\"vertex_plan_entries_packets_planned_reference_dense\":[",
            rr7_time.pair_index,(rr7_time.pair_index&1u)?"candidate":"baseline",
            (unsigned long long)rr7_vp_segment_bytes(),rr7_draw_segment_records());
        for(unsigned mode=0;mode<2;mode++) {
            fprintf(f,"%s[",mode?",":"");
            for(unsigned i=0;i<4;i++)
                fprintf(f,"%s%llu",i?",":"",rr7_vertex_plan_entries[mode][i]-rr7_time.vertex_plan_start_entries[mode][i]);
            fprintf(f,"]");
        }
        fprintf(f,"],\n");
    }
    if(rr7_time.capacity_pair) {
        fprintf(f,"\"window_index\":%u,\"window_count\":5,\"capacity_variant\":\"%s\",\"vp_capacity_bytes\":%llu,\"vp_storage_per_parity_bytes\":%llu,\"draw_capacity_records\":%u,\"draw_storage_per_parity_records\":%u,\n\"capacity_entries_reserve_record_basic_vp_pressure\":[",
            rr7_time.pair_index,(rr7_time.pair_index&1u)?"candidate":"baseline",
            (unsigned long long)(RR7_VP_BASE_BYTES*((rr7_time.pair_index&1u)?2u:1u)),
            (unsigned long long)rr7_vp_storage_bytes(),
            RR7_DRAW_BASE_RECORDS*((rr7_time.pair_index&1u)?2u:1u),
            rr7_draw_storage_records());
        for(unsigned mode=0;mode<2;mode++) {
            fprintf(f,"%s[",mode?",":"");
            for(unsigned i=0;i<4;i++) {
                unsigned long long end=atomic_load_explicit(&rr7_vp_capacity_counters[mode][i],memory_order_acquire);
                fprintf(f,"%s%llu",i?",":"",end-rr7_time.capacity_start_entries[mode][i]);
            }
            fprintf(f,"]");
        }
        fprintf(f,"],\n");
    }
    fprintf(f, "\"owner_tid\":%u,\"foreign_calls\":%u,\"frequency\":%llu,\"start_qpc\":%llu,\"end_qpc\":%llu,\n",
        atomic_load(&rr7_time.owner), atomic_load(&rr7_time.foreign_calls), rr7_time.freq, rr7_time.start_qpc, rr7_time.end_qpc);
    fprintf(f, "\"requested_duration_ms\":%u,\"limit\":%u,\"completed_scopes\":%llu,\"open_scopes\":%u,\"max_depth\":%u,\"reason\":\"%s\",\n\"metrics\":[\n",
        rr7_time.duration_ms, rr7_time.limit, rr7_time.completed, rr7_time.depth, rr7_time.max_depth,
        rr7_time.reason == 1 ? "duration" : "scope_limit");
    for (unsigned i=0; i<RR7_T_PHASES; ++i) {
        const rr7_time_metric* m=&rr7_time.metrics[i];
        fprintf(f,"%s{\"name\":\"%s\",\"calls\":%llu,\"ticks\":%llu,\"min_ticks\":%llu,\"max_ticks\":%llu,\"outcomes_unknown_ok_fail_timeout\":[%llu,%llu,%llu,%llu],\"histogram_le_10us_100us_1ms_5ms_10ms_100ms_1s_above\":[",
            i ? ",\n" : "", rr7_time_names[i],m->calls,m->ticks,m->min_ticks,m->max_ticks,
            m->outcomes[0],m->outcomes[1],m->outcomes[2],m->outcomes[3]);
        for(unsigned j=0;j<8;j++)fprintf(f,"%s%llu",j?",":"",m->histogram[j]);
        fprintf(f,"]}");
    }
    fprintf(f,"\n],\n\"texture_counter_overflow\":%u,\"texture_counters\":{",rr7_time.texture_counter_overflow);
    for (unsigned i=0;i<RR7_C_COUNTERS;++i)
        fprintf(f,"%s\"%s\":%llu",i?",":"",rr7_texture_counter_names[i],rr7_time.texture_counters[i]);
    fprintf(f,"}\n}\n");
    const int failed = ferror(f);
    const int close_failed = fclose(f);
    /* Only an owner with no open measured scope advances. Each output is
     * exclusive; any write failure stops the pair and restores the default. */
    if (rr7_time_pair_active() && !failed && !close_failed && rr7_time.pair_index < 4) {
        ++rr7_time.pair_index;
        if (!rr7_time_pair_path()) return;
        memset(rr7_time.metrics, 0, sizeof rr7_time.metrics);
        memset(rr7_time.texture_counters, 0, sizeof rr7_time.texture_counters);
        rr7_time.texture_counter_overflow = 0;
        rr7_time.started = rr7_time.closing = rr7_time.reason = 0;
        rr7_time.first_qpc = rr7_time.start_qpc = rr7_time.end_qpc = rr7_time.completed = 0;
        rr7_time.poll = rr7_time.max_depth = 0;
        atomic_store_explicit(&rr7_time.done, 0, memory_order_release);
    }
}
static rr7_time_scope rr7_time_begin_impl(unsigned phase)
{
    rr7_time_scope scope={0,phase,0};
    if (atomic_load_explicit(&rr7_time.init, memory_order_acquire) != 2) rr7_time_init();
    if (atomic_load_explicit(&rr7_time.init, memory_order_acquire) != 2 || !rr7_time.enabled ||
        atomic_load_explicit(&rr7_time.done,memory_order_acquire)) return scope;
    if(rr7_time_filtered(phase))return scope;
    unsigned tid=RR7_RSX_TIME_TID(), owner=atomic_load_explicit(&rr7_time.owner,memory_order_acquire);
    if (!owner) {
        unsigned zero=0; atomic_compare_exchange_strong_explicit(&rr7_time.owner,&zero,tid,memory_order_acq_rel,memory_order_acquire);
        owner=atomic_load_explicit(&rr7_time.owner,memory_order_acquire);
    }
    if(owner != tid) { atomic_fetch_add_explicit(&rr7_time.foreign_calls,1,memory_order_relaxed); return scope; }
    if (rr7_time.closing || phase >= RR7_T_PHASES) return scope;
    LARGE_INTEGER q; if(!RR7_RSX_TIME_QPC(&q) || q.QuadPart < 0)return scope;
    const unsigned long long now=(unsigned long long)q.QuadPart;
    if(!rr7_time.started) {
        if(rr7_time.capacity_pair && (phase!=RR7_T_RESERVE || !rr7_vp_capacity_boundary_ready())) return scope;
        if(!rr7_time.first_qpc)rr7_time.first_qpc=now;
        if ((now-rr7_time.first_qpc)*1000/rr7_time.freq < rr7_time.delay_ms) return scope;
        if(rr7_time.gate[0]) {
            if((rr7_time.poll++ & 63u) != 0)return scope;
            DWORD attrs=GetFileAttributesA(rr7_time.gate);
            if(attrs==INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_DIRECTORY))return scope;
        }
        if(rr7_time.dsp_mixer_pair) {
            for(unsigned i=0;i<3;i++)rr7_time.mixer_start_entries[i]=atomic_load_explicit(&g_rr7_dsp_mixer_entries[i],memory_order_acquire);
            atomic_store_explicit(&g_rr7_dsp_mixer_override,(int)(rr7_time.pair_index&1u),memory_order_release);
            atomic_store_explicit(&g_rr7_dsp_mixer_measure,1,memory_order_release);
        }
        if(rr7_time.env_pair) {
            for(unsigned path=0;path<2;path++)for(unsigned i=0;i<RR7_ENV_FLAGS;i++)
                rr7_time.env_start_entries[path][i]=atomic_load_explicit(&rr7_env_entries[path][i],memory_order_acquire);
            atomic_store_explicit(&rr7_env_override,(int)(rr7_time.pair_index&1u),memory_order_release);
            atomic_store_explicit(&rr7_env_measure,1,memory_order_release);
        }
        if(rr7_time.capacity_pair) {
            for(unsigned mode=0;mode<2;mode++)for(unsigned i=0;i<4;i++)
                rr7_time.capacity_start_entries[mode][i]=atomic_load_explicit(&rr7_vp_capacity_counters[mode][i],memory_order_acquire);
            atomic_store_explicit(&rr7_vp_capacity_override,(int)(rr7_time.pair_index&1u),memory_order_release);
            atomic_store_explicit(&rr7_vp_capacity_measure,1,memory_order_release);
        }
        if(rr7_time.dsp_direct_pair) {
            for(unsigned i=0;i<3;i++)rr7_time.dsp_direct_start_entries[i]=rr7_dsp_direct_get_entries(i);
            rr7_dsp_direct_set_mode((int)(rr7_time.pair_index&1u));
            rr7_dsp_direct_set_measure(1);
        }
        if(rr7_time.vertex_plan_pair)
            memcpy(rr7_time.vertex_plan_start_entries,rr7_vertex_plan_entries,sizeof(rr7_vertex_plan_entries));
        rr7_time.started=1;rr7_time.start_qpc=now;
    }
    scope.start=now;scope.valid=1;
    ++rr7_time.depth;if(rr7_time.depth>rr7_time.max_depth)rr7_time.max_depth=rr7_time.depth;
    return scope;
}
static rr7_time_scope rr7_time_begin(unsigned phase)
{
    /* Disabled steady-state path performs no Win32/QPC/file calls. Preserve
     * incidental host error state around enabled diagnostic work. */
    if(atomic_load_explicit(&rr7_time.init,memory_order_acquire)==2 &&
       (!rr7_time.enabled || atomic_load_explicit(&rr7_time.done,memory_order_acquire) || rr7_time_filtered(phase))) {
        rr7_time_scope t={0,phase,0};return t;
    }
    const DWORD error=GetLastError();const int e=errno;
    rr7_time_scope t=rr7_time_begin_impl(phase);
    errno=e;SetLastError(error);return t;
}
static void rr7_time_end_impl(rr7_time_scope scope, unsigned outcome)
{
    if(!scope.valid)return;
    LARGE_INTEGER q; q.QuadPart=(LONGLONG)scope.start; RR7_RSX_TIME_QPC(&q);
    unsigned long long now=(unsigned long long)q.QuadPart;
    const unsigned long long delta=now>=scope.start ? now-scope.start : 0;
    rr7_time_metric* m=&rr7_time.metrics[scope.phase];
    ++m->calls;m->ticks+=delta;if(m->calls==1 || delta<m->min_ticks)m->min_ticks=delta;
    if(delta>m->max_ticks)m->max_ticks=delta;
    ++m->outcomes[outcome<4?outcome:RR7_T_UNKNOWN];
    const unsigned long long us=delta*1000000/rr7_time.freq;
    const unsigned limits[7]={10,100,1000,5000,10000,100000,1000000};
    unsigned bin=0;while(bin<7 && us>limits[bin])++bin;++m->histogram[bin];
    ++rr7_time.completed;--rr7_time.depth;rr7_time.end_qpc=now;
    if(!rr7_time.closing && ((now-rr7_time.start_qpc)*1000/rr7_time.freq>=rr7_time.duration_ms || rr7_time.completed>=rr7_time.limit)) {
        rr7_time.closing=1;rr7_time.reason=rr7_time.completed>=rr7_time.limit?2:1;
    }
    if(rr7_time.closing && !rr7_time.depth)rr7_time_write();
}
static void rr7_time_end(rr7_time_scope scope, unsigned outcome)
{
    if(!scope.valid)return;
    const DWORD error=GetLastError();const int e=errno;
    rr7_time_end_impl(scope,outcome);errno=e;SetLastError(error);
}
static HRESULT rr7_time_signal(ID3D12CommandQueue* q,ID3D12Fence* f,UINT64 value)
{rr7_time_scope t=rr7_time_begin(RR7_T_SIGNAL);HRESULT r=q->lpVtbl->Signal(q,f,value);rr7_time_end(t,SUCCEEDED(r)?RR7_T_OK:RR7_T_FAIL);return r;}
static HRESULT rr7_time_set_event(ID3D12Fence* f,UINT64 value,HANDLE event)
{rr7_time_scope t=rr7_time_begin(RR7_T_SET_EVENT);HRESULT r=f->lpVtbl->SetEventOnCompletion(f,value,event);rr7_time_end(t,SUCCEEDED(r)?RR7_T_OK:RR7_T_FAIL);return r;}
static DWORD rr7_time_wait(HANDLE event,DWORD ms)
{rr7_time_scope t=rr7_time_begin(RR7_T_WAIT);DWORD r=WaitForSingleObject(event,ms);rr7_time_end(t,r==WAIT_OBJECT_0?RR7_T_OK:r==WAIT_TIMEOUT?RR7_T_TIMEOUT:RR7_T_FAIL);return r;}
static void rr7_time_execute(ID3D12CommandQueue* q,UINT n,ID3D12CommandList* const* lists)
{rr7_time_scope t=rr7_time_begin(RR7_T_EXECUTE);q->lpVtbl->ExecuteCommandLists(q,n,lists);rr7_time_end(t,RR7_T_UNKNOWN);}
static HRESULT rr7_time_close(ID3D12GraphicsCommandList* list)
{rr7_time_scope t=rr7_time_begin(RR7_T_CLOSE);HRESULT r=list->lpVtbl->Close(list);rr7_time_end(t,SUCCEEDED(r)?RR7_T_OK:RR7_T_FAIL);return r;}
static HRESULT rr7_time_reset_alloc(ID3D12CommandAllocator* a)
{rr7_time_scope t=rr7_time_begin(RR7_T_RESET_ALLOC);HRESULT r=a->lpVtbl->Reset(a);rr7_time_end(t,SUCCEEDED(r)?RR7_T_OK:RR7_T_FAIL);return r;}
static HRESULT rr7_time_reset_list(ID3D12GraphicsCommandList* list,ID3D12CommandAllocator* a,ID3D12PipelineState* pso)
{rr7_time_scope t=rr7_time_begin(RR7_T_RESET_LIST);HRESULT r=list->lpVtbl->Reset(list,a,pso);rr7_time_end(t,SUCCEEDED(r)?RR7_T_OK:RR7_T_FAIL);return r;}
#include "rr7_present_counter.inc"
static HRESULT rr7_time_present(IDXGISwapChain3* swap,UINT interval,UINT flags)
{rr7_time_scope t=rr7_time_begin(RR7_T_PRESENT);HRESULT r=swap->lpVtbl->Present(swap,interval,flags);rr7_present_note(r);rr7_time_end(t,SUCCEEDED(r)?RR7_T_OK:RR7_T_FAIL);return r;}

/* These wrappers observe existing calls once; they never substitute outcomes. */
static HRESULT rr7_time_texture_alloc(unsigned phase, ID3D12Device* device,
    const D3D12_HEAP_PROPERTIES* heap, D3D12_HEAP_FLAGS flags,
    const D3D12_RESOURCE_DESC* desc, D3D12_RESOURCE_STATES state,
    const D3D12_CLEAR_VALUE* clear, REFIID iid, void** resource)
{ rr7_time_scope t=rr7_time_begin(phase);
  HRESULT result=device->lpVtbl->CreateCommittedResource(device,heap,flags,desc,state,clear,iid,resource);
  rr7_time_end(t,SUCCEEDED(result)?RR7_T_OK:RR7_T_FAIL);return result; }
static HRESULT rr7_time_texture_map(ID3D12Resource* resource, UINT subresource,
    const D3D12_RANGE* range, void** mapped)
{ rr7_time_scope t=rr7_time_begin(RR7_T_TEXTURE_MAP);
  HRESULT result=resource->lpVtbl->Map(resource,subresource,range,mapped);
  rr7_time_end(t,SUCCEEDED(result)?RR7_T_OK:RR7_T_FAIL);return result; }
static void rr7_time_srv_create(ID3D12Device* device, ID3D12Resource* resource,
    const D3D12_SHADER_RESOURCE_VIEW_DESC* desc, D3D12_CPU_DESCRIPTOR_HANDLE dest)
{ rr7_time_scope t=rr7_time_begin(RR7_T_SRV_CREATE);
  device->lpVtbl->CreateShaderResourceView(device,resource,desc,dest);
  rr7_time_end(t,RR7_T_UNKNOWN); }
