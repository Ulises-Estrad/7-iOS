#ifndef RSX_BATCH_OBSERVER_H
#define RSX_BATCH_OBSERVER_H

/* Included after the private renderer types. This optional observer copies the
 * original ordered batch before any replay filters or lowering. It does not
 * call GPU commands, change guest memory, or alter draw admission. */
#define RR7_BATCH_VP_VERT_STRIDE 256u /* The generic VP input is sixteen float4s. */
static int rr7_batch_observer_ready = -1;
static unsigned rr7_batch_observer_count;
static unsigned rr7_batch_observer_limit;
static u32 rr7_batch_observer_fp;
static const char* rr7_batch_observer_dir;
static u32 rr7_batch_depth[MAX_DRAWS][16];

static int rr7_batch_observer_enabled(void)
{
    if (rr7_batch_observer_ready < 0) {
        const char* fp = getenv("RR7_BATCH_CAPTURE_FP");
        const char* limit = getenv("RR7_BATCH_CAPTURE_LIMIT");
        rr7_batch_observer_dir = getenv("RR7_BATCH_CAPTURE_DIR");
        rr7_batch_observer_fp = fp ? (u32)strtoul(fp, NULL, 16) : 0;
        rr7_batch_observer_limit = limit ? (unsigned)strtoul(limit, NULL, 10) : 3u;
        if (rr7_batch_observer_limit > 4u) rr7_batch_observer_limit = 4u;
        rr7_batch_observer_ready = rr7_batch_observer_fp && rr7_batch_observer_dir
            && *rr7_batch_observer_dir && rr7_batch_observer_limit ? 1 : 0;
    }
    return rr7_batch_observer_ready && rr7_batch_observer_count < rr7_batch_observer_limit;
}

static void rr7_batch_record_observe(u32 slot, const D3D12DrawRecord* dr,
                                    const rsx_state* state)
{
    if (!rr7_batch_observer_enabled() || slot >= MAX_DRAWS || !dr || !state) return;
    u32* d = rr7_batch_depth[slot];
    d[0] = 1; d[1] = dr->begin_epoch; d[2] = dr->vs_hash;
    d[3] = (u32)state->depth_test_enable; d[4] = (u32)state->depth_mask;
    d[5] = state->depth_func; d[6] = (u32)state->stencil_test_enable;
    d[7] = state->stencil_func; d[8] = state->stencil_ref; d[9] = state->stencil_mask;
    d[10] = state->stencil_op_fail; d[11] = state->stencil_op_zfail;
    d[12] = state->stencil_op_zpass;
    d[13] = state->surface_zeta_offset;
    d[14] = state->surface_zeta_pitch;
    d[15] = state->surface_format;
}

static int rr7_batch_write(unsigned sequence, const char* suffix,
                           const void* bytes, size_t count)
{
    char path[2048];
    int length = snprintf(path, sizeof(path), "%s/batch_%02u_%s", rr7_batch_observer_dir, sequence, suffix);
    if (length < 0 || (size_t)length >= sizeof(path)) return 0;
    FILE* file = fopen(path, "wbx");
    if (!file) return 0;
    size_t written = count ? fwrite(bytes, 1, count, file) : 0;
    int closed = fclose(file);
    return written == count && closed == 0;
}

static void rr7_batch_observe(void)
{
    if (!rr7_batch_observer_enabled() || !s_d3d.draw_count || s_d3d.draw_count > MAX_DRAWS
        || s_d3d.vp_parity < 0 || s_d3d.vp_parity > 1) return;
    unsigned selected = 0;
    u32 slots = 0;
    for (u32 i = 0; i < s_d3d.draw_count; ++i) {
        const D3D12DrawRecord* dr = &s_d3d.draws[i];
        if (dr->is_vp && !dr->is_clear && dr->fp_addr == rr7_batch_observer_fp) ++selected;
        if (dr->is_vp && !dr->is_clear) {
            if (dr->cb_slot >= MAX_DRAWS) return;
            if (slots <= dr->cb_slot) slots = dr->cb_slot + 1;
        }
    }
    if (!selected || s_d3d.vp_vb_offset > (u64)MAX_VERTICES * RR7_BATCH_VP_VERT_STRIDE
        || s_d3d.vb_offset > (u64)MAX_VERTICES * VERTEX_STRIDE
        || (s_d3d.vp_vb_offset && !s_d3d.vp_vb_mapped)
        || (s_d3d.vb_offset && !s_d3d.vb_mapped)
        || (slots && (!s_d3d.vp_cb_mapped || !s_d3d.vp_fpcb_mapped))) return;
    unsigned sequence = rr7_batch_observer_count++;
    int ok = rr7_batch_write(sequence, "records.bin", s_d3d.draws,
                             (size_t)s_d3d.draw_count * sizeof(D3D12DrawRecord));
    ok &= rr7_batch_write(sequence, "original_depth.bin", rr7_batch_depth, sizeof(rr7_batch_depth));
    ok &= rr7_batch_write(sequence, "vertices.bin", s_d3d.vp_vb_mapped
        ? (u8*)s_d3d.vp_vb_mapped + (u64)s_d3d.vp_parity * MAX_VERTICES * RR7_BATCH_VP_VERT_STRIDE : NULL,
        (size_t)s_d3d.vp_vb_offset);
    ok &= rr7_batch_write(sequence, "legacy_vertices.bin", s_d3d.vb_mapped,
        (size_t)s_d3d.vb_offset);
    ok &= rr7_batch_write(sequence, "constants.bin", s_d3d.vp_cb_mapped
        ? (u8*)s_d3d.vp_cb_mapped + (u64)s_d3d.vp_parity * MAX_DRAWS * VP_CB_STRIDE : NULL,
        (size_t)slots * VP_CB_STRIDE);
    ok &= rr7_batch_write(sequence, "fragment_constants.bin", s_d3d.vp_fpcb_mapped
        ? (u8*)s_d3d.vp_fpcb_mapped + (u64)s_d3d.vp_parity * MAX_DRAWS * VP_FPCB_STRIDE : NULL,
        (size_t)slots * VP_FPCB_STRIDE);

    ID3DBlob* blobs[64]; unsigned blob_count = 0;
    for (u32 i = 0; i < s_d3d.draw_count; ++i) {
        ID3DBlob* blob = s_d3d.draws[i].vs_blob;
        if (!s_d3d.draws[i].is_vp || s_d3d.draws[i].is_clear || !blob) continue;
        unsigned j;
        for (j = 0; j < blob_count && blobs[j] != blob; ++j) {}
        if (j < blob_count) continue;
        if (blob_count == 64) { ok = 0; break; }
        char suffix[64];
        snprintf(suffix, sizeof(suffix), "shader_%02u.dxbc", blob_count);
        size_t size = blob->lpVtbl->GetBufferSize(blob);
        if (size > 1024u * 1024u) { ok = 0; break; }
        ok &= rr7_batch_write(sequence, suffix, blob->lpVtbl->GetBufferPointer(blob), size);
        blobs[blob_count++] = blob;
    }
    char path[2048];
    int length = snprintf(path, sizeof(path), "%s/batch_%02u_metadata.json", rr7_batch_observer_dir, sequence);
    FILE* file = length >= 0 && (size_t)length < sizeof(path) ? fopen(path, "wx") : NULL;
    int metadata_ok = 0;
    if (file) {
        fprintf(file, "{\"sequence\":%u,\"frame_count\":%llu,\"parity\":%u,\"record_bytes\":%zu,"
            "\"record_count\":%u,\"selected_fp\":%u,\"selected_records\":%u,\"constant_slots\":%u,"
            "\"vertex_bytes\":%u,\"legacy_vertex_bytes\":%u,\"shader_count\":%u,\"binary_files_written\":%s,\"shaders\":[",
            sequence, (unsigned long long)s_d3d.frame_count, (unsigned)s_d3d.vp_parity, sizeof(D3D12DrawRecord),
            s_d3d.draw_count, rr7_batch_observer_fp, selected, slots,
            s_d3d.vp_vb_offset, s_d3d.vb_offset, blob_count, ok ? "true" : "false");
        for (unsigned i = 0; i < blob_count; ++i)
            fprintf(file, "%s{\"file_index\":%u,\"record_pointer\":%llu}", i ? "," : "", i,
                    (unsigned long long)(uintptr_t)blobs[i]);
        fprintf(file, "]}\n");
        int error = ferror(file);
        metadata_ok = fclose(file) == 0 && !error;
    }
    fprintf(stderr, "[RR7-batch-capture] sequence=%u frame=%llu records=%u selected=%u complete=%d\n",
            sequence, (unsigned long long)s_d3d.frame_count, s_d3d.draw_count, selected, ok && metadata_ok);
}
#endif
