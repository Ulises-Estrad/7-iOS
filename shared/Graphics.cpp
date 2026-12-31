#include "GraphicsLayout.hpp"
#include "Display.h"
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
std::atomic<unsigned> dimensions{0}, applied{100};
unsigned lastButtons, revision, soundCount, sounds[8];
bool closing;
uint64_t lastSeen;
uint64_t millis() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
bool active(uint64_t now) { return lastSeen && now-lastSeen < 380; }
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
    if (!active(now)) return held;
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
    if (memcmp(header,"SWG\0",4) || memcmp(header+8,"OptionRating",13)) return false;
    std::unique_lock lock(guard);
    auto now=millis();
    if (!active(now)) {
        page={};
        page.selected=unpack(applied);
        page.fixed_window=true;
        closing=false;
        soundCount=0;
        ++revision;
    }
    lastSeen=now;
    unsigned pending[8],count=soundCount;
    std::copy_n(sounds,count,pending);
    soundCount=0;
    lock.unlock();
    for (unsigned i=0;i<count;++i) call_guest(ctx,func_001AAF28,pending[i]);
    return true;
}
extern "C" bool SevenGraphicsText(ppu_context* ctx) {
    const unsigned id=ctx->gpr[4];
    if (id!=6001006 && id!=6001015 && id!=6008001 && id!=6008005) return false;
    const char *text="Graphics";
    if (id==6001015) text="Adjust rendering and display settings.";
    if (id==6008005) {
        std::lock_guard lock(guard);
        text=page.help();
    }
    // Stable guest strings. No allocations per frame and no writes into the text bank.
    static std::mutex strings;
    static std::array<std::pair<std::string_view,uint32_t>,16> cache;
    std::lock_guard lock(strings);
    for (auto& [label,addr]: cache) {
        if (!addr) {
            addr=uint32_t(call_guest(ctx,func_003FF7B4,menu_text_bytes(text,id==6001015||id==6008005)));
            if (!addr) return false;
            write_game_text(addr,text,id==6001015||id==6008005);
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
    {std::lock_guard lock(guard); snapshot=page;}
    const auto d=SevenDisplay();
    char size[32];
    std::snprintf(size,sizeof(size),"%u x %u",d.width,d.height);
    UiSurface ui{pixels,960*4*density,int(density)};
    draw_graphics_page(ui,0,{},false,snapshot,size);
    int y=graphics_baseline(snapshot.focused);
    ui.fill(160,y-9,5,5,0xffb9ffff);
}
