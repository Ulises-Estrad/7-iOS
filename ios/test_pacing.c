#include "SevenPacing.h"
#include <assert.h>
#include <stdio.h>

static void test_courses(void) {
    SevenCourseVisits visits={0};
    SevenRun run={0}, result;
    double t=20.;
    for (unsigned id=1;id<=6;id++) {
        unsigned course=id==6 ? 5 : id, session=id*256+id;
        assert(seven_course(session)==course);
        assert(!seven_measure_run(&run,session,SEVEN_MENU,t,&result));
        assert(!seven_course_preview(&visits,session,SEVEN_WORLD,t));
        t+=8;
        assert(!seven_course_preview(&visits,session,SEVEN_AV,t));
        assert(!seven_measure_run(&run,session,SEVEN_AV,t,&result));
        assert(!seven_measure_run(&run,session,SEVEN_AV,0,&result));
        assert(!seven_measure_run(&run,session,SEVEN_WORLD,t-1,&result));
        unsigned fps=id%2 ? 60 : 20;
        for (unsigned i=1;i<=fps*61;i++) {
            unsigned phase=(i>=fps*5 && i<fps*31) ? SEVEN_WORLD : SEVEN_AV;
            double now=t+(double)i/fps;
            unsigned shot=seven_course_preview(&visits,session,phase,now);
            assert(shot==(i==4*fps ? course+7 : i==25*fps ? course+12 : 0));
            int delivered=seven_measure_run(&run,session,phase,now,&result);
            assert(delivered==(i==60*fps));
        }
        assert(result.complete && result.session==session);
        assert(result.timing.count==fps*60 && fabs(result.timing.sum-60000.)<.001);
        assert(result.timing.dropped==1 && result.timing.unordered==1);
        assert(seven_percentile(&result.timing,50)==(fps==60?17:50));
        t+=62;
    }
    assert(!seven_measure_run(&run,1801,SEVEN_AV,t,&result)); // unknown
    assert(!seven_measure_run(&run,2049,SEVEN_AV,t+1,&result));
    assert(!seven_measure_run(&run,2049,SEVEN_AV,t+1.2,&result));
    assert(seven_measure_run(&run,2305,SEVEN_AV,t+3,&result));
    assert(!result.complete && result.session==2049 && result.timing.count==1);
    assert(!seven_measure_run(&run,2305,SEVEN_WORLD,t+3.1,&result));
    assert(seven_measure_run(&run,0,SEVEN_MENU,t+10,&result));
    assert(result.session==2305 && fabs(result.timing.sum-100.)<.001);
    puts("PASS five AV courses, six input signatures, timed previews, hidden HUD and interrupted runs");
}

int main(void) {
    test_courses();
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
