#include "SevenScanout.h"
#include <assert.h>
#include <stdio.h>

static RR7Sprite quad(unsigned w,unsigned h,float l,float r,float b,float t) {
    RR7Sprite q={0};
    q.vs_hash=0x150e1d1c;
    q.tex[0].w=w; q.tex[0].h=h;
    const float vertices[][5]={{l,t,0,1,9},{r,t,0,1,9},{l,b,0,1,9},{r,b,0,1,9}};
    const uint32_t order[]={0,1,2,2,1,3};
    seven_bounds(&q,(const uint8_t*)vertices,sizeof(vertices[0]),4,order,6);
    assert(q.quad && q.bounds.left==l && q.bounds.top==t &&
           q.bounds.right==r && q.bounds.bottom==b);
    return q;
}
static void check_av(unsigned w,unsigned h) {
    RR7Sprite a[5]={0};
    a[0].vs_hash=0x11eddd41;
    a[0].tex[0].raw=0x10000;
    a[0].tex[0].set=1;
    // Measured AV strip and the extrema of the scrolling text and header.
    a[1]=quad(2048,8,-1.0024f,1.0038f,-1.0111f,-.7833f);
    a[2]=quad(2048,2048,-.9992f,-.963f,-.8826f,-.7931f);
    a[3]=quad(2048,2048,.9646f,1.0008f,-.8826f,-.7931f);
    a[4]=quad(512,32,-.7837f,.8257f,.7778f,.8889f);
    rr7_hud_range av=rr7_find_hud_range(a,5,w,h);
    assert(av.kind==RR7_HUD_AV && av.first==1 && av.end==5);
    RR7Rect c=rr7_view(w,h,1);
    for (unsigned i=1;i<5;++i) {
        RR7Viewport d={c.x,c.y,c.w,c.h};
        float vp[]={c.x,c.y,c.w,c.h};
        unsigned sc[]={c.x,c.y,c.w,c.h};
        rr7_anchor_sprite(&av,i,&a[i],&d,c.x,c.y,w,h);
        seven_snap_edges(&d,c,w,h);
        assert(seven_reframe(vp,sc,d,w,h));
        assert(sc[0]==(i!=4 ? 0 : c.x) && sc[2]==(i!=4 ? w : c.w));
        assert(sc[3]==c.h && sc[1]==(i==4 ? 0 : h-c.h));
        assert(vp[1]>=0 && vp[3]==c.h);
    }
}
static void check_tiles(unsigned w,unsigned h) {
    RR7Rect c=rr7_view(w,h,1);
    float view[8]={1,1,1,1,0,0,0,0};
    seven_world_projection(view,(RR7Display){w,h,67},1280,720);
    assert(fabsf(view[0]*w/view[1]/h-16.f/9)<.0001f && view[2]==1);
    if (c.w==w) return;
    float pts[][5]={{-.9992f,0,0,1,7},{-.963f,0,0,1,8},{-.9992f,1,0,1,9},{-.963f,1,0,1,10}};
    float out[18][5]={0};
    uint32_t order[]={0,1,2,2,1,3};
    for (int side=0;side<=1;side++) {
        unsigned count=seven_marquee((uint8_t*)out,sizeof(out),(const uint8_t*)pts,sizeof pts[0],4,order,c.w,w);
        assert(count==12);
        assert(fabsf((out[1][0]-out[0][0])*w-.0362f*c.w)<.001f);
        assert(fabsf((out[6][0]-out[0][0])*w-2.f*c.w)<.001f);
        for (unsigned i=0;i<count;i++) assert(out[i][4]==pts[order[i%6]][4]);
        for (int i=0;i<4;i++) pts[i][0]+=1.9638f;
    }
    assert(!seven_marquee((uint8_t*)out,sizeof(out),(const uint8_t*)pts,sizeof pts[0],3,order,c.w,w));
}
static void check_frame(unsigned w,unsigned h) {
    check_tiles(w,h);
    check_av(w,h);
    // Measured guest bounds in the Windows Midtown Parkway draw stream.
    RR7Sprite a[7]={0};
    a[0].vs_hash=0x11eddd41;
    a[0].tex[0].raw=0x10000;
    a[0].tex[0].set=1;
    a[1]=quad(512,512,-.8711f,-.4336f,.1042f,.8819f);
    a[2]=quad(512,32,-1.0039f,-.4820f,-.8792f,-.5514f);
    a[3]=quad(512,32,.4836f,1.0055f,.2736f,.8903f);
    a[4]=quad(256,256,.5445f,.8758f,-.8486f,-.2931f);
    a[5]=quad(8,8,-1,1,-1,1);
    a[6]=quad(8,64,-.2611f,.2639f,.2531f,.4308f);
    assert(!rr7_find_hud_range(a,7,1920,1080).kind);
    assert(!rr7_find_hud_range(a+1,6,w,h).kind);
    rr7_hud_range range=rr7_find_hud_range(a,7,w,h);
    assert(range.kind==RR7_HUD_RACE);
    assert(range.map==1 && range.nitrous==2 && range.times==3 && range.speed==4);
    assert(range.overlay==5 && range.end==7);
    RR7Rect c=rr7_view(w,h,1);
    for (unsigned i=1;i<7;i++) {
        RR7Viewport d={c.x,c.y,c.w,c.h};
        float vp[]={c.x,c.y,c.w,c.h};
        unsigned sc[]={c.x,c.y,c.w,c.h};
        rr7_anchor_sprite(&range,i,&a[i],&d,c.x,c.y,w,h);
        seven_snap_edges(&d,c,w,h);
        assert(seven_reframe(vp,sc,d,w,h));
        assert(sc[0]==vp[0] && sc[1]==vp[1] && sc[2]==vp[2] && sc[3]==vp[3]);
        if (i<=4) {
            assert((i<=2 ? sc[0]==0 : sc[0]+sc[2]==w));
            assert((i%2 ? sc[1]==0 : sc[1]+sc[3]==h));
            assert(sc[2]==c.w && sc[3]==c.h);
        } else if(i==5) {
            assert(sc[0]==0 && sc[1]==0 && sc[2]==w && sc[3]==h);
        } else {
            assert(sc[0]==c.x && sc[1]==c.y && sc[2]==c.w && sc[3]==c.h);
        }
    }
    // Map the full menu car viewport once. A valid smaller raster is retained.
    RR7Rect all=seven_raster(c,1280,720,(RR7Rect){0,0,1280,720});
    assert(all.x==c.x && all.y==c.y && all.w==c.w && all.h==c.h);
    RR7Rect small=seven_raster(c,1280,720,(RR7Rect){640,360,640,360});
    assert(small.x+small.w==c.x+c.w && small.y+small.h==c.y+c.h);
    all=seven_raster(c,1280,720,(RR7Rect){0,0,1920,1080});
    assert(all.x==c.x && all.y==c.y && all.w==c.w && all.h==c.h);
}
static void check_composite(void) {
    const unsigned vs=0x11eddd41, fp=0x043e3e81;
    assert(seven_camera_triangle(vs,fp,257,32,3,0,1,65536,1920,1080));
    assert(seven_camera_triangle(vs,fp,257,32,3,0,1,65536,1280,720));
    assert(!seven_camera_triangle(vs,fp,257,32,3,0,1,65536,512,512));
    assert(!seven_camera_triangle(vs,fp,257,32,3,0,0,65536,1280,720));
    assert(!seven_camera_triangle(vs,fp,257,32,3,1,1,65536,1280,720));
    assert(!seven_camera_triangle(vs,fp,257,32,6,0,1,65536,1280,720));
    assert(!seven_camera_triangle(vs,fp+1,257,32,3,0,1,65536,1280,720));
    for (int i=0;i<3;++i) {
        const float *p=seven_screen_vertices[i];
        assert(p[3]==1 && p[4]==(1+p[0])/2 && p[5]==(1-p[1])/2);
    }
    for (int x=0;x<=1;++x) for (int y=0;y<=1;++y) {
        float u=x*.5f, v=(1-y)*.5f;
        assert(1-u-v>=0.f);
        for (int axis=0;axis<2;++axis) {
            float pos=seven_screen_vertices[0][axis]*u+seven_screen_vertices[1][axis]*(1-u-v)+
                      seven_screen_vertices[2][axis]*v;
            assert(pos==(axis ? 1-2*y : 2*x-1));
        }
    }
}
int main(void) {
    check_composite();
    RR7Rect clear=seven_clear_extent(0x880000,1,1408,768);
    assert(clear.w==1280 && clear.h==720);
    assert(seven_clear_extent(0x10000,0,1408,768).w==1280);
    assert(seven_clear_extent(0x1a00000,0,1408,768).w==1408);
    assert(seven_clear_extent(0,1,512,512).w==512);
    const unsigned ui=seven_depth_key(RR7_DISPLAY,2796,1290);
    const unsigned world=seven_depth_key(RR7_WORLD,2796,1290);
    const unsigned small=seven_depth_key(RR7_SMALL,256,128);
    assert(world!=ui && ui!=small && world!=small);
    assert(world==seven_depth_key(RR7_WORLD,1398,645));
    assert(small!=seven_depth_key(RR7_OTHER,512,128));
    assert(seven_fresh_depth(ui,20,19,1) && seven_fresh_depth(world,20,20,0));
    assert(!seven_fresh_depth(world,20,20,1) && !seven_fresh_depth(small,20,19,1));
    SevenScan scan={0};
    assert(!seven_presentable(scan,3,1));
    seven_wrote(&scan,0,5,1);
    seven_wrote(&scan,0,5,0);
    assert(scan.world && seven_presentable(scan,3,5));
    seven_wrote(&scan,2,9,0);
    assert(!scan.world && scan.slot==2 && scan.writes==1);
    assert(!seven_presentable(scan,2,9) && !seven_presentable(scan,3,5));
    assert(seven_presentable(scan,3,9));
    for (unsigned i=0;i<3;i++) {
        unsigned offset=(unsigned[]){0,0x880000,0x10000}[i];
        unsigned p=seven_pass(offset,256,128,i!=2);
        assert(p==RR7_SMALL);
        assert(seven_bloom_pass(p,0x043e4181,0)==seven_bloom_pass(p,0x043e4281,1));
        assert(seven_bloom_pass(p,0x043e4281,0)!=seven_bloom_pass(p,0x043e4281,1));
        assert(seven_bloom_pass(p,0x043e4281,0)==seven_bloom_pass(p,0x043e4481,1));
        assert(seven_bloom_pass(RR7_DISPLAY,0x043e4281,0)==RR7_DISPLAY);
    }
    assert(seven_pass(0x10000,1280,720,0)==RR7_WORLD);
    assert(seven_pass(0x10000,256,128,0)==RR7_SMALL);
    assert(seven_pass(0x10000,512,512,0)==RR7_REFLECTION);
    assert(seven_pass(0x880000,512,512,1)==RR7_REFLECTION);
    assert(seven_pass(0x880000,1920,1080,1)==RR7_DISPLAY);
    assert(seven_pass(0x880000,1280,720,1)==RR7_DISPLAY);
    assert(seven_pass(0x880000,1280,720,0)==RR7_OTHER);
    check_frame(2796,1290);
    check_frame(1280,590);
    check_frame(2796,1290);
    check_frame(1902,1033);
    check_frame(1921,1079);
    check_frame(2048,1536);
    puts("PASS display ownership, viewports, reflection reuse and race HUD anchors");
}
