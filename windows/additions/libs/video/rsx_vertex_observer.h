/* Optional bounded observation of an actual recorded vertex draw. */
#ifndef PS3RECOMP_RSX_VERTEX_OBSERVER_H
#define PS3RECOMP_RSX_VERTEX_OBSERVER_H

static int rr7_vertex_write(const char* dir, unsigned sequence,
                            const char* name, const void* data, size_t bytes)
{
    char path[1024];
    int n = snprintf(path, sizeof(path), "%s/vertex_%02u_%s", dir, sequence, name);
    if (n < 0 || (size_t)n >= sizeof(path)) return 0;
    FILE* file = fopen(path, "wbx");
    if (!file) return 0;
    int okay = fwrite(data, 1, bytes, file) == bytes;
    if (fclose(file) != 0) okay = 0;
    return okay;
}

static void rr7_vertex_observe(u32 slot, int vs_idx,
                               const D3D12DrawRecord* dr, const char* constants)
{
    static int configured = 0;
    static u32 requested_fp = 0;
    static const char* directory = NULL;
    static unsigned captured = 0;
    static u32 hashes[12];
    if (!configured) {
        configured = 1;
        const char* fp = getenv("RR7_VERTEX_CAPTURE_FP");
        directory = getenv("RR7_VERTEX_CAPTURE_DIR");
        if (fp && directory && *directory)
            requested_fp = (u32)strtoul(fp, NULL, 16);
    }
    if (!requested_fp || captured >= 12 || !dr || !dr->is_vp || dr->is_clear ||
        dr->fp_addr != requested_fp)
        return;
    const rsx_state* state = s_d3d.current_rsx_state;
    if (!state || vs_idx < 0 || vs_idx >= s_d3d.vp_vs_n ||
        !s_d3d.vp_vb_mapped || !constants || slot >= MAX_DRAWS) return;
    u32 hash = s_d3d.vp_vs[vs_idx].hash;
    for (unsigned i = 0; i < captured; ++i) if (hashes[i] == hash) return;
    u32 start = state->transform_program_start * 16u;
    if (start >= state->vp_ucode_bytes) start = 0;
    u32 length = state->vp_ucode_bytes - start;
    if (length < 16 || length > sizeof(state->vp_ucode)) return;
    u32 instructions = rsx_vp_program_size_instrs(state->vp_ucode + start, length);
    if (instructions) length = instructions * 16u;
    if (vp_hash_ucode(state->vp_ucode + start, length) != hash) return;
    size_t vertex_bytes = (size_t)(dr->vertex_count < 12 ? dr->vertex_count : 12) * 256;
    size_t capacity = (size_t)MAX_VERTICES * 256;
    if (dr->vb_byte_offset > capacity || vertex_bytes > capacity - dr->vb_byte_offset)
        return;
    const u8* vertices = (const u8*)s_d3d.vp_vb_mapped +
        (size_t)s_d3d.vp_parity * capacity + dr->vb_byte_offset;
    unsigned sequence = captured;
    hashes[captured++] = hash;
    int okay = rr7_vertex_write(directory, sequence, "record.bin", dr, sizeof(*dr));
    okay &= rr7_vertex_write(directory, sequence, "state.bin", state, sizeof(*state));
    okay &= rr7_vertex_write(directory, sequence, "ucode.bin", state->vp_ucode + start, length);
    okay &= rr7_vertex_write(directory, sequence, "constants.bin", constants,
                             RSX_MAX_VERTEX_CONSTANTS * 16 + 32);
    okay &= rr7_vertex_write(directory, sequence, "vertices.bin", vertices, vertex_bytes);
    char metadata[512];
    int count = snprintf(metadata, sizeof(metadata),
        "{\"sequence\":%u,\"frame_count\":%llu,\"slot\":%u,\"vs_idx\":%d,"
        "\"vs_hash\":%u,\"parity\":%u,\"program_start\":%u,\"ucode_bytes\":%u,"
        "\"vertex_count\":%u,\"sample_vertex_count\":%zu,\"fp\":%u,\"fp_exp32\":%u,"
        "\"binary_files_written\":%s}\n",
        sequence, (unsigned long long)s_d3d.frame_count, slot, vs_idx,
        hash, s_d3d.vp_parity, start / 16, length, dr->vertex_count,
        vertex_bytes / 256, dr->fp_addr, dr->fp_exp32, okay ? "true" : "false");
    if (count > 0 && (size_t)count < sizeof(metadata))
        okay &= rr7_vertex_write(directory, sequence, "metadata.json", metadata, (size_t)count);
    fprintf(stderr, "[RR7-vertex-observer] fp=%08X VS=%08X slot=%u parity=%u sample=%zu result=%s\n",
            dr->fp_addr, hash, slot, s_d3d.vp_parity, vertex_bytes / 256,
            okay ? "captured" : "incomplete");
}
static void rr7_index_observe(const rsx_state* state, u32 primitive, u32 first, u32 count)
{
    static int configured = 0;
    static u32 requested_fp = 0;
    static const char* directory = NULL;
    static unsigned captured = 0;
    static u32 addresses[12];
    if (!configured) {
        configured = 1;
        const char* fp = getenv("RR7_VERTEX_CAPTURE_FP");
        directory = getenv("RR7_VERTEX_CAPTURE_DIR");
        if (fp && directory && *directory) requested_fp = (u32)strtoul(fp, NULL, 16);
    }
    if (!requested_fp || captured >= 12 || !state || state->shader_program != requested_fp ||
        !count || count > 65536) return;
    extern uint8_t* vm_base;
    extern u32 cellGcmResolveLocated(int local, u32 offset);
    if (!vm_base) return;
    u32 element_bytes = ((state->index_array_dma >> 4) & 15u) == 1 ? 2u : 4u;
    u32 address = cellGcmResolveLocated((state->index_array_dma & 15u) == 0,
                                        state->index_array_offset);
    if (address == 0xFFFFFFFFu ||
        (u64)address + ((u64)first + count) * element_bytes > 0x100000000ull) return;
    address += first * element_bytes;
    for (unsigned i = 0; i < captured; ++i) if (addresses[i] == address) return;
    unsigned sequence = captured;
    addresses[captured++] = address;
    int okay = rr7_vertex_write(directory, sequence, "source_indices.bin", vm_base + address,
                                 (size_t)count * element_bytes);
    okay &= rr7_vertex_write(directory, sequence, "indexed_state.bin", state, sizeof(*state));
    char metadata[512];
    int length = snprintf(metadata, sizeof(metadata),
        "{\"sequence\":%u,\"frame_count\":%llu,\"begin_epoch\":%u,\"primitive\":%u,"
        "\"first\":%u,\"count\":%u,\"element_bytes\":%u,\"source_guest_address\":%u,"
        "\"restart_enabled\":%u,\"restart_index\":%u,\"binary_files_written\":%s}\n",
        sequence, (unsigned long long)s_d3d.frame_count, state->begin_epoch, primitive,
        first, count, element_bytes, address, state->restart_index_enable,
        state->restart_index, okay ? "true" : "false");
    if (length > 0 && (size_t)length < sizeof(metadata))
        okay &= rr7_vertex_write(directory, sequence, "indices_metadata.json", metadata, (size_t)length);
    fprintf(stderr, "[RR7-index-observer] fp=%08X first=%u count=%u restart=%u/%08X result=%s\n",
            requested_fp, first, count, state->restart_index_enable, state->restart_index,
            okay ? "captured" : "incomplete");
}
#endif
