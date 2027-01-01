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

static void test_state_tail(void) {
    static const u32 headers[]={
        0x41d90,0x40304,0x80308,0x40310,0x4031c,0x4037c,0x40320,0x80314,0x40324,
        0x4036c,0x40374,0x4183c,0x41830,0x41834,0x40380,0x80384,0x40a74,0x41d8c,
        0x40a6c,0x40a70,0x40300,0x41a08,0x41a1c,0x41a0c,0x41a14,0x41a28,0x41a3c,
        0x41a2c,0x41a34,0x41a48,0x41a5c,0x41a4c,0x41a54,0x41a68,0x41a7c,0x41a6c,
        0x41a74,0x41a88,0x41a9c,0x41a8c,0x41a94,0x41aa8,0x41abc,0x41aac,0x41ab4,
        0x41ac8,0x41adc,0x41acc,0x41ad4,0x41ae8,0x41afc,0x41aec,0x41af4,0x41b08,
        0x41b1c,0x41b0c,0x41b14,0x41b28,0x41b3c,0x41b2c,0x41b34,0x41b48,0x41b5c,
        0x41b4c,0x41b54,0x41b68,0x41b7c,0x41b6c,0x41b74,0x41b88,0x41b9c,0x41b8c,
        0x41b94,0x41ba8,0x41bbc,0x41bac,0x41bb4,0x41bc8,0x41bdc,0x41bcc,0x41bd4,
        0x808c0,0x40328,0x40348,0x40a68,0x80a78,0x40368,0x41ee0,0x41dac,0x41db0,
        0x41828,0x4182c,0x41fec,0x403bc,0x41db4,0x41ee4,0x41ee8,0x41838,0x4147c,
        0x41e98,0x41478,0x41ff0,0x41804,0x417cc,
    };
    static const u32 sync[]={0x80064,16,0,0x41d6c,2048,0x41d70,65536,0x40064,2048,0x40068,0};
    s_fifo_getoff=0x1000;
    u32 ptr=s_fifo_getoff;
    for (unsigned i=0;i<sizeof headers/sizeof *headers;++i) {
        vm_write32(ptr,headers[i]);
        ptr+=4*(1+(headers[i]>>18));
    }
    for (unsigned i=0;i<11;++i,ptr+=4) vm_write32(ptr,sync[i]);
    assert(ptr==0x1380 && seven_state_tail(ptr));
    assert(!seven_state_tail(ptr-4) && !seven_state_tail(ptr+4));
    assert(!seven_state_tail(0) && s_fifo_getoff==0x1000);
    for (unsigned i=0,j=s_fifo_getoff;i<sizeof headers/sizeof *headers;++i) {
        vm_write32(j,0x41808); // SET_BEGIN_END must force a frame boundary.
        assert(!seven_state_tail(ptr));
        vm_write32(j,headers[i]);
        j+=4*(1+(headers[i]>>18));
    }
    for (unsigned j=ptr-44;j<ptr;j+=4) {
        u32 original=vm_read32(j);
        vm_write32(j,original^1);
        assert(!seven_state_tail(ptr));
        vm_write32(j,original);
    }
    assert(seven_state_tail(ptr) && s_fifo_getoff==0x1000);
    s_fifo_getoff=0;
}
int main(void) {
    test_state_tail();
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
