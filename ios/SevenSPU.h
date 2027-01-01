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

typedef uint32_t seven_u4 __attribute__((vector_size(16)));
typedef float seven_f4 __attribute__((vector_size(16)));
static inline seven_u4 seven_words(u128 v) {
    seven_u4 x;
    memcpy(&x,&v,16);
    return x;
}
static inline u128 seven_word_result(seven_u4 v) {
    u128 r;
    memcpy(&r,&v,16);
    return r;
}
// Keep all four lanes together through the generated load, arithmetic,
// shuffle and store chain. Scalar union indexing otherwise splits each
// float vector into two pairs plus several interleaves on arm64.
typedef int32_t seven_i4 __attribute__((vector_size(16)));
#define spu_a(a,b)       seven_word_result(seven_words(a)+seven_words(b))
#define spu_ai(a,i)      seven_word_result(seven_words(a)+(uint32_t)(i))
#define spu_sf(a,b)      seven_word_result(seven_words(b)-seven_words(a))
#define spu_sfi(a,i)     seven_word_result((uint32_t)(i)-seven_words(a))
#define spu_andi(a,i)    seven_word_result(seven_words(a)&(uint32_t)(i))
#define spu_ori(a,i)     seven_word_result(seven_words(a)|(uint32_t)(i))
#define spu_ceq(a,b)     seven_word_result((seven_u4)(seven_words(a)==seven_words(b)))
#define spu_cgt(a,b)     seven_word_result((seven_u4)((seven_i4)seven_words(a)>(seven_i4)seven_words(b)))
#define spu_clgt(a,b)    seven_word_result((seven_u4)(seven_words(a)>seven_words(b)))
#define spu_ceqi(a,i)    seven_word_result((seven_u4)(seven_words(a)==(uint32_t)(i)))
#define spu_cgti(a,i)    seven_word_result((seven_u4)((seven_i4)seven_words(a)>(int32_t)(i)))
#define spu_clgti(a,i)   seven_word_result((seven_u4)(seven_words(a)>(uint32_t)(i)))
#define spu_fa(a,b)      seven_word_result((seven_u4)((seven_f4)seven_words(a)+(seven_f4)seven_words(b)))
#define spu_fs(a,b)      seven_word_result((seven_u4)((seven_f4)seven_words(a)-(seven_f4)seven_words(b)))
#define spu_fm(a,b)      seven_word_result((seven_u4)((seven_f4)seven_words(a)*(seven_f4)seven_words(b)))

// FI interpolates an encoded estimate. It is not division. Split
// 2^(e-140) into two normal powers, even for e=0 and e=255. The
// ten-bit step times the first power is exact, and the second multiply
// produces exactly the SDK's ldexpf result. Preserve both roundings
// in the final interpolation, the comparison with -0, and NaN payloads.
static inline u128 seven_fi(u128 a,u128 b) {
    const seven_u4 rb=seven_words(b);
    const seven_u4 e=(rb>>23)&255u, half=e>>1;
    const seven_f4 base=(seven_f4)(rb&0xfffffc00u);
    const seven_f4 lo=(seven_f4)((half+57u)<<23);
    const seven_f4 hi=(seven_f4)(((e-half)+57u)<<23);
    seven_f4 step=__builtin_convertvector(rb&1023u,seven_f4)*lo*hi;
    step=(seven_f4)((seven_u4)step^((seven_u4)(base<0.0f)&0x80000000u));
    const seven_f4 y=__builtin_convertvector(seven_words(a)&0x7ffffu,seven_f4)*0x1p-19f;
    return seven_word_result((seven_u4)(base-step*y));
}
static inline u128 seven_frest(u128 a) {
    const seven_u4 bits=seven_words(a), e=(bits>>23)&255u;
    const seven_u4 idx=(bits>>18)&31u;
    const seven_u4 fraction={
        spu_frest_fraction_lut[idx[0]],spu_frest_fraction_lut[idx[1]],
        spu_frest_fraction_lut[idx[2]],spu_frest_fraction_lut[idx[3]]
    };
    const seven_u4 exp=(253u-e)&(seven_u4)(e<253u);
    return seven_word_result((bits&0x80000000u)|(exp<<23)|fraction|
                             ((seven_u4)(e==0u)&0x7fffffffu));
}
static inline u128 seven_unsigned_float(u128 a,int i) {
    if (i!=155) return (spu_cuflt)(a,i);
    return seven_word_result((seven_u4)__builtin_convertvector(seven_words(a),seven_f4));
}
#define spu_frest(a) seven_frest((a))
#define spu_fi(a,b) seven_fi((a),(b))
#define spu_cuflt(a,i) seven_unsigned_float((a),(i))

#if defined(__aarch64__)
// The guest explicitly requests fused operations. Preserve their single
// rounding without relaxing FP semantics for the rest of the guest.
static inline u128 seven_mul_add(u128 a,u128 b,u128 c,int op) {
    float32x4_t x=vld1q_f32(a._f32), y=vld1q_f32(b._f32), z=vld1q_f32(c._f32);
    if (op==1) z=vnegq_f32(z);
    if (op==2) y=vnegq_f32(y);
    u128 r;
    vst1q_f32(r._f32,vfmaq_f32(z,x,y));
    return r;
}
#define spu_fma(a,b,c) seven_mul_add(a,b,c,0)
#define spu_fms(a,b,c) seven_mul_add(a,b,c,1)
#define spu_fnms(a,b,c) seven_mul_add(a,b,c,2)
#endif
#endif
