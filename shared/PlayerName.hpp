#pragma once
#include "GraphicsLayout.hpp"
#include <string_view>
namespace rr7 {
// Same five rows of keys and 16-character limit as the Windows editor.
struct PlayerName {
    static constexpr char name_keys[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789 _-";
    static constexpr unsigned name_erase=sizeof(name_keys)-1, name_apply=name_erase+1;
    unsigned focused=0,keyboard_column=0,direction=0;
    uint64_t repeat=0;
    char draft_name[17]{};
    const char *status=nullptr;
    static bool valid(std::string_view text) {
        return text.size()<=16 && text.find_first_not_of(' ')!=text.npos &&
               text.find_first_not_of(name_keys)==text.npos;
    }
    unsigned input(unsigned held,unsigned pressed,uint64_t now) {
        const unsigned dir=held&(left|right|up|down);
        if (dir!=direction) { direction=dir; repeat=now+350; }
        else if (dir && !(dir&(dir-1)) && now>=repeat) { repeat=now+100; pressed|=dir; }
        return pressed;
    }
    template<class Save>
    bool edit(unsigned pressed,Save save) {
        constexpr unsigned columns = 13;
        if (pressed & (left|right)) {
            if (focused >= name_erase) {
                focused = focused==name_erase ? name_apply : name_erase;
                keyboard_column = focused==name_erase ? 0 : columns-1;
            } else {
                const unsigned step = pressed & left ? columns-1 : 1;
                keyboard_column = (focused%columns + step)%columns;
                focused = focused/columns*columns + keyboard_column;
            }
        }
        if (pressed & (up|down)) {
            const bool backwards = (pressed & up)!=0;
            if (focused >= name_erase) focused = (backwards ? name_erase-columns : 0) + keyboard_column;
            else {
                keyboard_column = focused%columns;
                if ((backwards && focused < columns) || (!backwards && focused >= name_erase-columns))
                    focused = keyboard_column < columns/2 ? name_erase : name_apply;
                else focused = backwards ? focused-columns : focused+columns;
            }
        }
        if (!(pressed & confirm)) return false;
        const auto length = std::strlen(draft_name);
        if (focused == name_apply) {
            if (std::strspn(draft_name, " ") == length) {
                status = "Enter a player name first.";
                return false;
            }
            if (!save(draft_name)) { status="Could not save the player name."; return false; }
            status="Player name saved.";
            return true;
        } else if (focused==name_erase) {
            if (length) draft_name[length-1]=0;
            status=nullptr;
        } else if (length<sizeof(draft_name)-1) {
            draft_name[length]=name_keys[focused];
            draft_name[length+1]=0;
            status=nullptr;
        } else status="Names can have up to 16 characters.";
        return false;
    }
    void draw(const UiSurface& ui,bool first) const {
        constexpr uint32_t white=0xffffffffu, gold=0xffffbf00u;
        ui.text(145,69,first ? "Choose Your Player Name" : "Edit Player Name",.74f,white,.97f);
        draw_options_frame(ui,85,380);
        ui.text(179,120,draft_name[0] ? draft_name : "Enter a name",1.03f,gold);
        draw_options_rule(ui,137);
        for (unsigned i=0;i<name_erase;++i) {
            const int x=181+int(i%13)*36, y=168+int(i/13)*33;
            const char key[]={name_keys[i],0};
            bool current=focused==i;
            auto color=current ? gold : white;
            if (key[0]==' ') ui.text(x,y,"SP",current?.78f:.62f,color);
            else if (key[0]=='_') ui.fill(x,y-2,12,2,color);
            else ui.text(x,y,key,current?.94f:.74f,color,current?.89f:.97f);
        }
        draw_options_rule(ui,322);
        for (unsigned i=0;i<2;++i) {
            bool current=focused==name_erase+i;
            int x=i ? 418 : 179;
            ui.fill(x-18,341,current?5:3,current?5:3,current?0xffb9ffff:white);
            ui.text(x,349,i ? "Save Name" : "Backspace",current?1.f:.74f,current?gold:white,current?.89f:.97f);
        }
        if (status) ui.text(160,400,status,.69f,white);
    }
};
}
