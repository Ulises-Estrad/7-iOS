#include "GraphicsLayout.hpp"
#include "Display.h"
#include "SavePage.hpp"
#include "PlayerName.hpp"
#include <atomic>
#include <mutex>
#include <chrono>
#include <string_view>
#include "ppu_recomp.h"

extern "C" uint32_t ppu_vm_size;
extern "C" uint8_t *vm_base;
extern "C" PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
extern "C" void SevenLog(const char*, ...);
namespace {
using namespace rr7;
#include "GraphicsGuest.inc"
std::mutex guard;
GraphicsPage page;
SavePage save;
bool showingSave, swallowBack;
constexpr unsigned nameHelp=6099002;
PlayerName editor;
bool callSavedCue,firstName,editingName,nameBack,waitRelease,editorCancel,lastCancel;
unsigned editorKind;
uint64_t editorEntered,nameBackAt;
std::atomic<uint64_t> nameCancelUntil;
std::atomic<unsigned> nameRevision{1};
std::mutex nameGuard;
char localName[17]="Player";
std::atomic<bool> requested_save_page{false};
thread_local unsigned optionsManager;
std::atomic<int> manualResult{0};
uint64_t saveDeadline;
constexpr unsigned saveHelp=6099200;
std::atomic<unsigned> dimensions{0}, applied{100};
unsigned lastButtons, revision, soundCount, sounds[8];
bool closing;
uint64_t lastSeen;
uint64_t millis() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
bool active(uint64_t now) {
    // A synchronous write can span several UI ticks. Retain the current
    // selection and drawing until its callback or the existing deadline.
    return lastSeen && (now-lastSeen<380 ||
        (showingSave && save.busy && !closing && now<=saveDeadline));
}
unsigned pack(rr7_graphics_config c) {
    return c.resolution | c.antialiasing<<8 | c.mipmaps<<9 | c.anisotropy<<10;
}
rr7_graphics_config unpack(unsigned bits) {
    rr7_graphics_config c{bits&255,bits>>10,(bits>>9)&1,(bits>>8)&1,1,100};
    for (const auto& f: fields)
        if (f.value && field_index(f,c.*f.value)==f.count) c.*f.value=defaults.*f.value;
    return c;
}
}
extern "C" void SevenPlayerName(char *out,unsigned capacity) {
    if (!capacity) return;
    std::lock_guard lock(nameGuard);
    std::snprintf(out,capacity,"%s",localName);
}
extern "C" void SevenLoadName(const char *value) {
    if (!value || !PlayerName::valid(value)) return;
    std::lock_guard lock(nameGuard);
    std::snprintf(localName,sizeof localName,"%s",value);
    ++nameRevision;
}
extern "C" int SevenStoreName(const char*);
extern "C" unsigned SevenOptionSound(unsigned label) {
    if (label==0 && millis()<=nameCancelUntil.exchange(0)) return 1;
    return label;
}
#include "ProfileText.inc"
#include "MenuHandoff.inc"
#include "ReplayPicker.inc"
#include "OfflineMenus.inc"
extern "C" void SevenOptionsManager(unsigned address) { optionsManager=address; }
extern "C" void SevenSaveResult(int result) { manualResult=result; }
#include "RecordingIO.inc"
extern "C" int SevenApplyReset() {
    if (!applyReset()) return 0;
    // Defaults live outside GAME. Recover interrupted writes first, then
    // forget the prior name if the player removed the profile files.
    if (missing(profile) || (gameDirectory(profile) && missing(profile/"GAME"))) {
        SevenStoreName("Player");
        SevenLoadName("Player");
    }
    return 1;
}
extern "C" void SevenLoadGraphics(unsigned value) { applied=pack(unpack(value)); }
extern "C" void SevenOutput(unsigned w,unsigned h) {
    if (w && h && w<=65535 && h<=65535) dimensions=w|(h<<16);
}
extern "C" RR7Display SevenDisplay() {
    unsigned p=dimensions.load(), c=applied.load();
    return {p&65535,p>>16,c&255,(c>>8)&1,c>>10,(c>>9)&1};
}
extern "C" unsigned SevenMenuPad(unsigned held) {
    std::lock_guard lock(guard);
    const auto now=millis();
    unsigned pressed=held & ~lastButtons;
    lastButtons=held;
    if (!(held&confirm)) crossConsumed=false;
    else if (now<replayDeadline) crossConsumed=true;
    if (crossConsumed) { held&=~confirm; pressed&=~confirm; }
    if (pressed&(confirm|cancel)) lastCancel=(pressed&cancel)!=0;
    if (waitRelease) {
        waitRelease=!!(held&(confirm|cancel));
        if (waitRelease) return 0;
    }
    if (editorKind && now-editorEntered<1200 && (pressed&cancel)) editorCancel=true;
    if (editorKind && (now-editorEntered>=1600 || (pressed&confirm))) {
        editorKind=0; editorCancel=false;
    }
    // A map or flag movie can ignore Cancel until its opening animation ends.
    if (editorKind && editorKind!=3 && editorCancel) return ((now-editorEntered)/35)%2 ? cancel : 0;
    if (replayPhase!=ReplayPhase::idle) {
        replayInput(pressed);
        return 0;
    }
    if (!active(now)) return held;
    if (editingName) {
        if (!closing && !firstName && !nameBack && (pressed&cancel)) { nameBack=true; nameBackAt=now; }
        // The guest card closes with OK. Retry only until its actual rClose action.
        if (nameBack || closing) return nameBack && ((now-nameBackAt)/35)%2==0 ? confirm : 0;
        pressed=editor.input(held,pressed,now)&(up|down|left|right|confirm);
        if (pressed) {
            bool saved=editor.edit(pressed,[](const char* value) {
                if (!SevenStoreName(value)) return false;
                SevenLoadName(value);
                return true;
            });
            if (saved && firstName) {
                firstName=editingName=false;
                lastSeen=0;
                waitRelease=true;
                callSavedCue=true;
            } else if (soundCount<8) sounds[soundCount++]=(pressed&confirm)?0:4;
            ++revision;
        }
        return 0;
    }
    if (showingSave) {
        if (!(held&cancel)) swallowBack=false;
        if (!closing && pressed) {
            bool wasReset=save.reset;
            closing=save.input(pressed);
            if (!wasReset && save.reset) {
                SevenStoreName("Player");
                SevenLoadName("Player");
                SevenLog("deleted game progress, ignoring profile autosaves until relaunch");
            }
            if (!closing) {
                if (pressed&cancel) swallowBack=true;
                if (soundCount<8) sounds[soundCount++]=(pressed&cancel)?1:(pressed&confirm)?0:4;
                ++revision;
            }
        }
        return swallowBack ? 0 : held&cancel;
    }
    if (pressed & cancel) closing=true;
    if (!closing && page.input(held,pressed,now,[](OptionSound s) {
        if (soundCount<8) sounds[soundCount++]=unsigned(s);
    },[] {
        const auto bits=pack(page.selected);
        SevenStoreGraphics(bits);
        applied=bits;
        return true;
    })) ++revision;
    return held & cancel;
}
extern "C" bool SevenGraphicsDraw(ppu_context* ctx) {
    const auto resource=vm_read32(uint32_t(ctx->gpr[3])+8);
    if (resource<0x40000000u || resource>0xbfffffe0u || uint64_t(resource)+32>ppu_vm_size) return false;
    auto header=vm_base+resource;
    if (memcmp(header,"SWG\0",4)) return false;
    static thread_local bool drewMain;
    if (!memcmp(header+8,"MainMenu",9)) drewMain=true;
    if (!memcmp(header+8,"CommonSideBar",14)) {
        bool visible=drewMain;
        drewMain=false;
        return !visible;
    }
    if (!memcmp(header+8,"CommonCourseSelect",19)) drewMain=false;
    auto matches=[&](unsigned i) {
        auto& asset=menu_assets[i];
        return !memcmp(header+8,asset.name,std::strlen(asset.name)+1) &&
            uint64_t(resource)+asset.bytecode_end<=ppu_vm_size &&
            vm_read32(resource+0x74)==asset.bytecode_begin && vm_read32(resource+0x7c)==asset.bytecode_end;
    };
    if (matches(16)) {
        std::unique_lock lock(guard);
        bool picker=replayPhase!=ReplayPhase::idle;
        if (picker && replayPhase!=ReplayPhase::leaving) lastSeen=millis();
        unsigned pending[8],count=soundCount;
        std::copy_n(sounds,count,pending);
        soundCount=0;
        lock.unlock();
        for (unsigned i=0;i<count;++i) call_guest(ctx,func_001AAF28,pending[i]);
        return picker;
    }
    const bool onboarding=matches(19);
    const bool card=matches(12);
    if (!card && !onboarding && !matches(graphics_menu)) return false;
    std::unique_lock lock(guard);
    if (onboarding && !firstName) {
        bool play=callSavedCue;
        callSavedCue=false;
        lock.unlock();
        if (play) call_guest(ctx,func_001AAF28,0);
        return false;
    }
    bool name=card || onboarding, savePage=!name && requested_save_page.load();
    auto now=millis();
    if (!active(now) || showingSave!=savePage || editingName!=name) {
        showingSave=savePage;
        editingName=name;
        nameBack=card && (lastCancel || editorCancel);
        nameBackAt=now;
        if (name) {
            editor={};
            SevenPlayerName(editor.draft_name,sizeof editor.draft_name);
        }
        swallowBack=false;
        save={};
        save.reset=progressDeleted;
        page={};
        page.selected=unpack(applied);
        page.fixed_window=true;
        closing=false;
        soundCount=0;
        ++revision;
    }
    lastSeen=now;
    const bool issue=showingSave && save.issue;
    if (issue) {
        keepSaveVisible();
        save.issue=false;
        manualResult=optionsManager ? 0 : -1;
        saveDeadline=now+10000;
    }
    if (showingSave && save.busy && (manualResult || now>saveDeadline)) {
        keepSaveVisible();
        save.busy=false;
        save.status=manualResult>0 ? "Game data saved." : "Save could not be verified.";
        ++revision;
    }
    unsigned pending[8],count=soundCount;
    std::copy_n(sounds,count,pending);
    soundCount=0;
    lock.unlock();
    for (unsigned i=0;i<count;++i) call_guest(ctx,func_001AAF28,pending[i]);
    if (issue && optionsManager) {
        ppu_context call=*ctx;
        call.gpr[4]=1200;
        call.gpr[5]=0;
        call_guest(&call,func_001BF42C,optionsManager);
    }
    // Hide the original card only while replacing it with the local editor.
    return name;
}
static constexpr unsigned helpBase=6099100;
extern "C" unsigned SevenGraphicsHelpKey(unsigned id) {
    if ((id>=14006011 && id<=14006016) || id==14009005 || id==14008033) {
        std::lock_guard lock(storage);
        if (unsigned outcome=recordingResult.current(id)) return recordingKey+outcome;
    }
    if (id>=6005014 && id<=6005016) {
        std::lock_guard lock(guard);
        if (id!=6005016) noReplay=false;
        else if (replayPhase!=ReplayPhase::idle) return avKey+(save.status ? 2 : 1);
        else if (noReplay) return avKey;
        return id;
    }
    if (id==nameHelp) {
        std::lock_guard lock(guard);
        return nameHelp+unsigned(editor.status!=nullptr);
    }
    if (id==6008001 && requested_save_page) return 6099050;
    if (id!=6008005) return id;
    std::lock_guard lock(guard);
    if (requested_save_page) return saveHelp+save.helpRow();
    return helpBase+(page.status ? (page.focused==reset_row ? 8 : 9) : page.focused);
}
extern "C" bool SevenGraphicsText(ppu_context* ctx) {
    if (lookup_player_name(ctx) || lookup_ufra_invitation(ctx)) return true;
    const unsigned id=SevenGraphicsHelpKey(ctx->gpr[4]);
    const bool saveTip=id>=saveHelp && id<saveHelp+7;
    const bool help=id>=helpBase && id<helpBase+10;
    const char *text=nullptr;
    bool scroll=help || saveTip;
    switch (id) {
        case avKey: text="No replay data found"; scroll=true; break;
        case avKey+1: text="Select a replay to play."; scroll=true; break;
        case avKey+2: text="Select another replay or press Cancel."; scroll=true; break;
        case 6001010: case 6099050: text="Save"; break;
        case 6001023: case 2001022: text="Save game data or delete progress, replays or ghosts."; scroll=true; break;
        case 6001006: case 6008001: text="Graphics"; break;
        case 6001015: text="Adjust rendering and display settings."; scroll=true; break;
        case 2001005: case 3000003: case 14008006: text="TIME ATTACK"; break;
        case 10001001: text="Time Attack Top Menu"; break;
        case 2001019: text="Race for your fastest time with a course and machine of your choice."; scroll=true; break;
        case 14008034: text="Return to the Top Menu."; scroll=true; break;
        case 10003003: text="Load Ghost"; break;
        case 10003007: text="Choose a saved ghost for this course and machine category."; scroll=true; break;
        case 6001009: case 7001: text="Player Profile"; break;
        case 6001018: text="Edit your player name and map location."; scroll=true; break;
        case 6011070: text="Edit Player Name"; break;
        case 6011100: text="Change your local player name."; scroll=true; break;
        case nameHelp: case nameHelp+1: text="Choose characters and select Save Name."; scroll=true; break;
        case 7001019: text="Save Data"; break;
        case 7001020: text="Delete Data"; break;
        case 8008009: text="Unlimited Nitrous is now selectable in Arcade and Time Attack! \n"
            "Select Unlimited Nitrous at the Pre-race Confirmation Screen to use Unlimited Nitrous. "
            "Experience the thrill of endless nitrous!"; break;
        default:
            if (id>recordingKey && id<recordingKey+std::size(recordingNotices))
                text=recordingNotices[id-recordingKey];
            else if ((id>=5002006 && id<=5002011) || (id>=5016001 && id<=5016004) ||
                (id>=6010018 && id<=6010035) || (id>=6010038 && id<=6010045) ||
                id==9001004 || id==10001003 || id==10001005 || id==10001006 ||
                id==10003002 || id==10003006) text="";
            else if (!help && !saveTip) return false;
    }
    if (saveTip) {
        unsigned row=id-saveHelp;
        text=row<4 ? SavePage::tips[row] : row==4 ? "Select a replay to delete." :
             row==5 ? "Select a ghost to delete." : "Choose YES to confirm or NO to go back.";
    }
    if (help) {
        GraphicsPage row;
        row.focused=id-helpBase;
        text=row.focused==8 ? "Defaults selected. Choose Apply to save." :
             row.focused==9 ? "Graphics settings applied." : row.help();
    }
    // Stable guest strings. No allocations per frame and no writes into the text bank.
    static std::mutex strings;
    static std::array<std::pair<std::string_view,uint32_t>,96> cache;
    std::lock_guard lock(strings);
    for (auto& [label,addr]: cache) {
        if (!addr) {
            addr=uint32_t(call_guest(ctx,func_003FF7B4,menu_text_bytes(text,scroll)));
            if (!addr) return false;
            write_game_text(addr,text,scroll);
            label=text;
        }
        if (label==text) {ctx->gpr[3]=addr; return true;}
    }
    return false;
}

extern "C" unsigned SevenGraphicsRevision(void) {
    std::lock_guard lock(guard);
    return active(millis()) && !closing ? revision : 0;
}
extern "C" void SevenGraphicsPixels(uint8_t* pixels,unsigned density) {
    GraphicsPage snapshot;
    {
        std::lock_guard lock(guard);
        if (editingName) {editor.draw({pixels,960*4*density,int(density)},firstName); return;}
        if (showingSave) {save.draw({pixels,960*4*density,int(density)});return;}
        snapshot=page;
    }
    const auto d=SevenDisplay();
    char size[32];
    std::snprintf(size,sizeof(size),"%u x %u",d.width,d.height);
    UiSurface ui{pixels,960*4*density,int(density)};
    draw_graphics_page(ui,0,{},false,snapshot,size);
    int y=graphics_baseline(snapshot.focused);
    ui.fill(160,y-9,5,5,0xffb9ffff);
}
