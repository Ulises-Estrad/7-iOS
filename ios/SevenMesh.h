#pragma once
// Shaded geometry is still drawn with the current transforms, render
// state and material. Only the byte-exact vertex expansion and rebuilt
// topology can survive a frame. No address is assumed to be immutable.
enum {
    SEVEN_MESH_BYTES=2u<<20,
    SEVEN_MESH_PAGES=(48u<<20)/SEVEN_MESH_BYTES,
    SEVEN_MESH_FILLS=(4u<<20)/SEVEN_MESH_BYTES
};
void *SevenMeshPage(unsigned page, unsigned bytes);
void SevenMeshBind(unsigned page, unsigned vb, unsigned ib);

#ifdef SEVEN_MESH_DECODER
#include <stdint.h>
#include <string.h>

enum { SEVEN_MESH_WAYS=4, SEVEN_MESH_SETS=2048, SEVEN_MESH_ATTRS=8 };
typedef struct {
    uint32_t location, start, size;
} SevenSpan;

typedef struct {
    SevenSpan indices;
    uint32_t elem, primitive, base, baseIndex, restart, restartIndex, mask;
    rsx_dsp_vertex_attr attr[SEVEN_MESH_ATTRS];
} SevenMeshKey;

typedef struct {
    SevenMeshKey key;
    SevenSpan spans[1+SEVEN_MESH_ATTRS];
    unsigned count, vertices, indices, draws, page, vb, ib, checked;
} SevenMesh;

typedef struct {
    unsigned serial, page, start, last;
} SevenMeshSlot;
typedef struct {
    uint8_t *cpu;
    unsigned serial, used, last;
} SevenPage;

typedef struct {
    SevenPage pages[SEVEN_MESH_PAGES];
    SevenMeshSlot table[SEVEN_MESH_SETS][SEVEN_MESH_WAYS];
    unsigned epoch, current, renewed;
    unsigned attempts, hits, checked, saved, promoted;
} SevenMeshCache;
static SevenMeshCache seven_meshes;

static void seven_mesh_reset(void) {
    for (unsigned i=0;i<SEVEN_MESH_PAGES;i++)
        if (seven_meshes.pages[i].cpu) SevenMeshPage(i,0);
    memset(&seven_meshes,0,sizeof seven_meshes);
}
static void seven_mesh_advance(void) {
    ++seven_meshes.epoch;
    seven_meshes.renewed=seven_meshes.promoted=0;
    seven_meshes.attempts=seven_meshes.hits=0;
    seven_meshes.checked=seven_meshes.saved=0;
}
static unsigned seven_mesh_round(unsigned x) { return (x+15u)&~15u; }

// Never recycle a page referenced by the current command stream. Replacement
// creates a new Metal allocation. Submitted command buffers retain the old
// one until the GPU finishes. Limit cold fills during a cut or course load.
static SevenPage *seven_mesh_room(unsigned bytes) {
    SevenMeshCache *c=&seven_meshes;
    if (bytes>SEVEN_MESH_BYTES) return NULL;
    SevenPage *p=&c->pages[c->current];
    if (p->cpu && bytes<=SEVEN_MESH_BYTES-p->used) return p;
    if (c->renewed>=SEVEN_MESH_FILLS) return NULL;
    unsigned best=SEVEN_MESH_PAGES, age=0;
    for (unsigned i=0;i<SEVEN_MESH_PAGES;i++) {
        SevenPage *q=&c->pages[i];
        if (!q->cpu) { best=i; break; }
        unsigned idle=c->epoch-q->last;
        if (idle>age) { age=idle; best=i; }
    }
    if (best==SEVEN_MESH_PAGES) return NULL;
    ++c->renewed;
    uint8_t *storage=SevenMeshPage(best,SEVEN_MESH_BYTES);
    if (!storage) return NULL;
    p=&c->pages[best];
    p->cpu=storage; p->used=0; p->last=c->epoch;
    if (!++p->serial) {
        memset(c->table,0,sizeof c->table);
        ++p->serial;
    }
    c->current=best;
    return p;
}

static int seven_mesh_key(SevenMeshKey *key, const rsx_dispatch *rs,
                          const rsx_vertex_layout_plan *layout, unsigned first, unsigned count) {
    if (count<32 || !layout->count || layout->count>SEVEN_MESH_ATTRS) return 0;
    rsx_dsp_index_array ia;
    rsx_dsp_get_index_array(rs,&ia);
    unsigned elem=ia.is_u32 ? 4 : 2;
    uint64_t start=(uint64_t)ia.offset+(uint64_t)first*elem;
    if (count>SEVEN_MESH_BYTES/elem || start+count*elem>0x100000000ull) return 0;
    memset(key,0,sizeof *key);
    key->indices=(SevenSpan){ia.location ? RSX_LOCATION_MAIN : RSX_LOCATION_LOCAL,(unsigned)start,count*elem};
    key->elem=elem;
    key->primitive=rs->current_primitive;
    key->base=rsx_dsp_vertex_data_base_offset(rs);
    key->baseIndex=rsx_dsp_vertex_data_base_index(rs);
    key->restart=rsx_dsp_restart_index_enabled(rs,ia.is_u32);
    key->restartIndex=rsx_dsp_restart_index(rs);
    key->mask=layout->mask;
    for (unsigned i=0;i<layout->count;i++) {
        rsx_dsp_vertex_attr *a=&key->attr[i];
        rsx_dsp_get_vertex_attr(rs,layout->attrs[i],a);
        if (!a->type || !a->size || a->frequency>1) return 0;
    }
    return 1;
}

static SevenMeshSlot *seven_mesh_set(const SevenMeshKey *key) {
    uint32_t h=key->indices.start*0x9e3779b9u ^ key->attr[0].offset*0x85ebca6bu ^
               key->base*0x27d4eb2du ^ key->mask*0x165667b1u ^ key->indices.size;
    h^=h>>16;
    return seven_meshes.table[h&(SEVEN_MESH_SETS-1)];
}
static const SevenMesh *seven_mesh_find(const SevenMeshKey *key,rsx_vertex_guest_ptr_fn ptr) {
    SevenMeshCache *c=&seven_meshes;
    ++c->attempts;
    SevenMeshSlot *set=seven_mesh_set(key);
    for (unsigned i=0;i<SEVEN_MESH_WAYS;i++) {
        SevenMeshSlot *s=&set[i];
        SevenPage *p=&c->pages[s->page];
        if (!s->serial || s->serial!=p->serial) continue;
        const SevenMesh *m=(const SevenMesh *)(p->cpu+s->start);
        if (memcmp(key,&m->key,sizeof *key)) continue;
        const uint8_t *stored=(const uint8_t *)(m+1);
        for (unsigned j=0;j<m->count;j++) {
            SevenSpan b=m->spans[j];
            const uint8_t *src=ptr(NULL,b.location,b.start,b.size);
            if (!src || memcmp(src,stored,b.size)) {
                // An animation or reused guest allocation. Existing draws
                // still point to the old bytes, never modify them in place.
                s->serial=0;
                return NULL;
            }
            stored+=b.size;
        }
        s->last=p->last=c->epoch;
        ++c->hits;
        c->checked+=m->checked;
        c->saved+=m->ib-m->vb+m->indices*4;
        return m;
    }
    return NULL;
}

// Interleaved attributes overlap. Compare their union once, without
// touching padding outside the ranges resolved by the vertex fetcher.
static void seven_mesh_add(SevenMesh *m,SevenSpan b) {
    for (unsigned j=1;j<m->count;) {
        SevenSpan a=m->spans[j];
        uint64_t endA=(uint64_t)a.start+a.size, endB=(uint64_t)b.start+b.size;
        if (a.location!=b.location || a.start>endB || b.start>endA) { ++j; continue; }
        b.start=b.start<a.start ? b.start : a.start;
        b.size=(unsigned)((endA>endB ? endA : endB)-b.start);
        m->spans[j]=m->spans[--m->count];
    }
    m->spans[m->count++]=b;
}
static const SevenMesh *seven_mesh_store(const SevenMeshKey *key,const rsx_vertex_fetch_plan *plan,
                                         const void *vb,unsigned vertices,const uint32_t *ib,unsigned draws) {
    uint64_t vbBytes=(uint64_t)vertices*plan->layout.stride, ibBytes=ib ? (uint64_t)draws*4 : 0;
    if (vbBytes+ibBytes<1536 || vbBytes+ibBytes>SEVEN_MESH_BYTES ||
        !vertices || !draws || plan->inline_data || !plan->guest_ptr) return NULL;
    SevenMesh temp={0};
    temp.key=*key;
    temp.spans[temp.count++]=key->indices;
    for (unsigned i=0;i<plan->layout.count;i++) {
        const rsx_vertex_fetch_attr *a=&plan->attr[plan->layout.attrs[i]];
        if (!a->stable_base || !a->elem_size || a->stable_last<a->stable_first) return NULL;
        uint64_t start=(uint64_t)plan->base_offset+a->desc.offset+(uint64_t)a->stable_first*a->stride;
        uint64_t size=(uint64_t)(a->stable_last-a->stable_first)*a->stride+a->elem_size;
        if (size>SEVEN_MESH_BYTES || start+size>0x100000000ull) return NULL;
        seven_mesh_add(&temp,(SevenSpan){a->desc.location,(unsigned)start,(unsigned)size});
    }
    const uint8_t *src[1+SEVEN_MESH_ATTRS];
    for (unsigned i=0;i<temp.count;i++) {
        SevenSpan b=temp.spans[i];
        temp.checked+=b.size;
        if (temp.checked>vbBytes+ibBytes || !(src[i]=plan->guest_ptr(plan->guest_user,b.location,b.start,b.size)))
            return NULL;
    }
    unsigned header=seven_mesh_round(sizeof temp+temp.checked), rounded=seven_mesh_round((unsigned)vbBytes);
    unsigned bytes=header+rounded+seven_mesh_round((unsigned)ibBytes);
    SevenPage *p=seven_mesh_room(bytes);
    if (!p) return NULL;
    SevenMeshCache *c=&seven_meshes;
    SevenMeshSlot *set=seven_mesh_set(key), *victim=set;
    for (unsigned i=0;i<SEVEN_MESH_WAYS;i++) {
        if (!set[i].serial || set[i].serial!=c->pages[set[i].page].serial) { victim=&set[i]; break; }
        if (c->epoch-set[i].last>c->epoch-victim->last) victim=&set[i];
    }
    temp.vertices=vertices;
    temp.draws=draws;
    temp.indices=ib ? draws : 0;
    temp.page=c->current;
    temp.vb=p->used+header; temp.ib=temp.vb+rounded;
    SevenMesh *m=(SevenMesh *)(p->cpu+p->used);
    *m=temp;
    uint8_t *dst=(uint8_t *)(m+1);
    for (unsigned i=0;i<m->count;i++) {
        memcpy(dst,src[i],m->spans[i].size);
        dst+=m->spans[i].size;
    }
    memcpy(p->cpu+m->vb,vb,(unsigned)vbBytes);
    if (ib) memcpy(p->cpu+m->ib,ib,(unsigned)ibBytes);
    *victim=(SevenMeshSlot){p->serial,c->current,p->used,c->epoch};
    p->used+=bytes; p->last=c->epoch;
    c->promoted+=bytes;
    return m;
}
#endif
