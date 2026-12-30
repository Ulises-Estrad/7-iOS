/* Ridge Racer 7 game-local HLE repairs.
 * Reference: RPCS3 db7d845e09020d37ed53d2043d9e438c806e8ea4,
 * Emu/Cell/Modules/sys_mempool.cpp, sys_spu_.cpp and cellGcmSys.cpp.
 * These are native host implementations; all pointers returned to the title
 * remain 32-bit guest EAs and all guest scalar stores are big-endian.
 */
#include "ppu_recomp.h"
#include "ps3emu/error_codes.h"
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <vector>

extern "C" {
extern uint8_t* vm_base;
void ps3_hle_register_ctx(uint32_t, const char*, void (*)(ppu_context*));
uint32_t vm_read32(uint64_t);
void vm_write32(uint64_t, uint32_t);
int64_t sys_memory_free(ppu_context*);
}

namespace {
constexpr uint64_t guest_limit = UINT64_C(0x100000000);
constexpr uint32_t import_segment_arena_begin = 0x0d000000u;
constexpr uint32_t import_segment_arena_end   = 0x0e000000u;

void result(ppu_context* ctx, uint32_t code) {
    ctx->gpr[3] = static_cast<uint64_t>(static_cast<int64_t>(static_cast<int32_t>(code)));
}

bool guest_range(uint32_t ea, uint64_t size) {
    return ea != 0 && size <= guest_limit - ea;
}

struct Pool {
    uint32_t chunk;
    uint64_t chunk_size;
    uint64_t block_size;
    uint64_t alignment;
    std::vector<uint32_t> free_blocks;
};

/* RPCS3's object IDs are 1..1023. A host mutex replaces its LV2 mutex/cond
 * for the four imports RR7 actually uses (allocation is nonblocking).
 */
std::array<std::unique_ptr<Pool>, 1024> pools;
std::mutex pool_mutex;

void mempool_create(ppu_context* ctx) {
    const uint32_t out = static_cast<uint32_t>(ctx->gpr[3]);
    const uint32_t chunk = static_cast<uint32_t>(ctx->gpr[4]);
    const uint64_t chunk_size = ctx->gpr[5];
    const uint64_t block_size = ctx->gpr[6];
    uint64_t alignment = ctx->gpr[7];
    if (!guest_range(out, 4) || !guest_range(chunk, chunk_size)) {
        result(ctx, CELL_EFAULT); return;
    }
    if (alignment == 0 || alignment == 2) alignment = 4;
    /* RPCS3 has no explicit zero-size guard; reject it instead of dividing
     * by zero in the host. Its TODO about individual block alignment is
     * preserved: blocks are spaced by block_size without extra padding.
     */
    if (!block_size || block_size > chunk_size ||
        (alignment & (alignment - 1)) || (chunk & 7u)) {
        result(ctx, CELL_EINVAL); return;
    }
    try {
        auto pool = std::make_unique<Pool>();
        pool->chunk = chunk;
        pool->chunk_size = chunk_size;
        pool->block_size = block_size;
        pool->alignment = alignment;
        const uint64_t count = chunk_size / block_size;
        pool->free_blocks.reserve(static_cast<size_t>(count));
        for (uint64_t i = 0; i < count; ++i)
            pool->free_blocks.push_back(static_cast<uint32_t>(chunk + i * block_size));
        std::lock_guard<std::mutex> lock(pool_mutex);
        for (uint32_t id = 1; id < pools.size(); ++id) {
            if (pools[id]) continue;
            pools[id] = std::move(pool);
            vm_write32(out, id);
            result(ctx, CELL_OK);
            std::fprintf(stderr, "[RR7-HLE] mempool_create id=%u chunk=0x%08X blocks=%llu size=%llu\n",
                id, chunk, static_cast<unsigned long long>(count),
                static_cast<unsigned long long>(block_size));
            return;
        }
        result(ctx, CELL_EKRESOURCE);
    } catch (const std::bad_alloc&) {
        result(ctx, CELL_ENOMEM);
    }
}

void mempool_destroy(ppu_context* ctx) {
    const uint32_t id = static_cast<uint32_t>(ctx->gpr[3]);
    std::lock_guard<std::mutex> lock(pool_mutex);
    if (id && id < pools.size() && pools[id]) pools[id].reset();
    else std::fprintf(stderr, "[RR7-HLE] destroying nonexistent mempool %u\n", id);
    /* This API returns void. Preserve r3 rather than inventing CELL_OK. */
}

void mempool_try_allocate_block(ppu_context* ctx) {
    const uint32_t id = static_cast<uint32_t>(ctx->gpr[3]);
    std::lock_guard<std::mutex> lock(pool_mutex);
    if (!id || id >= pools.size() || !pools[id] || pools[id]->free_blocks.empty()) {
        ctx->gpr[3] = 0; return; // pointer return, NULL on failure/exhaustion
    }
    auto& blocks = pools[id]->free_blocks;
    ctx->gpr[3] = blocks.back(); // RPCS3 uses last-in, first-out allocation
    blocks.pop_back();
}

void mempool_free_block(ppu_context* ctx) {
    const uint32_t id = static_cast<uint32_t>(ctx->gpr[3]);
    const uint32_t block = static_cast<uint32_t>(ctx->gpr[4]);
    std::lock_guard<std::mutex> lock(pool_mutex);
    if (!id || id >= pools.size() || !pools[id]) {
        result(ctx, CELL_EINVAL); return;
    }
    auto& pool = *pools[id];
    /* Match the reference's bound check, including its permissive lower
     * bound/alignment behavior, rather than silently redefining the API.
     */
    if (static_cast<uint64_t>(block) > static_cast<uint64_t>(pool.chunk) + pool.chunk_size) {
        result(ctx, CELL_EINVAL); return;
    }
    try { pool.free_blocks.push_back(block); }
    catch (const std::bad_alloc&) { result(ctx, CELL_ENOMEM); return; }
    result(ctx, CELL_OK);
}

void spu_image_close(ppu_context* ctx) {
    const uint32_t image = static_cast<uint32_t>(ctx->gpr[3]);
    if (!guest_range(image, 16)) { result(ctx, CELL_EFAULT); return; }
    const uint32_t type = vm_read32(image);
    if (type == 1) {
        /* RPCS3 delegates kernel images to syscall 158. That syscall is
         * presently an unconditional-success stub in this toolkit, so
         * report lack of support instead of pretending to free one.
         */
        result(ctx, CELL_ENOSYS); return;
    }
    if (type != 0) { result(ctx, CELL_EINVAL); return; }
    const uint32_t segments = vm_read32(image + 8);
    const uint32_t count = vm_read32(image + 12);
    const uint64_t bytes = static_cast<uint64_t>(count) * 24;
    if (!count || count > 32 || !guest_range(segments, bytes)) {
        result(ctx, CELL_EINVAL); return;
    }
    if (segments >= import_segment_arena_begin &&
        static_cast<uint64_t>(segments) + bytes <= import_segment_arena_end) {
        /* The existing importer owns metadata in a permanent bump arena,
         * not an LV2 allocation. Dispose of those records, leaving the
         * caller-owned image struct unchanged (as in RPCS3). The toolkit's
         * arena cannot yet reclaim the address range; this is a bounded
         * metadata leak, explicitly reported rather than hidden.
         */
        std::memset(vm_base + segments, 0, static_cast<size_t>(bytes));
        static bool noted = false;
        if (!noted) {
            noted = true;
            std::fprintf(stderr, "[RR7-HLE] SPU import metadata disposed; toolkit bump arena cannot reclaim addresses\n");
        }
        result(ctx, CELL_OK); return;
    }
    /* For an actual LV2 allocation, reclaim it with the existing allocator.
     * Keep the syscall's result; a non-owned pointer must not succeed.
     */
    ctx->gpr[3] = segments;
    const int64_t ret = sys_memory_free(ctx);
    ctx->gpr[3] = static_cast<uint64_t>(ret);
}

void gcm_func15(ppu_context*) {
    /* This is a void SDK compatibility hook. RPCS3 also performs no action
     * (its SDK-version-dependent local-memory sizing remains a TODO).
     */
}
} // namespace

extern "C" void rr7_register_hle_overrides(void) {
    /* Context registration is first-wins. Call after sysprx/fs init but
     * BEFORE lv2_init_syscalls, which registers a stub image-close handler.
     */
    ps3_hle_register_ctx(0xca9a60bfu, "sys_mempool_create", mempool_create);
    ps3_hle_register_ctx(0x9d3c0f81u, "sys_mempool_destroy", mempool_destroy);
    ps3_hle_register_ctx(0x05c65656u, "sys_mempool_try_allocate_block", mempool_try_allocate_block);
    ps3_hle_register_ctx(0x608212fcu, "sys_mempool_free_block", mempool_free_block);
    ps3_hle_register_ctx(0xe0da8efdu, "sys_spu_image_close", spu_image_close);
    ps3_hle_register_ctx(0x3a33c1fdu, "_cellGcmFunc15", gcm_func15);
}
