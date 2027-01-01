#pragma once
#if defined(__aarch64__) || defined(SEVEN_TEST_LANES)
// The resident 7.1 mixer has a private local store, no self-modifying code
// and no raw-SPU aliases. Keep LS accesses as one load/store plus REV32.
// Word order, low-bit masking and wrap match spu_context.h exactly.
static inline seven_bytes seven_swap_lanes(seven_bytes bytes) {
    return __builtin_shufflevector(bytes,bytes,3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
}
// A selector applied to two copies of the same vector only needs one
// lookup table. High selectors retain the special 0 / FF / 80 behavior.
static inline u128 seven_shuffle_one(u128 a,u128 control) {
    seven_bytes c=seven_bytes_load(control);
    seven_bytes index=(c&143u)^3u;
#if defined(__aarch64__)
    seven_bytes value=vqtbl1q_u8(seven_bytes_load(a),index);
#else
    seven_bytes value=seven_select(seven_bytes_load(a),(seven_bytes){0},index);
#endif
    return seven_bytes_result(value|((seven_bytes)(c>=192u)^((seven_bytes)(c>=224u)&127u)));
}
static inline u128 seven_read_lane(const uint8_t *ls,uint32_t address) {
    seven_bytes bytes;
    memcpy(&bytes,ls+(address & (SPU_LS_MASK & ~15u)),16);
    return seven_bytes_result(seven_swap_lanes(bytes));
}
static inline void seven_write_lane(uint8_t *ls,uint32_t address,u128 value) {
    seven_bytes bytes=seven_swap_lanes(seven_bytes_load(value));
    memcpy(ls+(address & (SPU_LS_MASK & ~15u)),&bytes,16);
}
#define spu_ls_read128(c,a) seven_read_lane((c)->ls,a)
#define spu_ls_write128(c,a,v) seven_write_lane((c)->ls,a,v)

#if defined(__aarch64__)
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
#define spu_cflts(a,i) seven_truncate(a,i)
#define spu_csflt(a,i) seven_to_float(a,i)
#endif
#else
#define seven_shuffle_one(a,c) spu_shufb(a,a,c)
#endif
