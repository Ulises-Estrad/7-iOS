#include <assert.h>
#include <stdio.h>
#include "spu_helpers.h"
#define SEVEN_TEST_LANES
#include "SevenSPU.h"

static void same(u128 a,u128 b) { assert(!memcmp(&a,&b,16)); }
int main(void) {
    u128 a,b,c;
    for (int n=0;n<4096;n++) {
        for (int j=0;j<16;j++) {
            a._u8[j]=j*7+n;
            b._u8[j]=j*13-n;
            c._u8[j]=n+17*j;
        }
        // Parenthesized names select the SDK's scalar originals.
        same((spu_shufb)(a,b,c),spu_shufb(a,b,c));
        same((spu_shlqbyi)(a,n),spu_shlqbyi(a,n));
        same((spu_rotqbyi)(a,-n),spu_rotqbyi(a,-n));
        same((spu_rotqmbyi)(a,n),spu_rotqmbyi(a,n));
        c._u32[0]=n;
        same((spu_rotqby)(a,c),spu_rotqby(a,c));
        same((spu_shlqby)(a,c),spu_shlqby(a,c));
        same((spu_rotqmby)(a,c),spu_rotqmby(a,c));
        same((spu_rotqbybi)(a,c),spu_rotqbybi(a,c));
        same((spu_shlqbybi)(a,c),spu_shlqbybi(a,c));
        same((spu_rotqmbybi)(a,c),spu_rotqmbybi(a,c));
    }
    // All signs, exponents and step codes, including extended exponents
    // in estimates of zero and tiny values. Test unrelated input bits too.
    uint32_t state=7;
    for (unsigned e=0;e<512;e++) for (unsigned i=0;i<1024;i++) {
        for (int j=0;j<4;j++) {
            state=1664525u*state+1013904223u;
            a._u32[j]=(e<<23)|((i&31)<<18)|(state&0x3ffffu);
            b._u32[j]=(e<<23)|((state&0x7ffc00u)*(j!=0))|i;
            c._u32[j]=state;
        }
        same((spu_frest)(a),spu_frest(a));
        same((spu_fi)(a,(spu_frest)(a)),spu_fi(a,spu_frest(a)));
        same((spu_fi)(c,b),spu_fi(c,b));
        same((spu_cuflt)(c,155),spu_cuflt(c,155));
        same((spu_a)(a,c),spu_a(a,c));
        same((spu_ai)(c,-17),spu_ai(c,-17));
        same((spu_sf)(b,c),spu_sf(b,c));
        same((spu_sfi)(c,-1),spu_sfi(c,-1));
        same((spu_andi)(c,-9),spu_andi(c,-9));
        same((spu_ori)(c,8),spu_ori(c,8));
        same((spu_ceq)(a,b),spu_ceq(a,b));
        same((spu_cgt)(a,c),spu_cgt(a,c));
        same((spu_clgt)(a,c),spu_clgt(a,c));
        same((spu_ceqi)(b,-1),spu_ceqi(b,-1));
        same((spu_cgti)(c,-1),spu_cgti(c,-1));
        same((spu_clgti)(c,-7),spu_clgti(c,-7));
        // Avoid comparisons between two unspecified NaN payloads.
        if ((e&255u)!=255u) {
            same((spu_fa)(a,b),spu_fa(a,b));
            same((spu_fs)(a,b),spu_fs(a,b));
            same((spu_fm)(a,b),spu_fm(a,b));
        }
    }
    puts("PASS 4096 SPU byte permutations and 2097152 lanes of estimates, FI and conversion");
}
