#include "SevenReplayMath.h"
#include <cassert>
#include <cstdio>
int main() {
    using namespace seven_replay;
    static_assert(ppu_vrefp(0x3f800000,false)==0x3f7ff800);
    static_assert(ppu_vrsqrtefp(0x3f800000,false)==0x3f7ff400);
    assert(evaluate(-1,false,false)!=evaluate(-1,false,false));
    assert(std::isinf(evaluate(0,true,false)));
    assert(ppu_vrefp(0x80000000,true)==0xff800000u);
    assert(ppu_vrsqrtefp(1,true)==0x7f800000);
    assert(ppu_vrsqrtefp(1,false)!=0x7f800000);
    float a[4]={1.00000011920928955078125f,1,4,3}, c[4]={.99999988079071044921875f,3,2,5};
    float b[4]={-1,3,-8,1}, out[4]={};
    fused(out,a,b,c,false);
    assert(out[0]==-0x1p-46f && out[1]==6 && out[2]==0 && out[3]==16);
    b[0]=1; fused(out,a,b,c,true);
    assert(out[0]==0x1p-46f && out[1]==0 && out[2]==-16 && out[3]==-14);
    unsigned id=0;
    for (auto& sig:recordings) {
        ++id;
        assert(!match(0x2e520,sig.inputBytes,sig.input));
        assert(!match(0x2e380,sig.headerBytes,sig.header));
        assert(!match(0x2e520,sig.inputBytes,sig.input^32));
        assert(!active());
        assert(!match(0x2e380,sig.headerBytes,sig.header^1));
        assert(!match(0x2e520,sig.inputBytes,sig.input));
        assert(!match(0x2e380,sig.headerBytes,sig.header));
        assert(match(0x2e520,sig.inputBytes,sig.input)==id);
        { Import load{128}; assert(!active()); }
        assert(active());
        reset_channel(140,1); reset_input(128,1);
        update_scene(64,false,[](uint32_t p){return p==64+0x80?128:0;});
        assert(active());
        reset_input(128,0); assert(!active());
        { Import load{256}; }
        update_scene(64,true,[](uint32_t p){return p==64+0x90?256:0;});
        assert(active());
        update_scene(64,false,[](uint32_t){return 0;}); assert(!active());
        { Import load{256}; } reset_channel(268,0); assert(!active());
    }
    puts("PASS: disc input pair recognition, VMX rounding, user replay isolation, scene and controller reset");
}
