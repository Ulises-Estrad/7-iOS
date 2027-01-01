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
