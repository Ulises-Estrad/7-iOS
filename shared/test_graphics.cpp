#include "PlayerName.hpp"
#include "Display.h"
#include <cassert>
#include <vector>
using namespace rr7;
int main() {
    GraphicsPage page;
    page.fixed_window=true;
    unsigned saves=0;
    rr7_graphics_config applied=defaults;
    auto press=[&](unsigned held,unsigned edge,unsigned time=0) {
        page.input(held,edge,time,[](OptionSound){},[&] {
            applied=page.selected; ++saves; return true;
        });
    };
    press(left,left);
    assert(page.selected.resolution==99 && applied.resolution==100);
    press(left,0,349); assert(page.selected.resolution==99);
    press(left,0,350); assert(page.selected.resolution==98);
    press(left,0,449); assert(page.selected.resolution==98);
    press(left,0,450); assert(page.selected.resolution==97);
    for(int i=0;i<201;i++) press(left,left);
    assert(page.selected.resolution==25);
    for(unsigned i=25;i<200;i++) {
        assert(page.selected.resolution==i);
        press(right,right);
    }
    press(right,right); assert(page.selected.resolution==200);
    press(up,up); press(confirm,confirm);
    assert(applied.resolution==200 && saves==1);
    press(up,up); press(confirm,confirm);
    assert(page.selected.resolution==100 && applied.resolution==200);
    press(down,down); press(confirm,confirm);
    assert(applied.resolution==100 && saves==2);
    for (int i=0;i<5;i++) press(down,down);
    press(left,left);
    assert(page.selected.borderless==1 && page.focused==4);
    for (auto width:{1280u,1902u,2556u,2868u}) {
        unsigned height=width==1280 ? 720 : width==1902 ? 1033 : width==2556 ? 1179 : 1320;
        for(unsigned scale=25;scale<=200;scale++) {
            unsigned w=rr7_scale(width,scale),h=rr7_scale(height,scale);
            RR7Display cfg{width,height,scale};
            auto output=rr7_target(cfg,0x880000,1280,720,1);
            auto world=rr7_target(cfg,0x10000,1280,720,0);
            auto square=rr7_target(cfg,0x10000,512,512,0);
            assert(output.w==width && output.h==height);
            assert(world.w==w && world.h==h && square.w==512 && square.h==512);
            auto full=rr7_view(w,h,0),hud=rr7_view(output.w,output.h,1);
            assert(full.w==w && full.h==h && !full.x && !full.y);
            assert(hud.w<=width && hud.h<=height && abs(int(hud.w*9)-int(hud.h*16))<=8);
            auto a=rr7_scissor(hud,1280,720,{0,0,640,720});
            auto b=rr7_scissor(hud,1280,720,{640,0,640,720});
            assert(a.x+a.w==b.x && b.x+b.w==hud.x+hud.w && a.h==hud.h);
        }
    }
    for (int k:{1,2}) {
        std::vector<uint32_t> pixels(960*540*k*k);
        UiSurface surface{(uint8_t*)pixels.data(),unsigned(960*4*k),k};
        // Profile supplies its own title. Only first-run setup needs a heading.
        PlayerName edit{};
        for (bool first : {false,true}) {
            std::fill(pixels.begin(),pixels.end(),0);
            edit.draw(surface,first);
            auto below=pixels.begin()+80*960*k*k;
            assert((std::count(pixels.begin(),below,0u)!=below-pixels.begin())==first);
            assert(std::count(below,pixels.end(),0xffffffffu)>20);
        }
        for(page.focused=0;page.focused<=apply_row;page.focused++) {
            std::fill(pixels.begin(),pixels.end(),0);
            draw_graphics_page(surface,0,{},false,page,"2868 x 1320");
            assert(std::count(pixels.begin(),pixels.end(),0xffffbf00u)>10);
        }
    }
    puts("PASS: Windows Graphics fields, repeat, Apply, Reset, fixed window, scale, scissor and UI");
}
