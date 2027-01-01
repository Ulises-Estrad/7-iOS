#include "SevenAudio.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
int main(void) {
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
    assert(offset==6*SevenBytes);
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
