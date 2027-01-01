#pragma once
#include "GraphicsLayout.hpp"
#include "RecordingStore.hpp"

namespace rr7 {
struct SavePage {
    static constexpr const char* labels[]={"Save Data","Delete Data","Delete Replay Data","Delete Ghost Data"};
    static constexpr const char* tips[]={"Save your current game data.","Delete game progress. Replays and ghosts are kept.",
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
            reset=deleteProgress();
            status=reset ? "Data deleted. Relaunch to start fresh." : "Could not delete game data.";
            return;
        }
        bool ok=row<files.size() && deleteRecording(files[row],focus==3);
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
            else if (reset) status="Data deleted. Relaunch to start fresh.";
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
            else std::snprintf(prompt,sizeof(prompt),"Delete game data? Replays and ghosts will be kept.");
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
        else if (list && !ask && row<files.size() && !files[row].details.empty()) {
            char detail[132];
            std::snprintf(detail,sizeof(detail),"%s %02u    %s    %s",focus==3?"Ghost":"Replay",row+1,
                          files[row].label.c_str(),files[row].details.c_str());
            float scale=std::min(.68f,32.f/float(std::strlen(detail)));
            ui.text(170,top+int(count)*30+54,detail,scale,white);
        }
    }
};
}
