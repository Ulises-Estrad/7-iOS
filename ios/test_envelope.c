// The build fills in the instruction bodies from the image being shipped.
#include "spu_helpers.h"
#include <assert.h>
#include <stdio.h>
static u128 reference_load(spu_context *ctx,uint32_t a) {
    u128 v;
    a&=SPU_LS_MASK & ~15u;
    for (unsigned j=0;j<16;j++) v._u8[j^3]=ctx->ls[a+j];
    return v;
}
static void reference_store(spu_context *ctx,uint32_t a,u128 v) {
    a&=SPU_LS_MASK & ~15u;
    for (unsigned j=0;j<16;j++) ctx->ls[a+j]=v._u8[j^3];
}
#define spu_ls_read128(c,a) reference_load(c,a)
#define spu_ls_write128(c,a,v) reference_store(c,a,v)
static unsigned lifted(spu_context *ctx,unsigned pc) {
    switch (pc) {
    /* LIFTED */
    default: assert(0); return 0;
    }
}
#undef spu_ls_read128
#undef spu_ls_write128
int g_spu_ls_watch_n;
#define SEVEN_TEST_LANES
#include "SevenSPU.h"
#include "SevenEnvelope.h"

static spu_context a,b;
static uint32_t state=1327;
static uint32_t word(void) {
    return state=1664525u*state+1013904223u;
}
static unsigned run(spu_context *ctx,unsigned pc,int fast) {
    unsigned folded=0;
    for (unsigned t=0;t<20000;t++) {
        ctx->pc=pc;
        if (fast) {
            if (pc==0x3730 || pc==0x3600) folded+=seven_envelope_ramp(ctx,pc==0x3730);
            if (pc==0x3448) folded+=seven_envelope_gain(ctx);
        }
        pc=lifted(ctx,pc);
        if (pc==0x338c || pc==0x3328 || pc==0x32d0) return folded;
    }
    assert(0);
    return 0;
}

int main(void) {
    a.image_id=b.image_id=24;
    a.ls=a.ls_store; b.ls=b.ls_store;
    g_spu_smc_watch=g_spu_ls_probe=0;
    unsigned totals[3]={0};
    for (unsigned j=0;j<SPU_LS_SIZE;j+=4) {
        uint32_t w=(word()&0x807fffffu)|0x3f000000u;
        for (unsigned k=0;k<4;k++) a.ls[j+k]=(uint8_t)(w>>(24-8*k));
    }
    for (unsigned p=0;p<3;p++) for (unsigned n=0;n<1024;n++) {
        unsigned pc=(unsigned[]){0x3730,0x3600,0x3448}[p];
        u128 *r=a.gpr;
        for (unsigned j=0;j<128;j++) for (unsigned k=0;k<4;k++)
            r[j]._u32[k]=word()&0xbfffffffu;
        uint32_t pos=(n%10==1 ? SPU_LS_SIZE-32 : (word()&0x1fff0u))+(n&3)*4;
        uint32_t i=word()&63u, count=n<9 ? n : (word()&511u)+1;
        if (pc==0x3730) {
            r[8]._u32[0]=pos; r[9]._u32[0]=i;
            r[19]._u32[0]=i+count; r[25]._u32[0]=i;
            r[11]._u32[0]=i+(n%3==1 ? count/2 : count+5);
        } else if (pc==0x3600) {
            r[11]._u32[0]=pos; r[4]._u32[0]=i;
            r[18]._u32[0]=i+count; r[13]._f32[0]=(float)(i+count+1u);
        } else {
            r[8]._u32[0]=(n%7==1 ? pos : 0x34000u)+((word()&3)*4u);
            r[9]._u32[0]=i*16; r[10]._u32[0]=i;
            r[88]._u32[0]=pos-i*16;
            r[12]._u32[0]=i+count; r[13]._u32[0]=i+(n%4==0 ? count/2 : count+5);
            if (n%8) r[11]=spu_ila(0x10203);
            else r[11]=spu_ila(0);
        }
        g_spu_ls_watch_n=n%47==1;
        memcpy(b.gpr,a.gpr,sizeof a.gpr);
        memcpy(b.ls,a.ls,SPU_LS_SIZE);
        run(&a,pc,0);
        unsigned folded=run(&b,pc,1);
        if (g_spu_ls_watch_n) assert(!folded);
        totals[p]+=folded;
        if (a.pc!=b.pc || memcmp(a.gpr,b.gpr,sizeof a.gpr) || memcmp(a.ls,b.ls,SPU_LS_SIZE)) {
            fprintf(stderr,"mismatch pc=%x case=%u pos=%x i=%u count=%u folded=%u\n",
                    pc,n,pos,i,count,folded);
            return 1;
        }
    }
    for (unsigned i=0;i<3;i++) assert(totals[i]>30000);
    printf("PASS 3072 gain jobs, all registers and LS, folded=%u/%u/%u\n",
           totals[0],totals[1],totals[2]);
}
