/* Diagnostic only, called solely by the serialized FIFO consumer before
 * existing method routing. Raw handles are not treated as object classes.
 * No guest reads/writes, GPU calls, events, waits or FIFO-state updates here. */
#define GCM_TRANSFER_MAX_RECORDS 32768u
typedef struct {
    u64 ns, ordinal;
    u32 packet_io, arg_ea, pass_put, subchannel, method, data, binding;
} gcm_transfer_record;
typedef struct {
    int init, enabled, started, done, gate_open;
    unsigned poll, count, limit;
    u64 ordinal;
    char path[1024], gate[1024];
    u32 bindings[8], binding_mask, initial_bindings[8], initial_mask;
    u32 initial_2d[6], initial_3089[14], initial_309e[4];
    gcm_transfer_record* rows;
} gcm_transfer_observer;
static gcm_transfer_observer s_transfer_observer;
_Static_assert(sizeof(s_gcm2d) == 24, "observer NV3062 snapshot layout");
_Static_assert(sizeof(s_nv3089) == 56, "observer NV3089 snapshot layout");
_Static_assert(sizeof(s_nv309e) == 16, "observer NV309E snapshot layout");

static int gcm_transfer_observer_enabled(void)
{
    gcm_transfer_observer* o = &s_transfer_observer;
    if (!o->init) {
        const char* p = getenv("RR7_TRANSFER_CAPTURE_PATH");
        const char* g = getenv("RR7_TRANSFER_CAPTURE_GATE");
        const char* l = getenv("RR7_TRANSFER_CAPTURE_LIMIT");
        o->init = 1;
        if (!p || !*p || strlen(p) >= sizeof(o->path) ||
            (g && strlen(g) >= sizeof(o->gate))) return 0;
        strcpy(o->path, p);
        if (g) strcpy(o->gate, g);
        o->limit = GCM_TRANSFER_MAX_RECORDS;
        if (l && *l) {
            char* end;
            unsigned long n = strtoul(l, &end, 10);
            if (*end || !n || n > GCM_TRANSFER_MAX_RECORDS) return 0;
            o->limit = (unsigned)n;
        }
        o->rows = calloc(o->limit, sizeof(*o->rows));
        if (!o->rows) return 0;
        o->enabled = 1;
    }
    return o->enabled && !o->done;
}

static void gcm_transfer_array(FILE* f, const u32* data, unsigned n)
{
    fputc('[', f);
    for (unsigned i = 0; i < n; ++i) fprintf(f, "%s%u", i ? "," : "", data[i]);
    fputc(']', f);
}

static void gcm_transfer_finish(const char* reason)
{
    gcm_transfer_observer* o = &s_transfer_observer;
    if (o->done) return;
    o->done = 1;
    /* Exclusive creation preserves an existing evidence file. Output happens
     * once, after collection; no per-method logging or filesystem writes. */
    FILE* f = fopen(o->path, "wbx");
    if (!f) {
        fprintf(stderr, "[RR7-transfer] capture withheld: exclusive file open failed\n");
        free(o->rows); o->rows = NULL;
        return;
    }
    fprintf(f, "{\"schema\":1,\"capture_kind\":\"decoded-before-routing\","
               "\"reason\":\"%s\",\"limit\":%u,\"count\":%u,\"binding_mask\":%u,"
               "\"initial_bindings\":", reason, o->limit, o->count, o->initial_mask);
    gcm_transfer_array(f, o->initial_bindings, 8);
    fputs(",\"initial_nv3062_inline\":", f); gcm_transfer_array(f, o->initial_2d, 6);
    fputs(",\"initial_nv3089\":", f); gcm_transfer_array(f, o->initial_3089, 14);
    fputs(",\"initial_nv309e\":", f); gcm_transfer_array(f, o->initial_309e, 4);
    fputs(",\"records\":[\n", f);
    for (unsigned i = 0; i < o->count; ++i) {
        const gcm_transfer_record* r = &o->rows[i];
        fprintf(f, "%s{\"ns\":%llu,\"ordinal\":%llu,\"packet_io\":%u,\"arg_ea\":%u,"
                   "\"pass_put\":%u,\"subchannel\":%u,\"method\":%u,\"data\":%u,\"binding\":%u}",
                i ? ",\n" : "", (unsigned long long)r->ns,
                (unsigned long long)r->ordinal, r->packet_io, r->arg_ea,
                r->pass_put, r->subchannel, r->method, r->data, r->binding);
    }
    fputs("\n],\"complete\":true}\n", f);
    int ok = !ferror(f);
    if (fclose(f)) ok = 0;
    fprintf(stderr, "[RR7-transfer] %s count=%u reason=%s\n", ok ? "complete" : "file-write-failed", o->count, reason);
    free(o->rows); o->rows = NULL;
}

static int gcm_transfer_surface_method(u32 m)
{
    return m == 0x0200u || m == 0x0204u || m == 0x0208u || m == 0x020Cu ||
           m == 0x0210u || m == 0x0214u || m == 0x0218u || m == 0x021Cu ||
           m == 0x0288u || m == 0x028Cu || m == 0x1A20u;
}

static void gcm_transfer_observe(u32 subch, u32 method, u32 data,
                                 u32 packet_io, u32 arg_ea, u32 pass_put)
{
    gcm_transfer_observer* o = &s_transfer_observer;
    ++o->ordinal;
    if (subch >= 8u || (!subch && method && !gcm_transfer_surface_method(method))) return;
    if ((o->poll++ & 63u) == 0u) {
        int open = 1;
        if (o->gate[0]) { FILE* gate = fopen(o->gate, "rb"); open = gate != NULL; if (gate) fclose(gate); }
        o->gate_open = open;
        if (!open && o->started) { gcm_transfer_finish("gate-closed"); return; }
    }
    if (o->gate_open && !o->started) {
        o->started = 1;
        o->initial_mask = o->binding_mask;
        memcpy(o->initial_bindings, o->bindings, sizeof(o->initial_bindings));
        memcpy(o->initial_2d, &s_gcm2d, sizeof(o->initial_2d));
        memcpy(o->initial_3089, &s_nv3089, sizeof(o->initial_3089));
        memcpy(o->initial_309e, &s_nv309e, sizeof(o->initial_309e));
    }
    if (!method) { o->bindings[subch] = data; o->binding_mask |= 1u << subch; }
    if (!o->gate_open) return;
    gcm_transfer_record* r = &o->rows[o->count++];
    r->ns = get_timestamp_ns(); r->ordinal = o->ordinal;
    r->packet_io = packet_io; r->arg_ea = arg_ea; r->pass_put = pass_put;
    r->subchannel = subch; r->method = method; r->data = data; r->binding = o->bindings[subch];
    if (o->count == o->limit) gcm_transfer_finish("limit");
}
