#include "SevenPacing.h"
#include <assert.h>
#include <stdio.h>

int main(void) {
    SevenPacing p={0};
    SevenWindow w={0};
    double t=1234.;
    for (unsigned i=0;i<=120;i++)
        assert(seven_presented(&p,SEVEN_MENU,t+i/60.,&w)==(i==120));
    assert(w.count==120 && fabs(w.sum-2000)<1e-6 && w.phase==SEVEN_MENU);
    assert(!w.late && !w.slow && seven_percentile(&w,99)==17);
    t+=2;
    for (unsigned i=1;i<=25;i++)
        assert(!seven_presented(&p,SEVEN_MENU,t+i/30.,&w));
    // Don't count a loading transition as part of either stable scene.
    t+=3;
    assert(seven_presented(&p,SEVEN_DRIVE,t,&w));
    assert(w.phase==SEVEN_MENU && w.count==25 && w.late==25 && !w.slow);
    assert(!seven_presented(&p,SEVEN_DRIVE,0,&w));
    assert(!seven_presented(&p,SEVEN_DRIVE,t-0.001,&w));
    for (unsigned i=0;i<120;i++) {
        t+=(i==0 ? .051 : i==1 ? .53 : .0167);
        assert(seven_presented(&p,SEVEN_DRIVE,t,&w)==(i==119));
    }
    assert(w.phase==SEVEN_DRIVE && w.dropped==1 && w.unordered==1);
    assert(w.late==2 && w.slow==2 && seven_percentile(&w,99)==51 && fabs(w.worst-530)<1e-4);
    SevenVisits v={0};
    const unsigned order[]={SEVEN_MOVIE,SEVEN_MENU,SEVEN_MACHINE,SEVEN_AV,SEVEN_DRIVE,SEVEN_PAUSE,SEVEN_DRIVE};
    unsigned int n=0;
    for (unsigned k=0;k<7;k++) for (unsigned i=1;i<=300;i++) {
        unsigned shot=seven_preview_slot(&v,order[k]);
        if (!shot) continue;
        assert(shot<=SEVEN_PREVIEWS);
        n++;
        if (k==4) assert((i==120 && shot==2) || (i==121 && shot==3));
        if (k==5) assert(i==10 && shot==6);
        if (k==6) assert(i==16 && shot==7);
    }
    assert(n==7 && v.done==254);
    puts("PASS: 60/30 Hz windows, drops, out-of-order callbacks, long hitches and bounded gameplay previews");
}
