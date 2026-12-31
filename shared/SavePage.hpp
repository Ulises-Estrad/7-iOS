#pragma once
#include "GraphicsLayout.hpp"
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace rr7 {
namespace fs=std::filesystem;
inline const fs::path saveRoot="./gamedata/dev_hdd0/home/00000001/savedata";
struct Recording {
    fs::path directory;
    std::string label;
    fs::file_time_type time;
    uintmax_t bytes;
    bool operator==(const Recording&) const = default;
};

inline std::vector<Recording> recordings(bool ghost) {
    std::vector<Recording> result;
    const char* kind=ghost ? "GHOST" : "REPLAY";
    for (unsigned i=0;i<100;++i) {
        char name[40];
        std::snprintf(name,sizeof(name),"BLJS10001%s%02u",kind,i);
        auto dir=saveRoot/name;
        std::error_code ec;
        if (!fs::is_directory(fs::symlink_status(dir,ec)) ||
            !fs::is_regular_file(fs::symlink_status(dir/kind,ec))) continue;
        auto stamp=fs::last_write_time(dir/kind,ec);
        if (ec) continue;
        auto bytes=fs::file_size(dir/kind,ec);
        if (ec || !bytes) continue;
        std::string label=name;
        if (fs::is_regular_file(fs::symlink_status(dir/"PARAM.SFO",ec))) {
            std::ifstream in(dir/"PARAM.SFO");
            for (std::string line; std::getline(in,line);) {
                if (line.starts_with("DETAIL=") && line.size()>7) {
                    label=line.substr(7,48);
                    if (label.ends_with('\r')) label.pop_back();
                    break;
                }
            }
        }
        result.push_back({dir,label,stamp,bytes});
    }
    return result;
}

// Retire a single flat guest save atomically before removing its contents.
// Refuse unexpected nested directories and links.
inline bool retire(const fs::path& dir) {
    std::error_code ec;
    if (!fs::is_directory(fs::symlink_status(dir,ec))) return false;
    fs::directory_iterator it(dir,ec);
    for (; !ec && it!=fs::directory_iterator();it.increment(ec))
        if (!fs::is_regular_file(it->symlink_status(ec))) return false;
    auto retired=saveRoot/(".retired-"+dir.filename().string());
    if (ec || fs::exists(retired,ec) || ec) return false;
    fs::rename(dir,retired,ec);
    if (ec) return false;
    fs::remove_all(retired,ec);
    return !ec;
}
inline const auto resetMarker=saveRoot/".rr7-reset-progress";
inline bool applyReset() {
    std::error_code ec;
    if (!fs::is_regular_file(fs::symlink_status(resetMarker,ec))) return true;
    auto profile=saveRoot/"BLJS10001GAME";
    if (fs::exists(profile,ec) && !retire(profile)) return false;
    return !ec && fs::remove(resetMarker,ec);
}
struct SavePage {
    static constexpr const char* labels[]={"Save Data","Delete Data","Delete Replay Data","Delete Ghost Data"};
    static constexpr const char* tips[]={"Save your current game data.","Reset game progress on the next launch.",
        "Delete a saved replay.","Delete a saved ghost."};
    unsigned focus=0, row=0;
    bool list=false, ask=false, yes=false, issue=false, busy=false, reset=false;
    const char* status=nullptr;
    std::vector<Recording> files;
    unsigned helpRow() const {return ask ? 6 : list ? 4+(focus==3) : focus;}
    void reload() {
        files=recordings(focus==3);
        list=!files.empty();
        row=list ? std::min<unsigned>(row,files.size()-1) : 0;
        if (!list) status=focus==3 ? "No saved ghosts." : "No saved replays.";
    }
    void removeSelected() {
        if (!list) {
            std::error_code ec;
            fs::create_directories(saveRoot,ec);
            if (!ec && !fs::exists(resetMarker,ec) && !ec) {
                std::ofstream marker(resetMarker);
                marker<<"reset\n";
                marker.close();
                reset=marker.good();
            }
            status=reset ? "Progress will reset on the next launch." : "Unable to schedule reset.";
            return;
        }
        auto current=recordings(focus==3);
        bool ok=row<current.size() && current[row]==files[row] && retire(files[row].directory);
        reload();
        status=ok ? "Deleted." : "Could not delete. Check the selection.";
    }
    // true passes Back to the original Options transition.
    bool input(unsigned pressed) {
        if (busy || !pressed) return false;
        status=nullptr;
        if (pressed&cancel) {
            if (ask) ask=false;
            else if (list) list=false;
            else return true;
        } else if (ask) {
            if (pressed&(left|right)) yes=!yes;
            else if (pressed&confirm) {
                ask=false;
                if (yes) removeSelected();
            }
        } else if (pressed&(up|down)) {
            auto& selected=list ? row : focus;
            unsigned count=list ? unsigned(files.size()) : 4;
            selected=(selected+((pressed&up) ? count-1 : 1))%count;
        } else if (pressed&confirm) {
            if (list || focus==1) { ask=true; yes=false; }
            else if (focus>=2) {row=0;reload();}
            else if (reset) status="Progress reset is pending.";
            else {issue=busy=true; status="Saving...";}
        }
        return false;
    }
    void draw(const UiSurface& ui) const {
        constexpr unsigned white=0xffffffffu, gold=0xffffbf00u;
        unsigned count=ask ? 2 : list ? std::min<unsigned>(8,files.size()) : 4;
        unsigned start=list && row>=8 ? row-7 : 0;
        int top=ask ? 142 : 85;
        draw_options_frame(ui,top,top+int(count)*30+19);
        if (ask) {
            char prompt[108];
            if (list) std::snprintf(prompt,sizeof(prompt),"Delete %s %02u?",focus==3?"ghost":"replay",row+1);
            else std::snprintf(prompt,sizeof(prompt),"Reset game progress on next launch?");
            ui.text(155,119,prompt,.87f,white);
        }
        for (unsigned i=0;i<count;++i) {
            bool on=ask ? i==unsigned(!yes) : list ? start+i==row : i==focus;
            int y=top+32+int(i)*30;
            char item[96];
            if (!ask && list) std::snprintf(item,sizeof(item),"%02u   %s",start+i+1,files[start+i].label.c_str());
            auto title=ask ? (i?"NO":"YES") : list ? item : labels[i];
            ui.fill(161,y-8,on?5:3,on?5:3,on?0xffb9ffff:white);
            ui.text(180,y,title,list?.70f:(on?1.f:.80f),on?gold:white,.93f);
        }
        if (status) ui.text(160,top+int(count)*30+55,status,.78f,white);
    }
};
}
