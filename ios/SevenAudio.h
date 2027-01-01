#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>

// The game publishes one 256-frame, 8-channel, big endian block after each
// mixer event. Index arithmetic is in blocks until the final guest address.
enum { SevenFrames=256, SevenChannels=8, SevenBytes=SevenFrames*SevenChannels*4 };
// Aggregate timings only. Keeping these separate from the queue and the
// downmix makes it possible to identify which stage missed its deadline.
typedef struct {
    uint64_t jobs, prepare, mix, submit, maximum, over, worstMix;
} SevenJobMeter;
static inline void seven_job_sample(SevenJobMeter *m,const uint64_t stamp[4]) {
    if (stamp[0]>stamp[1] || stamp[1]>stamp[2] || stamp[2]>stamp[3]) return;
    uint64_t duration=stamp[3]-stamp[0], mix=stamp[2]-stamp[1];
    ++m->jobs;
    m->prepare+=stamp[1]-stamp[0];
    m->mix+=mix;
    m->submit+=stamp[3]-stamp[2];
    if (duration>m->maximum) m->maximum=duration;
    if (mix>m->worstMix) m->worstMix=mix;
    if (duration>5333333u) ++m->over;
}

typedef struct {
    uint64_t first, next, copies, moved, full, empty, bridged;
    unsigned started, run, maxRun, burst, edges, joins;
    float rawStep, outputStep, lastRaw[2], lastOut[2], effectPeak;
    unsigned haveRaw, haveOut;
} SevenAudioCursor;

static inline int seven_reserve(SevenAudioCursor *r,uint64_t read,unsigned blocks,
                                unsigned base,uint64_t target,uint64_t n,unsigned *offset) {
    if (!base || n!=SevenBytes || blocks<4 || blocks>32 || target<base ||
        target-base>=blocks*SevenBytes || (target-base)%SevenBytes) return 0;
    // Two periods of preroll once on startup. After a deadline miss,
    // the next real block belongs in the current unread slot. Reinserting
    // the preroll here used to turn one late period into three holes.
    if (!r->started) {
        r->next=r->first=read+2;
        r->started=1;
    } else if (r->next<read || r->next-read>blocks) {
        r->next=read;
    }
    uint64_t slot;
    if (r->next-read==blocks) { ++r->full; slot=r->next-1; }
    else slot=r->next++;
    *offset=(unsigned)(slot%blocks)*SevenBytes;
    r->moved+=base+*offset!=target;
    ++r->copies;
    return 1;
}

// Measure dry game effects separately from the downstream disc reader.
static inline void seven_dry_level(SevenAudioCursor *r,const float *pcm,int ready) {
    if (!ready) {
        if (!r->run) ++r->burst;
        if (++r->run>r->maxRun) r->maxRun=r->run;
        return;
    }
    r->run=0;
    if (r->haveRaw) {
        float step=fmaxf(fabsf(pcm[0]-r->lastRaw[0]),fabsf(pcm[1]-r->lastRaw[1]));
        if (step>r->rawStep) r->rawStep=step;
        if (step>.20f) ++r->edges;
    }
    for (unsigned i=0;i<SevenFrames*2;i++)
        if (fabsf(pcm[i])>r->effectPeak) r->effectPeak=fabsf(pcm[i]);
    memcpy(r->lastRaw,pcm+2*(SevenFrames-1),sizeof r->lastRaw);
    r->haveRaw=1;
}
static inline void seven_dry_output(SevenAudioCursor *r,const float *pcm) {
    if (r->haveOut) {
        float step=fmaxf(fabsf(pcm[0]-r->lastOut[0]),fabsf(pcm[1]-r->lastOut[1]));
        if (step>r->outputStep) r->outputStep=step;
        if (step>.20f) ++r->joins;
    }
    memcpy(r->lastOut,pcm+2*(SevenFrames-1),sizeof r->lastOut);
    r->haveOut=1;
}

// Only the game's port can run dry while the separate music reader
// continues. Bridge a short hole with a phase-matched period from the last
// 21 ms of real stereo output. Both ears use the same lag. The read cursor
// and guest event clock advance normally, even on a missing period.
enum { SevenHistory=1024, SevenJoin=128, SevenFade=4*SevenFrames };
typedef struct {
    float pcm[SevenHistory][2];
    unsigned end, have, lag, loss;
} SevenContinuity;

static inline unsigned seven_lag(const SevenContinuity *s) {
    // The caller has at least one complete block. Compare the tail with
    // earlier samples and use the first low-error continuation.
    float best=INFINITY;
    unsigned period=SevenFrames, tail=s->end-SevenJoin;
    for (unsigned k=96;k+SevenJoin<=s->have;k++) {
        float error=0;
        for (unsigned j=0;j<SevenJoin;j+=4) {
            unsigned p=(tail+j)&(SevenHistory-1), q=(p-k)&(SevenHistory-1);
            float l=s->pcm[p][0]-s->pcm[q][0];
            float r=s->pcm[p][1]-s->pcm[q][1];
            error+=l*l+r*r;
        }
        if (error<best) { best=error; period=k; }
        if (!error) break;
    }
    return period;
}

static inline float seven_predict(const SevenContinuity *s,unsigned t,unsigned c) {
    if (t>=SevenFade) return 0.f;
    unsigned pos=t%s->lag;
    unsigned at=(s->end-s->lag+pos)&(SevenHistory-1);
    float v=s->pcm[at][c];
    // Crossfade the loop seam for nonperiodic sounds.
    unsigned left=s->lag-pos;
    if (left<=32 && s->lag+32<=s->have) {
        float w=(left-1)/32.f;
        v=w*v+(1.f-w)*s->pcm[(at-s->lag)&(SevenHistory-1)][c];
    }
    // A single lost period should not introduce a 25% volume dip.
    // Sustain for one block, then retire a stalled voice by 21 ms.
    if (t<SevenFrames) return v;
    float u=(SevenFade-t)/(float)(SevenFade-SevenFrames);
    return v*u*u*(3.f-2.f*u);
}

static inline void seven_continue(SevenContinuity *s,float *stereo,int ready) {
    if (ready) {
        // Keep original samples, not a synthetic loop. After a long gap
        // start a new history instead of matching against pre-pause sound.
        if (s->loss==SevenFade) s->have=0;
        float overlap[SevenJoin][2];
        if (s->loss) for (unsigned i=0;i<SevenJoin;i++) {
            float w=(i+1.f)/SevenJoin;
            w=w*w*(3.f-2.f*w);
            for (unsigned c=0;c<2;c++)
                overlap[i][c]=w*stereo[2*i+c]+(1.f-w)*seven_predict(s,s->loss+i,c);
        }
        // The 1024-sample circular history is always block-aligned.
        memcpy(&s->pcm[s->end],stereo,SevenFrames*sizeof s->pcm[0]);
        s->end=(s->end+SevenFrames)&(SevenHistory-1);
        if (s->have<SevenHistory) s->have+=SevenFrames;
        if (s->loss) memcpy(stereo,overlap,sizeof overlap);
        s->loss=0;
        return;
    }
    if (!s->have || s->loss>=SevenFade) {
        memset(stereo,0,SevenFrames*2*sizeof(float));
        return;
    }
    if (!s->loss) s->lag=seven_lag(s);
    for (unsigned i=0;i<SevenFrames;i++) {
        unsigned t=s->loss+i;
        // A click at the first missing sample is much more noticeable
        // than a short transition onto the matched cycle.
        float w=t<16 ? t/16.f : 1.f;
        w=w*w*(3.f-2.f*w);
        for (unsigned c=0;c<2;c++) {
            if (t>=16) { stereo[2*i+c]=seven_predict(s,t,c); continue; }
            float last=s->pcm[(s->end-1)&(SevenHistory-1)][c];
            float previous=s->pcm[(s->end-2)&(SevenHistory-1)][c];
            float slope=fmaxf(-.03f,fminf(.03f,last-previous));
            float start=last+slope*(t+1.f);
            float sample=seven_predict(s,t,c);
            // Preserve the local slope on a tonal seam. Bound extrapolation
            // by the two endpoints so a transient cannot overshoot.
            float limit=fmaxf(fabsf(last),fabsf(sample));
            start=fmaxf(-limit,fminf(limit,start));
            stereo[2*i+c]=w*sample+(1.f-w)*start;
        }
    }
    s->loss+=SevenFrames;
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
