/* Opt-in, owner-thread HUD capture after profiling. Original pair modes keep
 * six images. Chain mode records mirrored quiet levels at empty segments.
 * Original resource, copy and GPU completion paths remain unchanged. */
#include "rr7_vm_read32_gate.h"
#include "rr7_ab10_audit_gate.h"
#ifndef RR7_CLOCK_CHAIN_HAS_STORE
#define RR7_CLOCK_CHAIN_HAS_STORE 0
#endif
#if RR7_CLOCK_CHAIN_HAS_STORE
#include "rr7_store_watch_gate.h"
#endif
#ifndef RR7_CLOCK_MS
#define RR7_CLOCK_MS GetTickCount64
#endif
#ifndef RR7_CLOCK_QPC
#define RR7_CLOCK_QPC QueryPerformanceCounter
#endif
#ifndef RR7_CLOCK_FREQ
#define RR7_CLOCK_FREQ QueryPerformanceFrequency
#endif
#ifndef RR7_CLOCK_TID
#define RR7_CLOCK_TID GetCurrentThreadId
#endif
#ifndef RR7_CLOCK_ATTRS
#define RR7_CLOCK_ATTRS GetFileAttributesA
#endif
/* Indexed assembly and the HUD clock share the renderer owner. */
static int rr7_ring_mode;
static unsigned long long rr7_ring_packets;
static struct {
    int enabled, started, done, mode, index, copy_this_render, vertex_plan_pair, dsp_direct_pair;
    int chain_pair, chain_dsp_components, baseline_only, ab10_pair, hot7988_pair, ring_pair, stage, applied_stage;
    unsigned poll;
    DWORD owner;
    u64 start_ms, next_ms;
    LARGE_INTEGER freq, render_qpc, copy_qpc, complete_qpc, chain_due_qpc;
    char directory[512], gate[512];
} rr7_clock = { .applied_stage=-1 };
static unsigned rr7_clock_chain_blocks(void)
{ return RR7_CLOCK_CHAIN_HAS_STORE ? 8u : 6u; }
static int rr7_clock_chain_level(unsigned stage)
{
    static const int without_store[]={0,1,2,2,1,0};
    static const int with_store[]={0,1,2,3,3,2,1,0};
    return RR7_CLOCK_CHAIN_HAS_STORE ? with_store[stage] : without_store[stage];
}
static int rr7_clock_chain_read_mode(int level)
{ return rr7_clock.baseline_only || rr7_clock.chain_dsp_components ? 1 : level>=1; }
static int rr7_clock_chain_dsp_mode(int level)
{
    static const int components_modes[]={0,2,1};
    return rr7_clock.baseline_only ? 0 : rr7_clock.chain_dsp_components ? components_modes[level] : level>=2;
}
static int rr7_clock_store_mode(void)
{
#if RR7_CLOCK_CHAIN_HAS_STORE
    return rr7_store_watch_get_mode();
#else
    return -1;
#endif
}
static int rr7_clock_store_measure(void)
{
#if RR7_CLOCK_CHAIN_HAS_STORE
    return rr7_store_watch_is_measuring();
#else
    return 0;
#endif
}
static int rr7_clock_store_diagnostics(void)
{
#if RR7_CLOCK_CHAIN_HAS_STORE
    return rr7_store_watch_diagnostics_active();
#else
    return 0;
#endif
}
static int rr7_clock_ab10_mode(int level) { return level==1; }
static int rr7_clock_chain_adopted(void)
{
    int level=rr7_clock_chain_level((unsigned)rr7_clock.stage);
    return rr7_clock.applied_stage==rr7_clock.stage
        && rr7_vm_read32_get_mode()==rr7_clock_chain_read_mode(level)
        && !rr7_vm_read32_is_measuring() && !rr7_vm_read32_diagnostics_active()
        && rr7_dsp_direct_get_mode()==rr7_clock_chain_dsp_mode(level)
        && !rr7_dsp_direct_is_measuring() && !rr7_dsp_direct_unavailable()
        && rr7_clock_store_mode()==(RR7_CLOCK_CHAIN_HAS_STORE ? level>=3 : -1)
        && (!rr7_clock.ab10_pair || (rr7_ab10_cache_available() && rr7_ab10_cache_get_mode()==rr7_clock_ab10_mode(level)))
        && (!rr7_clock.hot7988_pair || (rr7_7988_cache_available() && rr7_ab10_cache_get_mode()==1
            && rr7_7988_cache_get_mode()==rr7_clock_ab10_mode(level)))
        && (!rr7_clock.ring_pair || (rr7_ab10_cache_get_mode()==1 && rr7_7988_cache_get_mode()==0
            && rr7_ring_mode==rr7_clock_ab10_mode(level)))
        && !rr7_clock_store_measure() && !rr7_clock_store_diagnostics();
}
static int rr7_clock_apply_chain(void)
{
    int level=rr7_clock_chain_level((unsigned)rr7_clock.stage);
    rr7_vm_read32_set_measure(0); rr7_dsp_direct_set_measure(0);
#if RR7_CLOCK_CHAIN_HAS_STORE
    rr7_store_watch_set_measure(0);
#endif
    rr7_vm_read32_set_mode(rr7_clock_chain_read_mode(level)); rr7_dsp_direct_set_mode(rr7_clock_chain_dsp_mode(level));
#if RR7_CLOCK_CHAIN_HAS_STORE
    rr7_store_watch_set_mode(level>=3);
#endif
    if(rr7_clock.ab10_pair) rr7_ab10_cache_set_mode(rr7_clock_ab10_mode(level));
    if(rr7_clock.hot7988_pair) rr7_7988_cache_set_mode(rr7_clock_ab10_mode(level));
    if(rr7_clock.ring_pair) rr7_ring_mode=rr7_clock_ab10_mode(level);
    rr7_clock.mode=level; rr7_clock.applied_stage=rr7_clock.stage;
    rr7_clock.next_ms=RR7_CLOCK_MS()+1000u;
    LARGE_INTEGER q;
    if(!RR7_CLOCK_QPC(&q) || q.QuadPart<0) return 0;
    rr7_clock.chain_due_qpc.QuadPart=q.QuadPart+rr7_clock.freq.QuadPart;
    return 1;
}
__attribute__((constructor)) static void rr7_clock_launch_config(void)
{
    DWORD error=GetLastError(); int eno=errno;
    const char* enabled=getenv("RR7_CLOCK_CAPTURE");
    if (rr7_vp_exact_one(enabled)) {
        const char* directory=getenv("RR7_CLOCK_CAPTURE_DIR");
        const char* gate=getenv("RR7_CLOCK_CAPTURE_GATE");
        if (directory && *directory && strlen(directory)<470 && gate && *gate
            && strlen(gate)<sizeof(rr7_clock.gate)) {
            strcpy(rr7_clock.directory,directory); strcpy(rr7_clock.gate,gate);
            rr7_clock.enabled=1;
            rr7_clock.vertex_plan_pair=rr7_vp_exact_one(getenv("RR7_CLOCK_VERTEX_PLAN_PAIR"));
            rr7_clock.dsp_direct_pair=rr7_vp_exact_one(getenv("RR7_CLOCK_DSP_DIRECT_PAIR"));
            rr7_clock.chain_pair=rr7_vp_exact_one(getenv("RR7_CLOCK_CHAIN_PAIR"));
            rr7_clock.chain_dsp_components=rr7_vp_exact_one(getenv("RR7_CLOCK_CHAIN_DSP_COMPONENTS"));
            rr7_clock.baseline_only=rr7_vp_exact_one(getenv("RR7_CLOCK_BASELINE_ONLY"));
            rr7_clock.ab10_pair=rr7_vp_exact_one(getenv("RR7_CLOCK_AB10_PAIR"));
            rr7_clock.hot7988_pair=rr7_vp_exact_one(getenv("RR7_CLOCK_7988_PAIR"));
            rr7_clock.ring_pair=rr7_vp_exact_one(getenv("RR7_CLOCK_RING_PAIR"));
            if((rr7_clock.ab10_pair || rr7_clock.hot7988_pair || rr7_clock.ring_pair) && !rr7_clock.baseline_only) rr7_clock.enabled=0;
            if(rr7_clock.ring_pair && (rr7_clock.ab10_pair || rr7_clock.hot7988_pair)) rr7_clock.enabled=0;
            if(rr7_clock.ab10_pair && rr7_clock.hot7988_pair) rr7_clock.enabled=0;
            if(rr7_clock.baseline_only && (!rr7_clock.chain_pair || !rr7_clock.chain_dsp_components || RR7_CLOCK_CHAIN_HAS_STORE)) rr7_clock.enabled=0;
            if(rr7_clock.chain_dsp_components && (!rr7_clock.chain_pair || RR7_CLOCK_CHAIN_HAS_STORE)) rr7_clock.enabled=0;
            if(rr7_clock.vertex_plan_pair + rr7_clock.dsp_direct_pair + rr7_clock.chain_pair > 1) rr7_clock.enabled=0;
        }
    }
    rr7_present_counter.enabled=rr7_clock.enabled&&rr7_clock.baseline_only;
    errno=eno; SetLastError(error);
}
static void rr7_clock_stop(const char* reason)
{
    DWORD error=GetLastError(); int eno=errno;
    rr7_clock.done=1; rr7_clock.copy_this_render=0;
    if (rr7_clock.chain_pair) {
        rr7_vm_read32_set_measure(0); rr7_vm_read32_set_mode(-1);
        rr7_dsp_direct_set_measure(0); rr7_dsp_direct_set_mode(-1);
#if RR7_CLOCK_CHAIN_HAS_STORE
        rr7_store_watch_set_measure(0); rr7_store_watch_set_mode(-1);
#endif
    } else if (rr7_clock.dsp_direct_pair) {
        rr7_dsp_direct_set_measure(0); rr7_dsp_direct_set_mode(-1);
    } else if (rr7_clock.vertex_plan_pair)
        atomic_store_explicit(&rr7_vertex_plan_override,-1,memory_order_release);
    else atomic_store_explicit(&rr7_vp_capacity_override,-1,memory_order_release);
    if(rr7_clock.ab10_pair) rr7_ab10_cache_set_mode(-1);
    if(rr7_clock.hot7988_pair) rr7_7988_cache_set_mode(0);
    if(rr7_clock.ring_pair) rr7_ring_mode=0;
    if(rr7_clock.baseline_only && strcmp(reason,"complete")==0) rr7_ab10_audit_request();
    fprintf(stderr,"[RR7-clock] stopped reason=%s mode=%d images=%d\n",
            reason,rr7_clock.mode,rr7_clock.index);
    errno=eno; SetLastError(error);
}
static int rr7_clock_profiler_idle(void)
{
    if (!rr7_time.enabled) return 1;
    if (!atomic_load_explicit(&rr7_time.done,memory_order_acquire) || rr7_time.depth) return 0;
    return !rr7_time_pair_active() || rr7_time.pair_index==4;
}
static void rr7_clock_select_empty_impl(void)
{
    if (!rr7_clock_profiler_idle() || !rr7_vp_capacity_boundary_ready()) return;
    if (rr7_clock.chain_pair && (!rr7_vp_configured_large || !rr7_vp_storage_large)) return;
    if (!rr7_clock.started) {
        if (rr7_clock.poll++ & 15u) return;
        DWORD gate_attributes=RR7_CLOCK_ATTRS(rr7_clock.gate);
        if (gate_attributes==INVALID_FILE_ATTRIBUTES ||
            (gate_attributes & FILE_ATTRIBUTE_DIRECTORY)) return;
        rr7_clock.owner=RR7_CLOCK_TID();
        if (!rr7_clock.owner || !RR7_CLOCK_FREQ(&rr7_clock.freq)
            || rr7_clock.freq.QuadPart<=0) { rr7_clock_stop("clock_unavailable"); return; }
        rr7_clock.started=1; rr7_clock.start_ms=RR7_CLOCK_MS();
        rr7_clock.next_ms=rr7_clock.start_ms+2000u;
    }
    if (RR7_CLOCK_TID()!=rr7_clock.owner) return;
    if (RR7_CLOCK_MS()-rr7_clock.start_ms>(rr7_clock.chain_pair?90000u:60000u)) { rr7_clock_stop("deadline"); return; }
    if (rr7_clock.chain_pair) {
        if(rr7_clock.applied_stage!=rr7_clock.stage && !rr7_clock_apply_chain()) { rr7_clock_stop("qpc_unavailable"); return; }
    } else if (rr7_clock.dsp_direct_pair)
        rr7_dsp_direct_set_mode(rr7_clock.mode);
    else if (rr7_clock.vertex_plan_pair)
        atomic_store_explicit(&rr7_vertex_plan_override,rr7_clock.mode,memory_order_release);
    else atomic_store_explicit(&rr7_vp_capacity_override,rr7_clock.mode,memory_order_release);
}
static void rr7_clock_select_empty(void)
{
    if (!rr7_clock.enabled || rr7_clock.done || !rr7_vp_capacity_boundary_ready()
        || !rr7_clock_profiler_idle()) return;
    DWORD error=GetLastError(); int eno=errno;
    rr7_clock_select_empty_impl(); errno=eno; SetLastError(error);
}
static void rr7_clock_begin_render(int barrier, int display)
{
    if (!rr7_clock.enabled || rr7_clock.done || !rr7_clock.started) return;
    DWORD error=GetLastError(); int eno=errno;
    if (RR7_CLOCK_TID()!=rr7_clock.owner) { errno=eno; SetLastError(error); return; }
    rr7_clock.copy_this_render=0;
    if(rr7_clock.baseline_only && (rr7_present_counter.invalid || !rr7_present_counter.count || rr7_present_counter.qpc<=0)) { rr7_clock_stop("present_counter_unavailable"); errno=eno; SetLastError(error); return; }
    if (!barrier && display && rr7_clock_profiler_idle()
        && rr7_vp_segment_bytes()==RR7_VP_BASE_BYTES*(((rr7_clock.vertex_plan_pair||rr7_clock.dsp_direct_pair||rr7_clock.chain_pair)?rr7_vp_configured_large:rr7_clock.mode)?2u:1u)
        && rr7_draw_segment_records()==RR7_DRAW_BASE_RECORDS*(((rr7_clock.vertex_plan_pair||rr7_clock.dsp_direct_pair||rr7_clock.chain_pair)?rr7_vp_configured_large:rr7_clock.mode)?2u:1u)
        && (!rr7_clock.vertex_plan_pair || atomic_load_explicit(&rr7_vertex_plan_override,memory_order_acquire)==rr7_clock.mode)
        && (!rr7_clock.dsp_direct_pair || (rr7_dsp_direct_get_mode()==rr7_clock.mode && !rr7_dsp_direct_is_measuring()))
        && (!rr7_clock.chain_pair || rr7_clock_chain_adopted())
        && RR7_CLOCK_MS()>=rr7_clock.next_ms) {
        if (RR7_CLOCK_QPC(&rr7_clock.render_qpc)) {
            /* GetTickCount64 has coarse resolution. QPC enforces the actual
             * settle/spacing deadline before allowing the copy. */
            if(!rr7_clock.chain_pair || rr7_clock.render_qpc.QuadPart>=rr7_clock.chain_due_qpc.QuadPart) rr7_clock.copy_this_render=1;
        }
        else rr7_clock_stop("qpc_unavailable");
    }
    errno=eno; SetLastError(error);
}
static void rr7_clock_mark_copy(void)
{
    if (!rr7_clock.enabled || rr7_clock.done || !rr7_clock.copy_this_render) return;
    DWORD error=GetLastError(); int eno=errno;
    if (RR7_CLOCK_TID()==rr7_clock.owner && !RR7_CLOCK_QPC(&rr7_clock.copy_qpc)) rr7_clock_stop("qpc_unavailable");
    errno=eno; SetLastError(error);
}
static int rr7_clock_write_bmp(const unsigned char* rgba,u32 pitch,u32 w,u32 h,const char* path)
{
    if (!rgba || !w || !h || w>8192 || h>8192 || pitch<(u64)w*4u) return 0;
    u32 rowbytes=(w*3u+3u)&~3u, size=rowbytes*h;
    unsigned char* row=(unsigned char*)malloc(rowbytes);
    if (!row) return 0;
    FILE* f=fopen(path,"wbx");
    if (!f) { free(row); return 0; }
    unsigned char hdr[54]={0}; u32 fields[7]={size+54u,54u,40u,w,h,size,0};
    hdr[0]='B';hdr[1]='M'; hdr[26]=1;hdr[28]=24;
    const unsigned offsets[6]={2,10,14,18,22,34};
    for(unsigned i=0;i<6;i++) for(unsigned b=0;b<4;b++) hdr[offsets[i]+b]=(unsigned char)(fields[i]>>(8u*b));
    int ok=fwrite(hdr,1,sizeof(hdr),f)==sizeof(hdr);
    memset(row,0,rowbytes);
    for(u32 y=h;ok && y>0;y--) {
        const unsigned char* source=rgba+(u64)(y-1)*pitch;
        for(u32 x=0;x<w;x++) { row[3*x]=source[4*x+2];row[3*x+1]=source[4*x+1];row[3*x+2]=source[4*x]; }
        ok=fwrite(row,1,rowbytes,f)==rowbytes;
    }
    if(fclose(f)) ok=0; free(row); return ok;
}
static void rr7_clock_finish_capture(const void* rgba,u32 pitch,u32 w,u32 h)
{
    if (!rr7_clock.enabled || !rr7_clock.copy_this_render || rr7_clock.done) return;
    DWORD error=GetLastError(); int eno=errno;
    if (RR7_CLOCK_TID()!=rr7_clock.owner) { errno=eno; SetLastError(error); return; }
    char bmp[512],meta[512];
    if (!RR7_CLOCK_QPC(&rr7_clock.complete_qpc)
        || rr7_clock.complete_qpc.QuadPart<rr7_clock.copy_qpc.QuadPart
        || rr7_clock.copy_qpc.QuadPart<rr7_clock.render_qpc.QuadPart) {
        rr7_clock_stop("qpc_order"); goto finished;
    }
    if(rr7_clock.chain_pair && !rr7_clock_chain_adopted()) { rr7_clock_stop("selector_changed"); goto finished; }
    snprintf(bmp,sizeof(bmp),rr7_clock.chain_pair?"%s/chain_%d_%d.bmp":"%s/clock_%d_%d.bmp",rr7_clock.directory,rr7_clock.chain_pair?rr7_clock.stage:rr7_clock.mode,rr7_clock.index);
    snprintf(meta,sizeof(meta),rr7_clock.chain_pair?"%s/chain_%d_%d.json":"%s/clock_%d_%d.json",rr7_clock.directory,rr7_clock.chain_pair?rr7_clock.stage:rr7_clock.mode,rr7_clock.index);
    if (!rr7_clock_write_bmp((const unsigned char*)rgba,pitch,w,h,bmp)) {
        rr7_clock_stop("image_unavailable"); goto finished;
    }
    FILE* f; f=fopen(meta,"wbx");
    if (!f) { rr7_clock_stop("metadata_unavailable"); goto finished; }
    static const char* const levels[]={"reference","read32","dsp_direct","store_watch"};
    static const char* const components[]={"dsp_reference","b488_direct","expanded_dsp"};
    int ok; ok=fprintf(f,"{\"schema\":1,\"complete\":true,\"variant\":\"%s\",\"mode\":%d,\"index\":%d,"
        "\"chain_pair\":%d,\"chain_has_store\":%d,\"chain_dsp_components\":%s,\"stage\":%d,\"level\":%d,\"store_watch_mode\":%d,\"store_watch_measure\":%d,\"store_watch_diagnostics\":%d,"
        "\"ring_pair\":%s,\"ring_mode\":%d,\"ring_packets\":%llu,"
        "\"hot7988_pair\":%s,\"hot7988_mode\":%d,\"hot7988_admitted\":%llu,\"hot7988_fallback\":%llu,"
        "\"ab10_cache_pair\":%s,\"ab10_cache_mode\":%d,\"ab10_cache_available\":%d,\"baseline_only\":%s,\"present_count\":%llu,\"present_qpc\":%lld,\"present_invalid\":%d,\"owner_tid\":%lu,\"width\":%u,\"height\":%u,\"vp_capacity_bytes\":%llu,\"draw_capacity_records\":%u,"
        "\"vertex_plan_pair\":%d,\"vertex_plan_mode\":%d,\"dsp_direct_pair\":%d,\"dsp_direct_mode\":%d,\"dsp_direct_measure\":%d,\"dsp_direct_unavailable\":%d,\"vm_read32_mode\":%d,\"vm_read32_measure\":%d,\"vm_read32_diagnostics\":%d,\"frequency\":%lld,\"render_qpc\":%lld,\"copy_qpc\":%lld,\"complete_qpc\":%lld,"
        "\"sampling\":\"Internal backbuffer after composite, verified GPU completion before Map; renderer record latency and readback perturb timing\"}\n",
        rr7_clock.chain_pair?(rr7_clock.ring_pair?(rr7_ring_mode?"indexed_ring":"baseline"):rr7_clock.hot7988_pair?(rr7_clock_ab10_mode(rr7_clock.mode)?"7988_specialized":"baseline"):rr7_clock.ab10_pair?(rr7_clock_ab10_mode(rr7_clock.mode)?"ab10_specialized":"baseline"):rr7_clock.baseline_only?"baseline":rr7_clock.chain_dsp_components?components[rr7_clock.mode]:levels[rr7_clock.mode]):(rr7_clock.mode?"candidate":"baseline"),rr7_clock.mode,rr7_clock.index,
        rr7_clock.chain_pair,RR7_CLOCK_CHAIN_HAS_STORE,rr7_clock.chain_dsp_components?"true":"false",rr7_clock.chain_pair?rr7_clock.stage:-1,rr7_clock.chain_pair?rr7_clock.mode:-1,rr7_clock_store_mode(),rr7_clock_store_measure(),rr7_clock_store_diagnostics(),
        rr7_clock.ring_pair?"true":"false",rr7_ring_mode,rr7_ring_packets,
        rr7_clock.hot7988_pair?"true":"false",rr7_7988_cache_get_mode(),rr7_7988_count(1),rr7_7988_count(0),
        rr7_clock.ab10_pair?"true":"false",rr7_ab10_cache_get_mode(),rr7_ab10_cache_available(),
        rr7_clock.baseline_only?"true":"false",rr7_clock.baseline_only?rr7_present_counter.count:0ull,
        (long long)(rr7_clock.baseline_only?rr7_present_counter.qpc:0),rr7_clock.baseline_only?rr7_present_counter.invalid:0,
        (unsigned long)rr7_clock.owner,w,h,
        (unsigned long long)rr7_vp_segment_bytes(),rr7_draw_segment_records(),
        rr7_clock.vertex_plan_pair,rr7_clock.vertex_plan_pair?rr7_clock.mode:-1,
        rr7_clock.dsp_direct_pair,rr7_dsp_direct_get_mode(),rr7_dsp_direct_is_measuring(),rr7_dsp_direct_unavailable(),rr7_vm_read32_get_mode(),rr7_vm_read32_is_measuring(),rr7_vm_read32_diagnostics_active(),
        (long long)rr7_clock.freq.QuadPart,(long long)rr7_clock.render_qpc.QuadPart,
        (long long)rr7_clock.copy_qpc.QuadPart,(long long)rr7_clock.complete_qpc.QuadPart)>0;
    if(fclose(f)) ok=0;
    if(!ok) { rr7_clock_stop("metadata_write"); goto finished; }
    rr7_clock.copy_this_render=0;
    if(rr7_clock.chain_pair) {
        if(++rr7_clock.index==2) {
            if((unsigned)rr7_clock.stage+1u==rr7_clock_chain_blocks()) { rr7_clock_stop("complete"); goto finished; }
            ++rr7_clock.stage; rr7_clock.index=0;
        } else {
            rr7_clock.next_ms=RR7_CLOCK_MS()+5000u;
            rr7_clock.chain_due_qpc.QuadPart=rr7_clock.complete_qpc.QuadPart+5*rr7_clock.freq.QuadPart;
        }
    } else if (++rr7_clock.index==3) {
        if (rr7_clock.mode==1) { rr7_clock_stop("complete"); goto finished; }
        rr7_clock.mode=1;rr7_clock.index=0;rr7_clock.next_ms=RR7_CLOCK_MS()+2000u;
    } else rr7_clock.next_ms=RR7_CLOCK_MS()+10000u;
finished:
    errno=eno; SetLastError(error);
}
