#include <cassert>
#include <cstdio>
#include <algorithm>
#include <cmath>
#include "SevenLights.h"
#include "SevenScanout.h"

using std::min;
using std::max;
using std::abs;
#include "lights.hpp"

// Use the exact Metal depth test and aggregation functions on a synthetic
// depth buffer. No visibility is carried from one frame or lamp to another.
template<typename Surface>
static float shade(SevenLamp p,unsigned width,unsigned height,Surface scene) {
    if (!seven_lamp_inside(p.x,p.y)) return 0;
    unsigned bits=0;
    for (int i=0;i<64;++i) {
        int x=(i%8)*2-7,y=(i/8)*2-7;
        float u=p.x+x*.125f*p.rx,v=p.y+y*.125f*p.ry;
        if (!(u>=0 && u<1 && v>=0 && v<1)) continue;
        bits+=seven_lamp_vote(p.z,scene(unsigned(u*width),unsigned(v*height)),x,y);
    }
    return min(seven_lamp_fraction(bits&255,(bits>>8)&255,bits>>16),
               seven_lamp_center(p.z,scene(unsigned(p.x*width),unsigned(p.y*height))));
}

int main() {
    static_assert(sizeof(SevenLamp)==32);
    assert(seven_screen_shade(0x95476309,0x043e4081,96));
    assert(!seven_screen_shade(0x5dd9f87d,0x043e4a81,96));
    assert(!seven_screen_shade(0x95476309,0x043e4081,3));
    assert(seven_lamp_signature(SevenLampMask,SevenLampMask,SevenLampCopy,SevenLampAverage,SevenLampGlare));
    assert(seven_lamp_signature(SevenLampMask,SevenLampMask,SevenLampCopy,SevenLampAverage,SevenLampHalo));
    assert(!seven_lamp_signature(SevenLampMask,SevenLampCopy,SevenLampCopy,SevenLampAverage,SevenLampHalo));
    for (unsigned i=1;i<=SevenMaxLamps;i++)
        assert(unsigned(seven_lamp_texel(i)*SevenMaxLamps)==i-1);
    const unsigned output[][2]={{1920,1080},{1902,1033},{2796,1290},{2532,1170},{2048,1536},{2778,1284}};
    for (auto &size:output) {
        float xf[8]={1,1,.5f,1,0,0,.5f,0};
        RR7Display d{};
        d.width=size[0];d.height=size[1];
        seven_world_projection(xf,d,1920,1080);
        for (unsigned scale : {50,65,75,100}) {
            unsigned w=(size[0]*scale+50)/100,h=(size[1]*scale+50)/100;
            float v[8]={-.0706489f,.602483f,.995381f,1,-.00625f,-.0111111f,0,1};
            SevenLamp lamp{};
            assert(seven_lamp_probe(&lamp,v,xf));
            assert(fabsf(lamp.z-.9976905f)<1.e-6f);
            assert(fabsf(lamp.rx*w-lamp.ry*h)<.01f);
            if (d.width==2796) assert(fabsf(lamp.x-.471026f)<.0001f);
            auto clear=[](unsigned,unsigned){return 1.f;};
            auto wall=[](unsigned,unsigned){return .994f;};
            auto narrow=[&](unsigned x,unsigned y){
                return fabsf(x+.5f-lamp.x*w)<1.6f ? .95f : 1.f;
            };
            assert(shade(lamp,w,h,clear)==1.f && shade(lamp,w,h,wall)==0.f);
            assert(shade(lamp,w,h,narrow)==0.f);
            float last=1.f;
            for (int shift=-12;shift<=12;++shift) {
                auto edge=[&](unsigned x,unsigned){return x+.5f<lamp.x*w+shift ? .90f : 1.f;};
                float current=shade(lamp,w,h,edge);
                assert(current>=0.f && current<=last);
                last=current;
            }
            assert(last==0.f && shade(lamp,w,h,clear)==1.f);
            // Include a visible outer tap with the center just offscreen.
            // Sampling a clamped depth at the border would leak a halo.
            auto outside=[](unsigned,unsigned){assert(false);return 1.f;};
            for (float edge : {-.05f, -.00001f, 1.f, 1.00001f}) {
                auto off=lamp;
                off.x=edge;
                assert(!shade(off,w,h,outside));
                off=lamp;
                off.y=edge;
                assert(!shade(off,w,h,outside));
            }
            assert(seven_lamp_inside(0.f,0.f) && seven_lamp_inside(.99999f,.99999f));
            assert(!seven_lamp_inside(NAN,.5f));
            v[2]=NAN;
            assert(!seven_lamp_probe(&lamp,v,xf));
        }
    }
    puts("PASS: 24 light projection cases, occluders, edge motion and slot isolation");
}
