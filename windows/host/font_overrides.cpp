/* RR7 cellFont/cellFontFT native backend.
 * ABI/structures/errors: RPCS3 db7d845e09020d37ed53d2043d9e438c806e8ea4,
 * Emu/Cell/Modules/cellFont.{h,cpp}, cellFontFT.{h,cpp}.
 * Uses the same stb_truetype implementation already compiled by the toolkit.
 * We cannot wrap its cellFont helpers: their font/renderer layouts differ.
 * No host pointers are stored in guest structures. Missing font files and
 * unsupported surface formats return actual errors, never empty-glyph success.
 */
#include "ppu_recomp.h"
#include "../toolkit/ps3recomp/libs/font/stb_truetype.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <vector>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include <ps3emu/vm_mutation.h>

extern "C" {
extern uint8_t* vm_base;
extern uint32_t ppu_hle_inject_base;
uint32_t vm_read32(uint64_t);
void vm_write32(uint64_t, uint32_t);
void ps3_hle_register_ctx(uint32_t, const char*, void (*)(ppu_context*));
}

namespace {
enum : uint32_t {
    OK=0, INVALID=0x80540002u, UNINITIALIZED=0x80540003u,
    ALREADY_INITIALIZED=0x80540006u, ALLOCATION_FAILED=0x80540007u,
    UNSUPPORTED_FONTSET=0x80540008u, OPEN_FAILED=0x80540009u,
    FONT_OPEN_FAILED=0x8054000bu, ALREADY_OPENED=0x8054000fu,
    UNSUPPORTED_CODE=0x80540011u, RENDERER_BOUND=0x80540020u,
    RENDERER_UNBOUND=0x80540021u, RENDERER_INVALID=0x80540022u,
    UNSUPPORTED_SURFACE=0x80540040u,
};
constexpr uint64_t guest_limit=UINT64_C(0x100000000);
bool valid(uint32_t ea,uint64_t n) { return ea && n<=guest_limit-ea; }
uint32_t arg(const ppu_context* c,unsigned n) { return static_cast<uint32_t>(c->gpr[n]); }
void ret(ppu_context* c,uint32_t r) { c->gpr[3]=uint64_t(int64_t(int32_t(r))); }
void writef(uint32_t ea,float f) { uint32_t bits;std::memcpy(&bits,&f,4);vm_write32(ea,bits); }

struct Face { std::vector<unsigned char> bytes; stbtt_fontinfo info{}; };
struct Font {
    uint32_t library=0, renderer=0, unique_id=0, data_ea=0;
    float scale_x=1,scale_y=1;
    std::vector<std::shared_ptr<Face>> faces;
};
struct Renderer {uint32_t library;};
std::mutex state_mutex;
bool initialized=false;
std::map<uint32_t,bool> libraries;
std::map<uint32_t,Font> fonts;
std::map<uint32_t,Renderer> renderers;
uint32_t next_library=0;

uint32_t font_status(uint32_t ea,Font*& out) {
    if (!initialized) return UNINITIALIZED;
    auto i=fonts.find(ea); if (i==fonts.end()) return INVALID;
    out=&i->second; return OK;
}
bool library_valid(uint32_t ea) { return initialized && libraries.count(ea); }

/* Validate sfnt/TTC table boundaries before stb reads a caller-supplied file. */
uint32_t readbe(const unsigned char* p) {return uint32_t(p[0])<<24|uint32_t(p[1])<<16|uint32_t(p[2])<<8|p[3];}
std::shared_ptr<Face> load_face(std::vector<unsigned char> data,uint32_t sub) {
    if (data.size()<12 || sub>0x7fffffffu) return {};
    uint32_t off=0;
    if (readbe(data.data())==0x74746366u) {
        const uint32_t count=readbe(data.data()+8);
        if (sub>=count || 12ull+4ull*count>data.size()) return {};
        off=readbe(data.data()+12+4*sub);
    } else if (sub) return {};
    if (uint64_t(off)+12>data.size()) return {};
    const auto* p=data.data()+off;
    const uint32_t tag=readbe(p);
    if (tag!=0x00010000u && tag!=0x4f54544fu && tag!=0x74727565u) return {};
    const uint32_t count=uint32_t(p[4])<<8|p[5];
    if (uint64_t(off)+12ull+16ull*count>data.size()) return {};
    for (uint32_t i=0;i<count;++i) {
        const auto* t=p+12+16*i;
        if (uint64_t(readbe(t+8))+readbe(t+12)>data.size()) return {};
    }
    auto face=std::make_shared<Face>();face->bytes=std::move(data);
    if (!stbtt_InitFont(&face->info,face->bytes.data(),int(off))) return {};
    return face;
}

std::shared_ptr<Face> read_font_file(const std::string& filename) {
    /* The variable may name either a firmware root or the font directory.
     * Defaults only inspect this task's extracted firmware locations.
     */
    std::vector<std::filesystem::path> roots;
    if (const char* p=std::getenv("RR7_FONT_DIR")) roots.emplace_back(p);
    if (const char* p=std::getenv("PS3_FIRMWARE_DIR")) {
        roots.emplace_back(std::filesystem::path(p)/"dev_flash/data/font");
        roots.emplace_back(std::filesystem::path(p)/"data/font");
    }
    roots.emplace_back("work/game/dev_flash/data/font");
    roots.emplace_back("../game/dev_flash/data/font");
    roots.emplace_back("../../game/dev_flash/data/font");
    roots.emplace_back("work/firmware/dev_flash/data/font");
    roots.emplace_back("../firmware/dev_flash/data/font");
    roots.emplace_back("../../firmware/dev_flash/data/font");
    for (const auto& root:roots) {
        const auto path=root/filename;
        std::ifstream f(path,std::ios::binary|std::ios::ate);if(!f)continue;
        auto size=f.tellg();if(size<12 || size>64*1024*1024)continue;
        std::vector<unsigned char> data(static_cast<size_t>(size));f.seekg(0);
        if(!f.read(reinterpret_cast<char*>(data.data()),size))continue;
        auto face=load_face(std::move(data),0);
        if(face) {std::fprintf(stderr,"[RR7-font] loaded %s\n",path.string().c_str());return face;}
    }
    std::fprintf(stderr,"[RR7-font] missing or invalid PS3 font %s; set RR7_FONT_DIR to extracted PS3 font directory\n",filename.c_str());
    return {};
}

std::vector<std::string> fontset_files(uint32_t type) {
    switch(type) {
    case 0x00:return {"SCE-PS3-RD-R-LATIN.TTF"};case 0x01:return {"SCE-PS3-RD-L-LATIN.TTF"};
    case 0x02:return {"SCE-PS3-RD-B-LATIN.TTF"};case 0x18:return {"SCE-PS3-RD-R-LATIN2.TTF"};
    case 0x19:return {"SCE-PS3-RD-L-LATIN2.TTF"};case 0x1a:return {"SCE-PS3-RD-B-LATIN2.TTF"};
    case 0x20:return {"SCE-PS3-MT-R-LATIN.TTF"};case 0x08:return {"SCE-PS3-NR-R-JPN.TTF"};
    case 0x09:return {"SCE-PS3-NR-L-JPN.TTF"};case 0x0a:return {"SCE-PS3-NR-B-JPN.TTF"};
    case 0x0c:return {"SCE-PS3-YG-R-KOR.TTF"};case 0x40:return {"SCE-PS3-SR-R-LATIN.TTF"};
    case 0x41:return {"SCE-PS3-SR-R-LATIN2.TTF"};case 0x43:return {"SCE-PS3-VR-R-LATIN.TTF"};
    case 0x44:return {"SCE-PS3-VR-R-LATIN2.TTF"};case 0x48:return {"SCE-PS3-SR-R-JPN.TTF"};
    case 0x100:return {"SCE-PS3-NR-R-JPN.TTF"};
    /* RR7's observed 0x101 request is the NewRodin Gothic Latin set.
     * Resolve actual PS3 Latin and Japanese faces; choose by glyph coverage.
     * RPCS3's composite-font branch currently substitutes only Rodin Latin.
     */
    case 0x101:case 0x104:return {"SCE-PS3-RD-R-LATIN.TTF","SCE-PS3-NR-R-JPN.TTF"};
    case 0x204:return {"SCE-PS3-RD-R-LATIN2.TTF","SCE-PS3-NR-R-JPN.TTF"};
    default:return {};
    }
}
void store_font(uint32_t ea,const Font& f,uint32_t origin) {
    writef(ea,f.scale_x);writef(ea+4,f.scale_y);writef(ea+8,0);
    vm_write32(ea+12,f.renderer);vm_write32(ea+16,f.data_ea);vm_write32(ea+20,origin);
}
uint32_t publish_font(uint32_t ea,Font font,uint32_t origin) {
    if(!valid(ea,24))return INVALID;
    if(fonts.count(ea))return ALREADY_OPENED;
    fonts.emplace(ea,std::move(font));store_font(ea,fonts.at(ea),origin);return OK;
}

void initialize(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);uint32_t config=arg(c,4);
    if(initialized){ret(c,ALREADY_INITIALIZED);return;}
    if(!valid(config,20)||vm_read32(config+4)<24){ret(c,INVALID);return;}
    initialized=true;std::fprintf(stderr,"[RR7-font] Initialize revision=0x%llX config=0x%08X\n",
        static_cast<unsigned long long>(c->gpr[3]),config);ret(c,OK);
}
void initialize_ft(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);uint32_t config=arg(c,4),out=arg(c,5);
    if(!valid(out,4)){ret(c,INVALID);return;}vm_write32(out,0);
    if(!initialized){ret(c,UNINITIALIZED);return;}
    if(!valid(config,24)){ret(c,INVALID);return;}
    if(next_library>=128){ret(c,ALLOCATION_FAILED);return;}
    const uint32_t base=ppu_hle_inject_base+0x60000u;
#ifdef _WIN32
    if(!ps3_vm_virtual_alloc(vm_base+(base&~0xfffu),0x1000,MEM_COMMIT,PAGE_READWRITE)){ret(c,ALLOCATION_FAILED);return;}
#else
    if(mprotect(vm_base+(base&~0xfffu),0x1000,PROT_READ|PROT_WRITE)){ret(c,ALLOCATION_FAILED);return;}
#endif
    uint32_t lib=base+32u*next_library++;
    std::memset(vm_base+lib,0,32);vm_write32(lib,0);vm_write32(lib+4,0x43);
    libraries.emplace(lib,true);vm_write32(out,lib);ret(c,OK);
}
void end_library(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);uint32_t lib=arg(c,3);
    if(!library_valid(lib)){ret(c,initialized?INVALID:UNINITIALIZED);return;}
    for(const auto& f:fonts)if(f.second.library==lib){ret(c,ALREADY_OPENED);return;}
    for(const auto& r:renderers)if(r.second.library==lib){ret(c,RENDERER_INVALID);return;}
    libraries.erase(lib);std::memset(vm_base+lib,0,32);ret(c,OK);
}
void end(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);
    if(!initialized){ret(c,UNINITIALIZED);return;}
    fonts.clear();renderers.clear();libraries.clear();initialized=false;next_library=0;ret(c,OK);
}
void open_memory(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);
    uint32_t lib=arg(c,3),data=arg(c,4),size=arg(c,5),sub=arg(c,6),id=arg(c,7),out=arg(c,8);
    if(!library_valid(lib)){ret(c,initialized?INVALID:UNINITIALIZED);return;}
    if(!valid(data,size)||!size||size>64*1024*1024||!valid(out,24)||int32_t(id)<0){ret(c,INVALID);return;}
    std::vector<unsigned char> bytes(vm_base+data,vm_base+data+size);
    auto face=load_face(std::move(bytes),sub);if(!face){ret(c,FONT_OPEN_FAILED);return;}
    Font font;font.library=lib;font.unique_id=id;font.data_ea=data;font.faces.push_back(std::move(face));
    std::fprintf(stderr,"[RR7-font] OpenFontMemory data=0x%08X size=%u sub=%u out=0x%08X\n",data,size,sub,out);
    ret(c,publish_font(out,std::move(font),3));
}
void open_fontset(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);uint32_t lib=arg(c,3),type_ea=arg(c,4),out=arg(c,5);
    if(!library_valid(lib)){ret(c,initialized?INVALID:UNINITIALIZED);return;}
    if(!valid(type_ea,8)||!valid(out,24)){ret(c,INVALID);return;}
    uint32_t type=vm_read32(type_ea),map=vm_read32(type_ea+4);
    std::fprintf(stderr,"[RR7-font] OpenFontset type=0x%X map=%u out=0x%08X\n",type,map,out);
    if(map!=1){ret(c,INVALID);return;}
    auto files=fontset_files(type);if(files.empty()){ret(c,UNSUPPORTED_FONTSET);return;}
    Font font;font.library=lib;
    for(const auto& file:files){auto face=read_font_file(file);if(!face){ret(c,OPEN_FAILED);return;}font.faces.push_back(std::move(face));}
    ret(c,publish_font(out,std::move(font),0));
}
void close_font(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);uint32_t ea=arg(c,3);
    if(!initialized){ret(c,UNINITIALIZED);return;}
    if(!fonts.erase(ea)){ret(c,INVALID);return;}std::memset(vm_base+ea,0,24);ret(c,OK);
}
void create_renderer(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);uint32_t lib=arg(c,3),config=arg(c,4),ea=arg(c,5);
    if(!library_valid(lib)){ret(c,initialized?INVALID:UNINITIALIZED);return;}
    if(!valid(config,20)||!valid(ea,256)||renderers.count(ea)){ret(c,INVALID);return;}
    std::memset(vm_base+ea,0,256);vm_write32(ea+0x40,lib);
    renderers.emplace(ea,Renderer{lib});ret(c,OK);
}
void destroy_renderer(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);uint32_t ea=arg(c,3);
    if(!initialized){ret(c,UNINITIALIZED);return;}
    if(!renderers.count(ea)){ret(c,RENDERER_INVALID);return;}
    for(auto& f:fonts)if(f.second.renderer==ea){f.second.renderer=0;vm_write32(f.first+12,0);}
    renderers.erase(ea);std::memset(vm_base+ea,0,256);ret(c,OK);
}
void bind_renderer(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);Font* f;auto e=font_status(arg(c,3),f);if(e){ret(c,e);return;}
    uint32_t r=arg(c,4);auto i=renderers.find(r);
    if(i==renderers.end()||i->second.library!=f->library){ret(c,RENDERER_INVALID);return;}
    if(f->renderer){ret(c,RENDERER_BOUND);return;}f->renderer=r;vm_write32(arg(c,3)+12,r);ret(c,OK);
}
void unbind_renderer(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);Font* f;auto e=font_status(arg(c,3),f);if(e){ret(c,e);return;}
    if(!f->renderer){ret(c,RENDERER_UNBOUND);return;}f->renderer=0;vm_write32(arg(c,3)+12,0);ret(c,OK);
}
void scale_pixel(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);Font* f;auto e=font_status(arg(c,3),f);if(e){ret(c,e);return;}
    float x=float(c->fpr[1]),y=float(c->fpr[2]);
    if(!std::isfinite(x)||!std::isfinite(y)||x<=0||y<=0||x>4096||y>4096){ret(c,INVALID);return;}
    f->scale_x=x;f->scale_y=y;writef(arg(c,3),x);writef(arg(c,3)+4,y);ret(c,OK);
}
std::shared_ptr<Face> glyph_face(const Font& f,uint32_t code,uint32_t* index=nullptr) {
    if(code>0x10ffffu || (code>=0xd800&&code<=0xdfff))return {};
    for(uint32_t i=0;i<f.faces.size();++i)if(stbtt_FindGlyphIndex(&f.faces[i]->info,int(code))){if(index)*index=i;return f.faces[i];}
    return {};
}
void glyph_metrics(const Font& f,const Face& face,uint32_t code,uint32_t out) {
    float sy=stbtt_ScaleForPixelHeight(&face.info,f.scale_y),sx=sy*f.scale_x/f.scale_y;
    int x0=0,y0=0,x1=0,y1=0,advance=0,bearing=0;
    stbtt_GetCodepointBox(&face.info,int(code),&x0,&y0,&x1,&y1);
    stbtt_GetCodepointHMetrics(&face.info,int(code),&advance,&bearing);
    /* Horizontal glyph metrics. The imported APIs do not request vertical
     * layout; the reserved vertical fields follow RPCS3's zero convention.
     */
    const float values[8]={float(x1-x0)*sx,float(y1-y0)*sy,float(bearing)*sx,float(y1)*sy,float(advance)*sx,0,0,0};
    for(unsigned i=0;i<8;++i)writef(out+4*i,values[i]);
}
void metrics(ppu_context* c,bool rendering) {
    std::lock_guard<std::mutex> lock(state_mutex);Font* f;auto e=font_status(arg(c,3),f);if(e){ret(c,e);return;}
    if(rendering&&!f->renderer){ret(c,RENDERER_UNBOUND);return;}
    uint32_t out=arg(c,5),code=arg(c,4);if(!valid(out,32)){ret(c,INVALID);return;}
    auto face=glyph_face(*f,code);if(!face){ret(c,UNSUPPORTED_CODE);return;}
    glyph_metrics(*f,*face,code,out);ret(c,OK);
}
void char_metrics(ppu_context* c){metrics(c,false);}
void render_metrics(ppu_context* c){metrics(c,true);}
void horizontal_layout(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);Font* f;auto e=font_status(arg(c,3),f);if(e){ret(c,e);return;}
    uint32_t out=arg(c,4);if(!valid(out,12)){ret(c,INVALID);return;}
    const auto& face=*f->faces.front();int ascent,descent,gap;stbtt_GetFontVMetrics(&face.info,&ascent,&descent,&gap);
    float sy=stbtt_ScaleForPixelHeight(&face.info,f->scale_y);
    writef(out,float(ascent)*sy);writef(out+4,float(ascent-descent+gap)*sy);writef(out+8,float(gap)*sy);ret(c,OK);
}
void font_id_code(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);Font* f;auto e=font_status(arg(c,3),f);if(e){ret(c,e);return;}
    uint32_t code=arg(c,4),index=0,out_id=arg(c,5),out_code=arg(c,6);
    if((out_id&&!valid(out_id,4))||(out_code&&!valid(out_code,4))){ret(c,INVALID);return;}
    if(!glyph_face(*f,code,&index)){ret(c,UNSUPPORTED_CODE);return;}
    if(out_id)vm_write32(out_id,f->unique_id+index);
    if(out_code)vm_write32(out_code,code);ret(c,OK);
}
void surface_init(ppu_context* c) {
    uint32_t ea=arg(c,3);if(!valid(ea,36))return;
    const uint32_t w=uint32_t(std::max(0,int32_t(arg(c,7)))),h=uint32_t(std::max(0,int32_t(arg(c,8))));
    vm_write32(ea,arg(c,4));vm_write32(ea+4,arg(c,5));vm_write32(ea+8,arg(c,6));
    vm_write32(ea+12,w);vm_write32(ea+16,h);vm_write32(ea+20,0);vm_write32(ea+24,0);vm_write32(ea+28,w);vm_write32(ea+32,h);
    /* void return: preserve incoming r3 */
}
void surface_scissor(ppu_context* c) {
    uint32_t ea=arg(c,3);if(!valid(ea,36))return;
    int64_t x=int32_t(arg(c,4)),y=int32_t(arg(c,5)),w=vm_read32(ea+12),h=vm_read32(ea+16);
    auto clamp=[](int64_t v,int64_t limit){return uint32_t(std::clamp(v,int64_t(0),limit));};
    uint32_t x0=clamp(x,w),y0=clamp(y,h),x1=clamp(x+arg(c,6),w),y1=clamp(y+arg(c,7),h);
    vm_write32(ea+20,x0);vm_write32(ea+24,y0);vm_write32(ea+28,std::max(x0,x1));vm_write32(ea+32,std::max(y0,y1));
}
void render_glyph(ppu_context* c) {
    std::lock_guard<std::mutex> lock(state_mutex);Font* f;auto e=font_status(arg(c,3),f);if(e){ret(c,e);return;}
    if(!f->renderer){ret(c,RENDERER_UNBOUND);return;}
    uint32_t code=arg(c,4),surface=arg(c,5),out_metrics=arg(c,8),out_trans=arg(c,9);
    float x=float(c->fpr[1]),y=float(c->fpr[2]);
    if(!valid(surface,36)||(out_metrics&&!valid(out_metrics,32))||(out_trans&&!valid(out_trans,24))||
       !std::isfinite(x)||!std::isfinite(y)||std::abs(x)>1e7f||std::abs(y)>1e7f){ret(c,INVALID);return;}
    uint32_t buffer=vm_read32(surface),stride=vm_read32(surface+4),pixel=vm_read32(surface+8),sw=vm_read32(surface+12),sh=vm_read32(surface+16);
    if(pixel!=1){ret(c,UNSUPPORTED_SURFACE);return;}
    if(!valid(buffer,uint64_t(stride)*sh)||stride<sw||sw>0x100000||sh>0x100000){ret(c,INVALID);return;}
    auto face=glyph_face(*f,code);if(!face){ret(c,UNSUPPORTED_CODE);return;}
    if(out_metrics)glyph_metrics(*f,*face,code,out_metrics);
    if(out_trans)std::memset(vm_base+out_trans,0,24);
    float sy=stbtt_ScaleForPixelHeight(&face->info,f->scale_y),sx=sy*f->scale_x/f->scale_y;
    int bw=0,bh=0,xoff=0,yoff=0;
    unsigned char* bitmap=stbtt_GetCodepointBitmap(&face->info,sx,sy,int(code),&bw,&bh,&xoff,&yoff);
    if(!bitmap){
        /* Whitespace legitimately has no outlines. This is distinct from
         * failed font/glyph loading, which is already an error above.
         */
        ret(c,stbtt_IsGlyphEmpty(&face->info,stbtt_FindGlyphIndex(&face->info,int(code)))?OK:ALLOCATION_FAILED);return;
    }
    int ascent,descent,gap;stbtt_GetFontVMetrics(&face->info,&ascent,&descent,&gap);
    int64_t left=int64_t(std::floor(x))+xoff,top=int64_t(std::floor(y))+int(ascent*sy)+yoff;
    int64_t x0=std::max<int64_t>({0,left,vm_read32(surface+20)}),y0=std::max<int64_t>({0,top,vm_read32(surface+24)});
    int64_t x1=std::min<int64_t>({sw,left+bw,vm_read32(surface+28)}),y1=std::min<int64_t>({sh,top+bh,vm_read32(surface+32)});
    for(int64_t yy=y0;yy<y1;++yy)for(int64_t xx=x0;xx<x1;++xx)
        vm_base[buffer+uint64_t(yy)*stride+xx]=bitmap[(yy-top)*bw+(xx-left)];
    stbtt_FreeBitmap(bitmap,nullptr);
    if(out_trans&&x1>x0&&y1>y0){
        vm_write32(out_trans,uint32_t(buffer+uint64_t(y0)*stride+x0));
        vm_write32(out_trans+4,stride);vm_write32(out_trans+8,uint32_t(x1-x0));vm_write32(out_trans+12,uint32_t(y1-y0));
        vm_write32(out_trans+16,buffer);vm_write32(out_trans+20,stride);
    }
    ret(c,OK);
}
} // namespace

extern "C" void rr7_register_font_overrides(void) {
    const struct {uint32_t nid;const char* name;void(*fn)(ppu_context*);} entries[]={
        {0xf03dcc29u,"cellFontInitializeWithRevision",initialize},
        {0x7a0a83c4u,"cellFontInitLibraryFreeTypeWithRevision",initialize_ft},
        {0x40d40544u,"cellFontEndLibrary",end_library},{0x7ab47f7eu,"cellFontEnd",end},
        {0x9e19072bu,"cellFontOpenFontMemory",open_memory},{0xa885cc9bu,"cellFontOpenFontset",open_fontset},
        {0xb276f1f6u,"cellFontCloseFont",close_font},{0x042e74e3u,"cellFontCreateRenderer",create_renderer},
        {0x21ebb248u,"cellFontDestroyRenderer",destroy_renderer},{0x66a23100u,"cellFontBindRenderer",bind_renderer},
        {0xf16379fau,"cellFontUnbindRenderer",unbind_renderer},{0x297f0e93u,"cellFontSetScalePixel",scale_pixel},
        {0x1387c45cu,"cellFontGetHorizontalLayout",horizontal_layout},{0x2da9fd9du,"cellFontGetRenderCharGlyphMetrics",render_metrics},
        {0xd8eaee9fu,"cellFontGetCharGlyphMetrics",char_metrics},{0x98ac5524u,"cellFontGetFontIdCode",font_id_code},
        {0x90b9465eu,"cellFontRenderSurfaceInit",surface_init},{0xb422b005u,"cellFontRenderSurfaceSetScissor",surface_scissor},
        {0x88be4799u,"cellFontRenderCharGlyphImage",render_glyph},
    };
    for(const auto& e:entries)ps3_hle_register_ctx(e.nid,e.name,e.fn);
}
