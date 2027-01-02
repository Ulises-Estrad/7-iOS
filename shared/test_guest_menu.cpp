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
uint32_t ppu_vm_size=movie+0x180000;
uint8_t* vm_base;
PPU_THREAD_LOCAL void (*g_trampoline_fn)(void*);
void SevenLog(const char*, ...) {}
void SevenStoreGraphics(unsigned value) { stored=value; }
int SevenStoreName(const char *value) { return PlayerName::valid(value); }
uint16_t vm_read16(uint64_t a) {uint16_t v; memcpy(&v,vm_base+a,2); return __builtin_bswap16(v);}
uint32_t vm_read32(uint64_t a) {uint32_t v; memcpy(&v,vm_base+a,4); return __builtin_bswap32(v);}
void vm_write16(uint64_t a,uint16_t v) {v=__builtin_bswap16(v); memcpy(vm_base+a,&v,2);}
void vm_write32(uint64_t a,uint32_t v) {v=__builtin_bswap32(v); memcpy(vm_base+a,&v,4);}
void vm_write64(uint64_t a,uint64_t v) {v=__builtin_bswap64(v); memcpy(vm_base+a,&v,8);}
}
void func_0013A6E4(ppu_context* c) {
    assert(!SevenGraphicsText(c)); // recursive lookup must go to the guest
    c->gpr[3]=0xd000;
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
#ifdef SEVEN_TEST_STORAGE
extern "C" int seven_test_payload(int,int,int,const void*,uint32_t,const char*);
extern "C" int seven_test_io(int kind,int read,int byte,int failure);
#endif
int main() {
#ifdef _WIN32
    vm_base=(uint8_t*)VirtualAlloc(nullptr,ppu_vm_size,MEM_RESERVE,PAGE_NOACCESS);
    assert(vm_base && VirtualAlloc(vm_base,0x10000,MEM_COMMIT,PAGE_READWRITE));
    assert(VirtualAlloc(vm_base+movie,ppu_vm_size-movie,MEM_COMMIT,PAGE_READWRITE));
#else
    vm_base=(uint8_t*)mmap(nullptr,ppu_vm_size,PROT_READ|PROT_WRITE,MAP_ANON|MAP_PRIVATE,-1,0);
    assert(vm_base!=MAP_FAILED);
#endif
    // The Cross that opens the replay must not be seen as its exit, even
    // when release and re-press land between two delayed GPU frames.
    assert(SevenMenuPad(confirm)==confirm);
    SevenWatchResult();
    assert(SevenMenuPad(confirm)==0 && SevenTransitionFrame(0,1)==2);
    SevenMenuPad(0);
    assert(SevenMenuPad(confirm|down)==down);
    for (int i=0;i<3;++i) assert(SevenTransitionFrame(1,0)==2);
    assert(!SevenTransitionFrame(1,0) && !SevenMenuPad(confirm));
    SevenMenuPad(0);
    assert(SevenMenuPad(confirm)==confirm);
    SevenMenuPad(0);
    SevenWatchResult();
    replayDeadline=millis()-1;
    assert(!SevenTransitionFrame(0,1) && SevenMenuPad(confirm)==confirm);
    SevenMenuPad(0);
    keepSaveVisible();
    for (int i=0;i<10;++i) assert(SevenTransitionFrame(0,1)==1);
    assert(!SevenTransitionFrame(0,1));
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
    auto movieNamed=[&](unsigned index) {
        ctx.gpr[3]=0x1000;
        memset(vm_base+movie,0,0x40000);
        memcpy(vm_base+movie,"SWG",3);
        auto& asset=menu_assets[index];
        strcpy((char*)vm_base+movie+8,asset.name);
        vm_write32(movie+0x74,asset.bytecode_begin);
        vm_write32(movie+0x7c,asset.bytecode_end);
    };
    auto push=[&](unsigned off,unsigned value) {
        ctx.gpr[9]=movie+off;
        ctx.gpr[3]=value;
        rr7_single_player_push(&ctx);
        ctx.gpr[3]=0x1000;
    };
    auto tap=[](unsigned key) { SevenMenuPad(key); SevenMenuPad(0); };
    // Time Attack rows and the six-row GP share a chain of short-circuit
    // tests. A target *after* the NOT loops back to test the same mode.
    movieNamed(result_menu);
    vm_write32(movie+0x54,0xa2c00);
    vm_write32(movie+0x58,0x80a);
    constexpr unsigned five=0x71ad8;
    vm_write32(movie+five,0x13);
    vm_write32(movie+five+4,0x32);
    vm_write32(movie+five+8,0x24);
    constexpr unsigned cases[]={0x71b30,0x71b68,0x71ba0,0x71bd8};
    for (auto at:cases) {
        vm_write32(movie+at,0x47);
        vm_write32(movie+at+4,0x32);
        vm_write32(movie+at+8,0x2c);
        vm_write32(movie+at+12,0x17);
    }
    for (int repeat=0;repeat<3;repeat++) {
        rr7_single_player_swg(&ctx);
        for (auto at:cases) {
            assert(vm_read32(movie+at)==0x47 && vm_read32(movie+at+4)==0x32);
            assert(vm_read32(movie+at+12)==0x17);
            assert(at+12+vm_read32(movie+at+8)==(at==cases[3] ? 0x71c10u : five));
        }
    }
    movieNamed(0); assert(!SevenGraphicsDraw(&ctx));
    movieNamed(6); assert(!SevenGraphicsDraw(&ctx)); assert(SevenGraphicsDraw(&ctx));
    movieNamed(0); assert(!SevenGraphicsDraw(&ctx));
    movieNamed(17); assert(!SevenGraphicsDraw(&ctx));
    movieNamed(6); assert(SevenGraphicsDraw(&ctx));
    SevenLoadName("Jan");
    SevenLoadName("                 ");
    assert(!strcmp(localName,"Jan") && !PlayerName::valid("~"));
    for(unsigned id : {6011070u,6011100u,6001018u,5002003u,8003001u,14008025u}) {
        ctx.gpr[4]=id;
        assert(SevenGraphicsText(&ctx));
        if (id==5002003) assert(vm_read16(ctx.gpr[3]+2)==menu_glyph('J'));
    }
    lastSeen=0;
    movieNamed(9); rr7_single_player_swg(&ctx);
    tap(confirm); push(0xd214,1);
    tap(cancel);
    movieNamed(12); vm_write32(movie+0x9974,6013001);
    rr7_single_player_swg(&ctx);
    assert(vm_read32(movie+0x9974)==nameHelp && SevenGraphicsDraw(&ctx));
    assert(nameBack && SevenMenuPad(0)==confirm);
    push(0x2194,1);
    assert(!nameBack && closing && SevenOptionSound(0)==1 && !SevenOptionSound(0));
    assert(!SevenGraphicsRevision());
    SevenMenuPad(0); lastSeen=0;tap(confirm);assert(SevenGraphicsDraw(&ctx));
    tap(confirm); // JanA
    tap(up); tap(right);
    assert(editor.focused==PlayerName::name_apply);
    std::vector<uint8_t> pixels(960*540*4);
    SevenGraphicsPixels(pixels.data(),1);
    assert(std::count_if(pixels.begin(),pixels.end(),[](auto b){return b!=0;})>12000);
    if (std::getenv("SEVEN_EXPORT_TEST_UI")) {
        std::ofstream out("name.raw",std::ios::binary);
        out.write((const char*)pixels.data(),pixels.size());
    }
    tap(confirm);
    assert(!strcmp(localName,"JanA"));
    ctx.gpr[4]=5002003;
    assert(SevenGraphicsText(&ctx) && vm_read16(ctx.gpr[3]+8)==menu_glyph('A'));
    ctx.gpr[4]=8009008;
    vm_write16(0xd002,0xff9c);
    assert(SevenGraphicsText(&ctx) && vm_read16(ctx.gpr[3]+2)==menu_glyph('J'));
    assert(vm_read16(ctx.gpr[3]+8)==menu_glyph('A') && vm_read16(ctx.gpr[3]+10)==0);
    const auto single=ctx.gpr[3];
    ctx.gpr[4]=8009005;
    vm_write16(0xd002,menu_glyph('D')); vm_write16(0xd004,0xff9c);
    vm_write16(0xd006,0xfffe); vm_write16(0xd008,0);
    assert(SevenGraphicsText(&ctx) && ctx.gpr[3]!=single);
    const auto finalGP=ctx.gpr[3];
    assert(vm_read16(finalGP+2)==menu_glyph('D') && vm_read16(finalGP+4)==menu_glyph('J'));
    assert(vm_read16(finalGP+12)==0xfffe && vm_read16(single+2)==menu_glyph('J'));
    SevenLoadName("Ulises");
    assert(SevenGraphicsText(&ctx) && ctx.gpr[3]==finalGP);
    assert(vm_read16(finalGP+4)==menu_glyph('U') && vm_read16(finalGP+16)==0xfffe);
    ctx.gpr[4]=8009004;
    assert(!lookup_ufra_invitation(&ctx)); // event argument, not a driver name
    SevenLoadName("JanA");
    lastSeen=0;
    movieNamed(19); vm_write32(movie+0xf5e8,1);
    rr7_single_player_swg(&ctx);
    assert(vm_read32(movie+0xf5e8)==7); push(0xf5e8,7);
    assert(firstName && SevenGraphicsDraw(&ctx)); tap(cancel);
    assert(!nameBack); tap(up); tap(right); tap(confirm);
    assert(!firstName && !SevenGraphicsDraw(&ctx) && !SevenGraphicsRevision());
#ifdef SEVEN_TEST_STORAGE
#include "../ios/test_storage.inc"
#endif
    puts("PASS: sidebar visibility, early Circle, name persistence, invitation glyphs and first-run handoff");
    puts("PASS: manual save dispatch, results and cancellation");
    puts("PASS: guest page, help keys, sound, held Confirm, Apply, persistence and Back");
}
