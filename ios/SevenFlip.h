#pragma once
// RR7 sends a flip into the *current guest bank* before it publishes PUT.
// Mirror the Windows commands. A CPU wait here costs a vblank and can
// present the previous frame, before this bank's final composite.
#include <stdatomic.h>
#include <stdint.h>

/* RPCS3 db7d845e cellGcmSys.cpp:594/730: safe APIs compare the byte address
 * current+8 with end, then call callback(ctx,8). end names the final dword.
 * Reread after the callback, which may switch/recycle the guest buffer. */
static s32 gcm_reserve_guest_command(u32 ctx, u32 bytes, int safe, u32* current)
{
    if (!vm_base || !ctx || (ctx & 3u) || ctx > UINT32_MAX - 16u)
        return CELL_GCM_ERROR_FAILURE;
    u32 cur = vm_read32(ctx + 8), end = vm_read32(ctx + 4);
    if (safe && (u64)cur + 8u >= end) {
        u32 callback = vm_read32(ctx + 12);
        if (!callback) return CELL_GCM_ERROR_FAILURE;
        s32 error = (s32)ppu_guest_call(callback, ctx, 8, 0, 0, 0, 0, 0, 0);
        if (error) return error;
        cur = vm_read32(ctx + 8); end = vm_read32(ctx + 4);
    }
    if (!cur || (cur & 3u) || (end & 3u) ||
        (u64)cur + bytes > (u64)end + 4u ||
        (u64)cur + bytes > UINT32_MAX)
        return CELL_GCM_ERROR_FAILURE;
    *current = cur;
    return CELL_OK;
}

static void gcm_wait_flip_command(void* context, int safe)
{
    const u32 ctx = (u32)(uintptr_t)context;
    u32 cur;
    s32 error = gcm_reserve_guest_command(ctx, 12, safe, &cur);
    if (error) {
        fprintf(stderr, "[cellGcmSys] SetWaitFlip: context=%08X reserve failed=%08X\n",
                ctx, (u32)error);
        return;
    }
    /* NV406E OFFSET(0x64), then ACQUIRE(0x68). This queues a GPU wait; it
     * neither waits on the CPU nor changes host flip-completion state. */
    vm_write32(cur, 0x00080064u);
    vm_write32(cur + 4, 0x10u);
    vm_write32(cur + 8, 0);
    vm_write32(ctx + 8, cur + 12);
}

/* RPCS3 cellGcmSys.cpp:584..629: append the real FEAC two-word packet.
 * Only the HLE-created default context updates PUT here, by exactly 8 bytes;
 * a title-owned context must still submit its own preceding command stream. */
static s32 gcm_prepare_flip_command(u32 ctx, u32 bufferId)
{
    if (bufferId >= CELL_GCM_MAX_DISPLAY_BUFFER_NUM)
        return CELL_GCM_ERROR_FAILURE;
    u32 cur;
    s32 error = gcm_reserve_guest_command(ctx, 8, 1, &cur);
    if (error) return error;
    vm_write32(cur, 0x0004FEACu);
    vm_write32(cur + 4, bufferId);
    vm_write32(ctx + 8, cur + 8);
    if (ctx == s_gcm_context_ea) {
        atomic_thread_fence(memory_order_release);
        vm_write32(GCM_CONTROL_GUEST_ADDR,
                   vm_read32(GCM_CONTROL_GUEST_ADDR) + 8u);
    }
    return (s32)bufferId;
}

// The FIFO reader retires a complete packet. Enqueue never publishes status.
static int seven_retire_flip(u32 put) {
    if (put >= s_fifo_getoff && put - s_fifo_getoff < 8u) return 0;
    u32 data = gcm_io2ea(s_fifo_getoff + 4u);
    if (!data) return 0;
    u32 id = vm_read32(data);
    if (id >= CELL_GCM_MAX_DISPLAY_BUFFER_NUM || !s_display_buffer_set[id]) return 0;
    s_fifo_getoff += 8u;
    gcm_flip_request(id, 2);
    for (u32 i = 0; i < 16u; i += 4u)
        vm_write32(GCM_LABEL_GUEST_BASE + 0x10u + i, 0);
    return 1;
}

// RR7 appends 213 words of state resets and an 11-word semaphore
// handshake after FEAC. Recognize the whole packet layout, not just the
// size or the final write. Let the normal reader EXECUTE these packets
// before presenting. No other frame's draws, clears or jumps may cross
// this boundary, and GET still has to reach the published PUT.
static int seven_state_tail(u32 put) {
    static const u32 setup[]={
        0x41d90,0x40304,0x80308,0x40310,0x4031c,0x4037c,0x40320,
        0x80314,0x40324,0x4036c,0x40374,0x4183c,0x41830,0x41834,
        0x40380,0x80384,0x40a74,0x41d8c,0x40a6c,0x40a70,0x40300
    };
    static const u32 texture[]={0x41a08,0x41a1c,0x41a0c,0x41a14};
    static const u32 restore[]={
        0x808c0,0x40328,0x40348,0x40a68,0x80a78,0x40368,0x41ee0,0x41dac,
        0x41db0,0x41828,0x4182c,0x41fec,0x403bc,0x41db4,0x41ee4,0x41ee8,
        0x41838,0x4147c,0x41e98,0x41478,0x41ff0,0x41804,0x417cc
    };
    static const u32 fences[]={
        0x80064,0x10,0, 0x41d6c,0x800, 0x41d70,0x10000, 0x40064,0x800, 0x40068,0
    };
    const u32 start=s_fifo_getoff;
    if (put<start || put-start!=224u*4u || (start&3)) return 0;
    // An IO page maps one contiguous MiB. Fall back at mapping boundaries.
    if ((start>>20)!=((put-1)>>20)) return 0;
    u32 at=gcm_io2ea(start);
    if (!at || gcm_io2ea(put-4)!=at+223u*4u) return 0;
    for (unsigned i=0;i<sizeof setup/sizeof setup[0];++i) {
        if (vm_read32(at)!=setup[i]) return 0;
        at+=4u*(1u+(setup[i]>>18));
    }
    for (unsigned unit=0;unit<15;++unit) for (unsigned i=0;i<4;++i,at+=8)
        if (vm_read32(at)!=texture[i]+32*unit) return 0;
    for (unsigned i=0;i<sizeof restore/sizeof restore[0];++i) {
        if (vm_read32(at)!=restore[i]) return 0;
        at+=4u*(1u+(restore[i]>>18));
    }
    for (unsigned i=0;i<sizeof fences/sizeof fences[0];++i,at+=4)
        if (vm_read32(at)!=fences[i]) return 0;
    return 1;
}
