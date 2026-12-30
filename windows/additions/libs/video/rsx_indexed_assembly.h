/* Stateful indexed triangle assembly. A draw packet is part of one BEGIN/END
 * stream; a restart marker ends that primitive without fetching its vertex. */
#ifndef PS3RECOMP_RSX_INDEXED_ASSEMBLY_H
#define PS3RECOMP_RSX_INDEXED_ASSEMBLY_H
#include <stdint.h>
#include <string.h>

#define RSX_ASSEMBLY_VERTEX_BYTES 256u
#define RSX_ASSEMBLY_CAPACITY_FAILURE UINT32_MAX
typedef struct {
    uint32_t epoch, primitive, pending, parity, slot_head;
    unsigned char vertices[4][RSX_ASSEMBLY_VERTEX_BYTES];
} rsx_indexed_stream;
typedef uint32_t (*rsx_assembly_index_reader)(const void*, uint32_t);
typedef void (*rsx_assembly_vertex_reader)(const void*, uint32_t, void*);

static inline uint32_t rsx_assemble_indexed(rsx_indexed_stream* stream,
    uint32_t epoch, uint32_t primitive, int restart_enabled, uint32_t restart_index,
    const void* context, uint32_t first, uint32_t count,
    rsx_assembly_index_reader read_index, rsx_assembly_vertex_reader read_vertex,
    void* destination, uint32_t capacity)
{
    /* RSX primitive enum: TRIANGLES=5, STRIP=6, FAN=7, QUADS=8. */
    if (primitive < 5 || primitive > 8) return RSX_ASSEMBLY_CAPACITY_FAILURE;
    if (stream->epoch != epoch || stream->primitive != primitive) {
        stream->epoch = epoch; stream->primitive = primitive;
        stream->pending = 0; stream->parity = 0;
    }
    uint32_t emitted = 0;
    unsigned char* out = destination;
    for (uint32_t n = 0; n < count; ++n) {
        uint32_t index = read_index(context, first + n);
        if (restart_enabled && index == restart_index) {
            stream->pending = 0; stream->parity = 0;
            continue;
        }
        uint32_t incoming = stream->pending;
        read_vertex(context, index, stream->vertices[incoming]);
        stream->pending++;
        uint32_t needed = primitive == 8 ? 4 : 3;
        if (stream->pending < needed) continue;
        uint32_t written = primitive == 8 ? 6 : 3;
        if (emitted > capacity || written > capacity - emitted) {
            stream->pending = 0; stream->parity = 0;
            return RSX_ASSEMBLY_CAPACITY_FAILURE;
        }
        unsigned order[6] = {0, 1, 2, 0, 2, 3};
        if (primitive == 6 && stream->parity) {order[0] = 1; order[1] = 0;}
        for (uint32_t k = 0; k < written; ++k)
            memcpy(out + (size_t)(emitted + k) * RSX_ASSEMBLY_VERTEX_BYTES,
                   stream->vertices[order[k]], RSX_ASSEMBLY_VERTEX_BYTES);
        emitted += written;
        if (primitive == 6) {
            memcpy(stream->vertices[0], stream->vertices[1], RSX_ASSEMBLY_VERTEX_BYTES);
            memcpy(stream->vertices[1], stream->vertices[2], RSX_ASSEMBLY_VERTEX_BYTES);
            stream->pending = 2; stream->parity ^= 1;
        } else if (primitive == 7) {
            memcpy(stream->vertices[1], stream->vertices[2], RSX_ASSEMBLY_VERTEX_BYTES);
            stream->pending = 2;
        } else {
            stream->pending = 0;
        }
    }
    return emitted;
}
/* Slots preserve the two pending vertices of a strip or fan without copying
   them. The reference layout is restored only when switching modes. */
static inline uint32_t rsx_indexed_ring_slot(uint32_t primitive, uint32_t head, uint32_t logical)
{
    if (primitive==7) return logical ? 1u+((logical-1u)^head) : 0u;
    uint32_t slot=head+logical;
    return slot>=3u ? slot-3u : slot;
}

static inline void rsx_indexed_ring_normalize(rsx_indexed_stream* stream)
{
    if (!stream->slot_head) return;
    unsigned char saved[2][RSX_ASSEMBLY_VERTEX_BYTES];
    for (uint32_t i=0;i<stream->pending;++i)
        memcpy(saved[i],stream->vertices[rsx_indexed_ring_slot(stream->primitive,stream->slot_head,i)],
               RSX_ASSEMBLY_VERTEX_BYTES);
    for (uint32_t i=0;i<stream->pending;++i)
        memcpy(stream->vertices[i],saved[i],RSX_ASSEMBLY_VERTEX_BYTES);
    stream->slot_head=0;
}

static inline uint32_t rsx_assemble_indexed_ring(rsx_indexed_stream* stream,
    uint32_t epoch,uint32_t primitive,int restart_enabled,uint32_t restart_index,
    const void* context,uint32_t first,uint32_t count,rsx_assembly_index_reader read_index,
    rsx_assembly_vertex_reader read_vertex,void* destination,uint32_t capacity)
{
    if (primitive!=6 && primitive!=7) {
        rsx_indexed_ring_normalize(stream);
        return rsx_assemble_indexed(stream,epoch,primitive,restart_enabled,restart_index,
            context,first,count,read_index,read_vertex,destination,capacity);
    }
    if (stream->epoch!=epoch || stream->primitive!=primitive) {
        stream->epoch=epoch;
        stream->primitive=primitive;
        stream->pending=stream->parity=stream->slot_head=0;
    }
    uint32_t emitted=0;
    unsigned char* out=destination;
    for (uint32_t n=0;n<count;++n) {
        uint32_t index=read_index(context,first+n);
        if (restart_enabled && index==restart_index) {
            stream->pending=stream->parity=stream->slot_head=0;
            continue;
        }
        uint32_t head=stream->slot_head;
        uint32_t incoming=rsx_indexed_ring_slot(primitive,head,stream->pending);
        read_vertex(context,index,stream->vertices[incoming]);
        if (++stream->pending<3) continue;
        if (emitted>capacity || 3u>capacity-emitted) {
            stream->pending=stream->parity=stream->slot_head=0;
            return RSX_ASSEMBLY_CAPACITY_FAILURE;
        }
        uint32_t a=rsx_indexed_ring_slot(primitive,head,0);
        uint32_t b=rsx_indexed_ring_slot(primitive,head,1);
        if (primitive==6 && stream->parity) { uint32_t temporary=a;a=b;b=temporary; }
        unsigned char* triangle=out+(size_t)emitted*RSX_ASSEMBLY_VERTEX_BYTES;
        memcpy(triangle,stream->vertices[a],RSX_ASSEMBLY_VERTEX_BYTES);
        memcpy(triangle+RSX_ASSEMBLY_VERTEX_BYTES,stream->vertices[b],RSX_ASSEMBLY_VERTEX_BYTES);
        memcpy(triangle+2u*RSX_ASSEMBLY_VERTEX_BYTES,stream->vertices[incoming],RSX_ASSEMBLY_VERTEX_BYTES);
        emitted+=3;
        stream->pending=2;
        if (primitive==6) {
            stream->parity^=1u;
            stream->slot_head=head==2u?0u:head+1u;
        } else {
            stream->slot_head=head^1u;
        }
    }
    return emitted;
}

#endif
