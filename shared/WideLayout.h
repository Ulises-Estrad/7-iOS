#pragma once
#include "HudLayout.h"
#include "Display.h"

// Native sprites arrive in painter order. Find the frame of a widget, then
// carry its transform through its contents. The leading edge of a glyph is
// never an anchor. All recognition is in the game's unmodified coordinates.
enum {
    RR7_PAGE_NONE, RR7_PAGE_MENU, RR7_PAGE_MAP, RR7_PAGE_RESULTS
};
enum {
    RR7_BOX_CENTER, RR7_BOX_LEFT, RR7_BOX_RIGHT, RR7_BOX_BOTTOM,
    RR7_BOX_MODAL, RR7_BOX_NEWS, RR7_BOX_HELP, RR7_BOX_TOP, RR7_BOX_MAP, RR7_BOX_PREVIEW
};
typedef struct {
    unsigned page, first, group;
    float slide, listTravel;
    int lower;
    unsigned helpStart, helpEnd;
    float textLeft, textRight;
} RR7Page;

static inline int rr7_canvas_quad(const rr7_sprite_bounds b) {
    return b.left<-.98f && b.right>.98f && b.bottom<-.98f && b.top>.98f;
}
static inline int rr7_shape(const RR7Sprite *s, unsigned w, unsigned h) {
    return !s->rt_off && s->quad && s->vs_hash==0x150e1d1cu &&
           s->tex[0].w==w && s->tex[0].h==h;
}

static inline RR7Page rr7_page(const RR7Sprite *draws, unsigned n, const rr7_hud_range *hud) {
    RR7Page p={0};
    if (hud->kind==RR7_HUD_RESULTS) {
        p.page=RR7_PAGE_RESULTS;
        p.first=hud->first;
        return p;
    }
    int backdrop=0, map=0, banner=0, panel=0;
    unsigned first=n;
    for (unsigned i=0;i<n;++i) {
        const RR7Sprite *s=draws+i;
        if (s->rt_off) continue;
        if (s->vs_hash==0x11eddd41u && s->tex[0].raw==0x10000u) {
            // The background can still be a live race while results slide in.
            first=n;
            map=backdrop=banner=panel=0;
            continue;
        }
        rr7_sprite_bounds b;
        if (!rr7_sprite_bounds_read(s,&b)) continue;
        if (first==n) first=i;
        float width=b.right-b.left;
        if (rr7_shape(s,8,256) && width>1.95f && b.top>.90f) banner=1;
        if (rr7_shape(s,4096,2048)) map=1;
        if (rr7_canvas_quad(b)) {
            if (rr7_shape(s,2048,8) && banner) {
                p.page=RR7_PAGE_RESULTS;
                p.first=first;
                return p;
            }
            if (rr7_shape(s,1024,512) || rr7_shape(s,1280,720) ||
                rr7_shape(s,8,8) || rr7_shape(s,4096,2048)) backdrop=1;
        }
        if ((rr7_shape(s,512,32) && width>.55f) ||
            (rr7_shape(s,1024,32) && width>.89f) ||
            (rr7_shape(s,2048,32) && width>1.8f) ||
            (rr7_shape(s,8,8) && width>1.72f && b.bottom<-.79f && b.top<-.70f)) panel=1;
    }
    // Unadorned FMV and unrelated render-to-texture passes retain their fit.
    if ((backdrop || map) && (banner || panel || map)) {
        p.page=map ? RR7_PAGE_MAP : RR7_PAGE_MENU;
        p.group=map ? RR7_BOX_MAP : RR7_BOX_CENTER;
        p.first=first;
    }
    return p;
}

// Some animated fills stop a fraction of a pixel inside the original
// scissor. Round outwards before scaling, otherwise one bright column of
// the previous pass can survive an otherwise complete transition.
static inline RR7Viewport rr7_coverage(rr7_sprite_bounds b, unsigned w, unsigned h) {
    float x0=fmaxf(-1.f,b.left), x1=fminf(1.f,b.right);
    float y0=fmaxf(-1.f,b.bottom), y1=fminf(1.f,b.top);
    float sx=(float)w/(x1-x0), sy=(float)h/(y1-y0);
    return (RR7Viewport){-(x0+1.f)*sx,(y1-1.f)*sy,2.f*sx,2.f*sy};
}

// Map a guest interval onto the two new edges in one operation. Extending a
// strip and moving its separately drawn caps have to meet at the same pixel.
static inline void rr7_span(RR7Viewport *v, float left, float right, float dx0, float dx1) {
    if (!(right>left)) return;
    float slope=(dx1-dx0)/(right-left);
    v->TopLeftX+=dx0-(1.f+left)*slope;
    v->Width+=2.f*slope;
}

// The stock help movie clips each fly-by at its own masks before it emits
// any glyphs. Widen the complete run once, including controller glyphs.
// Short, stationary copy retains its original font size and left margin.
static inline int rr7_ribbon(const RR7Sprite *draws,unsigned n,unsigned i) {
    if (i+6>=n || !rr7_shape(draws+i,64,64) || !rr7_shape(draws+i+1,64,64) ||
        !rr7_shape(draws+i+2,8,8) || !rr7_shape(draws+i+4,32,64) ||
        !rr7_shape(draws+i+5,32,64) || !rr7_shape(draws+i+6,64,64)) return 0;
    rr7_sprite_bounds b=draws[i+2].bounds;
    return b.right-b.left>1.10f && b.right-b.left<1.22f && b.top-b.bottom<.13f;
}
static inline void rr7_ribbon_text(RR7Page *p,const RR7Sprite *draws,unsigned n,unsigned i) {
    p->helpStart=p->helpEnd=i+7;
    rr7_sprite_bounds bar=draws[i+2].bounds;
    p->textLeft=bar.left+.003125f;
    p->textRight=bar.right-.0020833f;
    int clipped=0;
    for (unsigned j=i+7;j<n && j<i+256;j++) {
        const RR7Sprite *s=draws+j;
        rr7_sprite_bounds b;
        if (!rr7_sprite_bounds_read(s,&b) || rr7_shape(s,256,128)) break;
        if (rr7_shape(s,8,8) && b.right-b.left<.026f &&
            (fabsf(b.left-bar.left)<.012f || fabsf(b.right-bar.right)<.012f)) {
            if (clipped) p->helpEnd=j;
            break;
        }
        if (rr7_shape(s,2048,2048) &&
            (b.left<=p->textLeft+.001f || b.right>=p->textRight-.001f)) clipped=1;
    }
}

static inline int rr7_page_view(RR7Page *p, const RR7Sprite *draws, unsigned n, unsigned i,
                                RR7Viewport *v, RR7Rect fit, unsigned w, unsigned h) {
    if (!p->page || i<p->first || i>=n || (fit.w==w && fit.h==h)) return 0;
    const RR7Sprite *s=draws+i;
    // The pre-race card draws a live vehicle between its last slice and
    // its labels. Move that pass, including its scissor, with the card.
    // The standalone carousel is drawn before the card and stays centered.
    if (p->group==RR7_BOX_PREVIEW && !s->rt_off && s->vs_hash!=0x150e1d1cu &&
        s->vs_hash && s->vs_hash!=0xd99cc771u) {
        v->TopLeftX+=(float)(w-fit.w-fit.x);
        v->TopLeftY-=(float)fit.y;
        return 1;
    }
    rr7_sprite_bounds b;
    if (!rr7_sprite_bounds_read(s,&b)) return 0;
    const unsigned tw=s->tex[0].w, th=s->tex[0].h;
    const float width=b.right-b.left, height=b.top-b.bottom;
    const float l=-(float)fit.x, r=(float)(w-fit.w-fit.x);
    const float t=-(float)fit.y, d=(float)(h-fit.h-fit.y);
    const int solid=tw==8 && th==8;
    const int font=tw==2048 && th==2048;
    if (rr7_canvas_quad(b) && (solid || (tw==2048 && th==8) ||
            (tw==1024 && th==512) || (tw==1280 && th==720))) {
        // A full-screen dim or reveal belongs to the whole display even when
        // a panel behind it is still moving.
        *v=rr7_coverage(b,w,h);
        return 1;
    }
    if (tw==8 && th==256 && width>1.95f) {
        p->group=RR7_BOX_CENTER;
        v->TopLeftX=0; v->Width=(float)w; v->TopLeftY+=t;
        return 1;
    }
    // The GP map may zoom before the chrome fades in. Its grid, event
    // markers, route guides and backing map use the same coordinates.
    if (p->group==RR7_BOX_MAP && !(tw==2048 && th==32 && width>1.8f)) {
        // Keep badges round. Scale the anchor on the grid, not the icon.
        if (tw==th && tw>=16 && tw<=256 && width<.8f && height<1.2f) {
            v->TopLeftX+=l+(r-l)*(.5f+.25f*(b.left+b.right));
            v->TopLeftY+=t+(d-t)*(.5f-.25f*(b.bottom+b.top));
        } else *v=(RR7Viewport){0,0,(float)w,(float)h};
        return 1;
    }
    if (tw==512 && th==256 && width>.97f && height>.95f && p->group==RR7_BOX_CENTER) {
        v->TopLeftX=0; v->Width=(float)w; // scrolling course artwork
        return 1;
    }

    // The modal has three horizontal slices. Text, button outlines, language
    // glyphs and input icons share the modal's travel, not its stretch.
    if (tw==2048 && (th==32 || th==16) && width>1.80f) {
        p->group=RR7_BOX_MODAL;
        p->slide=b.left+1.0333333f;
        v->TopLeftX=0; v->Width=(float)w;
        return 1;
    }
    // Some pages draw the middle slice of a card before its end caps
    // (e.g. Machine Stats). The entire card must follow the same edge.
    if (tw==512 && (th==32 || th==8) && width>.55f && width<.74f) {
        // 0.625 is the two-line command strip. The AV sleeve and camera
        // card (0.71875) share the top edge with the normal 0.5625 card.
        p->group=width>.60f && width<.65f ? RR7_BOX_BOTTOM : RR7_BOX_RIGHT;
    } else if (tw==1024 && (th==8 || th==32 || th==128) && width>.89f && width<1.02f) {
        // Results use a wider 1.0-unit time/standings card than course select.
        p->group=width<.923f ? RR7_BOX_PREVIEW :
                 width<.96f ? RR7_BOX_LEFT : RR7_BOX_RIGHT;
        // The GP results list can exit through the opposite edge. Carry
        // its text, outline, cursor and clip as one widget. Both resting
        // positions end at or before -.65. By the time the list runs
        // into the guest clip plane that plane must be at screen right.
        if (p->group==RR7_BOX_LEFT) {
            float u=fminf(1.f,fmaxf(0.f,(b.left+.65f)/(1.65f-.9375f)));
            p->listTravel=u*u*(3.f-2.f*u);
        }
    } else if (solid && width>1.72f && height>.08f && height<.12f && b.bottom<-.79f) {
        p->group=RR7_BOX_NEWS;
        rr7_span(v,b.left,1,l,r);
        v->TopLeftY+=d;
        return 1;
    } else if (tw==32 && th==32 && p->group==RR7_BOX_CENTER &&
               b.top<.18f && b.bottom>-.26f) {
        // Main menu mode icons precede their question-mark ribbon.
        unsigned j=i+1;
        while (j<n && j-i<10 && rr7_shape(draws+j,32,32)) ++j;
        if (!rr7_ribbon(draws,n,j)) return 0;
        v->TopLeftX+=l;
        return 1;
    } else if (rr7_ribbon(draws,n,i)) {
        rr7_ribbon_text(p,draws,n,i);
        p->group=RR7_BOX_HELP;
        p->lower=b.bottom<-.50f;
    } else if (tw==256 && th==128 && width>.29f && width<.33f && b.right<-.60f) {
        // Union logo terminates the information ribbon.
        v->TopLeftX+=l; v->TopLeftY+=b.bottom<-.50f ? d : 0;
        p->group=RR7_BOX_TOP;
        return 1;
    }

    // The subtitle is emitted at the end of the preceding information
    // card. Baseline and em size remain constant while opacity and X animate.
    // The two exit zooms have different pivots. Even the four-letter
    // Save title shrinks to just a few pixels before disappearing.
    if ((font && height<.102f &&
         (fabsf(b.bottom-height/3.f-.6945f)<.0035f ||
          fabsf(b.bottom-height/6.f-.709f)<.0035f)) ||
        (tw==1024 && th==64 && b.bottom>.77f) ||
        (tw==256 && th==64 && b.bottom>.7f && b.left<-.60f)) {
        v->TopLeftX+=l; v->TopLeftY+=t;
        return 1;
    }
    if (solid && width>1.50f && height<.012f && (b.bottom>.79f || p->group==RR7_BOX_TOP)) {
        rr7_span(v,b.left,fminf(b.right,1.f),l,r);
        if (b.bottom>.79f) v->TopLeftY+=t;
        return 1;
    }
    // The editable racing number follows a smaller copy printed in the
    // information card. Keep the large plates and their arrows together.
    if (p->group==RR7_BOX_RIGHT && tw==128 && th==256 && width>.18f &&
        height>.5f && i+1<n && rr7_shape(draws+i+1,128,256)) {
        p->group=RR7_BOX_CENTER;
    }
    // Machine carousel arrows bracket the 3-D preview, not the text
    // panel that immediately precedes them. Its busy icon stays centered.
    if (p->group==RR7_BOX_LEFT && i && tw==32 && th==32 &&
        rr7_shape(s-1,32,32) && s->tex[0].raw==s[-1].tex[0].raw &&
        // Audio sliders have the same texture and 1.03-unit span.
        b.left-s[-1].bounds.left>1.09f && b.left-s[-1].bounds.left<1.17f &&
        fabsf(b.bottom-s[-1].bounds.bottom)<.01f) {
        v->TopLeftX+=r;
        p->group=RR7_BOX_CENTER;
        return 1;
    }
    switch (p->group) {
        case RR7_BOX_TOP:
            v->TopLeftX+=l;
            if (th==128 && tw==1024) v->TopLeftY+=t;
            break;
        case RR7_BOX_LEFT:
            v->TopLeftX+=l+p->listTravel*(r-l);
            v->TopLeftY+=t;
            break;
        case RR7_BOX_PREVIEW:
        case RR7_BOX_RIGHT: v->TopLeftX+=r; v->TopLeftY+=t; break;
        case RR7_BOX_BOTTOM: v->TopLeftX+=r; v->TopLeftY+=d; break;
        case RR7_BOX_MODAL:
            v->TopLeftX+=p->slide*(r-l)*.5f;
            break;
        case RR7_BOX_NEWS:
            // The engine clips the entire text run at the edge of its atlas.
            // A single continuous transform preserves the scroll phase.
            if (font) rr7_span(v,-.712f,1,l,r);
            else v->TopLeftX+=l;
            v->TopLeftY+=d;
            break;
        case RR7_BOX_HELP:
            if (i>=p->helpStart && i<p->helpEnd)
                rr7_span(v,p->textLeft,p->textRight,l,r);
            else if (solid && width>1.1f) rr7_span(v,b.left,b.right,l,r);
            else if ((solid || (tw==32 && th==64)) && b.left>.42f) v->TopLeftX+=r;
            else v->TopLeftX+=l;
            if (p->lower) v->TopLeftY+=d;
            break;
        default: return 0;
    }
    return 1;
}
