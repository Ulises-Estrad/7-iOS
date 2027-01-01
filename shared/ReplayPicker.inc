// Caller holds guard for the picker and its display. The save worker only
// consumes the chosen disk slot, never the display row or the UI mutex.
namespace {
enum class ReplayPhase { idle, picking, chosen, loading, leaving };
ReplayPhase replayPhase{};
std::atomic<int> requestedReplay{-1};
std::atomic<bool> replayHandoff{false};
bool noReplay=false;
thread_local bool avPlayProbe=false;
constexpr unsigned avKey=6099230;
void openReplayPicker() {
    std::lock_guard lock(guard);
    if (replayPhase!=ReplayPhase::idle) return;
    auto entries=recordings(false);
    noReplay=entries.empty();
    SevenLog("AV replay list count=%u",unsigned(entries.size()));
    if (noReplay) return;
    save={};
    save.files=std::move(entries);
    save.focus=2;
    save.list=showingSave=true;
    editingName=closing=swallowBack=false;
    replayPhase=ReplayPhase::picking;
    lastSeen=millis();
    waitRelease=true;
    ++revision;
}
void closeReplayPicker() {
    replayPhase=ReplayPhase::idle;
    replayHandoff=false;
    requestedReplay=-1;
    showingSave=closing=false;
    save={};
    lastSeen=0;
    waitRelease=true;
    ++revision;
}
void replayInput(unsigned pressed) {
    if (replayPhase!=ReplayPhase::picking || !pressed) return;
    if (pressed&cancel) closeReplayPicker();
    else if (pressed&confirm) {
        const auto files=recordings(false);
        if (save.row>=files.size() || files[save.row]!=save.files[save.row]) {
            if (files.empty()) { closeReplayPicker(); noReplay=true; }
            else {
                save.files=files;
                save.row=std::min<unsigned>(save.row,files.size()-1);
                save.status="List updated. Select a replay.";
            }
        } else {
            save.status=nullptr;
            replayPhase=ReplayPhase::chosen;
        }
    } else if (pressed&(up|down)) save.input(pressed&(up|down));
    else return;
    if (soundCount<8 && replayPhase!=ReplayPhase::chosen)
        sounds[soundCount++]=(pressed&cancel)?1:(pressed&confirm)?0:4;
    ++revision;
}
}
extern "C" int SevenTakeReplay() {
    std::lock_guard lock(guard);
    if (replayPhase!=ReplayPhase::chosen) return 0;
    requestedReplay=int(save.files[save.row].slot);
    replayPhase=ReplayPhase::loading;
    return 1;
}
extern "C" int SevenReplaySlot() { return requestedReplay.exchange(-1); }
extern "C" void SevenReplayTransition(int committed) {
    std::lock_guard lock(guard);
    if (replayPhase!=ReplayPhase::loading) return;
    requestedReplay=-1;
    if (committed) {
        replayPhase=ReplayPhase::leaving;
        replayHandoff=true;
        lastSeen=0;
    } else {
        replayPhase=ReplayPhase::picking;
        save.status="Could not load this replay.";
        lastSeen=millis();
    }
    ++revision;
}
extern "C" void SevenReplayPlaying() {
    // The first sampled frame can have advanced beyond zero during loading.
    // Only the committed handoff may release input to the race.
    if (!replayHandoff.load(std::memory_order_acquire)) return;
    std::lock_guard lock(guard);
    if (replayPhase==ReplayPhase::leaving) closeReplayPicker();
}
