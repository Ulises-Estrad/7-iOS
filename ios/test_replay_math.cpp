#include "SevenReplayMath.h"
#include <cassert>
#include <cstdio>
#include "SevenCamera.h"
#include <initializer_list>

static void test_visibility() {
    using namespace seven_camera;
    assert(visibility_extent(1920,1080,1920,1080)==1.f);
    assert(visibility_extent(256,256,2796,1290)==1.f);
    assert(visibility_extent(480,96,2796,1290)==1.f);
    assert(visibility_extent(1920,1080,0,0)==1.f);
    const float widen=visibility_extent(1920,1080,2796,1290);
    assert(widen==visibility_extent(1280,720,2796,1290));
    assert(widen>1.31f && widen<1.32f);
    Lens local;
    for (float f : {.075f,.326f,.703f,1.24f}) {
        auto original=bits(f), expanded=local.visibility(12,original,widen);
        float growth=std::tan(value(expanded)*.5f)/std::tan(f*.5f);
        assert(std::fabs(growth-widen)<.00001f);
        // A car at 1.1 times the old edge still overlaps the phone.
        assert(growth>1.1f && growth>2796.f*9/(16*1290));
        assert(local.projection(12,expanded)==original);
        assert(local.projection(24,expanded)==expanded);
        assert(local.projection(12,expanded+1)==expanded+1);
        assert(local.visibility(12,original,1.f)==original);
        assert(local.projection(12,expanded)==expanded);
    }
    assert(local.visibility(12,bits(0.f),widen)==bits(0.f));
    puts("PASS AV visibility bounds, exact camera projection, HUD and reflection isolation");
}

int main() {
    test_visibility();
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
        { Import load{128,id}; assert(!active() && !session()); }
        assert(active() && (session()&255)==id);
        auto first=session();
        reset_input(128,0);
        assert(!session());
        { Import load{128,id}; }
        assert(session()!=first && (session()&255)==id);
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
