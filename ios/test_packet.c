#include "SevenPacket.h"
#include <assert.h>
#include <stdio.h>
static rsx_dispatch ref,fast;
static u32 state=37,packets;
static u32 next_word(void) {
    state=1664525u*state+1013904223u;
    return state;
}
static void check(u32 method,u32 count,u32 step,u32 slot) {
    assert(seven_plain_packet(0,method,count,step));
    unsigned char data[2047*4+1];
    ref.regs[0x1e9c/4]=fast.regs[0x1e9c/4]=slot;
    ref.regs[0x1efc/4]=fast.regs[0x1efc/4]=slot;
    for (unsigned i=0;i<count;++i) {
        u32 word=(method==0x1efc && !i) ? slot : next_word();
        rsx_dispatch_method(&ref,method+i*step,word);
        u32 be=__builtin_bswap32(word);
        memcpy(data+1+i*4,&be,4);
    }
    seven_dispatch_packet(&fast,method,count,step,data+1);
    assert(!memcmp(&ref,&fast,sizeof ref));
    ++packets;
}
int main(void) {
    rsx_dispatch_init(&ref,NULL);
    rsx_dispatch_init(&fast,NULL);
    // Mist Falls interleaves thousands of 2D transfers with tree geometry.
    // The two 3D slots alias, transfer state must not clobber any of them.
    seven_graphics_method(&fast,0x304,1);
    seven_graphics_method(&fast,0x2308,0x206);
    seven_graphics_method(&fast,0x30c,255);
    rsx_dispatch_method(&ref,0x304,1);
    rsx_dispatch_method(&ref,0x308,0x206);
    rsx_dispatch_method(&ref,0x30c,255);
    seven_graphics_method(&fast,0x630c,0x50800);
    seven_graphics_method(&fast,0x6300,11);
    seven_graphics_method(&fast,0x6304,0x10001000);
    seven_graphics_method(&fast,0xa304,12);
    seven_graphics_method(&fast,0xa308,0x10004);
    seven_graphics_method(&fast,0xa30c,0x10004);
    for (unsigned i=0;i<4;++i) seven_graphics_method(&fast,0xa400+i*4,next_word());
    seven_graphics_method(&fast,0xe920,1);
    rsx_dispatch_method(&ref,0xe920,1);
    assert(!memcmp(&ref,&fast,sizeof ref));
    assert(seven_transfer_packet(3,0x30c,1,4));
    assert(seven_transfer_packet(3,0x300,2,4));
    assert(seven_transfer_packet(5,0x304,3,4));
    assert(seven_transfer_packet(5,0x400,4,4));
    assert(seven_transfer_packet(5,0x400,256,4));
    assert(!seven_transfer_packet(5,0x400,257,4));
    assert(!seven_transfer_packet(5,0x400,4,0));
    assert(!seven_transfer_packet(5,0x400,0,4));
    assert(!seven_transfer_packet(3,0x300,3,4));
    assert(!seven_transfer_packet(0,0x304,3,4));
    assert(!seven_plain_packet(7,0x1eac,1,4));
    assert(!seven_plain_packet(0,0x64,2,4));
    assert(!seven_plain_packet(0,0x50,1,4));
    assert(!seven_plain_packet(0,0x17fc,2,4));
    assert(!seven_plain_packet(0,0x1d68,4,4));
    assert(!seven_plain_packet(0,0x1d74,1,0));
    assert(!seven_plain_packet(0,0x1ffc,2,4));
    assert(!seven_plain_packet(0,0xb80,0,4));
    assert(!seven_plain_packet(0,0xb80,2048,0));
    const u32 slots[]={0,1,17,461,504,511,512,543,544,~0u};
    for (unsigned j=0;j<sizeof slots/sizeof *slots;++j) {
        for (unsigned n=1;n<=36;++n) {
            check(0xb80,n,4,slots[j]);
            check(0xb84,n,4,slots[j]);
            check(0x1efc,n,4,slots[j]);
            check(0x1f00,n,4,slots[j]);
            check(0x1f04,n,4,slots[j]);
            check(0xb80,n,0,slots[j]);
            check(0x1f00,n,0,slots[j]);
        }
    }
    check(0x1a00,128,4,0);
    check(0x1824,2047,0,0);
    printf("PASS %u packet comparisons including unaligned input and range boundaries\n",packets);
}
