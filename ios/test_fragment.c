#include "SevenFragment.h"
#include <assert.h>
#include <stdio.h>

static void word(u8 *p,u32 x) {
    p[0]=x>>8; p[1]=x; p[2]=x>>24; p[3]=x>>16;
}
static rsx_fp_constant_block expected,actual;
static void compare(SevenFragmentCode *f,u8 *p,u32 n,u64 vertex,int hits) {
    int same=seven_fragment_matches(f,p,n);
    assert(same==hits);
    assert(rsx_fp_program_size(p,n)==n);
    assert(rsx_fp_collect_constants(p,n,&expected)>=0);
    memset(&actual,0x7a,sizeof actual);
    u64 key=seven_fragment_decode(f,same,p,n,vertex,&actual);
    assert(key && key==rsx_fp_structural_hash(p,n,vertex));
    assert(actual.count==expected.count && actual.sampled==expected.sampled);
    assert(!memcmp(actual.values,expected.values,actual.count*16u));
}
int main(void) {
    u8 p[8192]={0};
    const u64 a=0xAAABBCCDu,b=a+1;
    SevenFragmentCode *f=seven_fragment_slot(0x4550001);
    word(p,(0x17u<<24)|(4u<<17)|1u);
    word(p+4,2);
    word(p+16,0x3f800000);
    compare(f,p,32,a,0);
    compare(f,p,32,a,1);
    assert(actual.count==1 && actual.values[0][0]==0x3f800000 && actual.sampled==16);
    assert(!seven_fragment_matches(f,NULL,32) && !seven_fragment_matches(f,p,31));
    word(p+28,0x3e800000);
    compare(f,p,32,a,0);
    compare(f,p,32,b,1);
    compare(f,p,32,b,1);
    assert(actual.values[0][3]==0x3e800000);
    word(p,(0x17u<<24)|(9u<<17)|1u);
    compare(f,p,32,a,0);
    assert(actual.sampled==512);
    word(p,0x01000001);
    word(p+4,0);
    compare(f,p,16,a,0);
    assert(!actual.count && !actual.sampled);
    // The same address can be recycled for a longer program or truncated
    // in the middle of a constant. A failed load cannot poison the entry.
    memset(p,0,sizeof p);
    for (unsigned i=0;i<65;++i) word(p+i*32+4,2);
    word(p+64*32,1);
    compare(f,p,65*32,a,0);
    compare(f,p,65*32,a,0);
    assert(!seven_fragment_decode(f,0,p,16,a,&actual));
    word(p+64*32,0);
    word(p+sizeof p-16,1);
    compare(f,p,sizeof p,a,0);
    compare(f,p,sizeof p,a,0);
    puts("PASS inline colors, masks, length changes, vertex pairs and oversized shaders");
    return 0;
}
