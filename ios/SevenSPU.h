#pragma once
// Included only in translated SPU units after spu_helpers.h. The guest keeps
// 32-bit words in host order, so selector bits 0 and 1 address reversed lanes.
#if defined(__aarch64__) || defined(SEVEN_TEST_LANES)
#if defined(__aarch64__)
#include <arm_neon.h>
#endif
typedef uint8_t seven_bytes __attribute__((vector_size(16)));

static inline seven_bytes seven_bytes_load(u128 v) {
    seven_bytes out;
    memcpy(&out,v._u8,16);
    return out;
}
static inline u128 seven_bytes_result(seven_bytes v) {
    u128 out;
    memcpy(out._u8,&v,16);
    return out;
}
static inline seven_bytes seven_select(seven_bytes a,seven_bytes b,seven_bytes idx) {
#if defined(__aarch64__)
    uint8x16x2_t ab={{a,b}};
    return vqtbl2q_u8(ab,idx);
#else
    seven_bytes v;
    for (int i=0;i<16;i++)
        v[i]=idx[i]<16 ? a[idx[i]] : idx[i]<32 ? b[idx[i]-16] : 0;
    return v;
#endif
}
static inline u128 seven_shufb(u128 a,u128 b,u128 control) {
    const seven_bytes c=seven_bytes_load(control);
    // Preserve bit 7 so TBL produces zero for all special selectors.
    seven_bytes index=(c&159u)^3u;
    seven_bytes v=seven_select(seven_bytes_load(a),seven_bytes_load(b),index);
    seven_bytes all=(seven_bytes)(c>=192u);
    seven_bytes high=(seven_bytes)(c>=224u);
    return seven_bytes_result(v|(all^(high&127u)));
}
static inline u128 seven_bytes_move(u128 a,int distance,int wrap) {
    if (!distance) return a;
    const seven_bytes ord={3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12};
    seven_bytes idx=ord+(uint8_t)distance;
    if (wrap) idx&=15u;
    idx^=3u;
#if defined(__aarch64__)
    return seven_bytes_result(vqtbl1q_u8(seven_bytes_load(a),idx));
#else
    return seven_bytes_result(seven_select(seven_bytes_load(a),(seven_bytes){0},idx));
#endif
}
#define spu_shufb(a,b,c) seven_shufb((a),(b),(c))
#define spu_rotqbyi(a,n) seven_bytes_move((a),(n)&15,1)
#define spu_rotqby(a,b) spu_rotqbyi((a),(b)._u32[0])
#define spu_rotqbybi(a,b) spu_rotqbyi((a),(b)._u32[0]>>3)
#define spu_shlqbyi(a,n) seven_bytes_move((a),(n)&31,0)
#define spu_shlqby(a,b) spu_shlqbyi((a),(b)._u32[0])
#define spu_shlqbybi(a,b) spu_shlqbyi((a),(b)._u32[0]>>3)
#define spu_rotqmbyi(a,n) seven_bytes_move((a),-(int)((0u-(unsigned)(n))&31),0)
#define spu_rotqmby(a,b) spu_rotqmbyi((a),(b)._u32[0])
#define spu_rotqmbybi(a,b) spu_rotqmbyi((a),(b)._u32[0]>>3)
#endif
