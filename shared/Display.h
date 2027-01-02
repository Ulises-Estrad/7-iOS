#pragma once
#include <stdint.h>
typedef struct { unsigned width, height, scale, fxaa, anisotropy, mipmaps; } RR7Display;
typedef struct { unsigned x,y,w,h; } RR7Rect;
#ifdef __cplusplus
extern "C" {
#endif
RR7Display SevenDisplay(void);
void SevenOutput(unsigned w,unsigned h);
unsigned SevenMenuPad(unsigned buttons);
unsigned SevenTransitionFrame(int replay,int results);
void SevenGraphicsInit(void);
void SevenStoreGraphics(unsigned packed);
void SevenLoadGraphics(unsigned packed);
void SevenGraphicsTick(void);
#ifdef __cplusplus
}
#endif

static inline unsigned rr7_scale(unsigned dim,unsigned pct) {
    unsigned value = (dim * pct + 50) / 100;
    return value ? value : 1;
}
// Only the full-size world attachment participates in resolution scaling.
static inline int rr7_world(unsigned offset,unsigned w,unsigned h) {
    return offset==0x10000 && ((w==1280 && h==720) || (w==1920 && h==1080));
}
static inline RR7Rect rr7_target(RR7Display d,unsigned offset,unsigned w,unsigned h,int display) {
    RR7Rect r={0,0,w,h};
    if (!d.width || !d.height) return r;
    if (display) { r.w=d.width; r.h=d.height; }
    else if (rr7_world(offset,w,h)) {
        r.w=rr7_scale(d.width,d.scale);
        r.h=rr7_scale(d.height,d.scale);
    }
    return r;
}
static inline RR7Rect rr7_view(unsigned w,unsigned h,int ui) {
    RR7Rect r={0,0,w,h};
    if (ui) {
        if (w*9>h*16) r.w=(h*16+4)/9;
        else r.h=(w*9+8)/16;
        r.x=(w-r.w)/2;
        r.y=(h-r.h)/2;
    }
    return r;
}
static inline unsigned rr7_edge(unsigned p,unsigned src,unsigned dst) {
    return p>=src ? dst : (p*dst+src/2)/src;
}
static inline RR7Rect rr7_scissor(RR7Rect r,unsigned w,unsigned h,RR7Rect guest) {
    unsigned l=rr7_edge(guest.x,w,r.w), t=rr7_edge(guest.y,h,r.h);
    RR7Rect result={r.x+l,r.y+t,rr7_edge(guest.x+guest.w,w,r.w)-l,
                               rr7_edge(guest.y+guest.h,h,r.h)-t};
    return result;
}
