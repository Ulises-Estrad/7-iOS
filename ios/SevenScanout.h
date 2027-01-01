#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "HudLayout.h"
#include "Display.h"

// The guest reuses the same addresses for different passes. The key uses the
// guest dimensions, never the resolution the host picked for the main pass.
enum { RR7_OTHER, RR7_DISPLAY, RR7_WORLD, RR7_REFLECTION, RR7_SMALL, RR7_BLUR };

// The 720p clear uses a padded allocation. Treat the padding as part of
// the following full-frame surface only on the two scanouts and scene RT.
// A texture or a draw using an arbitrary offscreen allocation stays literal.
static inline RR7Rect seven_clear_extent(unsigned offset, int display, unsigned w, unsigned h) {
    if (display || offset==0x10000) {
        if (w==1408 && h==768) return (RR7Rect){0,0,1280,720};
    }
    return (RR7Rect){0,0,w,h};
}

// Full-size display and scene targets resize in place. All fixed-size
// depth targets keep exact dimensions even when the zeta address is reused.
static inline unsigned seven_depth_key(unsigned pass, unsigned w, unsigned h) {
    if (pass==RR7_DISPLAY || pass==RR7_WORLD) return pass;
    return (w<<16) | h;
}
static inline int seven_fresh_depth(unsigned key,unsigned frame,unsigned last,int cleared) {
    return !cleared || ((key==RR7_DISPLAY || key==RR7_WORLD) && last!=frame);
}

static inline unsigned seven_pass(unsigned offset, unsigned w, unsigned h, int display) {
    if (w==512 && h==512 && (display || offset==0x10000)) return RR7_REFLECTION;
    if ((offset==0x10000 || display) && w==256 && h==128) return RR7_SMALL;
    if (rr7_world(offset,w,h)) return RR7_WORLD;
    return display && ((w==1280 && h==720) || (w==1920 && h==1080)) ? RR7_DISPLAY : RR7_OTHER;
}

// The guest downsamples the current world, then blurs in-place at a
// scanout address. The second pass needs both the old pixels to read and
// a different attachment to write. The following pass consumes that result.
static inline unsigned seven_bloom_pass(unsigned pass,unsigned fragment,int sampled) {
    if (pass!=RR7_SMALL) return pass;
    if (fragment==(sampled ? 0x043e4481u : 0x043e4281u)) return RR7_BLUR;
    return RR7_SMALL;
}

typedef struct {
    unsigned slot, handle, writes, world;
} SevenScan;
static inline void seven_wrote(SevenScan *last, unsigned slot, unsigned handle, int camera) {
    if (!last->writes || last->handle!=handle) *last=(SevenScan){slot,handle,0,0};
    last->writes++;
    last->world |= !!camera;
}
static inline int seven_presentable(SevenScan scan, unsigned count, unsigned handle) {
    return scan.writes && scan.slot<count && handle && scan.handle==handle;
}
static inline unsigned seven_shader(const uint8_t *bytes, unsigned length) {
    unsigned hash=2166136261u;
    for (unsigned i=0;i<length;i++) hash=(hash^bytes[i])*16777619u;
    return hash;
}
static inline RR7Rect seven_raster(RR7Rect view,unsigned w,unsigned h,RR7Rect vp) {
    if (vp.w<2 || vp.h<2 || vp.w>w || vp.h>h || vp.x>w-vp.w || vp.y>h-vp.h) return view;
    return rr7_scissor(view,w,h,vp);
}
static inline void seven_bounds(RR7Sprite *sprite,const uint8_t *points,unsigned stride,
                                unsigned vertices,const uint32_t *indices,unsigned index_count) {
    sprite->quad=0;
    if (sprite->rt_off || stride<16 || (indices ? index_count : vertices)!=6) return;
    rr7_sprite_bounds b={0};
    for (int i=0;i<3;i++) {
        unsigned j=indices ? indices[i] : (unsigned)i;
        if (j>=vertices) return;
        const float *v=(const float *)(points+(size_t)j*stride);
        if (v[3]!=1.f || !isfinite(v[0]) || !isfinite(v[1])) return;
        if (!i) b=(rr7_sprite_bounds){v[0],v[0],v[1],v[1]};
        else {
            b.left=fminf(b.left,v[0]); b.right=fmaxf(b.right,v[0]);
            b.bottom=fminf(b.bottom,v[1]); b.top=fmaxf(b.top,v[1]);
        }
    }
    sprite->bounds=b;
    sprite->quad=1;
}
// Move a draw's clip edges with its viewport. A fitted scissor may have lost
// half a pixel when centering on a phone with an odd number of spare pixels.
static inline int seven_reframe(float vp[4], unsigned sc[4], RR7Viewport v,unsigned w,unsigned h) {
    if (!(vp[2]>0 && vp[3]>0 && v.Width>0 && v.Height>0)) return 0;
    float sx=v.Width/vp[2], sy=v.Height/vp[3];
    int x0=(int)lroundf(v.TopLeftX+(sc[0]-vp[0])*sx);
    int y0=(int)lroundf(v.TopLeftY+(sc[1]-vp[1])*sy);
    int x1=(int)lroundf(v.TopLeftX+(sc[0]+sc[2]-vp[0])*sx);
    int y1=(int)lroundf(v.TopLeftY+(sc[1]+sc[3]-vp[1])*sy);
    if (x0<0) x0=0;
    if (y0<0) y0=0;
    if (x1>(int)w) x1=(int)w;
    if (y1>(int)h) y1=(int)h;
    if (x1<=x0 || y1<=y0) return 0;
    sc[0]=x0; sc[1]=y0; sc[2]=x1-x0; sc[3]=y1-y0;
    vp[0]=v.TopLeftX; vp[1]=v.TopLeftY; vp[2]=v.Width; vp[3]=v.Height;
    return 1;
}

// A single period of the AV instructions is already split at the two 16:9
// boundaries. Continue exactly that period through the extra screen area.
// Emit only the copies intersecting the screen, in the same triangle list.
// Texture coordinates (including split letters), colors and height stay intact.
static inline unsigned seven_marquee(uint8_t *out, unsigned capacity,
        const uint8_t *vb,unsigned stride,unsigned n,const uint32_t *ib,
        unsigned period,unsigned screen) {
    if (!vb || !period || screen<=period || stride<16 || stride>capacity/18 ||
        (!ib && n!=6)) return 0;
    const float scale=(float)period/screen;
    const float center=((int)(2*((screen-period)/2)+period)-(int)screen)/(float)screen;
    float x[6],lo=2.f,hi=-2.f;
    for (unsigned j=0;j<6;j++) {
        unsigned v=ib ? ib[j] : j;
        if (v>=n) return 0;
        memcpy(&x[j],vb+(size_t)v*stride,sizeof(float));
        if (!isfinite(x[j])) return 0;
        x[j]=x[j]*scale+center;
        lo=fminf(lo,x[j]); hi=fmaxf(hi,x[j]);
    }
    unsigned count=0;
    for (int tile=-1;tile<=1;tile++) {
        float shift=tile*2.f*scale;
        if (hi+shift<=-1.f || lo+shift>=1.f) continue;
        for (unsigned j=0;j<6;j++) {
            uint8_t *dst=out+stride*count++;
            float pos=x[j]+shift;
            memcpy(dst,vb+(size_t)(ib ? ib[j] : j)*stride,stride);
            memcpy(dst,&pos,sizeof(pos));
        }
    }
    return count;
}

// Both command banks use this one oversized triangle to resolve the
// finished race + bloom. The guest's dynamic vertex area is reused on
// the following flip. Keep this pass independent of the source bank.
// The vertex shader still applies the guest UV transform (constant 467).
static inline int seven_camera_triangle(unsigned vs, unsigned fp, unsigned mask,
                                        unsigned stride, unsigned count, int indexed,
                                        int display, unsigned tex, unsigned tw, unsigned th) {
    return display && vs==0x11eddd41u && fp==0x043e3e81u &&
           mask==0x101u && stride==32 && count==3 && !indexed && rr7_world(tex,tw,th);
}
static const float seven_screen_vertices[3][8]={
    { 3,-1,0,1, 2, 1,0,1},
    {-1,-1,0,1, 0, 1,0,1},
    {-1, 3,0,1, 0,-1,0,1}
};

// Use one projection for geometry and its depth-independent shadows. The
// aspect comes from the output, even when the scaled target rounds to odd pixels.
static inline void seven_world_projection(float xf[8], RR7Display d, unsigned w, unsigned h) {
    if (!d.width || !d.height || !w || !h) return;
    float ratio=((float)w*d.height)/((float)h*d.width);
    if (ratio<1.f) xf[0]*=ratio;
    else xf[1]/=ratio;
}

static inline void seven_snap_edges(RR7Viewport *vp, RR7Rect canvas,unsigned w,unsigned h) {
    if (vp->TopLeftX==2.f*canvas.x && canvas.x && vp->Width==canvas.w)
        vp->TopLeftX=(float)(w-canvas.w);
    if (vp->TopLeftY==2.f*canvas.y && canvas.y && vp->Height==canvas.h)
        vp->TopLeftY=(float)(h-canvas.h);
}

void SevenNextSprite(const RR7Sprite *);
