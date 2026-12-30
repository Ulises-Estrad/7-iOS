/* RR7 native ATRAC3+ cellAdec bridge. Guest ABI and codec priming/conversion:
 * RPCS3 db7d845e09020d37ed53d2043d9e438c806e8ea4 cellAdec/cellAtracXdec.
 * Native codec: exact FFmpeg n9.0.1 public headers and validated local DLLs.
 * One real 2048-sample codec frame per AU, never a fabricated silence decoder.
 * The hardware's first decoded frame primes overlap state and reports size 0;
 * subsequent output is the actual decoded PCM in PS3 channel order/endian.
 */
#include "ppu_recomp.h"
#include "ps3emu/guest_call.h"
#include "media_trace.h"
#include "ffmpeg9_runtime.h"
#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

extern "C" {
extern uint8_t* vm_base;
void ps3_hle_register_ctx(uint32_t,const char*,void(*)(ppu_context*));
}
namespace {
rr7_media_diagnostics::Trace trace("adec");
template<unsigned Key,uint32_t Nid,void(*Function)(ppu_context*)>void traced_api(ppu_context* c){
 const bool logged=trace.admit<Key>();
 if(logged)trace.line("API enter nid=%08x lr=%08x r3..r8=%llx/%llx/%llx/%llx/%llx/%llx",Nid,uint32_t(c->lr),(unsigned long long)c->gpr[3],(unsigned long long)c->gpr[4],(unsigned long long)c->gpr[5],(unsigned long long)c->gpr[6],(unsigned long long)c->gpr[7],(unsigned long long)c->gpr[8]);
 Function(c);
 if(logged)trace.line("API return nid=%08x r3=%016llx",Nid,(unsigned long long)c->gpr[3]);
}
constexpr uint32_t fatal=0x80610001,seq=0x80610002,arg_error=0x80610003,busy=0x80610004,empty=0x80610005;
constexpr uint32_t bad_ats=0x80612266,codec_error=0x80612281,codec_fatal=0x8061228c;
constexpr uint64_t invalid_pts=UINT64_MAX,address_limit=UINT64_C(0x100000000);
constexpr uint32_t workspace=0x40000,item_offset=0x600,bsi_offset=0x640,pcm_offset=0x680;
bool range(uint64_t ea,uint64_t n) { return vm_base && ea && ea<address_limit && n<=address_limit-ea; }
uint32_t arg(ppu_context* c,unsigned n) { return uint32_t(c->gpr[n]); }
void result(ppu_context* c,uint32_t value) { c->gpr[3]=uint64_t(int64_t(int32_t(value))); }
bool supported(uint32_t codec) { return codec==3 || (codec>=13 && codec<=15); }
bool type(uint32_t ea,uint32_t& codec) { if (!range(ea,4)) return false; codec=vm_read32(ea); return supported(codec); }
unsigned channels(unsigned config) { return config<=4?config:config+1; }
// These map each FFmpeg INPUT plane to its SDK OUTPUT position. FFmpeg9 5.1
// planes are FL,FR,C,LFE,RL,RR; SDK ATRACX output is FL,C,FR,RL,RR,LFE.
// The pinned RPCS3 table lists the inverse permutation for 6/7 channels, so
// derive this direction from the explicitly documented channel orders.
constexpr uint8_t ch_map[7][8]={{0},{0,1},{0,2,1},{0,2,1,3},{0,2,1,5,3,4},{0,2,1,6,3,4,5},{0,1,2,3,4,5,6,7}};
struct Config {
    uint32_t rate{},channel_config{},out_channels{},nbytes{},word_size{};
    bool includes_ats{};
};
bool valid_config(const Config& p,bool require_stream) {
    if (p.word_size!=2 && p.word_size!=3 && p.word_size!=4 && p.word_size!=0x84) return false;
    if (!p.out_channels || p.out_channels>8) return false;
    return !require_stream || ((p.rate==44100 || p.rate==48000) && p.channel_config>=1 && p.channel_config<=7 &&
        p.nbytes && p.nbytes<=0x2000 && channels(p.channel_config)==p.out_channels);
}
struct Au {
    uint32_t info_ea{},data_ea{},size{},pcm_handle{};
    uint64_t pts=invalid_pts,cookie{};
    std::vector<uint8_t> bytes;
    bool end{};
};
struct Decoder {
    uint32_t handle{},size{},codec{},callback{},cb_arg{},next_pcm{},pcm_bytes{};
    Config config; bool started=false,stop=false,processing=false,has_pcm=false,item_read=false;
    bool initialized=false,prime=true,fault=false;
    uint64_t previous_pts=invalid_pts;
    std::mutex mutex; std::condition_variable changed; std::thread worker;
    std::deque<Au> commands;
    AVCodecContext* context=nullptr; AVPacket* packet=nullptr; AVFrame* frame=nullptr;
    void free_codec() {
        auto& f=rr7_ffmpeg::api();
        if (context) f.avcodec_free_context(&context);
        if (packet) f.av_packet_free(&packet);
        if (frame) f.av_frame_free(&frame);
        initialized=false;
    }
    ~Decoder() {
        { std::lock_guard<std::mutex> l(mutex); stop=true; changed.notify_all(); }
        if (worker.joinable() && worker.get_id()!=std::this_thread::get_id()) worker.join();
        free_codec();
    }
};
std::mutex registry_mutex;
std::map<uint32_t,std::shared_ptr<Decoder>> decoders;
std::shared_ptr<Decoder> find(uint32_t handle) {
    std::lock_guard<std::mutex> l(registry_mutex); auto it=decoders.find(handle);
    return it==decoders.end()?nullptr:it->second;
}
template<typename Callback> void unlocked(std::unique_lock<std::mutex>& l,Callback cb) {
    l.unlock(); try { cb(); } catch (...) { l.lock(); throw; } l.lock();
}
void notify(const std::shared_ptr<Decoder>& a,uint32_t msg,uint32_t data) {
    const bool logged=msg==0?trace.admit<40>():msg==1?trace.admit<41>():msg==2?trace.admit<42>():trace.admit<43>();
    if(logged)trace.line("callback enter kind=%u opd=%08x handle=%08x data=%08x arg=%08x",msg,a->callback,a->handle,data,a->cb_arg);
    ps3_invoke_guest(a->callback,a->handle,msg,uint64_t(int64_t(int32_t(data))),a->cb_arg,0,0,0,0);
    if(logged)trace.line("callback return kind=%u handle=%08x",msg,a->handle);
}
uint32_t initialize(Decoder& a,const Au& au) {
    auto& f=rr7_ffmpeg::api();
    Config p=a.config;
    if (p.includes_ats) {
        if (au.bytes.size()<8 || au.bytes[0]!=0x0f || au.bytes[1]!=0xd0) return bad_ats;
        const uint16_t params=uint16_t((uint16_t(au.bytes[2])<<8)|au.bytes[3]);
        const unsigned rate=params>>13;
        p.rate=rate==1?44100:(rate==2?48000:0);
        p.channel_config=(params>>10)&7; p.nbytes=((params&1023)+1)*8;
    }
    if (!valid_config(p,true) || au.bytes.size()<p.nbytes+(p.includes_ats?8u:0u)) return bad_ats;
    if ((a.codec==13 && p.out_channels>2) || (a.codec==14 && p.out_channels>6)) return arg_error;
    a.free_codec(); a.config=p;
    const AVCodec* codec=f.avcodec_find_decoder(AV_CODEC_ID_ATRAC3P);
    if (!codec) return codec_fatal;
    a.context=f.avcodec_alloc_context3(codec); a.packet=f.av_packet_alloc(); a.frame=f.av_frame_alloc();
    if (!a.context || !a.packet || !a.frame) return codec_fatal;
    a.context->block_align=int(p.nbytes); a.context->sample_rate=int(p.rate);
    a.context->ch_layout.nb_channels=int(channels(p.channel_config));
    a.context->thread_count=1;
    const int status=f.avcodec_open2(a.context,codec,nullptr);
    if (status<0) { rr7_ffmpeg::log_error("ATRAC3+ open",status); return codec_fatal; }
    a.initialized=true; return 0;
}
uint32_t decode(Decoder& a,const Au& au,uint32_t& reported_bytes) {
    if (!a.initialized) { const uint32_t ret=initialize(a,au); if (ret) return ret; }
    auto& f=rr7_ffmpeg::api();
    const size_t skip=a.config.includes_ats?8:0;
    if (au.bytes.size()!=a.config.nbytes+skip) return bad_ats;
    // Subsequent ATS fields are ignored by hardware after the first valid
    // header. Framing still requires exactly the configured codec frame size.
    f.av_packet_unref(a.packet);
    int ret=f.av_new_packet(a.packet,int(a.config.nbytes));
    if (ret<0) return codec_fatal;
    std::memcpy(a.packet->data,au.bytes.data()+skip,a.config.nbytes);
    a.packet->pts=au.pts==invalid_pts?AV_NOPTS_VALUE:int64_t(au.pts);
    ret=f.avcodec_send_packet(a.context,a.packet);
    if (ret<0) { rr7_ffmpeg::log_error("ATRAC3+ send AU",ret); return codec_error; }
    f.av_frame_unref(a.frame); ret=f.avcodec_receive_frame(a.context,a.frame);
    if (ret<0) { rr7_ffmpeg::log_error("ATRAC3+ receive PCM",ret); return codec_error; }
    if (a.frame->nb_samples!=2048 || a.frame->format!=AV_SAMPLE_FMT_FLTP ||
        a.frame->ch_layout.nb_channels!=int(a.config.out_channels)) return codec_fatal;
    const uint32_t width=a.config.word_size==2?2:4;
    a.pcm_bytes=2048*a.config.out_channels*width;
    if (!range(uint64_t(a.handle)+pcm_offset,a.pcm_bytes) || pcm_offset+a.pcm_bytes>a.size) return codec_fatal;
    const uint32_t data=a.handle+pcm_offset;
    if (a.prime) {
        // Verified SPU/LLE behavior: this real frame populates the codec's
        // overlap history, is not played, and PCMOUT reports zero samples.
        std::memset(vm_base+data,0,a.pcm_bytes); a.prime=false; reported_bytes=0; return 0;
    }
    const uint8_t* map=ch_map[a.config.channel_config-1];
    for (unsigned channel=0;channel<a.config.out_channels;++channel) {
        const float* samples=reinterpret_cast<const float*>(a.frame->extended_data[channel]);
        if (!samples) return codec_fatal;
        for (unsigned sample=0;sample<2048;++sample) {
            float v=samples[sample]; if (!std::isfinite(v)) return codec_fatal;
            const uint32_t dst=data+(sample*a.config.out_channels+map[channel])*width;
            if (a.config.word_size==0x84) {
                v=std::max(-1.0f,std::min(v,std::nextafter(1.0f,0.0f)));
                uint32_t bits; std::memcpy(&bits,&v,4); vm_write32(dst,bits);
            } else if (a.config.word_size==2) {
                const int32_t value=v>=1?32767:(v<=-1?-32768:int32_t(std::floor(double(v)*32768)));
                vm_write16(dst,uint16_t(value));
            } else if (a.config.word_size==3) {
                const int32_t value=v>=1?0x7fffff:(v<=-1?-0x800000:int32_t(std::floor(double(v)*8388608)));
                vm_write32(dst,uint32_t(value)&0xffffff); // SDK 24-bit samples in 32-bit words.
            } else {
                const int64_t value=v>=1?INT32_MAX:(v<=-1?INT32_MIN:int64_t(std::floor(double(v)*2147483648.0)));
                vm_write32(dst,uint32_t(value));
            }
        }
    }
    // ATRACX reports the SDK word width; 24-bit PCM is physically carried in
    // 32-bit words, and Realign/GetPcm copies that full physical storage.
    reported_bytes=2048*a.config.out_channels*(a.config.word_size&0x7f); return 0;
}
void make_item(Decoder& a,const Au& au,uint32_t bytes,uint32_t status) {
    uint64_t pts=au.pts;
    if (pts==invalid_pts && a.previous_pts!=invalid_pts)
        pts=(a.previous_pts+(a.config.rate==48000?3840:4180))&UINT64_C(0x1ffffffff);
    if (pts!=invalid_pts) a.previous_pts=pts;
    const uint32_t it=a.handle+item_offset,bsi=a.handle+bsi_offset;
    std::memset(vm_base+it,0,48);
    vm_write32(it,au.pcm_handle); vm_write32(it+4,status); vm_write32(it+8,a.handle+pcm_offset); vm_write32(it+12,bytes);
    vm_write32(it+16,bsi); vm_write32(it+24,au.data_ea); vm_write32(it+28,au.size);
    vm_write64(it+32,pts); vm_write64(it+40,au.cookie);
    vm_write32(bsi,a.config.rate); vm_write32(bsi+4,a.config.channel_config); vm_write32(bsi+8,a.config.nbytes);
}
void loop(const std::shared_ptr<Decoder>& a) {
    std::unique_lock<std::mutex> l(a->mutex);
    while (!a->stop) {
        a->changed.wait(l,[&]{return a->stop || (!a->commands.empty() && !a->has_pcm);});
        if (a->stop) break;
        Au au=std::move(a->commands.front()); a->commands.pop_front(); a->processing=true;
        try {
            if (au.end) {
                a->started=false; vm_write32(a->handle+12,0x100);
                unlocked(l,[&]{notify(a,3,0);});
            } else {
                uint32_t bytes=0; const uint32_t status=decode(*a,au,bytes);
                if (status) {
                    a->prime=true;
                    if (a->pcm_bytes) std::memset(vm_base+a->handle+pcm_offset,0,a->pcm_bytes);
                    unlocked(l,[&]{notify(a,2,status);});
                }
                unlocked(l,[&]{notify(a,0,au.info_ea);});
                if (a->stop) break;
                make_item(*a,au,bytes,status); a->has_pcm=true; a->item_read=false;
                if(!status&&trace.admit<48>())trace.line("PCM publish handle=%08x info=%08x source=%08x/%u pcm=%08x bytes=%u rate=%u channels=%u pts=%016llx cookie=%016llx",a->handle,au.info_ea,au.data_ea,au.size,a->handle+pcm_offset,bytes,a->config.rate,a->config.out_channels,(unsigned long long)au.pts,(unsigned long long)au.cookie);
                unlocked(l,[&]{notify(a,1,status);});
            }
        } catch (const std::exception& error) {
            std::fprintf(stderr,"[RR7-adec] native/guest callback exception: %s\n",error.what());
            a->fault=true; a->started=false; a->commands.clear();
        }
        a->processing=false; a->changed.notify_all();
    }
}
void query(ppu_context* c) {
    uint32_t codec; const uint32_t out=arg(c,4);
    if (!type(arg(c,3),codec) || !range(out,12)) { result(c,arg_error); return; }
    auto& f=rr7_ffmpeg::api(); if (!f.ready || !f.avcodec_find_decoder(AV_CODEC_ID_ATRAC3P)) { result(c,fatal); return; }
    vm_write32(out,workspace); vm_write32(out+4,0x491000); vm_write32(out+8,0x01020000); result(c,0);
}
void open_decoder(ppu_context* c) {
    uint32_t codec; const uint32_t res=arg(c,4),cb=arg(c,5),out=arg(c,6);
    if (!type(arg(c,3),codec) || !range(res,20) || !range(cb,8) || !range(out,4) || !vm_read32(cb)) { result(c,arg_error); return; }
    auto& f=rr7_ffmpeg::api(); if (!f.ready || !f.avcodec_find_decoder(AV_CODEC_ID_ATRAC3P)) { result(c,fatal); return; }
    const uint32_t size=vm_read32(res),base=vm_read32(res+4);
    if (!range(base,size) || base>UINT32_MAX-127 || size<workspace || size==UINT32_MAX || vm_read32(res+16)==UINT32_MAX) { result(c,arg_error); return; }
    const uint32_t handle=(base+127)&~127u,delta=handle-base;
    if (size-delta<workspace) { result(c,arg_error); return; }
    auto a=std::make_shared<Decoder>(); a->handle=handle; a->size=size-delta; a->codec=codec;
    a->callback=vm_read32(cb); a->cb_arg=vm_read32(cb+4);
    {
        std::lock_guard<std::mutex> lock(registry_mutex);
        for (const auto& p:decoders) if (uint64_t(handle)<uint64_t(p.second->handle)+p.second->size &&
            uint64_t(p.second->handle)<uint64_t(handle)+a->size) { result(c,busy); return; }
        decoders.emplace(handle,a);
    }
    std::memset(vm_base+handle,0,pcm_offset);
    vm_write32(handle,handle); vm_write32(handle+4,0x530); vm_write32(handle+12,0x100); vm_write32(handle+16,codec);
    std::memcpy(vm_base+handle+20,vm_base+res,20); vm_write32(handle+40,a->callback); vm_write32(handle+44,a->cb_arg);
    vm_write64(handle+56,invalid_pts); vm_write32(handle+64,1);
    std::weak_ptr<Decoder> weak=a; a->worker=std::thread([weak]{if(auto owned=weak.lock())loop(owned);});
    vm_write32(out,handle); result(c,0);
}
void start(ppu_context* c) {
    auto a=find(arg(c,3)); const uint32_t param=arg(c,4);
    if (!a || !range(param,26)) { result(c,arg_error); return; }
    Config p{vm_read32(param),vm_read32(param+4),vm_read32(param+8),vm_read32(param+12),vm_read32(param+20),vm_read8(param+25)!=0};
    if (vm_read8(param+24) || vm_read8(param+25)>1 || !valid_config(p,!p.includes_ats)) {
        std::fprintf(stderr,"[RR7-adec] unsupported/invalid ATRAC3+ config rate=%u channel_config=%u out=%u nbytes=%u word=%x downmix=%u ats=%u\n",
            p.rate,p.channel_config,p.out_channels,p.nbytes,p.word_size,vm_read8(param+24),vm_read8(param+25));
        result(c,arg_error); return;
    }
    std::lock_guard<std::mutex> l(a->mutex);
    if (a->stop) { result(c,seq); return; }
    if (a->processing || a->has_pcm || !a->commands.empty()) { result(c,busy); return; }
    a->free_codec(); a->config=p; a->prime=true; a->fault=false; a->started=true; vm_write32(a->handle+12,0x200); result(c,0);
    std::fprintf(stderr,"[RR7-adec] StartSeq handle=%08x codec=%u out_channels=%u word=%x ATS=%u\n",a->handle,a->codec,p.out_channels,p.word_size,p.includes_ats);
}
void decode_au(ppu_context* c) {
    auto a=find(arg(c,3)); const uint32_t info=arg(c,4);
    if (!a || !range(info,24)) { result(c,arg_error); return; }
    Au au; au.info_ea=info; au.data_ea=vm_read32(info); au.size=vm_read32(info+4); au.pts=vm_read64(info+8); au.cookie=vm_read64(info+16);
    if (!au.size || au.size>0x2008 || !range(au.data_ea,au.size) ||
        (au.pts!=invalid_pts && (au.pts>>32)>1)) { result(c,arg_error); return; }
    std::lock_guard<std::mutex> l(a->mutex);
    if (a->stop || !a->started || a->fault) { result(c,seq); return; }
    if (a->commands.size()>=32) { result(c,busy); return; }
    try { au.bytes.assign(vm_base+au.data_ea,vm_base+au.data_ea+au.size); }
    catch(const std::exception&) { result(c,fatal); return; }
    au.pcm_handle=a->next_pcm++ & 31; a->commands.push_back(std::move(au)); a->changed.notify_all(); result(c,0);
}
void end(ppu_context* c) {
    auto a=find(arg(c,3)); if (!a) { result(c,arg_error); return; }
    std::lock_guard<std::mutex> l(a->mutex);
    if (!a->started || a->stop) { result(c,seq); return; }
    if (a->commands.size()>=32) { result(c,busy); return; }
    Au command; command.end=true; a->commands.push_back(std::move(command)); a->started=false;
    a->changed.notify_all(); result(c,0);
}
void get_item(ppu_context* c) {
    auto a=find(arg(c,3)); const uint32_t out=arg(c,4);
    if (!a) { result(c,arg_error); return; }
    if (!range(out,4)) { result(c,fatal); return; }
    std::lock_guard<std::mutex> l(a->mutex);
    if (!a->has_pcm || a->item_read) { result(c,empty); return; }
    a->item_read=true; vm_write32(out,a->handle+item_offset); result(c,0);
}
void get_pcm(ppu_context* c) {
    auto a=find(arg(c,3)); const uint32_t out=arg(c,4);
    if (!a) { result(c,arg_error); return; }
    std::lock_guard<std::mutex> l(a->mutex);
    if (!a->has_pcm) { result(c,empty); return; }
    if (out && !range(out,a->pcm_bytes)) { result(c,arg_error); return; }
    if (out && a->pcm_bytes) std::memmove(vm_base+out,vm_base+a->handle+pcm_offset,a->pcm_bytes);
    a->has_pcm=false; a->item_read=false; a->changed.notify_all(); result(c,0);
}
void close_decoder(ppu_context* c) {
    auto a=find(arg(c,3)); if (!a) { result(c,arg_error); return; }
    if (a->worker.get_id()==std::this_thread::get_id()) { result(c,busy); return; }
    { std::lock_guard<std::mutex> l(a->mutex); a->stop=true; a->changed.notify_all(); }
    if (a->worker.joinable()) a->worker.join();
    { std::lock_guard<std::mutex> l(registry_mutex); decoders.erase(a->handle); }
    a->free_codec(); vm_write32(a->handle,0); vm_write32(a->handle+12,0xa00); result(c,0);
}
} // namespace
extern "C" void rr7_register_adec_overrides(void) {
    static bool registered=false; if (registered) return; registered=true;
    ps3_hle_register_ctx(0x1529e506,"cellAdecDecodeAu",traced_api<0,0x1529e506,decode_au>);
    ps3_hle_register_ctx(0x487b613e,"cellAdecStartSeq",traced_api<1,0x487b613e,start>);
    ps3_hle_register_ctx(0x7e4a4a49,"cellAdecQueryAttr",traced_api<2,0x7e4a4a49,query>);
    ps3_hle_register_ctx(0x847d2380,"cellAdecClose",traced_api<3,0x847d2380,close_decoder>);
    ps3_hle_register_ctx(0x97ff2af1,"cellAdecGetPcm",traced_api<4,0x97ff2af1,get_pcm>);
    ps3_hle_register_ctx(0xbd75f78b,"cellAdecGetPcmItem",traced_api<5,0xbd75f78b,get_item>);
    ps3_hle_register_ctx(0xd00a6988,"cellAdecOpen",traced_api<6,0xd00a6988,open_decoder>);
    ps3_hle_register_ctx(0xe2ea549b,"cellAdecEndSeq",traced_api<7,0xe2ea549b,end>);
}
extern "C" void rr7_shutdown_adec_overrides(void) {
    std::vector<uint32_t> handles;
    { std::lock_guard<std::mutex> l(registry_mutex); for(auto& p:decoders)handles.push_back(p.first); }
    for(uint32_t h:handles) { ppu_context c{}; c.gpr[3]=h; close_decoder(&c); }
}
