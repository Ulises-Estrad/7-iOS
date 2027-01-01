#include "rsx_vertex_compact.h"
#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#define SEVEN_MESH_DECODER
#include "SevenMesh.h"

static rsx_dispatch rs;
static u8 data[2][4096], vertices[128][32];
static u32 triangles[192];
static u8 *pages[SEVEN_MESH_PAGES];
static int refuse, unavailable;
static unsigned acquired, released;

void *SevenMeshPage(unsigned page,unsigned bytes) {
    assert(page<SEVEN_MESH_PAGES);
    if (bytes && refuse) return NULL;
    u8 *fresh=bytes ? malloc(bytes) : NULL;
    if (bytes) { assert(fresh); ++acquired; }
    if (pages[page]) { free(pages[page]); ++released; }
    return pages[page]=fresh;
}
static const u8 *resolve(void *user,u32 loc,u32 off,u32 size) {
    return !unavailable && loc<2 && off<=4096 && size<=4096-off ? data[loc]+off : NULL;
}
static const SevenMesh *store(const SevenMeshKey *key,const rsx_vertex_fetch_plan *p) {
    const SevenMesh *m=seven_mesh_store(key,p,vertices,128,triangles,192);
    assert(m && m->count==2 && m->checked==384+128*16);
    assert(!(m->vb%16) && !(m->ib%16));
    assert(!memcmp(pages[m->page]+m->vb,vertices,sizeof vertices));
    assert(!memcmp(pages[m->page]+m->ib,triangles,sizeof triangles));
    return m;
}

int main(void) {
    for (unsigned j=0;j<2;j++) for (unsigned i=0;i<4096;i++) data[j][i]=(j+i*7u)&255;
    for (unsigned j=0;j<192;j++) triangles[j]=j%128;
    memset(vertices,0x5a,sizeof vertices);
    rsx_vertex_fetch_plan p={0};
    p.guest_ptr=resolve;
    p.layout.count=2; p.layout.stride=32; p.layout.attrs[1]=7;
    p.layout.mask=(1u<<0)|(1u<<7);
    rs.regs[0x181c/4]=46;
    rs.regs[0x1820/4]=17; // 16-bit indices, main memory.
    for (unsigned j=0;j<2;j++) {
        unsigned n=p.layout.attrs[j];
        rs.regs[0x1740/4+n]=RSX_VTX_TYPE_FLOAT | (2u<<4) | (16u<<8);
        rs.regs[0x1680/4+n]=j*8;
        rsx_vertex_fetch_attr *a=&p.attr[n];
        rsx_dsp_get_vertex_attr(&rs,n,&a->desc);
        a->elem_size=8; a->stride=16;
        a->stable_first=3; a->stable_last=130;
        a->stable_base=data[0]+48+j*8;
    }
    SevenMeshKey key,other;
    assert(!seven_mesh_key(&key,&rs,&p.layout,1,31));
    assert(!seven_mesh_key(&key,&rs,&p.layout,UINT32_MAX,192));
    assert(seven_mesh_key(&key,&rs,&p.layout,1,192));
    assert(key.indices.location==1 && key.indices.start==48);
    assert(!seven_mesh_find(&key,resolve));
    const SevenMesh *m=store(&key,&p);
    seven_mesh_advance();
    assert(seven_mesh_find(&key,resolve)==m);
    assert(seven_meshes.hits==1 && seven_meshes.saved==sizeof vertices+sizeof triangles);
    rs.regs[0x1dac/4]=1;
    assert(seven_mesh_key(&other,&rs,&p.layout,1,192));
    assert(!seven_mesh_find(&other,resolve));
    other=key; other.attr[1].stride++;
    assert(!seven_mesh_find(&other,resolve));
    rs.regs[0x1740/4] |= 2u<<16;
    assert(!seven_mesh_key(&other,&rs,&p.layout,1,192));
    // The byte before and after each span must not invalidate a hit.
    // At either end or in the middle, changing one bit must invalidate.
    for (unsigned j=0;j<2;j++) {
        unsigned len=j ? 384 : 2048;
        data[j][47]^=1; data[j][48+len]^=1;
        assert(seven_mesh_find(&key,resolve)==m);
        const unsigned offsets[]={48,48+len/2,47+len};
        for (unsigned k=0;k<3;k++) {
            data[j][offsets[k]]^=1;
            assert(!seven_mesh_find(&key,resolve));
            assert(pages[m->page][m->vb]==0x5a);
            m=store(&key,&p);
        }
    }
    unavailable=1;
    assert(!seven_mesh_find(&key,resolve));
    assert(!seven_mesh_store(&key,&p,vertices,128,triangles,192));
    unavailable=0;
    m=store(&key,&p);
    assert(!seven_mesh_room(SEVEN_MESH_BYTES+1));
    // Fill the remaining pages, respecting the replacement budget per frame.
    for (unsigned i=1;i<SEVEN_MESH_PAGES;i++) {
        if (seven_meshes.renewed==SEVEN_MESH_FILLS) {
            assert(!seven_mesh_room(SEVEN_MESH_BYTES));
            seven_mesh_advance();
        }
        assert(seven_mesh_find(&key,resolve)==m);
        SevenPage *q=seven_mesh_room(SEVEN_MESH_BYTES);
        assert(q==&seven_meshes.pages[i]);
        q->used=SEVEN_MESH_BYTES;
    }
    seven_mesh_advance();
    for (unsigned i=0;i<SEVEN_MESH_PAGES;i++) seven_meshes.pages[i].last=seven_meshes.epoch;
    assert(!seven_mesh_room(SEVEN_MESH_BYTES)); // No current draw can be evicted.
    seven_mesh_advance();
    refuse=1;
    assert(!seven_mesh_room(SEVEN_MESH_BYTES));
    assert(seven_mesh_find(&key,resolve)==m);
    refuse=0;
    assert(seven_mesh_room(SEVEN_MESH_BYTES)==&seven_meshes.pages[1]);
    assert(seven_mesh_find(&key,resolve)==m);
    seven_meshes.pages[1].used=SEVEN_MESH_BYTES;
    seven_mesh_advance();
    seven_meshes.pages[0].last=0;
    assert(seven_mesh_room(SEVEN_MESH_BYTES)==&seven_meshes.pages[0]);
    assert(!seven_mesh_find(&key,resolve)); // Old slot cannot alias the new allocation.
    seven_mesh_reset();
    assert(released==acquired && acquired==SEVEN_MESH_PAGES+2);
    puts("PASS mesh input spans, descriptor changes, frame pins, failed allocations, recycling and teardown");
}
