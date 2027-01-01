#pragma once
#include <math.h>
#include <stdint.h>

enum {
    SEVEN_MENU, SEVEN_MOVIE, SEVEN_MACHINE, SEVEN_AV, SEVEN_INTRO,
    SEVEN_DRIVE, SEVEN_PAUSE, SEVEN_REPLAY, SEVEN_RESULTS, SEVEN_WORLD,
    SEVEN_SCENES, SEVEN_PREVIEWS=17
};

// Demo 5 and Demo 6 are two input streams for the same course.
static inline unsigned seven_course(unsigned session) {
    unsigned id=session&255u;
    return id==6 ? 5 : id<=5 ? id : 0;
}

typedef struct {
    unsigned session, taken;
    double start;
} SevenCourseVisits;

// Keep two bounded snapshots per course, overwriting on replay. No movie
// capture or continuous readback on the render queue.
static inline unsigned seven_course_preview(SevenCourseVisits *s,unsigned session,
                                            unsigned phase,double now) {
    unsigned course=seven_course(session);
    if (!course || !(now>0.)) return 0;
    if (s->session!=session) {
        if (phase!=SEVEN_AV) return 0;
        *s=(SevenCourseVisits){.session=session,.start=now};
    }
    if (phase!=SEVEN_AV && phase!=SEVEN_WORLD) return 0;
    if (s->taken>=2 || now-s->start < (s->taken ? 25. : 4.)) return 0;
    return 7+course+5*s->taken++;
}

// Visit counts are in rendered frames, independent of dispatch speed.
// Don't take the driving pair under the fade at the start of the race.
typedef struct {
    unsigned last, consecutive, driving, paused, done;
} SevenVisits;

static inline unsigned seven_preview_slot(SevenVisits *s, unsigned scene) {
    if (s->last!=scene) {
        s->consecutive=0;
        s->last=scene;
    }
    ++s->consecutive;
    unsigned slot=0;
    if (scene==SEVEN_MACHINE && s->consecutive>=32) slot=1;
    if (scene==SEVEN_MOVIE && s->consecutive>=30) slot=4;
    if (scene==SEVEN_AV && s->consecutive>=36) slot=5;
    if (scene==SEVEN_DRIVE) {
        ++s->driving;
        if (s->paused && s->consecutive>=16 && !(s->done & (1u<<7))) slot=7;
        else if (s->consecutive>=120) slot=(s->done & (1u<<2)) ? 3 : 2;
    }
    if (scene==SEVEN_PAUSE && s->driving>=16 && s->consecutive>=10) {
        slot=6;
        s->paused=1;
    }
    if (!slot || (s->done & (1u<<slot))) return 0;
    s->done |= 1u<<slot;
    return slot;
}

typedef struct {
    double sum, worst;
    unsigned phase, count, late, slow, dropped, unordered, bins[251];
} SevenWindow;

typedef struct {
    double last;
    SevenWindow current;
} SevenPacing;

static inline unsigned seven_percentile(const SevenWindow *w,unsigned pct) {
    unsigned target=(w->count*pct+99)/100, seen=0;
    for (unsigned ms=0;ms<=250;ms++) {
        seen+=w->bins[ms];
        if (seen>=target) return ms;
    }
    return 250;
}

static inline void seven_interval(SevenWindow *w,double ms) {
    w->sum+=ms;
    if (ms>w->worst) w->worst=ms;
    w->late+=ms>20.;
    w->slow+=ms>40.;
    ++w->bins[ms>=250. ? 250u : (unsigned)(ms+.5)];
    ++w->count;
}

// Process timestamps from the compositor. A missing timestamp is a drop,
// never an artificial zero-length interval. Keep the gap until the next
// real frame. Do not combine the last frame of one scene with the next.
static inline int seven_presented(SevenPacing *state,unsigned scene,double stamp,SevenWindow *output) {
    SevenWindow *w=&state->current;
    if (scene>=SEVEN_SCENES) return 0;
    if (!(stamp>0) || !isfinite(stamp)) { ++w->dropped; return 0; }
    if (stamp<=state->last) { ++w->unordered; return 0; }
    int emit=0;
    if (!state->last || scene!=w->phase) {
        if (w->count>=12 || w->dropped || w->unordered) { *output=*w; emit=1; }
        *w=(SevenWindow){.phase=scene};
    } else {
        seven_interval(w,(stamp-state->last)*1000.);
        if (w->count>=120) {
            *output=*w;
            *w=(SevenWindow){.phase=scene};
            emit=1;
        }
    }
    state->last=stamp;
    return emit;
}

// A run starts on the first displayed AV frame, not on disc load.
// Stay on the same clock with the HUD hidden. End exactly once on
// the first display crossing sixty seconds or on leaving an early run.
typedef struct {
    unsigned session, complete;
    double first, last;
    SevenWindow timing;
} SevenRun;
static inline int seven_measure_run(SevenRun *run,unsigned session,unsigned phase,
                                    double stamp,SevenRun *out) {
    if (!(stamp>0.) || !isfinite(stamp)) {
        if (session==run->session && run->first && !run->complete) ++run->timing.dropped;
        return 0;
    }
    if (stamp<=run->last) {
        if (session==run->session && run->first && !run->complete) ++run->timing.unordered;
        return 0;
    }
    int ended=0;
    if (session!=run->session || (phase!=SEVEN_AV && phase!=SEVEN_WORLD)) {
        if (run->first && !run->complete && run->timing.count) { *out=*run; ended=1; }
        *run=(SevenRun){.session=session,.last=stamp};
    }
    if (!run->first) {
        if (phase==SEVEN_AV && seven_course(session)) run->first=stamp;
    } else if (!run->complete) {
        seven_interval(&run->timing,(stamp-run->last)*1000.);
        if (stamp-run->first>=60.) {
            run->complete=1;
            run->last=stamp;
            *out=*run;
            ended=1;
        }
    }
    run->last=stamp;
    return ended;
}
