#include "rsx_vertex_compact.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

static u8 data[320][16];
static const u8 *resolve(void *user,u32 space,u32 off,u32 size) {
    return off<=sizeof(data) && size<=sizeof(data)-off ? (const u8 *)data+off : NULL;
}

int main(void) {
    for (unsigned i=0;i<sizeof(data);++i) ((u8 *)data)[i]=(i*73u+i/17u+1u)&255u;
    rsx_vertex_ref ref[300],copy[300];
    for (unsigned i=0;i<300;++i) {
        ref[i].vertex_id=0xffff0u+(i*109u)%241u;
        ref[i].base_index=23;
    }
    rsx_vertex_fetch_plan p={0};
    p.layout.count=2; p.layout.stride=32;
    p.layout.attrs[1]=7;
    p.guest_ptr=resolve;
    u8 refbytes[300][32],fast[300][32];
    for (unsigned fmt=1;fmt<=7;fmt++) for (unsigned n=1;n<=4;n++) {
        for (int k=0;k<2;k++) {
            rsx_vertex_fetch_attr *a=&p.attr[p.layout.attrs[k]];
            a->stride=16;
            a->desc.type=k ? fmt : RSX_VTX_TYPE_FLOAT;
            a->desc.size=k ? n : 3;
            a->elem_size=16;
        }
        rsx_vertex_fetch_plan_prepare(&p,ref,300);
        for (unsigned j=0;j<300;++j)
            assert(rsx_vertex_fetch_one(&p,&ref[j],refbytes[j]));
        assert(seven_vertex_batch(&p,ref,300,&fast[0][0]));
        assert(!memcmp(refbytes,fast,sizeof fast));
    }
    p.attr[7].desc.frequency=3;
    assert(!seven_vertex_batch(&p,ref,300,&fast[0][0]));
    p.attr[7].desc.frequency=1;
    p.attr[7].stable_base=NULL;
    assert(!seven_vertex_batch(&p,ref,300,&fast[0][0]));

    rsx_vertex_remap r={0};
    for (int repeat=0;repeat<8;repeat++) {
        for (unsigned i=0;i<300;i++)
            ref[i]=(rsx_vertex_ref){(i%17)*65536u,i%5};
        memcpy(copy,ref,sizeof ref);
        u32 n=0;
        assert(rsx_vertex_remap_build(&r,ref,300,&n) && n==85);
        for (unsigned i=0;i<300;i++) {
            u32 j=rsx_vertex_remap_index(&r,i);
            assert(j==i%85 && !memcmp(&copy[i],&ref[j],sizeof(*ref)));
        }
    }
    rsx_vertex_remap_destroy(&r);
    puts("PASS vertex streams, compact attributes, wraparound and colliding indices");
}
