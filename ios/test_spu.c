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
    puts("PASS 4096 SPU byte permutations, shifts and rotates against reference");
}
