#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include "HudLayout.h"
#include "Display.h"

// The guest reuses the same addresses for different passes. The key uses the
// guest dimensions, never the resolution the host picked for the main pass.
enum { RR7_OTHER, RR7_DISPLAY, RR7_WORLD, RR7_REFLECTION, RR7_SMALL, RR7_BLUR };

// The six single-mip RGBA8 targets are the camera images sampled by
// the paint shader. They live entirely on the GPU. The memory at the
// same guest address is not the output of the render passes.
enum { SEVEN_CUBE_BASE=0x01a50000, SEVEN_CUBE_EDGE=256,
       SEVEN_CUBE_STRIDE=4*SEVEN_CUBE_EDGE*SEVEN_CUBE_EDGE };
typedef struct {
    uint32_t parent, face[6], written;
} SevenCube;
static inline int seven_cube_face(unsigned offset, unsigned w, unsigned h) {
    unsigned delta=offset-SEVEN_CUBE_BASE;
    if (w!=SEVEN_CUBE_EDGE || h!=SEVEN_CUBE_EDGE || delta>=6*SEVEN_CUBE_STRIDE ||
        delta%SEVEN_CUBE_STRIDE) return -1;
    return (int)(delta/SEVEN_CUBE_STRIDE);
}
static inline int seven_cube_request(unsigned offset, unsigned w, unsigned h,
                                      unsigned format, unsigned levels, unsigned remap) {
    return seven_cube_face(offset,w,h)==0 && (format&0xbfu)==0xa5 &&
           levels<=1 && (remap&0xffffu)==0xaae4;
}
static inline void seven_cube_written(SevenCube *c,unsigned offset,unsigned handle) {
    int face=seven_cube_face(offset,SEVEN_CUBE_EDGE,SEVEN_CUBE_EDGE);
    if (face>=0 && handle && c->face[face]==handle) c->written|=1u<<face;
}
static inline void seven_cube_forget(SevenCube *c,unsigned handle) {
    for (unsigned i=0;i<6;i++) if (handle && handle==c->face[i]) {
        c->face[i]=0;
        c->written &= ~(1u<<i);
    }
}
static inline uint32_t seven_cube_sample(const SevenCube *c,const unsigned *targets,unsigned n) {
    if (c->written!=63 || !c->parent) return 0;
    for (unsigned i=0;i<6;i++) {
        if (!c->face[i]) return 0;
        for (unsigned j=0;j<n;j++) if (targets[j]==c->face[i]) return 0;
    }
    return c->parent;
}
#if defined(__APPLE__) || defined(SEVEN_TEST_CUBE)
uint32_t SevenReflectionFace(uint32_t *parent,unsigned face);
#endif

// The body VP transforms positions with constants 4..7. Part draws at
// the same origin share a group. This measures submitted body transforms,
// not the number of entrants in the race or the number of textures.
typedef struct { unsigned count; float origins[32][4]; } SevenBodies;
static inline unsigned seven_body_group(SevenBodies *b,const void *constants,size_t bytes) {
    if (!constants || bytes<128) return 0;
    const uint8_t *origin=(const uint8_t *)constants+7*16;
    for (unsigned i=0;i<b->count;i++)
        if (!memcmp(origin,b->origins[i],16)) return 1u<<i;
    if (b->count>=32) return 0;
    memcpy(b->origins[b->count],origin,16);
    return 1u<<b->count++;
}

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

// In a boost frame the scene moves to the other back buffer, the radial
// mesh reads that scene into 0x10000, then the normal composite returns
// to the display. Reuse one scaled scratch attachment across both banks.
// Keep 0 as a valid address. The reflection and bloom passes share it.
typedef struct { unsigned active, offset, width, height; } SevenBorrow;
static inline int seven_bank_address(unsigned offset) {
    return offset==0 || offset==0x880000u;
}
static inline int seven_race_bank(SevenBorrow *b,int display,unsigned addr,
        unsigned w,unsigned h,int depth,int menu,int composite,unsigned fragment) {
    if (!display || menu || composite || !seven_bank_address(addr) ||
        !rr7_world(0x10000u,w,h)) return 0;
    // Depth clears and depth-tested geometry identify the start of this
    // scene. Keep its subsequent translucent draws on the same target.
    // 2b01 is the light reduction pass. It uses display scratch pixels.
    if (fragment==0x043e2b01u) return 0;
    if (depth) *b=(SevenBorrow){1,addr,w,h};
    return b->active && addr==b->offset && w==b->width && h==b->height;
}
static inline int seven_boost_image(const SevenBorrow *b,unsigned target,
        unsigned w,unsigned h,unsigned fp,unsigned src,unsigned tw,unsigned th) {
    return b->active && rr7_world(target,w,h) && b->offset==src &&
           b->width==tw && b->height==th && tw==w && th==h &&
           (fp==0x043e4a81u || fp==0x043e3e81u || fp==0x043e3901u);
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

// The guest already moves and wraps the entire AV line. Its viewport
// covers the physical screen. Match the glyph height to the new horizontal
// scale about its moving center, without generating any side copies.
// Each draw has its own staging allocation. UV, color, X and indices stay put.
static inline void seven_av_height(uint8_t *vb, unsigned stride, unsigned n,
                                   rr7_sprite_bounds b, unsigned canvas, unsigned screen) {
    if (!canvas || screen<=canvas || stride<16 || (n!=4 && n!=6)) return;
    const float center=(b.top+b.bottom)*.5f;
    const float factor=fminf((float)screen/canvas,1.25f);
    for (unsigned i=0;i<n;i++) {
        uint8_t *p=vb+(size_t)i*stride+sizeof(float);
        float y;
        memcpy(&y,p,sizeof y);
        y=center+(y-center)*factor;
        memcpy(p,&y,sizeof y);
    }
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

// Seaside's tunnel shade is a radial fan in screen coordinates. Its
// outer ring includes the corners at 16:9. Projecting it a second time
// puts the darkest part of that ring inside the phone's field of view.
static inline int seven_screen_shade(unsigned vs,unsigned fp,unsigned count) {
    return vs==0x95476309u && fp==0x043e4081u && count==96u;
}

// The Windows shader lets fully opaque foliage survive interpolation
// error at GEQUAL 255. Match that endpoint in both Metal upload paths.
// The adjacent 254/255 level, the soft fringe and every other test stay exact.
static inline float seven_alpha_reference(unsigned func, float ref) {
    return (func & 7u) == 6u && ref == 1.f ? ref - .000001f : ref;
}

// The Windows renderer filters both sides of the mip transition. Use
// that sampling for the two captured scenery passes and their mirror
// textures only. Leave the HUD, shadows, LOD bounds and cutout masks alone.
static inline int seven_scenery_filter(unsigned pass,unsigned vs,unsigned fp,
                                       unsigned filter,unsigned w,unsigned h,unsigned mips) {
    if ((filter&0x07070000u)!=0x01050000u || w<128 || h<128 || mips<2) return 0;
    if (pass==RR7_REFLECTION) return vs==0x6384ec2du && fp==0x043d6601u;
    return pass==RR7_WORLD && ((vs==0xf8e3a0b5u && fp==0x043d0501u) ||
                               (vs==0xe4b2efe3u && fp==0x043d8401u));
}

// The projected shadow is a square in a four-column atlas. The guest
// computes its UVs from the original clip position, before the Metal
// viewport epilogue. Use the same aspect in the writer and each receiver.
// Keep the wide view's outermost linear sample inside its own 128px tile.
static inline int seven_shadow_atlas(unsigned offset,unsigned w,unsigned h) {
    return offset==0x01a00000u && w==512 && h==128;
}
static inline int seven_shadow_projection(float *x,float *y,RR7Display d) {
    if (!d.width || !d.height || d.width*9u==d.height*16u) return 0;
    float xf[8]={1,1};
    seven_world_projection(xf,d,16,9);
    *x*=xf[0]*(127.f/128.f);
    *y*=xf[1]*(127.f/128.f);
    return 1;
}
static inline int seven_shadow_unit(unsigned vs) {
    return vs==0xcfb74e9du ? 2 : vs==0x125f0d68u ? 1 : 0;
}
static inline int seven_shadow_lookup(float *constants,unsigned n,unsigned vs,RR7Display d) {
    if (!seven_shadow_unit(vs)) return 0;
    for (unsigned k=0;k<n;k++) {
        float *c=constants+4*k;
        // x and y multiply pre-viewport X/W and Y/W. z and w are
        // the tile center and must stay fixed when widening the lens.
        if (c[0]==.125f && c[1]==-.5f && c[3]==.5f &&
            (c[2]==.125f || c[2]==.375f || c[2]==.625f || c[2]==.875f))
            return seven_shadow_projection(c,c+1,d);
    }
    return 0;
}

static inline void seven_snap_edges(RR7Viewport *vp, RR7Rect canvas,unsigned w,unsigned h) {
    if (vp->TopLeftX==2.f*canvas.x && canvas.x && vp->Width==canvas.w)
        vp->TopLeftX=(float)(w-canvas.w);
    if (vp->TopLeftY==2.f*canvas.y && canvas.y && vp->Height==canvas.h)
        vp->TopLeftY=(float)(h-canvas.h);
}

void SevenNextSprite(const RR7Sprite *);
