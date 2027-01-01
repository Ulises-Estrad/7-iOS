#include "SevenConstants.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static unsigned seed=3711;
static unsigned next_value(void) { return seed=1664525*seed+1013904223; }

#define BANK "cbuffer C { float4 vp_c[512]; float4 vp_posscale; float4 vp_posoffset; };\n"
static void fallback(const char *input) {
    char text[2048];
    strcpy(text,input);
    SevenConstants plan={0};
    seven_plan_constants(&plan,text);
    assert(!plan.count && !strcmp(text,input));
}
int main(void) {
    uint8_t guest[512][16],copy[514][16];
    float xf[8]={.72f,1,1,1,0,0,0,0};
    SevenConstants plan={0};
    for (unsigned i=0;i<512;i++) for (unsigned j=0;j<16;j++) guest[i][j]=(uint8_t)(next_value()>>24);
    fallback(BANK "vp_c[(82u + a0.x) & 511u]");
    fallback(BANK "vp_c[467] + vp_c[foo]");
    fallback(BANK "vp_c[512]");
    fallback(BANK "vp_c[3u]");
    fallback(BANK "vp_c[1");
    fallback("vp_c[13]");
    fallback("float4 vp_c[32]; vp_c[10]");
    char text[4096];
    unsigned len=sprintf(text,"%s",BANK);
    for (unsigned k=0;k<65;k++) len+=sprintf(text+len,"vp_c[%u]+",k);
    fallback(text);
    assert(seven_stage_constants(*copy,guest,&plan,xf)==sizeof copy);
    assert(!memcmp(copy,guest,sizeof guest) && !memcmp(copy[512],xf,sizeof xf));

    for (unsigned t=0;t<4096;t++) {
        unsigned n=t%57,original[57];
        len=sprintf(text,"%s",BANK);
        for (unsigned k=0;k<n;k++) {
            original[k]=next_value()>>23;
            len+=sprintf(text+len,"vp_c[%u]+",original[k]);
        }
        seven_plan_constants(&plan,text);
        assert(plan.count>=8 && plan.count<=64);
        unsigned size=seven_stage_constants(*copy,guest,&plan,xf);
        assert(size==(plan.count+2)*16 && !memcmp(copy[plan.count],xf,sizeof xf));
        assert(!memcmp(copy,guest,8*16));
        char *digits=strstr(text,"vp_c[")+5;
        assert(strtoul(digits,NULL,10)==plan.count);
        for (unsigned i=0;i<n;i++) {
            digits=strstr(digits,"vp_c[")+5;
            unsigned dst=(unsigned)strtoul(digits,NULL,10);
            assert(dst<plan.count && !memcmp(copy[dst],guest[original[i]],16));
        }
    }
    puts("PASS 4096 constant banks, body transforms, viewport placement, indexed reads and unknown syntax");
}
