#include "WideLayout.h"
#include <assert.h>
#include <stdio.h>

static RR7Sprite box(unsigned w,unsigned h,float l,float r,float b,float t) {
    RR7Sprite a={0};
    a.vs_hash=0x150e1d1c; a.quad=1;
    a.tex[0].w=w; a.tex[0].h=h;
    a.bounds=(rr7_sprite_bounds){l,r,b,t};
    return a;
}
static void layout(unsigned w,unsigned h) {
    const RR7Rect c=rr7_view(w,h,1);
    const RR7Viewport base={c.x,c.y,c.w,c.h};
    const rr7_hud_range none={0};
    const float x=w-c.w,y=h-c.h;
    RR7Sprite draws[]={
        box(1024,512,-1.002f,1,-.9997f,1),
        box(8,256,-1,1,.52f,1),
        box(512,32,.43f,1.149f,.88f,.94f),  // AV info card
        box(2048,2048,.464f,.48f,.86f,.89f),
        box(1024,32,.149f,1.056f,-.33f,-.27f), // pre-race 3D pass
        {.vs_hash=0x5a0dd066u},
        box(1024,32,-.71f,.227f,.64f,.71f),
        box(2048,2048,.91f,.92f,.4f,.48f),
        box(512,8,.52f,1.145f,-.74f,-.61f),
        box(2048,2048,-.51f,-.48f,-.77f,-.73f),
        box(2048,32,-1.033333f,.904f,.60f,.65f),
        box(2048,2048,.69f,.73f,.34f,.39f),
        box(8,8,-.74f,1.02f,-.90f,-.80f),
        box(2048,2048,-.712f,-.698f,-.90f,-.81f),
        box(2048,2048,.982f,1.0f,-.90f,-.81f),
        box(8,8,-.9993f,1.f,-1,.9998f),
        box(2048,2048,-.33f,-.30f,.7205f,.7985f),
    };
    enum { n=sizeof(draws)/sizeof(draws[0]) };
    RR7Page p=rr7_page(draws,n,&none);
    assert(p.page==RR7_PAGE_MENU);
    RR7Viewport out[n];
    for (unsigned i=0;i<n;++i) {
        RR7Viewport v=base;
        assert(rr7_page_view(&p,draws,n,i,&v,c,w,h));
        assert(isfinite(v.TopLeftX) && isfinite(v.Width));
        if (i==0 || i==15) { // real edge, including sub-pixel fade
            assert(v.TopLeftX<=.01f && v.TopLeftY<=.01f);
            assert(v.TopLeftX+v.Width>=w-.01f && v.TopLeftY+v.Height>=h-.01f);
        }
        if (i>=2 && i<=5) assert(v.TopLeftX==x && v.TopLeftY==0);
        if (i==6 || i==7 || i==16) assert(!v.TopLeftX && !v.TopLeftY);
        if (i==8 || i==9) assert(v.TopLeftX==x && v.TopLeftY==y);
        if (i==10) assert(!v.TopLeftX && v.Width==w);
        if (i==11) assert(fabsf(v.TopLeftX-c.x)<.01f);
        if (i==13 || i==14) assert(fabsf(v.TopLeftX+v.Width-w)<.01f && v.TopLeftY==y);
        out[i]=v;
    }
    assert(out[13].Width==out[14].Width && out[13].TopLeftX==out[14].TopLeftX);

    RR7Sprite result[]={
        box(8,256,-1,1,.52f,1),box(2048,8,-1,1,-1,1),
        box(1024,32,.06f,1.06f,-.36f,-.29f),box(2048,2048,.62f,.65f,-.26f,-.21f)
    };
    p=rr7_page(result,4,&none);
    assert(p.page==RR7_PAGE_RESULTS);
    for (unsigned i=0;i<4;++i) {
        RR7Viewport v=base;
        assert(rr7_page_view(&p,result,4,i,&v,c,w,h));
        if (i>=2) assert(v.TopLeftX==x);
    }
    // GP "Menu" exit, including the last partial frame. The list
    // leaves through the right of the screen, not a fitted viewport.
    float prior=-1;
    const float xList[]={-.705f,-.652f,-.355f,.18f,.49f,.85f,.98f,1.f};
    for (unsigned j=0;j<sizeof(xList)/sizeof(xList[0]);++j) {
        float left=xList[j];
        RR7Sprite list[]={box(1024,32,left,left+.9375f,-.07f,-.01f),
                          box(1024,8,left,left+.9375f,-.01f,.65f),
                          box(1024,32,left,left+.9375f,.65f,.72f),
                          box(2048,2048,left+.083f,left+.10f,.31f,.39f),
                          box(128,128,left+.037f,left+.073f,.23f,.31f)};
        p.first=0;
        for (unsigned i=0;i<5;i++) {
            RR7Viewport v=base;
            assert(rr7_page_view(&p,list,5,i,&v,c,w,h));
            assert(v.Width==c.w && v.Height==c.h);
            if (i) assert(fabsf(v.TopLeftX-prior)<.01f);
            assert(v.TopLeftX>=prior-.01f);
            if (j<2) assert(v.TopLeftX==0);
            if (j>=3) assert(v.TopLeftX+v.Width==w);
            prior=v.TopLeftX;
        }
    }
    RR7Sprite map[]={box(4096,2048,-2,3,-2,3),box(128,128,.35f,.45f,-.14f,.06f)};
    p=rr7_page(map,2,&none);
    RR7Viewport v=base;
    assert(p.page==RR7_PAGE_MAP && rr7_page_view(&p,map,2,1,&v,c,w,h));
    assert(v.Width==c.w && v.Height==c.h && fabsf(v.TopLeftX-.70f*x)<.01f);
    // The backdrop alone must not stretch a movie, reflection or icon.
    assert(!rr7_page(draws,1,&none).page);
    RR7Sprite isolated[]={box(1280,720,-1,1,-1,1),box(512,32,.43f,1.15f,.88f,.94f)};
    isolated[1].rt_off=0x20000;
    assert(!rr7_page(isolated,2,&none).page);
    v=base;
    assert(!rr7_page_view(&p,map,2,0,&v,(RR7Rect){0,0,1920,1080},1920,1080));
}
int main(void) {
    layout(2796,1290);layout(1280,590);layout(1902,1033);
    layout(1921,1079);layout(2048,1536);layout(3440,1440);
    puts("PASS page cards, car inset, modal clips, headings, results and GP map at six aspect ratios");
}
