// Filled by test_mixer.py from the same image that will be compiled for Seven.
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

static void reference_case(spu_context *ctx,unsigned number) {
    int limit=3;
    switch (number) {
    /* SCALAR */
    }
}

#undef spu_ls_read128
#undef spu_ls_write128
#define SEVEN_TEST_LANES
#include "SevenSPU.h"
#include "SevenMixer.h"
static void local_case(spu_context *ctx,unsigned number) {
    int limit=3;
    switch (number) {
    /* LOCAL */
    }
}

static spu_context a,b;
static uint32_t state=17;
static uint32_t word(void) {
    state=1664525u*state+1013904223u;
    // Keep random floating inputs finite while testing lane order and wrap.
    return state & 0xbfffffffu;
}
int main(void) {
    a.ls=a.ls_store;
    b.ls=b.ls_store;
    for (unsigned round=0;round<8;round++) {
        for (unsigned j=0;j<SPU_LS_SIZE;j+=4) {
            uint32_t w=word();
            for (unsigned k=0;k<4;k++) a.ls[j+k]=(uint8_t)(w>>(24-8*k));
        }
        for (unsigned n=0;n<LOOP_COUNT;n++) {
            for (unsigned j=0;j<128;j++) for (int k=0;k<4;k++) a.gpr[j]._u32[k]=word();
            memcpy(b.gpr,a.gpr,sizeof a.gpr);
            memcpy(b.ls,a.ls,SPU_LS_SIZE);
            reference_case(&a,n);
            local_case(&b,n);
            if (memcmp(a.gpr,b.gpr,sizeof a.gpr) || memcmp(a.ls,b.ls,SPU_LS_SIZE)) {
                fprintf(stderr,"Mixer loop %u diverged in round %u\n",n,round);
                return 1;
            }
        }
    }
    puts("PASS all LOOP_COUNT sound loops match scalar registers and local store for eight input sets");
    return 0;
}
