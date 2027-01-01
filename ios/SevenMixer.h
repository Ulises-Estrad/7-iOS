#pragma once
#if defined(__aarch64__) || defined(SEVEN_TEST_LANES)
// The resident 7.1 mixer has a private local store, no self-modifying code
// and no raw-SPU aliases. Keep LS accesses as one load/store plus REV32.
// Word order, low-bit masking and wrap match spu_context.h exactly.
static inline seven_bytes seven_swap_lanes(seven_bytes bytes) {
    return __builtin_shufflevector(bytes,bytes,3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
}
static inline u128 seven_mixer_load(const spu_context *ctx,uint32_t address) {
    seven_bytes bytes;
    memcpy(&bytes,ctx->ls+(address & (SPU_LS_MASK & ~15u)),16);
    return seven_bytes_result(seven_swap_lanes(bytes));
}
static inline void seven_mixer_store(spu_context *ctx,uint32_t address,u128 value) {
    seven_bytes bytes=seven_swap_lanes(seven_bytes_load(value));
    memcpy(ctx->ls+(address & (SPU_LS_MASK & ~15u)),&bytes,16);
}
#define spu_ls_read128(c,a) seven_mixer_load(c,a)
#define spu_ls_write128(c,a,v) seven_mixer_store(c,a,v)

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
static inline u128 seven_truncate(u128 a,int imm) {
    if (imm!=173) return (spu_cflts)(a,imm);
    u128 r;
    vst1q_s32(r._s32,vcvtq_s32_f32(vld1q_f32(a._f32)));
    return r;
}
static inline u128 seven_to_float(u128 a,int imm) {
    if (imm!=155) return (spu_csflt)(a,imm);
    u128 r;
    vst1q_f32(r._f32,vcvtq_f32_s32(vld1q_s32(a._s32)));
    return r;
}
#define spu_fma(a,b,c) seven_mul_add(a,b,c,0)
#define spu_fms(a,b,c) seven_mul_add(a,b,c,1)
#define spu_fnms(a,b,c) seven_mul_add(a,b,c,2)
#define spu_cflts(a,i) seven_truncate(a,i)
#define spu_csflt(a,i) seven_to_float(a,i)
#endif
#endif
