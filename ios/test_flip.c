#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef int32_t s32;
typedef uint32_t u32;
typedef uint64_t u64;
enum {
    CELL_OK=0, CELL_GCM_ERROR_FAILURE=-1, CELL_GCM_MAX_DISPLAY_BUFFER_NUM=8,
    GCM_CONTROL_GUEST_ADDR=0x100, GCM_LABEL_GUEST_BASE=0x200
};
static u32 mem[2048], *vm_base=mem, s_gcm_context_ea=0x300;
static u32 s_fifo_getoff, s_display_buffer_set[8]={1,0,1};
static unsigned callbacks, retired, selected;
static u32 vm_read32(u32 ea) {
    assert(!(ea&3) && ea<sizeof mem);
    return mem[ea/4];
}
static void vm_write32(u32 ea,u32 value) {
    assert(!(ea&3) && ea<sizeof mem);
    mem[ea/4]=value;
}
static u32 gcm_io2ea(u32 io) { return io<sizeof mem ? io : 0; }
static u64 ppu_guest_call(u32 fn, u32 ctx, u32 size, ...) {
    assert(fn==0x500 && size==8);
    ++callbacks;
    vm_write32(ctx+4,0x1000);
    vm_write32(ctx+8,0x800);
    return 0;
}
static s32 gcm_flip_request(u32 id,int in_fifo) {
    assert(in_fifo==2);
    ++retired;
    selected=id;
    return CELL_OK;
}

#include "SevenFlip.h"

int main(void) {
    const u32 ctx=0x400;
    vm_write32(ctx+4,0x1000);
    vm_write32(ctx+8,0x800);
    vm_write32(GCM_CONTROL_GUEST_ADDR,0x600);
    memset(&mem[GCM_LABEL_GUEST_BASE/4],0xff,48);
    for (int frame=0;frame<256;++frame) {
        const u32 id=(frame&1) ? 0:2;
        vm_write32(ctx+8,0x800);
        assert(gcm_prepare_flip_command(ctx,id)==(s32)id);
        gcm_wait_flip_command((void*)(uintptr_t)ctx,1);
        assert(vm_read32(ctx+8)==0x814 && vm_read32(GCM_CONTROL_GUEST_ADDR)==0x600);
        assert(vm_read32(0x800)==0x4feac && vm_read32(0x804)==id);
        assert(vm_read32(0x808)==0x80064 && vm_read32(0x80c)==0x10 && !vm_read32(0x810));
        s_fifo_getoff=0x800;
        assert(!seven_retire_flip(0x804) && s_fifo_getoff==0x800 && retired==(u32)frame);
        assert(seven_retire_flip(0x814) && retired==(u32)frame+1 && selected==id);
        assert(s_fifo_getoff==0x808);
        for (int i=0;i<48;i+=4) assert(vm_read32(GCM_LABEL_GUEST_BASE+i)==(i>=16 && i<32 ? 0:~0u));
    }
    assert(!callbacks);
    vm_write32(ctx+8,0x1000);
    assert(gcm_prepare_flip_command(ctx,0)<0 && vm_read32(ctx+8)==0x1000);
    vm_write32(ctx+12,0x500);
    assert(!gcm_prepare_flip_command(ctx,0) && callbacks==1 && vm_read32(ctx+8)==0x808);
    assert(gcm_prepare_flip_command(0,0)<0 && gcm_prepare_flip_command(ctx,8)<0);
    s_fifo_getoff=0x800;
    vm_write32(0x804,1);
    assert(!seven_retire_flip(0x810) && s_fifo_getoff==0x800 && retired==256);
    vm_write32(s_gcm_context_ea+4,0x1000);
    vm_write32(s_gcm_context_ea+8,0x900);
    assert(!gcm_prepare_flip_command(s_gcm_context_ea,0) && vm_read32(GCM_CONTROL_GUEST_ADDR)==0x608);
    puts("PASS: 256 queued flips, waits, label bounds, invalid/incomplete packets and bank recycle");
}
