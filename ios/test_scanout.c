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
    assert(rr7_classify_hud(a,5).kind==RR7_HUD_AV);
    assert(av.kind==RR7_HUD_AV && av.first==1 && av.end==5);
    for (unsigned t=0;t<=20;t++) {
        float shift=.01f*t;
        a[1]=quad(2048,8,-1.0024f,1.0038f,-1.0111f-shift,-.7833f-shift);
        assert(rr7_find_hud_range(a,5,w,h).kind==RR7_HUD_AV);
    }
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
static void check_single_strip(unsigned w,unsigned h) {
    RR7Rect c=rr7_view(w,h,1);
    float view[8]={1,1,1,1,0,0,0,0};
    seven_world_projection(view,(RR7Display){w,h,67},1280,720);
    assert(fabsf(view[0]*w/view[1]/h-16.f/9)<.0001f && view[2]==1);
    if (c.w==w) return;
    // Left, center and right are one continuous strip even midway through
    // a hide transition. An extra glyph must never appear in either margin.
    for (int k=-1; k<=1; ++k) {
        float x=.98f*k;
        float pts[][5]={{x,-.8826f,0,1,7},{x+.03f,-.8826f,0,1,8},
                        {x,-.7931f,0,1,9},{x+.03f,-.7931f,0,1,10}};
        const rr7_sprite_bounds b={x,x+.03f,-.8826f,-.7931f};
        seven_av_height((uint8_t*)pts,sizeof pts[0],4,b,c.w,w);
        assert(pts[0][0]==x && pts[3][0]==x+.03f);
        assert(fabsf(pts[0][1]+pts[2][1]-b.bottom-b.top)<.00001f);
        assert(fabsf((pts[2][1]-pts[0][1])/(b.top-b.bottom)-fminf((float)w/c.w,1.25f))<.00001f);
        for(int i=0;i<4;i++) assert(pts[i][4]==7+i);
    }
}
static void check_frame(unsigned w,unsigned h) {
    check_single_strip(w,h);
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
static void check_reflection(void) {
    SevenCube c={.parent=72};
    unsigned to[]={14,15};
    for (unsigned i=0;i<6;i++) {
        unsigned off=0x01a50000u+i*0x40000u;
        assert(seven_cube_face(off,256,256)==(int)i);
        assert(seven_cube_face(off+4,256,256)==-1);
        assert(seven_cube_face(off,512,512)==-1);
        c.face[i]=30+i;
        assert(!seven_cube_sample(&c,to,2));
        seven_cube_written(&c,off,16);
        assert(!seven_cube_sample(&c,to,2));
        seven_cube_written(&c,off,c.face[i]);
    }
    assert(seven_cube_face(0x10000,256,256)==-1);
    assert(seven_cube_face(0x01bd0000,256,256)==-1);
    assert(seven_cube_request(0x01a50000,256,256,0xa5,1,0xaae4));
    assert(!seven_cube_request(0x01a50000,256,256,0xa5,2,0xaae4));
    assert(!seven_cube_request(0x01a50000,256,256,0x86,1,0xaae4));
    assert(!seven_cube_request(0x01a50000,256,256,0xa5,1,0xaaaa));
    assert(!seven_cube_request(0x01a90000,256,256,0xa5,1,0xaae4));
    assert(seven_cube_sample(&c,to,2)==72);
    to[1]=32;
    assert(!seven_cube_sample(&c,to,2)); // even a second render target matters
    seven_cube_forget(&c,32);
    c.face[2]=48;
    assert(!seven_cube_sample(&c,to,2));
    seven_cube_written(&c,0x01ad0000,48);
    assert(seven_cube_sample(&c,to,2)==72);
}

static void check_foliage(void) {
    const float near_opaque=nextafterf(1.f,0.f);
    const float cut=seven_alpha_reference(0x206u,1.f);
    assert(near_opaque>=cut && 254.f/255.f<cut && .999998f<cut);
    for(unsigned f=0x200; f<=0x207; ++f)
        for(unsigned byte=0; byte<=255; ++byte) {
            float ref=byte/255.f;
            float result=seven_alpha_reference(f,ref);
            if(f!=0x206u || byte!=255) assert(result==ref);
            // No source texel with a different 8-bit alpha changes sides.
            for(unsigned sample=0;sample<=255;++sample)
                assert((sample/255.f>=ref)==(sample/255.f>=result));
        }
}

static void check_shadows(void) {
    const unsigned vs=0xf8e3a0b5, fp=0x043d0501, point=0x01053f00;
    assert(seven_scenery_filter(RR7_WORLD,vs,fp,point,512,256,10));
    assert(seven_scenery_filter(RR7_WORLD,0xe4b2efe3,0x043d8401,point,512,512,10));
    assert(seven_scenery_filter(RR7_REFLECTION,0x6384ec2d,0x043d6601,point,256,1024,11));
    assert(!seven_scenery_filter(RR7_OTHER,0x6384ec2d,0x043d6601,point,256,1024,11));
    assert(!seven_scenery_filter(RR7_WORLD,0xe4b2efe3,fp,point,512,512,10));
    assert(!seven_scenery_filter(RR7_WORLD,vs,fp,point,16,16,5));
    assert(!seven_scenery_filter(RR7_WORLD,vs,fp,point,512,256,1));
    assert(!seven_scenery_filter(RR7_WORLD,vs,fp,0x02063f00,512,256,10));
    assert(!seven_scenery_filter(RR7_WORLD,vs,0,point,512,256,10));
    assert(!seven_scenery_filter(RR7_WORLD,0,fp,point,512,256,10));
    assert(!seven_scenery_filter(RR7_REFLECTION,vs,fp,point,512,256,10));
    assert(!seven_scenery_filter(RR7_DISPLAY,vs,fp,point,512,256,10));
    assert(seven_shadow_atlas(0x1a00000,512,128));
    assert(!seven_shadow_atlas(0x1a00000,512,512));
    assert(!seven_shadow_atlas(0x10000,512,128));
    assert(seven_shadow_unit(0xcfb74e9d)==2 && seven_shadow_unit(0x125f0d68)==1);
    RR7Display phone={2796,1290,100,0,1,0};
    float c[]={.125f,-.5f,.125f,.5f};
    assert(!seven_shadow_lookup(c,1,0,phone));
    assert(!seven_shadow_lookup(c,1,0xcfb74e9d,(RR7Display){1920,1080,100,0,1,0}));
    assert(c[0]==.125f && c[1]==-.5f);
    // The prior mapping left the active tile at x=815 in a 896px preview.
    float r=1290.f*16.f/(2796.f*9.f);
    assert((2.f*814.f/896.f-1.f)/r<1.f && (2.f*816.f/896.f-1.f)/r>1.f);
    RR7Display outputs[]={phone,{2796,1290,50,0,1,0},{2048,1536,75,0,1,0}};
    for (unsigned i=0;i<3;i++) for (unsigned tile=0;tile<4;tile++) {
        RR7Display d=outputs[i];
        float world[8]={1.f,1.f}, x=1.f,y=1.f;
        seven_world_projection(world,d,1920,1080);
        assert(seven_shadow_projection(&x,&y,d));
        float center=tile*.25f+.125f;
        float uv[]={1,1,1,1,.125f,-.5f,center,.5f,1,1,1,1};
        assert(seven_shadow_lookup(uv,3,0x125f0d68,d));
        assert(uv[0]==1 && uv[8]==1 && uv[6]==center && uv[7]==.5f);
        for (int j=-512;j<=512;j++) {
            float clipX=(j/512.f)/world[0],clipY=(j/512.f)/world[1];
            float u=512.f*(uv[6]+uv[4]*clipX)-tile*128.f;
            float v=128.f*(uv[7]+uv[5]*clipY);
            assert(u>=.499f && u<=127.501f && v>=.499f && v<=127.501f);
            assert(fabsf(u-(64.f+64.f*x*clipX))<.001f);
            assert(fabsf(v-(64.f-64.f*y*clipY))<.001f);
        }
    }
}

static void check_nitrous(void) {
    // On Industrial Drive the normal offscreen world switches to a display
    // bank before the boost mesh. Either bank, including zero, is legal.
    for (unsigned bank=0;bank<2;bank++) for (unsigned high=0;high<2;high++) {
        const unsigned off=bank ? 0x880000u : 0, w=high ? 1920 : 1280, h=high ? 1080 : 720;
        SevenBorrow b={0};
        assert(!seven_race_bank(&b,1,off,w,h,0,0,0,0));
        assert(!seven_race_bank(&b,1,off,w,h,1,1,0,0));
        assert(!seven_race_bank(&b,1,off,w,h,1,0,1,0));
        assert(!seven_race_bank(&b,1,off,256,128,1,0,0,0));
        assert(!seven_race_bank(&b,1,off,w,h,1,0,0,0x43e2b01));
        assert(!b.active && seven_race_bank(&b,1,off,w,h,1,0,0,0));
        for (int j=0;j<595;j++) assert(seven_race_bank(&b,1,off,w,h,0,0,0,0));
        assert(!seven_race_bank(&b,1,off^0x880000u,w,h,0,0,0,0));
        const unsigned mesh[]={0x43e4a81,0x43e3e81,0x43e3901};
        for (int i=0;i<3;++i) {
            assert(seven_boost_image(&b,0x10000,w,h,mesh[i],off,w,h));
            assert(!seven_boost_image(&b,0x10000,w,h,mesh[i],off^0x880000u,w,h));
            assert(!seven_boost_image(&b,0x10000,w,h,mesh[i],off,w/2,h/2));
        }
        assert(!seven_boost_image(&b,0x10000,w,h,0x43e2b01,off,w,h));
        b=(SevenBorrow){0};
        assert(!seven_boost_image(&b,0x10000,w,h,mesh[0],off,w,h));
    }
}
int main(void) {
    check_nitrous();
    check_foliage();
    check_shadows();
    check_reflection();
    SevenBodies groups={0};
    float constants[8][4]={{0}};
    assert(!seven_body_group(&groups,constants,127));
    for (unsigned i=0;i<34;i++) {
        constants[7][0]=(float)i;
        unsigned expected=i<32 ? 1u<<i : 0;
        assert(seven_body_group(&groups,constants,sizeof constants)==expected);
        constants[0][1]=1.f;
        assert(seven_body_group(&groups,constants,sizeof constants)==expected);
    }
    assert(groups.count==32);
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
