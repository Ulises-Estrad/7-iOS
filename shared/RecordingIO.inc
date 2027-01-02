// Included by Graphics.cpp. The SDK owns guest callbacks and their partial
// byte counts. Only expose complete recordings to the menu after publication.
#include "RecordingIO.h"
namespace {
struct ResultWrite {
    unsigned saved=0, busy=0, notice=0, help=0;
    uint64_t until=0;
    void finish(unsigned outcome) {
        if (outcome==1 || outcome==3) saved|=outcome==1 ? 1u : 2u;
        keepSaveVisible();
        busy=help=0;
        notice=outcome;
    }
    unsigned current(unsigned id) {
        if (notice && !help) { help=id; until=millis()+4500; }
        if (id!=help || millis()>=until) notice=0;
        return notice;
    }
};
ResultWrite recordingResult;
constexpr unsigned recordingKey=6099240;
constexpr const char* recordingNotices[]={"","Replay saved.","Could not save replay.",
   "Ghost saved.","Could not save ghost.","Replay slots full. Delete a replay in Options.",
   "Ghost slots full. Delete a ghost in Options."};
}
extern "C" void SevenEnterResults() {
    std::lock_guard lock(storage);
    recordingResult={};
    replayDeadline=0;
}
extern "C" int SevenBeginRecording(unsigned kind) {
    std::lock_guard lock(storage);
    if (kind!=1 && kind!=2) return 0;
    if (recordingResult.busy) return 0;
    if (recordingResult.saved & kind) {
        recordingResult.finish(kind==1 ? 1 : 3);
        return 0;
    }
    keepSaveVisible();
    recordingResult.busy=kind;
    recordingResult.notice=0;
    return 1;
}
extern "C" void SevenRecordingFailed(unsigned kind) {
    std::lock_guard lock(storage);
    if (kind || recordingResult.busy)
        recordingResult.finish((kind ? kind : recordingResult.busy)==2 ? 4 : 2);
}
extern "C" int SevenExecuteRecording(unsigned kind, void* opaque, SevenDataCallback execute, int failure) {
    std::lock_guard lock(storage);
    if (kind!=1 && kind!=2) return failure;
    PendingRecording pending;
    const bool ghost=kind==2;
    int created=pending.begin(ghost), rc=failure;
    if (!created) {
        const auto slot=pending.final.filename().string(), path=pending.staging.string();
        rc=execute(opaque,slot.c_str(),path.c_str(),0);
        if (!rc && !pending.publish()) rc=failure;
    }
    recordingResult.finish(created==1 ? (ghost?6:5) : (ghost?3:1)+(rc!=0));
    SevenLog("recording kind=%u result=%08X notice=%u",kind,(unsigned)rc,recordingResult.notice);
    return rc;
}
extern "C" int SevenExecuteProfile(void* opaque, SevenDataCallback execute, int failure) {
    std::lock_guard lock(storage);
    // Complete the guest's callback sequence after Delete Data. Do not let
    // a late autosave from the still-running session restore the deleted file.
    PendingProfile pending;
    int rc=failure;
    if (progressDeleted) rc=execute(opaque,"BLJS10001GAME",nullptr,1);
    else if (pending.begin()) {
        const auto path=nextProfile.string();
        rc=execute(opaque,"BLJS10001GAME",path.c_str(),0);
        if (!rc && !pending.publish()) rc=failure;
    }
    SevenSaveResult(!rc && !progressDeleted ? 1 : -1);
    return rc;
}
