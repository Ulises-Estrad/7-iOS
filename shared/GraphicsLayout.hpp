#pragma once
#include "Graphics.hpp"
namespace rr7 {
struct UiGlyph {
    uint16_t offset, runs;
    uint8_t width, height;
    int8_t top;
};

#include "rr7_graphics_font.inc"

using GlyphAlpha = std::array<uint8_t,32*32>;
const GlyphAlpha& glyph_alpha(unsigned index)
{
    static const auto atlas=[] {
        std::array<GlyphAlpha,std::size(ui_glyphs)> decoded{};
        for (unsigned i=0; i<decoded.size(); ++i) {
            const auto& g=ui_glyphs[i];
            auto* output=decoded[i].data();
            for (unsigned r=0; r<g.runs; ++r) {
                const auto run=ui_alpha_runs[g.offset+r];
                output=std::fill_n(output,(run&15u)+1,uint8_t((run>>4)*17));
            }
        }
        return decoded;
    }();
    return atlas[index];
}

struct UiSurface {
    uint8_t* pixels;
    unsigned pitch;
    int density;

    uint32_t& pixel(int x, int y) const
    {
        return reinterpret_cast<uint32_t*>(pixels + y*pitch)[x];
    }

    static uint32_t mix(uint32_t first, uint32_t second, unsigned alpha)
    {
        uint32_t result = 0xff000000u;
        for (int shift : {0, 8, 16}) {
            const auto a = (first >> shift) & 255u;
            const auto b = (second >> shift) & 255u;
            result |= ((a*(255-alpha)+b*alpha+127)/255) << shift;
        }
        return result;
    }

    void fill(int x, int y, int width, int height, uint32_t color) const
    {
        x*=density; y*=density; width*=density; height*=density;
        for (int row=y; row<y+height; ++row) {
            auto begin = &pixel(x, row);
            std::fill_n(begin, width, color);
        }
    }

    void text(int left, int baseline, const char* label, float scale, uint32_t color, float horizontal=1.f) const
    {
        float x = float(left*density);
        baseline*=density;
        scale*=density;
        const float scale_x=scale*horizontal;
        for (unsigned char c; (c=*label++);) {
            if (c == ' ') {
                x += 8*scale_x;
                continue;
            }
            if (c < 33 || c > 126) c = '?';
            const auto& g = ui_glyphs[c-33];
            const auto& alpha=glyph_alpha(c-33);
            const float y = baseline+g.top*scale;
            const auto texel = [&](int gx, int gy) {
                if (gx < 0 || gy < 0 || gx >= g.width || gy >= g.height) return 0.f;
                return float(alpha[gy*g.width+gx]);
            };
            for (int py=int(y); py<std::min(int(std::ceil(y+g.height*scale)), int(RR7_GRAPHICS_UI_HEIGHT)*density); ++py) {
                const float sy = (py+0.5f-y)/scale-0.5f;
                const int gy = int(std::floor(sy));
                const float ty = sy-gy;
                for (int px=int(x); px<std::min(int(std::ceil(x+g.width*scale_x)), int(RR7_GRAPHICS_UI_WIDTH)*density); ++px) {
                    const float sx = (px+0.5f-x)/scale_x-0.5f;
                    const int gx = int(std::floor(sx));
                    const float tx = sx-gx;
                    const float top = texel(gx,gy)*(1-tx)+texel(gx+1,gy)*tx;
                    const float bottom = texel(gx,gy+1)*(1-tx)+texel(gx+1,gy+1)*tx;
                    const auto a = unsigned(top*(1-ty)+bottom*ty+0.5f);
                    if (a) {
                        auto& dst=pixel(px,py);
                        const auto keep=((dst>>24)*(255-a)+127)/255;
                        const auto opacity=a+keep;
                        dst=(mix(dst,color,(a*255+opacity/2)/opacity)&0xffffffu) | (opacity<<24);
                    }
                }
            }
            x += (g.width+2.5f)*scale_x;
        }
    }

    void arrow(int x, int y, int direction,uint32_t color) const
    {
        for (int dy=-6; dy<=6; ++dy) {
            const int width=7-std::abs(dy);
            for (int n=0; n<width; ++n) fill(x+n*direction,y+dy,1,1,color);
        }
    }
};
void draw_options_frame(const UiSurface& ui, int top, int bottom)
{
    // The stock Options frame dims the animated backdrop. Its outline stays
    // white farther across the panel than the translucent black interior.
    constexpr float left=145.f, right=602.f, radius=9.f;
    const int density=ui.density;
    for(int y=top*density;y<bottom*density;++y) {
        const float fy=(y+0.5f)/density;
        // Between the rounded corners the entire panel row is identical.
        if (fy-1.f/density>=top+radius && fy<=bottom-radius) {
            std::memcpy(&ui.pixel(int(left)*density,y),&ui.pixel(int(left)*density,y-1),
                        size_t(right-left)*density*sizeof(uint32_t));
            continue;
        }
        for(int x=int(left)*density;x<int(right)*density;++x) {
            const float fx=(x+0.5f)/density;
            const float dx=std::max(0.f,left+radius-fx);
            const float dy=std::max(0.f,std::max(top+radius-fy,fy-bottom+radius));
            const float distance=radius-std::sqrt(dx*dx+dy*dy);
            const float edge=std::clamp(distance*density+0.5f,0.f,1.f);
            if(edge==0) continue;
            const float rim=edge*std::clamp((3.7f-distance)*density+0.5f,0.f,1.f)
                *std::clamp((right-fx)/325.f,0.f,1.f);
            const float shadow=edge*std::clamp((right-fx)*0.00148f,0.f,0.64f);
            const float alpha=rim+(1.f-rim)*shadow;
            if(alpha<=0.f) continue;
            const unsigned gray=unsigned(255.f*rim/alpha+0.5f);
            ui.pixel(x,y)=(unsigned(alpha*255.f+0.5f)<<24)|(gray*0x010101u);
        }
    }
}

void draw_options_rule(const UiSurface& ui,int y)
{
    const int density=ui.density;
    for(int x=165*density;x<572*density;++x) {
        const float pos=(x+0.5f)/density;
        const float fade=std::clamp((572.f-pos)/306.f,0.f,1.f);
        for(int row=0;row<2*density;++row) {
            const float edge=std::clamp(1.45f*density-row,0.f,1.f);
            const unsigned ink=unsigned(255*fade*edge);
            if (!ink) continue;
            auto& pixel=ui.pixel(x,y*density+row);
            const unsigned under=((pixel>>24)*(255-ink)+127)/255;
            const unsigned alpha=ink+under;
            const unsigned gray=(255*ink+(pixel&255)*under+alpha/2)/alpha;
            pixel=(alpha<<24)|(gray*0x010101u);
        }
    }
}



using AnimatedRows = std::array<bool,apply_row+1>;
int graphics_baseline(unsigned row) { return 117+int(row)*30+(row>=reset_row ? 1 : 0); }
void draw_graphics_page(const UiSurface& ui,unsigned phase,const AnimatedRows& rows,bool animation, const GraphicsPage& page, const char* output_size_label)
{
    const auto& selected=page.selected;
    unsigned focused=page.focused;
    constexpr uint32_t white = 0xffffffffu, gold = 0xffffbf00u;
    if (!animation) draw_options_frame(ui,85,343);
    for (unsigned i=0; i<=apply_row; ++i) {
        if (rows[i]!=animation) continue;
        const int y=graphics_baseline(i);
        const bool active = i==focused;
        const float weight=(active ? 1.f : 0.f);
        const auto color=UiSurface::mix(white,gold,unsigned(weight*255.f+0.5f));
        const float scale=0.74f+0.26f*weight;
        if (!active) ui.fill(161,y-8,3,3,white);
        const char* label = i<reset_row ? fields[i].title : i==reset_row ? "Reset Defaults" : "Apply";
        ui.text(180,y,label,scale,color,0.97f-0.08f*weight);
        if (i<reset_row) {
            const auto& field = fields[i];
            if (!field.value) {
                ui.text(526,y,output_size_label,0.74f,color,0.97f);
                continue;
            }
            char percent[8];
            const auto value = selected.*field.value;
            const char* label;
            if (field.value == &rr7_graphics_config::resolution) {
                std::snprintf(percent,sizeof(percent),"%u%%",value);
                label = percent;
            } else {
                label = field.labels[field_index(field,value)];
            }
            ui.text(526,y,label,0.74f,color,0.97f);
            if (page.fixed_window && field.value == &rr7_graphics_config::borderless) continue;
            ui.arrow(516,y-8,-1,color);
            ui.arrow(689,y-8,1,color);
        }
    }
    if (animation) return;
    draw_options_rule(ui,117+int(reset_row)*30-24);

}
}
