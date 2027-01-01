#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>

// The game publishes one 256-frame, 8-channel, big endian block after each
// mixer event. Index arithmetic is in blocks until the final guest address.
enum { SevenFrames=256, SevenChannels=8, SevenBytes=SevenFrames*SevenChannels*4 };
typedef struct {
    uint64_t next, copies, moved, full, empty;
    unsigned started;
} SevenAudioCursor;

static inline int seven_reserve(SevenAudioCursor *r,uint64_t read,unsigned blocks,
                                unsigned base,uint64_t target,uint64_t n,unsigned *offset) {
    if (!base || n!=SevenBytes || blocks<4 || blocks>32 || target<base ||
        target-base>=blocks*SevenBytes || (target-base)%SevenBytes) return 0;
    // Like the desktop ring, never overwrite an older pending block. Leave
    // two periods of slack on startup and after a missed deadline.
    if (!r->started || r->next<read || r->next-read>blocks) {
        r->next=read+2;
        r->started=1;
    }
    uint64_t slot;
    if (r->next-read==blocks) { ++r->full; slot=r->next-1; }
    else slot=r->next++;
    *offset=(unsigned)(slot%blocks)*SevenBytes;
    r->moved+=base+*offset!=target;
    ++r->copies;
    return 1;
}

typedef struct {
    float gain, previous[2], dc[2];
    unsigned invalid, over, blocks;
    float peak, outputPeak;
} SevenMixMeter;

// Drop corrupt input before summing it into every speaker. Ordinary float
// headroom is valid, including individual samples exceeding unity.
static inline float seven_sample(SevenMixMeter *m,float x) {
    if (!isfinite(x) || fabsf(x)>16.f) { ++m->invalid; return 0; }
    return x;
}
static inline void seven_stereo(SevenMixMeter *m,float *to,const float *from,unsigned n,float gain) {
    float l=seven_sample(m,from[0]), r=n>1 ? seven_sample(m,from[1]) : l;
    if (n==8 || n==6) {
        // FL FR C LFE SL SR RL RR. No subwoofer in the stereo output.
        float c=seven_sample(m,from[2]);
        l=.707f*l+.5f*(c+seven_sample(m,from[4])+(n==8 ? seven_sample(m,from[6]) : 0.f));
        r=.707f*r+.5f*(c+seven_sample(m,from[5])+(n==8 ? seven_sample(m,from[7]) : 0.f));
    }
    to[0]+=l*gain;
    to[1]+=r*gain;
}
static inline void seven_master(SevenMixMeter *m,float *pcm,unsigned frames) {
    float peak=0.f;
    // Remove DC below the audible range, then attenuate *both* channels
    // together before overload. Never drive quiet sounds up to full scale.
    for (unsigned i=0;i<frames*2;i++) {
        unsigned c=i&1;
        float x=seven_sample(m,pcm[i]);
        float y=x-m->previous[c]+.9987f*m->dc[c];
        m->previous[c]=x; m->dc[c]=y;
        pcm[i]=y;
        if (fabsf(y)>peak) peak=fabsf(y);
    }
    if (peak>m->peak) m->peak=peak;
    const float maximum=.68f;
    float desired=peak*maximum>.87f ? .87f/peak : maximum;
    if (desired<maximum) ++m->over;
    if (!m->blocks++ || m->gain>desired) m->gain=desired;
    float step=(desired-m->gain)*.04f/(float)(frames ? frames : 1);
    for (unsigned i=0;i<frames;i++) {
        for (unsigned j=i*2;j<i*2+2;j++) {
            pcm[j]=fmaxf(-.88f,fminf(.88f,pcm[j]*m->gain));
            if (fabsf(pcm[j])>m->outputPeak) m->outputPeak=fabsf(pcm[j]);
        }
        m->gain+=step;
    }
}

// Advance 256 / 48000 seconds exactly, without tying audio to a render tick
// or catching up a long interruption by emitting dozens of events at once.
static inline uint64_t seven_period(uint64_t due,uint64_t now,unsigned *third) {
    if (now>due+5333333) due=now;
    due+=5333333;
    if (++*third==3) { ++due; *third=0; }
    return due;
}
