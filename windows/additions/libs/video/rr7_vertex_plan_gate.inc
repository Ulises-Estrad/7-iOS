/* Default-off packet-local enabled-array decoder. The FIFO renderer owns RSX
 * state until its packet returns. Dense arrays retain the original path. */
static int rr7_vertex_plan_configured;
static _Atomic int rr7_vertex_plan_override = -1;
__attribute__((constructor)) static void rr7_vertex_plan_launch_config(void)
{
    DWORD error=GetLastError(); int eno=errno;
    rr7_vertex_plan_configured=rr7_vp_exact_one(getenv("RR7_VERTEX_PLAN"));
    errno=eno; SetLastError(error);
}

/* Only renderer-owned, valid vertex timing scopes increment these counters. */
static unsigned long long rr7_vertex_plan_entries[2][4];
