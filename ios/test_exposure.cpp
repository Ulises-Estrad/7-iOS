#include <cassert>
#include <cstdio>
#include "exposure.hpp"

int main() {
    static_assert(sizeof(SevenExposure)==32);
    SevenExposure state{};
    auto frame=[&](float mean,float dark=0,float light=0) {
        seven_filter(state,mean,dark,light);
        return !state.held;
    };
    // Boot to a dark screen, then recover on the first useful frame.
    assert(frame(0,1));
    assert(frame(.26f));
    // Recreate both phases of the iPhone race capture, including a still-lit HUD.
    for (int i=0;i<120;i++) {
        assert(!frame(.038f,63.f/64));
        assert(state.accepted==.26f);
        assert(frame(.26f));
    }
    assert(state.total==120 && state.darkHolds==120);
    assert(!frame(.80f,0,1));
    assert(frame(.24f));
    assert(!frame(0,1));
    assert(!frame(1,0,1));
    assert(frame(.5f));
    // A sustained blackout must still be allowed during loading.
    assert(!frame(.046f,1));
    assert(frame(.046f,1));
    assert(frame(.046f,1));
    assert(frame(.41f));
    // Don't hold legitimate cuts, tunnel entrances or a gradual fade to black.
    assert(frame(.72f,0,.5f));
    assert(frame(.08f,.70f));
    assert(frame(.01f,.90f));
    assert(frame(0,1));
    assert(state.total==124 && state.lightHolds==2);
    state={};
    for (int i=0; i<240; ++i) {
        if (i%60==0) assert(frame(0,1));
        assert(!frame(1,0,1));
    }
    assert(state.accepted==0 && !state.initialized);
    assert(frame(.23f));
    assert(!frame(1,0,1));
    assert(frame(1,0,1));
    assert(state.accepted==1);
    puts("PASS Metal exposure recovery, alternating HUD-only frames, white blanks and normal cuts");
}
