#include "SevenAudio.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
static void test_continuity(void) {
    SevenContinuity state={0};
    float block[SevenFrames*2], original[SevenFrames*2];
    seven_continue(&state,block,0);
    for (unsigned i=0;i<SevenFrames*2;i++) assert(!block[i]);
    // The exact 240-sample cycle exercises matching across the history wrap.
    unsigned phase=0, holes=0;
    float last=0, jump=0, rawJump=0;
    for (unsigned k=0;k<240;k++) {
        int ready=(k<8 || k%2==0 || k%11==0);
        for (unsigned i=0;i<SevenFrames;i++) {
            block[2*i]=ready ? .6f*sinf((float)((phase+i)%240u)*.02617993878f) : 0.f;
            block[2*i+1]=-.5f*block[2*i];
        }
        if (ready) phase+=SevenFrames;
        else ++holes;
        memcpy(original,block,sizeof original);
        unsigned recovering=state.loss;
        seven_continue(&state,block,ready);
        if (!ready) {
            assert(state.lag==240);
            for (unsigned i=0;i<SevenFrames*2;i++) assert(isfinite(block[i]));
        } else {
            unsigned start=recovering ? SevenJoin*2 : 0;
            assert(!memcmp(block+start,original+start,sizeof block-start*sizeof(float)));
        }
        jump=fmaxf(jump,fabsf(block[0]-last));
        if (!ready) rawJump=fmaxf(rawJump,fabsf(last));
        for (unsigned i=0;i<SevenFrames;i++) {
            assert(fabsf(block[2*i+1]+.5f*block[2*i])<1.e-6f);
            assert(fabsf(block[2*i])<=.60001f);
        }
        last=block[2*SevenFrames-2];
    }
    printf("Audio test holes=%u peak boundary jump %.4f (zero fill %.4f)\n",holes,jump,rawJump);
    assert(holes>90 && rawJump>.5f && jump<.025f);
    for (int i=0;i<20;i++) seven_continue(&state,block,0);
    assert(state.loss==SevenFade);
    for (unsigned i=0;i<2*SevenFrames;i++) assert(block[i]==0);
    for (unsigned i=0;i<2*SevenFrames;i++) block[i]=.5f;
    seven_continue(&state,block,1);
    assert(block[0]<.01f && block[2*SevenJoin-1]==.5f && state.have==SevenFrames);
    // Real silent samples must stay silent. No synthesis on a valid block.
    memset(block,0,sizeof block);
    seven_continue(&state,block,1);
    for (unsigned i=0;i<2*SevenFrames;i++) assert(block[i]==0);
}


static void test_periods(void) {
    SevenJobMeter j={0};
    const uint64_t ontime[]={1000,201000,5061000,5334333};
    const uint64_t late[]={1000,51000,5251000,5334334};
    const uint64_t invalid[]={501,303,811,2001};
    seven_job_sample(&j,ontime);
    seven_job_sample(&j,late);
    seven_job_sample(&j,invalid);
    assert(j.jobs==2 && j.over==1 && j.maximum==5333334 && j.worstMix==5200000);
    assert(j.prepare+j.mix+j.submit==10666667);
    SevenAudioCursor r={0};
    float block[2*SevenFrames]={0};
    block[2*SevenFrames-1]=.4f;
    seven_dry_level(&r,block,1);
    seven_dry_output(&r,block);
    for (int i=0;i<3;i++) seven_dry_level(&r,block,0);
    seven_dry_level(&r,block,1);
    block[1]=.39f;
    seven_dry_output(&r,block);
    assert(r.run==0 && r.maxRun==3 && r.burst==1 && r.edges==1 && !r.joins);
    assert(r.rawStep==.4f && r.outputStep<.011f && r.effectPeak==.4f);
}

static void test_sweep(void) {
    SevenContinuity state={0};
    float block[SevenFrames*2],ref[SevenFrames*2];
    float previous=0, prior=0, worst=0, step=0, joined=0;
    unsigned holes=0,real=0;
    double phase=0,energy=0,rendered=0;
    // Changing speed, a second harmonic, and isolated / clustered gaps.
    // No recorded audio. Drive the input clock only on completed jobs.
    for (unsigned b=0;b<1875;b++) {
        int ready=b<6 || (b%18!=0 && b%20!=1);
        for (unsigned i=0;i<SevenFrames;i++) {
            double rate=85.+245.*(b*SevenFrames+i)/(1875.*SevenFrames);
            if (ready) phase+=rate*6.283185307179586/48000.;
            block[2*i]=ready ? (float)(.46*sin(phase)+.14*sin(phase*2)) : 0;
            block[2*i+1]=-.4f*block[2*i];
        }
        if (!ready) ++holes;
        memcpy(ref,block,sizeof ref);
        unsigned recovery=state.loss;
        seven_continue(&state,block,ready);
        if (ready) {
            unsigned start=recovery ? SevenJoin*2 : 0;
            assert(!memcmp(block+start,ref+start,sizeof block-start*sizeof(float)));
            ++real;
        }
        for (unsigned i=0;i<SevenFrames;i++) {
            float delta=block[2*i]-previous;
            if (i==0) step=fmaxf(step,fabsf(delta));
            if (recovery || !ready) joined=fmaxf(joined,fabsf(delta-prior));
            worst=fmaxf(worst,fabsf(delta));
            if (ready) energy+=ref[2*i]*ref[2*i];
            else rendered+=block[2*i]*block[2*i];
            previous=block[2*i];
            prior=delta;
            assert(fabsf(block[2*i+1]+.4f*block[2*i])<.00001f);
        }
    }
    assert(holes==197 && worst<.041f && joined<.010f);
    assert(rendered*real>.9*energy*holes && rendered*real<1.10*energy*holes);
    printf("Sweep %u holes, step %.6f, max %.6f, change %.6f, relative RMS %.3f\n",
           holes,step,worst,joined,sqrt(rendered*real/(energy*holes)));
}

int main(void) {
    test_periods();
    test_sweep();
    test_continuity();
    const unsigned base=0x58000000;
    unsigned offset=0, slots[8]={0}, sent=0, got=0;
    SevenAudioCursor ring={0};
    assert(!seven_reserve(&ring,1,8,base,base-1,SevenBytes,&offset));
    assert(!seven_reserve(&ring,1,8,base,base+1,SevenBytes,&offset));
    assert(!seven_reserve(&ring,1,8,base,base,SevenBytes-1,&offset));
    assert(!seven_reserve(&ring,1,8,base,base+8*SevenBytes,SevenBytes,&offset));
    // Deliver in bursts with the same stale destination, then consume
    // each block once. The read index wraps independently of the producer.
    for (unsigned r=0;r<12000;r++) {
        for (int n=r%3 ? 0 : 3;n;n--) {
            assert(seven_reserve(&ring,r,8,base,base+(r%8)*SevenBytes,SevenBytes,&offset));
            assert(!slots[offset/SevenBytes]);
            slots[offset/SevenBytes]=++sent;
        }
        if (r>=2) assert(slots[r%8]==++got);
        slots[r%8]=0;
    }
    assert(got==11998 && ring.copies==12000 && !ring.full && ring.moved);
    for (unsigned i=0;i<10;i++)
        assert(seven_reserve(&ring,12000,8,base,base,SevenBytes,&offset));
    assert(ring.full==4 && offset==7*SevenBytes);
    assert(seven_reserve(&ring,12100,8,base,base,SevenBytes,&offset));
    // No new two-block silence after the late writer finally catches up.
    assert(offset==4*SevenBytes && ring.next==12101);
    assert(seven_reserve(&ring,12101,8,base,base,SevenBytes,&offset));
    assert(offset==5*SevenBytes);
    assert(ring.first==2);
    SevenMixMeter meter={0};
    float speakers[8]={0,0,0,1,0,0,0,0}, mixed[2]={0};
    seven_stereo(&meter,mixed,speakers,8,1.f);
    assert(!mixed[0] && !mixed[1]);
    speakers[2]=.8f; speakers[4]=.4f; speakers[6]=.2f;
    seven_stereo(&meter,mixed,speakers,8,1.f);
    assert(fabsf(mixed[0]-.7f)<.000001f && mixed[1]==.4f);
    // Invalid samples cannot poison subsequent samples or go to the device.
    float noisy[SevenFrames*2]={INFINITY,NAN,2,-2,1e23f,-1e30f};
    seven_master(&meter,noisy,SevenFrames);
    assert(meter.invalid==4 && meter.over==1);
    for (unsigned i=0;i<SevenFrames*2;i++) assert(isfinite(noisy[i]) && fabsf(noisy[i])<=.88f);
    assert(noisy[2]==-noisy[3]);
    for (unsigned p=0;p<16;p++) {
        for (unsigned i=0;i<SevenFrames*2;i++) noisy[i]=.3f;
        seven_master(&meter,noisy,SevenFrames);
    }
    assert(fabsf(noisy[511])<.002f);
    uint64_t t=0;
    unsigned third=0;
    for (unsigned i=0;i<187500;i++) t=seven_period(t,t,&third);
    assert(t==1000000000000ULL);
    assert(seven_period(t,t+90000000,&third)>t+90000000);
    printf("PASS: 12000 ordered writes, 7.1, DC rejection, invalid PCM, peak %.3f, no drift in 1000s\n",meter.outputPeak);
}
