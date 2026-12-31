// Run against the generated title ABI, without a GPU, save or retail data.
#include "Graphics.cpp"
#include <cassert>
#include <vector>
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#endif
constexpr uint32_t movie=0x40000000u;
static unsigned stored, sound, nextText=0x2000;
extern "C" {
uint32_t ppu_vm_size=movie+0x40000;
uint8_t* vm_base;
PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
void SevenStoreGraphics(unsigned value) { stored=value; }
uint32_t vm_read32(uint64_t a) {uint32_t v; memcpy(&v,vm_base+a,4); return __builtin_bswap32(v);}
void vm_write16(uint64_t a,uint16_t v) {v=__builtin_bswap16(v); memcpy(vm_base+a,&v,2);}
void vm_write32(uint64_t a,uint32_t v) {v=__builtin_bswap32(v); memcpy(vm_base+a,&v,4);}
void vm_write64(uint64_t a,uint64_t v) {v=__builtin_bswap64(v); memcpy(vm_base+a,&v,8);}
}
void func_003FF7B4(ppu_context* c) {
    auto length=c->gpr[3];
    c->gpr[3]=nextText;
    nextText+=length;
}
static bool dispatched;
void func_001BF42C(ppu_context* c) {
    assert(c->gpr[3]==0x9200 && c->gpr[4]==1200 && !c->gpr[5]);
    dispatched=true;
    SevenSaveResult(1);
}
void func_001AAF28(ppu_context* c) {sound=c->gpr[3];}
int main() {
#ifdef _WIN32
    vm_base=(uint8_t*)VirtualAlloc(nullptr,ppu_vm_size,MEM_RESERVE,PAGE_NOACCESS);
    assert(vm_base && VirtualAlloc(vm_base,0x10000,MEM_COMMIT,PAGE_READWRITE));
    assert(VirtualAlloc(vm_base+movie,0x40000,MEM_COMMIT,PAGE_READWRITE));
#else
    vm_base=(uint8_t*)mmap(nullptr,ppu_vm_size,PROT_READ|PROT_WRITE,MAP_ANON|MAP_PRIVATE,-1,0);
    assert(vm_base!=MAP_FAILED);
#endif
    ppu_context ctx{};
    ctx.gpr[1]=0x1800;
    ctx.gpr[3]=0x1000;
    vm_write32(0x1008,movie);
    memcpy(vm_base+movie,"SWG\0\0\0\0\0OptionRating",21);
    vm_write32(movie+0x74,0x190);
    vm_write32(movie+0x7c,0x17f78);
    vm_write32(movie+0x54,0x18000);
    vm_write32(movie+0x8ec8,6002033);
    vm_write32(movie+0x8ed0,6008006);
    rr7_single_player_swg(&ctx);
    assert(vm_read32(movie+0x8ec8)==6008005 && vm_read32(movie+0x8ed0)==6008005);
    assert(vm_read32(movie+0x18000+0x765*64+52)==0xc4fa0000);
    SevenLoadGraphics(0);
    SevenOutput(2556,1179);
    assert(SevenMenuPad(confirm)==confirm);
    SevenGraphicsDraw(&ctx);
    assert(SevenGraphicsRevision() && SevenMenuPad(confirm)==0);
    SevenMenuPad(0); SevenMenuPad(left); SevenMenuPad(0);
    assert(SevenDisplay().scale==100);
    SevenGraphicsDraw(&ctx);
    assert(sound==8);
    auto key=SevenGraphicsHelpKey(6008005);
    SevenMenuPad(up); SevenMenuPad(0);
    assert(SevenGraphicsHelpKey(6008005)!=key);
    SevenMenuPad(confirm); SevenMenuPad(0);
    auto d=SevenDisplay();
    assert(stored==99 && d.width==2556 && d.height==1179 && d.scale==99);
    ctx.gpr[4]=6001006;
    assert(SevenGraphicsText(&ctx));
    assert(vm_read32(ctx.gpr[3])==8); // Latin font selector, G
    assert(SevenMenuPad(cancel)==cancel && !SevenGraphicsRevision());
    SevenLoadGraphics(stored); assert(SevenDisplay().scale==99);
    ctx.gpr[3]=0x1000;
    requested_save_page=true;
    SevenOptionsManager(0x9200);
    SevenGraphicsDraw(&ctx);
    assert(SevenGraphicsHelpKey(6008001)==6099050);
    SevenMenuPad(0);SevenMenuPad(confirm);
    SevenGraphicsDraw(&ctx);
    assert(dispatched && save.busy);
    SevenGraphicsDraw(&ctx);
    assert(!save.busy && std::string_view(save.status)=="Game data saved.");
    SevenMenuPad(0);SevenMenuPad(down);SevenMenuPad(0);SevenMenuPad(confirm);
    assert(save.ask && !save.yes);
    assert(!SevenMenuPad(cancel) && !save.ask && !SevenMenuPad(cancel));
    SevenMenuPad(0);assert(SevenMenuPad(cancel)==cancel);
    puts("PASS: manual save dispatch, results and cancellation");
    puts("PASS: guest page, help keys, sound, held Confirm, Apply, persistence and Back");
}
