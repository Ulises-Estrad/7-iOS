/* Use the actual Metal upload path's byte conversion and component table. */
#include "rsx_texture_layout.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static void remap(unsigned control, unsigned fmt, unsigned a, unsigned r, unsigned g, unsigned b)
{
    u8 m[4];
    rsx_texture_component_remap(control, fmt, m);
    assert(m[0]==a && m[1]==r && m[2]==g && m[3]==b);
}

int main(void)
{
    const u8 plane[] = { 16, 128, 235, 0xcc, 95, 128, 224, 0xdd };
    const u8 expected[] = { 16, 128, 235, 95, 128, 224 };
    u8 pixels[6];
    rsx_tex_layout layout;
    rsx_texture_layout_pitched(0xa1, 3, 2, 4, &layout);
    assert(layout.fmt==RSX_TEXFMT_R8 && !layout.swizzled);
    rsx_texture_decode(pixels, 3, plane, 3, 2, &layout, 0);
    assert(!memcmp(pixels, expected, sizeof(pixels)));
    remap(0,      0x81, 0,0,0,0);
    remap(0xaae4, 0xa1, 0,0,0,0);
    remap(0xaaff, 0xa1, 0,0,0,0);
    remap(0xaaff, 0xe1, 0,0,0,0);
    remap(0xa4e4, 0xa1, RSX_REMAP_ZERO,RSX_REMAP_ONE,0,0);
    remap(0xaae4, 0x8b, 1,0,1,0);
    remap(0xaae4, 0xa5, 3,0,1,2);
    puts("Movie plane pitch, B8 swizzle and constant selectors passed");
    return 0;
}
