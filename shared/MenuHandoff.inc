// Gameplay, input and presentation run on different threads. Do not hold the
// menu or storage mutex while Metal is encoding, or wait for the GPU on input.
namespace {
std::atomic<unsigned> saveFrames{0}, replayFrames{0};
std::atomic<uint64_t> replayDeadline{0};
bool crossConsumed=false; // under guard
void keepSaveVisible() { saveFrames.store(10); }
bool takeFrame(std::atomic<unsigned>& frames) {
    unsigned n=frames.load();
    while (n && !frames.compare_exchange_weak(n,n-1)) {}
    return n!=0;
}
}
extern "C" void SevenWatchResult() {
    // The same Cross that requested View Replay is also Exit on the next
    // screen. Only rearm it after playback is drawing and it was released.
    replayFrames=3;
    replayDeadline=millis()+5000;
    SevenLog("results replay requested");
}
extern "C" unsigned SevenTransitionFrame(int replay,int results) {
    unsigned flags=takeFrame(saveFrames) ? 1u : 0u;
    auto until=replayDeadline.load();
    if (until) {
        const bool timedOut=millis()>=until;
        if (!timedOut) flags|=2u;
        if (timedOut || (replay && takeFrame(replayFrames) && !replayFrames)) {
            if (replayDeadline.compare_exchange_strong(until,0))
                SevenLog("results replay visible=%d results=%d",replay,results);
        }
    }
    return flags;
}
