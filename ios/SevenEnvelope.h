#pragma once
// Image 24 scales a run of interleaved words using the same gain curve.
// Fold *complete* interior iterations into vector operations. Leave the last
// iteration to the lifted guest so every output register, branch and PC is
// still produced by the instruction stream. No extra jobs or synthetic PCM.
#if defined(__aarch64__) || defined(SEVEN_TEST_LANES)
static inline int seven_envelope_allowed(const spu_context *ctx) {
    return ctx->image_id==24 && ctx->ls && !g_spu_ls_watch_n &&
           !g_spu_smc_watch && !g_spu_ls_probe;
}
static inline u128 seven_envelope_read(const uint8_t *src) {
    seven_bytes v;
    memcpy(&v,src,16);
    return seven_bytes_result(__builtin_shufflevector(v,v,3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12));
}
static inline void seven_envelope_write(uint8_t *dst,u128 value) {
    seven_bytes v=seven_bytes_load(value);
    v=__builtin_shufflevector(v,v,3,2,1,0,7,6,5,4,11,10,9,8,15,14,13,12);
    memcpy(dst,&v,16);
}
static inline unsigned seven_envelope_min(unsigned a,unsigned b) { return a<b?a:b; }
static inline unsigned seven_envelope_count(unsigned index,unsigned stop,unsigned step) {
    if (index>=stop || stop>UINT32_MAX-3u) return 0;
    // Allow bounded work per trampoline even for malformed guest counters.
    return seven_envelope_min((stop-index-1)/step,4096);
}
// 3600 uses successive overlapping four-word windows, 3730 disjoint ones.
// A lane in the original store comes from the preferred word of one SHUFB.
// Pack those four words into a vector instead of approximating the divide.
static inline unsigned seven_envelope_ramp(spu_context *ctx,int falling) {
    if (!seven_envelope_allowed(ctx)) return 0;
    u128 *r=ctx->gpr;
    unsigned counter=falling ? 9 : 4, cursor=falling ? 8 : 11, step=falling ? 4 : 1;
    uint32_t i=r[counter]._u32[0], end=r[19]._u32[0], start=r[cursor]._u32[0]&SPU_LS_MASK;
    unsigned stop=falling ? seven_envelope_min(end,r[11]._u32[0]) : r[18]._u32[0];
    unsigned count=seven_envelope_count(i,stop,step);
    if (!count || (start&3u) || start+(count-1)*step*4+16>SPU_LS_SIZE) return 0;
    u128 d=falling ? spu_cuflt(spu_sf(r[25],r[19]),155) : r[13];
    d=seven_word_result((seven_u4){0,0,0,0}+d._u32[0]);
    u128 reciprocal=spu_fi(d,spu_frest(d));
    seven_u4 index=(seven_u4){0,1,2,3}+i;
    for (unsigned k=0;k<count;k++,index+=step) {
        uint8_t *p=ctx->ls+start+k*step*4;
        u128 x=spu_cuflt(seven_word_result(falling ? end-index : index),155);
        u128 first=spu_fm(x,reciprocal);
        u128 gain=spu_fma(spu_fnms(first,d,x),reciprocal,first);
        u128 mixed=spu_fm(gain,seven_envelope_read(p));
        if (falling) mixed=spu_fm(gain,mixed);
        seven_envelope_write(p,mixed);
    }
    r[counter]=spu_ai(r[counter],count*step);
    r[cursor]=spu_ai(r[cursor],count*step*4);
    return count;
}
// Hoist the gain from the 3448 loop only when its local-store line cannot
// be overwritten by a destination. Wraparound goes through the guest.
static inline unsigned seven_envelope_gain(spu_context *ctx) {
    if (!seven_envelope_allowed(ctx)) return 0;
    u128 *r=ctx->gpr;
    uint32_t stop=seven_envelope_min(r[13]._u32[0],r[12]._u32[0]);
    unsigned count=seven_envelope_count(r[10]._u32[0],stop,4);
    unsigned from=r[8]._u32[0]&(SPU_LS_MASK&~15u);
    unsigned start=(r[9]._u32[0]+r[88]._u32[0])&(SPU_LS_MASK&~15u);
    unsigned end=start+64*count;
    if (!count || end>SPU_LS_SIZE || (from>=start && from<end)) return 0;
    u128 value=spu_rotqby(seven_envelope_read(ctx->ls+from),r[8]);
    u128 gain=spu_shufb(value,value,r[11]);
    for (unsigned at=start;at<end;at+=16) {
        uint8_t *p=ctx->ls+at;
        seven_envelope_write(p,spu_fm(seven_envelope_read(p),gain));
    }
    r[9]=spu_ai(r[9],64*count);
    r[10]=spu_ai(r[10],4*count);
    return count;
}
#else
#define seven_envelope_ramp(c,f) 0u
#define seven_envelope_gain(c) 0u
#endif
