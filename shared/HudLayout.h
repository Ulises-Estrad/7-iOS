#pragma once
// Windows playtesthud1206 geometry rules. Use guest extents throughout classification.
// The backend supplies one descriptor per draw after topology expansion.
#include <stdint.h>
#include <math.h>
typedef struct { float left, right, bottom, top; } rr7_sprite_bounds;
typedef enum { RR7_HUD_NONE, RR7_HUD_AV, RR7_HUD_RACE, RR7_HUD_INTRO, RR7_HUD_RESULTS, RR7_HUD_REPLAY } rr7_hud_kind;
typedef struct { rr7_hud_kind kind; unsigned first, end, overlay, map, nitrous, times, speed; unsigned choices, modal, controls, help, timer_first, timer_end; rr7_sprite_bounds timer_bounds; } rr7_hud_range;

typedef struct {
    unsigned rt_off, vs_hash, quad;
    struct { unsigned set, raw, w, h; } tex[1];
    rr7_sprite_bounds bounds;
} RR7Sprite;
typedef struct { float TopLeftX, TopLeftY, Width, Height; } RR7Viewport;
static inline int rr7_quad_bounds(const RR7Sprite *dr, rr7_sprite_bounds *box)
{
    if (!dr->quad || dr->rt_off) return 0;
    *box=dr->bounds;
    return 1;
}

static inline int rr7_sprite_bounds_read(const RR7Sprite *dr, rr7_sprite_bounds *box)
{
    return dr->vs_hash==0x150e1d1cu && rr7_quad_bounds(dr,box);
}

static inline int rr7_av_glyph(const RR7Sprite *s) {
    return !s->rt_off && s->quad && s->vs_hash==0x150e1d1cu &&
           s->tex[0].w==2048 && s->tex[0].h==2048 && s->bounds.top<-.65f;
}
static inline int rr7_screen_fade(const RR7Sprite *dr)
{
    /* Race transitions use a different vertex program from menu sprites.
       A menu's own solid backing must share the menu's fitted canvas. */
    if (dr->vs_hash!=0xd99cc771u) return 0;
    rr7_sprite_bounds b;
    return rr7_quad_bounds(dr,&b) && b.left<-.98f && b.right>.98f &&
        b.bottom<-.98f && b.top>.98f;
}

// Presentation and replay input also need the scene identity on a 16:9 screen.
static inline rr7_hud_range rr7_classify_hud(const RR7Sprite *draws, unsigned limit)
{
    rr7_hud_range range={RR7_HUD_NONE};
    /* A settings screen also uses the SWG shader. Recognize only the sprite
       pass that follows the final world composite and its native HUD shapes. */
    for (unsigned i=limit;i>0;--i) {
        const RR7Sprite *dr=&draws[i-1];
        if (dr->rt_off) return range;
        if (dr->vs_hash!=0x11eddd41u || !dr->tex[0].set || dr->tex[0].raw!=0x10000u) continue;
        range.first=i;
        range.overlay=range.map=range.nitrous=range.times=range.speed=limit;
        range.choices=range.modal=range.controls=range.help=limit;
        int top_intro_band=0, result_header=0;
        for (range.end=i;range.end<limit;++range.end) {
            const RR7Sprite *sprite=&draws[range.end];
            rr7_sprite_bounds b;
            if (!rr7_sprite_bounds_read(sprite,&b)) break;
            const float width=b.right-b.left, height=b.top-b.bottom;
            const unsigned texw=sprite->tex[0].w, texh=sprite->tex[0].h;
            if (range.end==i) {
                result_header=texw==8 && texh==256 && width>1.99f && height>.42f && height<.49f;
                if (texw==1024 && texh==64 && width>.91f && width<.97f &&
                    height>.10f && height<.14f && b.left<-.98f && b.bottom>.73f)
                    range.kind=RR7_HUD_REPLAY;
            }
            if (range.end==i+1 && result_header && texw==2048 && texh==8 && width>=1.99f && height>=1.99f)
                range.kind=RR7_HUD_RESULTS;
            if (range.kind==RR7_HUD_RESULTS) {
                if (range.choices==limit && texw==1024 && texh==32 && width>.90f && width<.98f)
                    range.choices=range.end;
                if (range.modal==limit && texw==2048 && texh==32 && width>1.85f && width<2.f)
                    range.modal=range.end;
                if (range.controls==limit && texw==512 && texh==32 && width>.60f && width<.66f)
                    range.controls=range.end;
                if (range.controls!=limit && range.help==limit && texw==64 && texh==64 && b.left<-.4f && b.bottom<-.55f)
                    range.help=range.end;
                continue;
            }
            if (range.kind==RR7_HUD_REPLAY) continue;
            /* The countdown is drawn after the map. Its label, digits and
               separators all fall inside one rounded, bottom-center panel. */
            if (sprite->tex[0].w==512 && sprite->tex[0].h==64 &&
                width>.69f && width<.73f && height>.10f && height<.12f &&
                fabsf(b.left+b.right)<.025f && b.top<-.65f) {
                range.timer_first=range.end;
                range.timer_end=range.end+1;
                range.timer_bounds=b;
            } else if (range.timer_end && range.end==range.timer_end) {
                const rr7_sprite_bounds t=range.timer_bounds;
                if (b.left>=t.left && b.right<=t.right && b.bottom>=t.bottom && b.top<=t.top)
                    ++range.timer_end;
            }
            if (sprite->tex[0].w==2048 && sprite->tex[0].h==8 && width>=1.99f) {
                if (range.end==i && b.bottom>0) top_intro_band=1;
                if (range.end==i+1 && top_intro_band && b.top<0) range.kind=RR7_HUD_INTRO;
            }
            // Identify the AV ribbon throughout its slide off the bottom.
            // An ordinary replay has two separate 32px button glyphs and
            // the same broad background, so keep its earlier classification.
            if (range.end==i && texw==2048 && texh==8 &&
                b.left<-.97f && b.right>.97f && b.bottom<-.96f &&
                height>.20f && height<.25f && b.top<-.73f)
                range.kind=RR7_HUD_AV;
            /* The nitrous and timing panels retain their dimensions from
               the first animation frame, including when they are offscreen. */
            if (range.overlay==limit) {
                if (range.end==i && sprite->tex[0].w==512 && sprite->tex[0].h==512 &&
                    width>.40f && width<.46f && height>.73f && height<.83f)
                    range.map=range.end;
                if (sprite->tex[0].w==512 && sprite->tex[0].h==32 && width>.50f && width<.55f) {
                    if (height>.30f && height<.36f) range.nitrous=range.end;
                    if (height>.59f && height<.65f) range.times=range.end;
                }
                if (sprite->tex[0].w==256 && sprite->tex[0].h==256 &&
                    width>.30f && width<.34f && height>.54f && height<.61f &&
                    range.speed==limit && b.top<0)
                    range.speed=range.end;
            }
            /* The pause dimmer precedes the complete modal display list,
               including all three slices of every button. */
            if (sprite->tex[0].w==8 && sprite->tex[0].h==8 &&
                width>=1.99f && height>=1.99f && range.end<range.overlay)
                range.overlay=range.end;
        }
        if (range.nitrous!=limit || range.times!=limit || (range.map!=limit && range.speed!=limit))
            range.kind=RR7_HUD_RACE;
        return range;
    }
    return range;
}

static inline rr7_hud_range rr7_find_hud_range(const RR7Sprite *draws, unsigned limit, unsigned width_px, unsigned height_px)
{
    if ((uint64_t)width_px*720u==(uint64_t)height_px*1280u) {
        rr7_hud_range unchanged={RR7_HUD_NONE};
        return unchanged;
    }
    return rr7_classify_hud(draws,limit);
}

/* Extend both ends of a single ribbon while its caps and text keep their native scale. */
static inline void rr7_expand_hud_strip(RR7Viewport *viewport, const rr7_sprite_bounds *b, float pad_x)
{
    /* Sprites overscan the guest stage. Move the visible endpoints, including the scissor edge. */
    const float left=fmaxf(-1.f,b->left), right=fminf(1.f,b->right);
    if (right<=left) return;
    const float extra=4.f*pad_x/(right-left);
    viewport->TopLeftX-=pad_x+(left+1.f)*.5f*extra;
    viewport->Width+=extra;
}

static inline void rr7_anchor_sprite(const rr7_hud_range *range,unsigned draw,const RR7Sprite *dr,
                              RR7Viewport *viewport,float pad_x,float pad_y,unsigned width_px,unsigned height_px)
{
    if (!range->first || draw<range->first || draw>=range->end) return;
    rr7_sprite_bounds b;
    if (!rr7_sprite_bounds_read(dr,&b)) return;
    const float cx=(b.left+b.right)*.5f, cy=(b.bottom+b.top)*.5f;
    const float width=b.right-b.left;
    if (range->kind==RR7_HUD_RESULTS) {
        const unsigned tw=dr->tex[0].w, th=dr->tex[0].h;
        if (draw==range->first || draw==range->first+1) {
            viewport->TopLeftX=0; viewport->Width=(float)width_px;
            if (draw==range->first+1) { viewport->TopLeftY=0;viewport->Height=(float)height_px; }
            else viewport->TopLeftY-=pad_y;
        } else if (draw>=range->help) {
            const int title=b.bottom>.65f;
            viewport->TopLeftY+=title ? -pad_y : pad_y;
            if (tw==8 && th==8 && width>1.f) rr7_expand_hud_strip(viewport,&b,pad_x);
            else viewport->TopLeftX+=!title && (tw==32 || tw==8) && b.left>.40f ? pad_x : -pad_x;
        } else if (draw>=range->controls) {
            viewport->TopLeftX+=pad_x; viewport->TopLeftY+=pad_y;
        } else if (draw>=range->modal) {
            /* Only the three broad frame slices span the output. The prompt and button triplets stay together. */
            if (tw==2048 && (th==16 || th==32) && width>1.85f) rr7_expand_hud_strip(viewport,&b,pad_x);
        } else {
            const int subtitle=range->modal<range->end && b.bottom>.70f && b.top<.84f;
            viewport->TopLeftX+=draw<range->choices && !subtitle ? pad_x : -pad_x;
            viewport->TopLeftY-=pad_y;
        }
        return;
    }
    if (range->kind==RR7_HUD_REPLAY) {
        if (b.bottom>.60f) {
            viewport->TopLeftX-=pad_x; viewport->TopLeftY-=pad_y;
        } else if (b.top>-.77f) {
            /* The help panel spans both screen halves vertically. Keep every
               slice, label and icon on the same right-anchored canvas. */
            viewport->TopLeftX+=pad_x;
        } else {
            viewport->TopLeftY+=pad_y;
            if (width>=1.99f) {viewport->TopLeftX=0;viewport->Width=(float)width_px;}
            else if (cx<-.25f) viewport->TopLeftX-=pad_x;
            else if (cx>.25f) viewport->TopLeftX+=pad_x;
        }
        return;
    }
    if (draw==range->overlay) {
        viewport->TopLeftX=0; viewport->Width=(float)width_px;
        viewport->TopLeftY=0; viewport->Height=(float)height_px;
        return;
    }
    if (draw>range->overlay) return;
    /* The race introduction slides wide gradient textures vertically.
       Expand only their horizontal span and dock the animated edge. */
    if (dr->tex[0].w==2048 && dr->tex[0].h==8 && width>=1.99f) {
        viewport->TopLeftX=0; viewport->Width=(float)width_px;
        viewport->TopLeftY+=cy>0 ? -pad_y : pad_y;
        return;
    }
    if (range->kind==RR7_HUD_INTRO) {
        /* Both movie ribbons carry one left-aligned group of icons and text. */
        viewport->TopLeftX-=pad_x;
        viewport->TopLeftY+=cy>0 ? -pad_y : pad_y;
    } else if (range->kind==RR7_HUD_AV) {
        if (cy<-.65f) {
            // Keep the original scroll period and clipping in one viewport.
            // This includes partial letters and button icons during a fade.
            if (width_px>viewport->Width) {
                viewport->TopLeftX=0; viewport->Width=(float)width_px;
            }
            viewport->TopLeftY+=pad_y;
        } else if (cy>.55f) {
            viewport->TopLeftY-=pad_y;  /* song banner is top-center */
        }
    } else if (range->kind==RR7_HUD_RACE) {
        /* Preserve native margins and glyph metrics. Central race messages,
           including countdown digits, remain centered. */
        if (draw>=range->timer_first && draw<range->timer_end) {
            viewport->TopLeftY+=pad_y;
            return;
        }
        int side=0, vertical=0;
        if (draw>=range->map && draw<range->nitrous && cx<0) { side=-1; vertical=-1; }
        else if (draw>=range->nitrous && draw<range->times && draw<range->speed && cx<0) { side=-1; vertical=1; }
        else if (draw>=range->times && draw<range->speed && cx>0) { side=1; vertical=-1; }
        else if (draw>=range->speed && cx>.25f && cy<0) { side=1; vertical=1; }
        else if (cx<-.25f || cx>.25f) { side=cx<0?-1:1; vertical=cy>.18f?-1:cy<-.18f?1:0; }
        viewport->TopLeftX+=side*pad_x;
        viewport->TopLeftY+=vertical*pad_y;
    }
}
