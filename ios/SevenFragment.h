#pragma once
#include <string.h>
#include "rsx_fp_decompiler.h"

// Complete byte comparison is mandatory. Dynamic lights, fades and water
// edit inline values. No guest pointers or texture bindings are retained.
enum { SevenFragmentSlots=128, SevenInlineValues=64 };
typedef struct {
    u32 size, count, sampled;
    u64 seed, key;
    u8 code[4096];
    u32 values[SevenInlineValues][4];
} SevenFragmentCode;

static inline SevenFragmentCode *seven_fragment_slot(u32 address) {
    static SevenFragmentCode decoded[SevenFragmentSlots];
    u32 tag=address>>4;
    return &decoded[(tag^(tag>>7)^(tag>>14))&(SevenFragmentSlots-1)];
}
static inline int seven_fragment_matches(const SevenFragmentCode *f,const u8 *source,u32 available) {
    return source && f->size && available>=f->size && !memcmp(source,f->code,f->size);
}

// A match from the length check is valid only within this draw, on the
// FIFO owner. The same fragment bytes paired with a different vertex
// program still need a new key. Long programs use the ordinary decoder.
static inline u64 seven_fragment_decode(SevenFragmentCode *f,int match,
                                        const u8 *fp,u32 n,u64 vertex,
                                        rsx_fp_constant_block *out) {
    if (match) {
        out->count=f->count;
        out->sampled=f->sampled;
        memcpy(out->values,f->values,f->count*16u);
        if (f->seed==vertex) return f->key;
    } else if (rsx_fp_collect_constants(fp,n,out)<0) return 0;

    const u64 hash=rsx_fp_structural_hash(fp,n,vertex);
    if (hash && n<=sizeof f->code && out->count<=SevenInlineValues) {
        f->seed=vertex;
        f->key=hash;
        if (!match) {
            f->size=n;
            f->count=out->count;
            f->sampled=out->sampled;
            memcpy(f->code,fp,n);
            memcpy(f->values,out->values,out->count*16u);
        }
    }
    return hash;
}
