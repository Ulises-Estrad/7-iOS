#pragma once
#include "rsx_dispatch.h"
#include <string.h>

// Run only the register-file backend when it is the sole renderer. Leave
// control packets, report writes, driver commands and ALL label traffic
// to cellGcmSys, including bursts that merely straddle a special register.
static inline int seven_plain_packet(u32 subchannel,u32 method,u32 count,u32 step) {
    if (subchannel || !count || count>2047 || (step!=0 && step!=4) ||
        method<0x100 || method>0x1ffc || (method&3)) return 0;
    u32 end=method+(count-1)*step;
    return end<0x2000 && (end<0x1800 || method>0x1800) &&
           (end<0x1d6c || method>0x1d74);
}

static inline u32 seven_command_word(const u8 *data) {
    u32 word;
    memcpy(&word,data,sizeof word);
    return __builtin_bswap32(word);
}

// Two extremely common NV4097 uploads have no callbacks. Match the
// reference dispatcher's register mirror, write counters, vec4 program
// cursor, and the non-advancing constant cursor. Noncanonical bursts
// remain on the regular dispatcher, with the same word order.
static inline void seven_dispatch_packet(rsx_dispatch *r,u32 method,u32 count,
                                         u32 step,const u8 *data) {
    if (step==4 && method==0x1efc && count>1) {
        rsx_dispatch_method(r,method,seven_command_word(data));
        method+=4; data+=4; --count;
    }
    if (step==4 && count<=32 && method==0x0b80) {
        u32 *cursor=&r->regs[0x1e9c/4];
        if (*cursor<RSX_DSP_VP_WORDS/4 && *cursor*4+count<=RSX_DSP_VP_WORDS) {
            u32 *dst=&r->vp[*cursor*4];
            for (unsigned i=0;i<count;++i) {
                dst[i]=r->regs[0x0b80/4+i]=seven_command_word(data+4*i);
                ++r->seen[0x0b80/4+i];
            }
            *cursor+=count/4;
            return;
        }
    }
    if (step==4 && count<=32 && method==0x1f00) {
        u32 slot=r->regs[0x1efc/4];
        if (slot<RSX_DSP_NUM_CONSTANTS && slot+(count+3)/4<=RSX_DSP_NUM_CONSTANTS) {
            for (unsigned i=0;i<count;++i) {
                r->constants[slot+i/4][i%4]=r->regs[0x1f00/4+i]=seven_command_word(data+4*i);
                ++r->seen[0x1f00/4+i];
            }
            return;
        }
    }
    for (u32 i=0;i<count;i++)
        rsx_dispatch_method(r,method+i*step,seven_command_word(data+4*i));
}
