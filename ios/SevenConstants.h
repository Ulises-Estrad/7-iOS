#pragma once
#include <stdint.h>
#include <string.h>

// A static VP normally uses two transforms and a few widely spaced
// constants. Keep rows 0..7 stable (including the body origin). Pack the
// other referenced rows in order at pipeline construction. Any indexed
// read, unknown syntax or large set retains the full guest constant bank.
enum { SevenPrefix=8, SevenRegisters=512, SevenCompact=64 };
typedef struct {
    uint16_t count, row[SevenCompact-SevenPrefix];
} SevenConstants;

static inline void seven_constant_digits(char *digits,unsigned value) {
    char *end=digits;
    while (*end>='0' && *end<='9') ++end;
    do {
        *--end=(char)('0'+value%10);
        value/=10;
    } while (value);
    while (end>digits) *--end=' ';
}
static inline void seven_plan_constants(SevenConstants *plan,char *vs) {
    plan->count=0;
    if (!vs) return;
    char *decl=strstr(vs,"float4 vp_c[512];");
    if (!decl || strstr(vs,"vp_c")!=decl+7) return;
    char *body=decl+sizeof "float4 vp_c[512];"-1;
    uint8_t used[SevenRegisters]={0};
    for (char *p=body;(p=strstr(p,"vp_c"));) {
        if (p[4]!='[' || p[5]<'0' || p[5]>'9') return;
        p+=5;
        unsigned n=0;
        do {
            n=10*n+(unsigned)(*p++-'0');
            if (n>=SevenRegisters) return;
        } while (*p>='0' && *p<='9');
        if (*p!=']') return;
        used[n]=1;
    }
    unsigned count=SevenPrefix;
    for (unsigned i=SevenPrefix;i<SevenRegisters;i++) if (used[i]) {
        if (count==SevenCompact) return;
        plan->row[count-SevenPrefix]=(uint16_t)i;
        used[i]=(uint8_t)count++;
    }
    // A rank in sorted order can never require more digits than its
    // source index. Only modify the shader after every reference validates.
    plan->count=(uint16_t)count;
    seven_constant_digits(decl+sizeof "float4 vp_c["-1,count);
    for (char *p=body;(p=strstr(p,"vp_c["));) {
        p+=5;
        char *digits=p;
        unsigned n=0;
        while (*p!=']') n=10*n+(unsigned)(*p++-'0');
        if (n>=SevenPrefix) seven_constant_digits(digits,used[n]);
    }
}
static inline unsigned seven_stage_constants(uint8_t *dst,const void *registers,
                                            const SevenConstants *plan,const float xf[8]) {
    const uint8_t *src=(const uint8_t *)registers;
    unsigned count=plan->count ? plan->count : SevenRegisters;
    if (count==SevenRegisters) memcpy(dst,src,16u*count);
    else {
        memcpy(dst,src,16u*SevenPrefix);
        for (unsigned i=SevenPrefix;i<count;i++)
            memcpy(dst+16u*i,src+16u*plan->row[i-SevenPrefix],16);
    }
    memcpy(dst+count*16u,xf,32);
    return (count+2u)*16u;
}
