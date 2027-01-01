#pragma once
#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

namespace rr7 {
namespace fs=std::filesystem;
inline const fs::path saveRoot="./gamedata/dev_hdd0/home/00000001/savedata";
inline const auto resetMarker=saveRoot/".rr7-reset-progress";
inline const auto profile=saveRoot/"BLJS10001GAME";
// The SDK callbacks run on a guest worker. Serialize publishing, selection
// and deletion. Nothing here acquires the UI mutex.
inline std::recursive_mutex storage;
inline bool progressDeleted=false;
struct Recording {
    fs::path directory;
    std::string label, details;
    fs::file_time_type time;
    uintmax_t bytes;
    unsigned slot;
    bool operator==(const Recording&) const = default;
};
inline std::string slotName(bool ghost,unsigned n) {
    char name[32];
    std::snprintf(name,sizeof(name),"BLJS10001%s%02u",ghost?"GHOST":"REPLAY",n);
    return name;
}
inline bool regular(const fs::path& file) {
    std::error_code ec;
    return fs::is_regular_file(fs::symlink_status(file,ec)) && !ec;
}
inline bool missing(const fs::path& path) {
    std::error_code ec;
    return fs::symlink_status(path,ec).type()==fs::file_type::not_found;
}
inline bool gameDirectory(const fs::path& dir) {
    std::error_code ec;
    return fs::is_directory(fs::symlink_status(dir,ec)) && !ec;
}
inline bool validRecording(const fs::path& dir, bool ghost) {
    auto body=dir/(ghost ? "GHOST" : "REPLAY");
    std::error_code ec;
    return gameDirectory(dir) && regular(body) && regular(dir/"PARAM.SFO") &&
           fs::file_size(body,ec)>0 && !ec && fs::file_size(dir/"PARAM.SFO",ec)>0 && !ec;
}
inline std::vector<Recording> recordings(bool ghost) {
    std::lock_guard lock(storage);
    std::vector<Recording> result;
    const char* kind=ghost ? "GHOST" : "REPLAY";
    if (!gameDirectory(saveRoot)) return result;
    for (unsigned i=0;i<100;++i) {
        auto dir=saveRoot/slotName(ghost,i);
        if (!validRecording(dir,ghost)) continue;
        std::error_code ec;
        auto stamp=fs::last_write_time(dir/kind,ec);
        if (ec) continue;
        auto bytes=fs::file_size(dir/kind,ec);
        if (ec || !bytes) continue;
        std::string label=ghost ? "Ghost" : "Replay",details;
        std::ifstream in(dir/"PARAM.SFO");
        for (std::string line;std::getline(in,line);) {
            if (!line.starts_with("DETAIL=") || line.size()<=7) continue;
            std::string time=line.substr(7,32),car,course;
            std::getline(in,car);
            std::getline(in,course);
            for (auto *v : {&time,&car,&course}) {
                if (v->ends_with('\r')) v->pop_back();
                if (v->find('=')!=std::string::npos) v->clear();
            }
            label=course.empty() ? time : course.substr(0,42);
            if (!course.empty()) details=car.substr(0,28)+"    "+time;
            break;
        }
        result.push_back({dir,label,details,stamp,bytes,i});
    }
    return result;
}
// Only the title's own flat directories can be retired. A symlink, nested
// directory or error leaves the selection untouched.
inline bool flat(const fs::path& dir) {
    if (dir.parent_path()!=saveRoot || !gameDirectory(saveRoot) || !gameDirectory(dir)) return false;
    std::error_code ec;
    fs::directory_iterator it(dir,ec);
    for (; !ec && it!=fs::directory_iterator();it.increment(ec))
        if (!fs::is_regular_file(it->symlink_status(ec))) return false;
    return !ec;
}
// The guest may reject the save in a later file callback. Leave the old
// profile live until all writes and metadata have succeeded. These two
// private siblings also cover a process exit between the two renames.
inline const auto nextProfile=saveRoot/".pending-BLJS10001GAME";
inline const auto priorProfile=saveRoot/".previous-BLJS10001GAME";
inline bool removePrivate(const fs::path& dir) {
    if (missing(dir)) return true;
    if (!flat(dir)) return false;
    std::error_code ec;
    fs::remove_all(dir,ec);
    return !ec;
}
inline bool recoverProfile() {
    if (missing(priorProfile)) return true;
    if (!flat(priorProfile)) return false;
    if (!missing(profile))
        return regular(profile/"GAME") && regular(profile/"PARAM.SFO") && removePrivate(priorProfile);
    std::error_code ec;
    fs::rename(priorProfile,profile,ec);
    return !ec;
}
struct PendingProfile {
    bool created=false;
    bool begin() {
        std::error_code ec;
        fs::create_directories(saveRoot,ec);
        if (ec || !gameDirectory(saveRoot) || !recoverProfile() || !removePrivate(nextProfile)) return false;
        if (!fs::create_directory(nextProfile,ec)) return false;
        created=true;
        if (missing(profile)) return true;
        if (!flat(profile)) return false;
        fs::directory_iterator it(profile,ec);
        for (; !ec && it!=fs::directory_iterator();it.increment(ec)) {
            if (!fs::copy_file(it->path(),nextProfile/it->path().filename(),ec)) return false;
        }
        return !ec;
    }
    bool publish() {
        if (!created || !flat(nextProfile)) return false;
        std::error_code ec;
        for (const char* file : {"GAME","PARAM.SFO"})
            if (!regular(nextProfile/file) || !fs::file_size(nextProfile/file,ec) || ec) return false;
        if (!missing(profile)) {
            if (!flat(profile) || !missing(priorProfile)) return false;
            fs::rename(profile,priorProfile,ec);
            if (ec) return false;
        }
        fs::rename(nextProfile,profile,ec);
        if (ec) { recoverProfile(); return false; }
        created=false;
        removePrivate(priorProfile);
        return true;
    }
    ~PendingProfile() { if (created) removePrivate(nextProfile); }
};
inline bool retire(const fs::path& dir) {
    if (!flat(dir)) return false;
    auto retired=saveRoot/(".retired-"+dir.filename().string());
    if (!removePrivate(retired)) return false;
    std::error_code ec;
    fs::rename(dir,retired,ec);
    if (ec) return false;
    fs::remove_all(retired,ec);
    return !ec;
}
inline bool deleteProgress() {
    std::lock_guard lock(storage);
    if (!removePrivate(nextProfile) || !removePrivate(priorProfile) ||
        !removePrivate(saveRoot/".retired-BLJS10001GAME") ||
        (!missing(profile) && !retire(profile))) return false;
    progressDeleted=true;
    return true;
}
inline bool applyReset() {
    // Honor an already confirmed reset from an older build once.
    std::lock_guard lock(storage);
    if (!recoverProfile() || !removePrivate(nextProfile) ||
        !removePrivate(saveRoot/".retired-BLJS10001GAME")) return false;
    if (missing(resetMarker)) return true;
    if (!regular(resetMarker) || (!missing(profile) && !retire(profile))) return false;
    std::error_code ec;
    return fs::remove(resetMarker,ec) && !ec;
}
inline bool deleteRecording(const Recording& entry, bool ghost) {
    std::lock_guard lock(storage);
    const auto current=recordings(ghost);
    return std::find(current.begin(),current.end(),entry)!=current.end() && retire(entry.directory);
}
struct PendingRecording {
    bool ghost=false;
    fs::path final, staging;
    // 0 ready, 1 full, -1 I/O failure. Never target an existing slot,
    // including an incomplete one we cannot identify.
    int begin(bool isGhost) {
        ghost=isGhost;
        std::error_code ec;
        fs::create_directories(saveRoot,ec);
        if (ec || !gameDirectory(saveRoot)) return -1;
        for (unsigned i=0;i<100;++i) {
            auto name=slotName(ghost,i);
            final=saveRoot/name;
            if (!missing(final)) continue;
            auto next=saveRoot/(".pending-"+name);
            if (!missing(next)) {
                if (!flat(next)) return -1;
                fs::remove_all(next,ec);
                if (ec) return -1;
            }
            if (!fs::create_directory(next,ec)) return -1;
            staging=next;
            return 0;
        }
        return 1;
    }
    bool publish() {
        if (!flat(staging) || !validRecording(staging,ghost) || !missing(final)) return false;
        std::error_code ec;
        fs::rename(staging,final,ec);
        if (ec) return false;
        staging.clear();
        return true;
    }
    ~PendingRecording() {
        std::error_code ec;
        if (!staging.empty() && flat(staging)) fs::remove_all(staging,ec);
    }
};
}
