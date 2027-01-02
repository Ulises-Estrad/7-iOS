#pragma once
#include <math.h>
#include <stdint.h>

// The game writes an alpha mask at the light, shrinks it to 4x4 in the
// corner of another target, then averages to 1x1. That temporary corner is
// neither aligned nor guaranteed to be initialized after a resize. Query the
// same projected area in this frame's depth attachment instead.
enum { SevenMaxLamps=64, SevenLampTaps=8 };
typedef struct {
    float x,y,z,reserved;    // normalized center and viewport depth
    float rx,ry,pad0,pad1;   // half-size of the original visibility quad
} SevenLamp;

static inline int seven_lamp_probe(SevenLamp *p,const float *v,const float *xf) {
    // VS 4b990ab2 emits clip.xy = position.xy + delta.xy, clip.w = 1.
    // The depth draw always uses the world viewport, including boost.
    const float x=(v[0]*xf[0]+xf[4]+1.f)*.5f;
    const float y=(1.f-v[1]*xf[1]-xf[5])*.5f;
    const float z=v[2]*xf[2]+xf[6];
    const float rx=fabsf(v[4]*xf[0])*.5f, ry=fabsf(v[5]*xf[1])*.5f;
    if (!(rx>0 && ry>0 && rx<.04f && ry<.04f &&
          x>=-8 && y>=-8 && x<=9 && y<=9 && z>=0 && z<=1)) return 0;
    *p=(SevenLamp){x,y,z,0,rx,ry,0,0};
    return 1;
}

// The first pair writes alpha only. The next two draws make the miniatures.
// Keep unrelated uses of the blit program (including display fades) intact.
enum { SevenLampMask=0x4b990ab2u, SevenLampCopy=0xbd958179u,
       SevenLampAverage=0xd09afc4cu, SevenLampHalo=0xda17d3f1u, SevenLampGlare=0x150e1d1cu };
static inline int seven_lamp_signature(unsigned a,unsigned b,unsigned c,unsigned d,unsigned e) {
    return a==SevenLampMask && b==SevenLampMask && c==SevenLampCopy &&
           d==SevenLampAverage && (e==SevenLampHalo || e==SevenLampGlare);
}

static inline float seven_lamp_texel(unsigned oneBasedSlot) {
    return ((float)oneBasedSlot-.5f)/(float)SevenMaxLamps;
}
