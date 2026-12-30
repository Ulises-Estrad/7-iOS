/* Default-off joint VP and draw-record capacity experiment. Physical spacing stays
 * fixed during a process. Logical capacity changes only for an empty segment;
 * retiring a segment still requires the existing verified GPU completion. */
#include <stdatomic.h>
#include <errno.h>
#define RR7_VP_BASE_BYTES ((u64)MAX_VERTICES * 256u)
#define RR7_DRAW_BASE_RECORDS 2048u
static int rr7_vp_storage_large, rr7_vp_configured_large;
static u64 rr7_vp_segment_limit = RR7_VP_BASE_BYTES;
static u32 rr7_draw_segment_limit = RR7_DRAW_BASE_RECORDS;
static _Atomic int rr7_vp_capacity_override = -1;
static _Atomic int rr7_vp_capacity_measure;
static _Atomic unsigned long long rr7_vp_capacity_counters[2][4];
static int rr7_vp_exact_one(const char* s)
{ return s && s[0]=='1' && !s[1]; }
__attribute__((constructor)) static void rr7_vp_capacity_launch_config(void)
{
    DWORD error=GetLastError(); int eno=errno;
    rr7_vp_configured_large=rr7_vp_exact_one(getenv("RR7_VP_CAPACITY_LARGE"));
    rr7_vp_storage_large=rr7_vp_configured_large ||
        rr7_vp_exact_one(getenv("RR7_VP_STORAGE_LARGE"));
    errno=eno;SetLastError(error);
}
static u64 rr7_vp_storage_bytes(void)
{ return RR7_VP_BASE_BYTES * (rr7_vp_storage_large ? 2u : 1u); }
static u32 rr7_draw_storage_records(void)
{ return RR7_DRAW_BASE_RECORDS * (rr7_vp_storage_large ? 2u : 1u); }
static u32 rr7_draw_segment_records(void)
{ return rr7_draw_segment_limit; }
static int rr7_vp_capacity_boundary_ready(void)
{ return !s_d3d.draw_count && !s_d3d.vb_offset && !s_d3d.vp_vb_offset; }
static void rr7_vp_choose_segment_capacity(void)
{
    if (!rr7_vp_capacity_boundary_ready()) return;
    int mode=atomic_load_explicit(&rr7_vp_capacity_override,memory_order_acquire);
    if (mode<0) mode=rr7_vp_configured_large;
    rr7_vp_segment_limit=RR7_VP_BASE_BYTES *
        ((mode && rr7_vp_storage_large) ? 2u : 1u);
    rr7_draw_segment_limit=RR7_DRAW_BASE_RECORDS *
        ((mode && rr7_vp_storage_large) ? 2u : 1u);
}
static u64 rr7_vp_segment_bytes(void)
{ return rr7_vp_segment_limit; }
static void rr7_vp_capacity_count(unsigned id)
{
    if(id>=4 || !atomic_load_explicit(&rr7_vp_capacity_measure,memory_order_acquire)) return;
    unsigned mode=rr7_vp_segment_limit>RR7_VP_BASE_BYTES;
    atomic_fetch_add_explicit(&rr7_vp_capacity_counters[mode][id],1,memory_order_relaxed);
}
