/* RR7 PAMF demux: real MPEG-2 PS parsing, guest-EA AUs and guest callbacks.
 * ABI: RPCS3 db7d845e09020d37ed53d2043d9e438c806e8ea4 cellDmux.{h,cpp}.
 * PS syntax: FFmpeg libavformat/mpeg.c. ATRAC ATS framing: RPCS3 v0.0.5.
 * Video AUs contain elementary bytes grouped at timestamped PES boundaries;
 * ATRAC AUs contain one original eight-byte ATS header plus its codec frame.
 * No codec decoding, fabricated timestamps or host-address guest callbacks.
 */
#include "ppu_recomp.h"
#include "ps3emu/guest_call.h"
#include "media_trace.h"
#include <algorithm>
#include <condition_variable>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

extern "C" {
extern uint8_t* vm_base;
void ps3_hle_register_ctx(uint32_t, const char*, void (*)(ppu_context*));
}
namespace {
rr7_media_diagnostics::Trace trace("dmux");
template<unsigned Key,uint32_t Nid,void(*Function)(ppu_context*)>void traced_api(ppu_context* c){
 const bool logged=trace.admit<Key>();
 if(logged)trace.line("API enter nid=%08x lr=%08x r3..r8=%llx/%llx/%llx/%llx/%llx/%llx",Nid,uint32_t(c->lr),(unsigned long long)c->gpr[3],(unsigned long long)c->gpr[4],(unsigned long long)c->gpr[5],(unsigned long long)c->gpr[6],(unsigned long long)c->gpr[7],(unsigned long long)c->gpr[8]);
 Function(c);
 if(logged)trace.line("API return nid=%08x r3=%016llx",Nid,(unsigned long long)c->gpr[3]);
}
constexpr uint32_t err_arg=0x80610201, err_seq=0x80610202, err_busy=0x80610203;
constexpr uint32_t err_empty=0x80610204, err_fatal=0x80610205;
constexpr uint64_t unknown_ts=UINT64_MAX, ea_limit=UINT64_C(0x100000000);
constexpr uint32_t dmux_workspace=0x1000, video_workspace=0x500000, audio_workspace=0x10000;
constexpr uint32_t version_upper=0x260000, version_lower=0x280000;
bool range(uint64_t ea,uint64_t n) { return vm_base && ea && ea<ea_limit && n<=ea_limit-ea; }
uint32_t arg(ppu_context* c,unsigned n) { return uint32_t(c->gpr[n]); }
void result(ppu_context* c,uint32_t r) { c->gpr[3]=uint64_t(int64_t(int32_t(r))); }
uint32_t align128(uint32_t n) { return (n+127u)&~127u; }
uint16_t be16(const uint8_t* p) { return uint16_t((uint16_t(p[0])<<8)|p[1]); }

struct Filter { uint32_t major{},minor{},s1{},s2{}; bool audio() const { return major==0xbd; } };
bool read_filter(uint32_t ea,Filter& f) {
    if (!range(ea,16)) return false;
    f={vm_read32(ea),vm_read32(ea+4),vm_read32(ea+8),vm_read32(ea+12)};
    return !f.s1 && !f.s2 && ((f.major>=0xe0 && f.major<=0xef && !f.minor) ||
                             (f.major==0xbd && f.minor<=15));
}
bool type_valid(uint32_t ea) { return range(ea,12) && vm_read32(ea)==1; }
bool overlaps(uint32_t a,uint32_t an,uint32_t b,uint32_t bn) {
    return uint64_t(a)<uint64_t(b)+bn && uint64_t(b)<uint64_t(a)+an;
}
struct Stamp { uint64_t offset{},pts=unknown_ts,dts=unknown_ts,cookie{}; };
struct Au { uint32_t info{},block{},length{}; bool read{}; };
struct Es {
    uint32_t handle{},size{},callback{},cb_arg{},generation{};
    Filter filter; bool active=true,callback_inflight=false;
    std::map<uint32_t,uint32_t> free;
    std::deque<Au> aus;
    std::vector<uint8_t> pending;
    std::deque<Stamp> stamps;
    uint64_t stream_offset{},pending_offset{},pts=unknown_ts,dts=unknown_ts,cookie{};
    bool began=false;
};
struct Input { std::vector<uint8_t> bytes; bool discontinuity{}; uint64_t cookie{}; };
struct Dmux {
    uint32_t handle{},size{},callback{},cb_arg{};
    std::mutex mutex; std::condition_variable changed;
    std::thread worker;
    bool stop=false,busy=false,fatal=false,program_ended=false;
    std::deque<Input> inputs;
    std::vector<uint8_t> tail;
    std::vector<std::shared_ptr<Es>> streams;
    ~Dmux() {
        { std::lock_guard<std::mutex> l(mutex); stop=true; changed.notify_all(); }
        if (worker.joinable() && worker.get_id()!=std::this_thread::get_id()) worker.join();
    }
};
std::mutex registry_mutex;
std::map<uint32_t,std::shared_ptr<Dmux>> demuxers;
struct EsRef { std::weak_ptr<Dmux> owner; std::weak_ptr<Es> es; };
std::map<uint32_t,EsRef> elementary;
std::shared_ptr<Dmux> find_dmux(uint32_t h) {
    std::lock_guard<std::mutex> l(registry_mutex);
    auto i=demuxers.find(h); return i==demuxers.end()?nullptr:i->second;
}
std::pair<std::shared_ptr<Dmux>,std::shared_ptr<Es>> find_es(uint32_t h) {
    std::lock_guard<std::mutex> l(registry_mutex);
    auto i=elementary.find(h); if (i==elementary.end()) return {};
    return {i->second.owner.lock(),i->second.es.lock()};
}
void queue_state(const Es& es) {
    vm_write32(es.handle+56,uint32_t(es.aus.size()));
    uint32_t unread=0; for (const auto& au:es.aus) unread+=!au.read;
    vm_write32(es.handle+60,unread);
    vm_write32(es.handle+64,es.aus.empty()?0:es.aus.front().info);
    vm_write32(es.handle+68,es.aus.empty()?0:es.aus.back().info);
}
void reset_assembler(Es& es) {
    es.pending.clear(); es.stamps.clear(); es.stream_offset=es.pending_offset=0;
    es.pts=es.dts=unknown_ts; es.cookie=0; es.began=false; ++es.generation;
}
void reset_queue(Es& es) {
    es.aus.clear(); es.free.clear();
    const uint32_t first=align128(es.handle+128);
    es.free.emplace(first,es.handle+es.size-first); queue_state(es);
}
void release_range(Es& es,uint32_t start,uint32_t length) {
    auto next=es.free.lower_bound(start);
    if (next!=es.free.begin()) {
        auto prev=std::prev(next);
        if (prev->first+prev->second==start) {
            start=prev->first; length+=prev->second; es.free.erase(prev);
        }
    }
    next=es.free.lower_bound(start);
    if (next!=es.free.end() && start+length==next->first) {
        length+=next->second; es.free.erase(next);
    }
    es.free.emplace(start,length);
}
void dmux_callback(const std::shared_ptr<Dmux>& d,uint32_t type,uint64_t supplemental) {
    const uint32_t msg=d->handle+0xc0;
    vm_write32(msg,type); vm_write32(msg+4,0); vm_write64(msg+8,supplemental);
    const bool logged=type==0?trace.admit<40>():type==1?trace.admit<41>():trace.admit<42>();
    if(logged)trace.line("callback enter kind=%u opd=%08x handle=%08x msg=%08x arg=%08x supplemental=%016llx",type,d->callback,d->handle,msg,d->cb_arg,(unsigned long long)supplemental);
    ps3_invoke_guest(d->callback,d->handle,msg,d->cb_arg,0,0,0,0,0);
    if(logged)trace.line("callback return kind=%u handle=%08x",type,d->handle);
}
void es_callback(const std::shared_ptr<Dmux>& d,const std::shared_ptr<Es>& es,uint64_t cookie) {
    const uint32_t msg=es->handle+80;
    vm_write32(msg,0); vm_write32(msg+4,0); vm_write64(msg+8,cookie);
    const bool logged=es->filter.audio()?trace.admit<43>():trace.admit<44>();
    if(logged)trace.line("ES callback enter opd=%08x dmux=%08x es=%08x msg=%08x arg=%08x cookie=%016llx",es->callback,d->handle,es->handle,msg,es->cb_arg,(unsigned long long)cookie);
    ps3_invoke_guest(es->callback,d->handle,es->handle,msg,es->cb_arg,0,0,0,0);
    if(logged)trace.line("ES callback return dmux=%08x es=%08x",d->handle,es->handle);
}
template<typename Callback> void callback_unlocked(std::unique_lock<std::mutex>& lock,Callback callback) {
    lock.unlock();
    try { callback(); }
    catch (...) { lock.lock(); throw; }
    lock.lock();
}
bool is_rap(const std::vector<uint8_t>& bytes) {
    for (size_t i=0;i+6<=bytes.size();++i)
        if (!bytes[i] && !bytes[i+1] && bytes[i+2]==1 && !bytes[i+3])
            return ((bytes[i+5]>>3)&7)==1; // MPEG-2 picture_coding_type I.
    return false;
}
// Called with d->mutex locked. Unlock before executing guest code, so AU
// callbacks can call GetAu/ReleaseAu and queue the next input without deadlock.
bool publish(const std::shared_ptr<Dmux>& d,const std::shared_ptr<Es>& es,
             std::unique_lock<std::mutex>& lock,const std::vector<uint8_t>& bytes,
             uint64_t pts,uint64_t dts,uint64_t cookie) {
    if (bytes.empty()) return true;
    if (bytes.size()>UINT32_MAX-255u) return false;
    const uint32_t wanted=align128(uint32_t(bytes.size())+128);
    if (wanted>es->size-128) return false;
    const uint32_t generation=es->generation;
    auto fit=[&] {
        return std::find_if(es->free.begin(),es->free.end(),[&](const auto& p){return p.second>=wanted;});
    };
    auto slot=fit();
    while (slot==es->free.end() && !d->stop && es->active && generation==es->generation) {
        d->changed.wait(lock); slot=fit();
    }
    if (d->stop || !es->active || generation!=es->generation) return true;
    const uint32_t meta=slot->first,available=slot->second;
    es->free.erase(slot);
    if (available>wanted) es->free.emplace(meta+wanted,available-wanted);
    std::memset(vm_base+meta,0,128);
    const uint32_t data=meta+128;
    std::memcpy(vm_base+data,bytes.data(),bytes.size());
    vm_write32(meta,data); vm_write32(meta+4,uint32_t(bytes.size()));
    vm_write32(meta+8,wanted-128); vm_write8(meta+12,es->filter.audio()?0:is_rap(bytes));
    vm_write64(meta+16,cookie); vm_write64(meta+24,pts); vm_write64(meta+32,dts);
    // The imported GetAu's third output is a guest pointer, not an AU count.
    // The PAMF MPEG2/ATRAC AU-specific reserved word is zero at meta+40.
    es->aus.push_back({meta,meta,wanted,false}); queue_state(*es);
    const bool logged=es->filter.audio()?trace.admit<48>():trace.admit<49>();
    if(logged)trace.line("AU publish es=%08x filter=%x/%x info=%08x data=%08x bytes=%zu queued=%zu pts=%016llx dts=%016llx cookie=%016llx",es->handle,es->filter.major,es->filter.minor,meta,data,bytes.size(),es->aus.size(),(unsigned long long)pts,(unsigned long long)dts,(unsigned long long)cookie);
    es->callback_inflight=true;
    try { callback_unlocked(lock,[&]{es_callback(d,es,cookie);}); }
    catch (...) { es->callback_inflight=false; d->changed.notify_all(); throw; }
    es->callback_inflight=false; d->changed.notify_all();
    return true;
}
bool timestamp(const uint8_t* p,uint8_t prefix,uint64_t& ts) {
    if ((p[0]>>4)!=prefix || !(p[0]&1) || !(p[2]&1) || !(p[4]&1)) return false;
    ts=(uint64_t(p[0]&14)<<29)|(uint64_t(p[1])<<22)|(uint64_t(p[2]&254)<<14)|
       (uint64_t(p[3])<<7)|(p[4]>>1);
    return true;
}
bool video_payload(const std::shared_ptr<Dmux>& d,const std::shared_ptr<Es>& es,
                   std::unique_lock<std::mutex>& lock,const uint8_t* p,size_t n,
                   uint64_t pts,uint64_t dts,uint64_t cookie) {
    if (pts!=unknown_ts || dts!=unknown_ts) {
        const uint32_t old_generation=es->generation;
        if (!publish(d,es,lock,es->pending,es->pts,es->dts,es->cookie)) return false;
        if (!es->active || d->stop || old_generation!=es->generation) return true;
        es->pending.clear(); es->pts=pts; es->dts=dts; es->cookie=cookie; es->began=true;
    } else if (!es->began) {
        es->began=true; es->cookie=cookie;
    }
    if (es->pending.size()+n>video_workspace-256) return false;
    const size_t old_size=es->pending.size();
    es->pending.insert(es->pending.end(),p,p+n);
    // RR7's PAMFs end their elementary video with sequence_end_code 000001b7;
    // they contain no PS program_end_code b9. Publish that last timestamp group
    // as soon as its actual sequence end arrives, including a split start code.
    for (size_t i=old_size>3?old_size-3:0;i+4<=es->pending.size();++i) {
        if (es->pending[i] || es->pending[i+1] || es->pending[i+2]!=1 || es->pending[i+3]!=0xb7) continue;
        const size_t end=i+4; const uint32_t generation=es->generation;
        const std::vector<uint8_t> au(es->pending.begin(),es->pending.begin()+end);
        if (!publish(d,es,lock,au,es->pts,es->dts,es->cookie)) return false;
        if (d->stop || !es->active || generation!=es->generation) return true;
        es->pending.erase(es->pending.begin(),es->pending.begin()+end);
        es->began=!es->pending.empty(); es->pts=es->dts=unknown_ts; es->cookie=cookie;
        i=0;
    }
    return true;
}
bool audio_payload(const std::shared_ptr<Dmux>& d,const std::shared_ptr<Es>& es,
                   std::unique_lock<std::mutex>& lock,const uint8_t* p,size_t n,
                   uint64_t pts,uint64_t dts,uint64_t cookie) {
    if (n<4) return false;
    const uint16_t first=be16(p+2); p+=4; n-=4;
    const uint64_t packet_offset=es->stream_offset;
    if (!es->began) {
        // A seek can start with a preceding frame's continuation. The private
        // header identifies the first new access unit, so do not guess a sync.
        if (first==0xffff || first>n) { es->stream_offset+=n; return true; }
        es->began=true; es->pending_offset=es->stream_offset+first;
        p+=first; n-=first; es->stream_offset+=first;
    }
    if (first!=0xffff && (pts!=unknown_ts || dts!=unknown_ts)) {
        const uint64_t anchor=packet_offset+first;
        es->stamps.push_back({anchor,pts,dts,cookie});
    }
    es->pending.insert(es->pending.end(),p,p+n); es->stream_offset+=n;
    while (es->pending.size()>=8) {
        const auto* frame=es->pending.data();
        if (frame[0]!=0x0f || frame[1]!=0xd0) return false;
        const size_t total=size_t(be16(frame+2)&0x3ff)*8+16;
        if (es->pending.size()<total) break;
        uint64_t frame_pts=unknown_ts,frame_dts=unknown_ts,frame_cookie=cookie;
        while (!es->stamps.empty() && es->stamps.front().offset<=es->pending_offset) {
            const auto s=es->stamps.front(); es->stamps.pop_front();
            if (s.offset==es->pending_offset) { frame_pts=s.pts; frame_dts=s.dts; frame_cookie=s.cookie; }
        }
        const uint32_t old_generation=es->generation;
        const std::vector<uint8_t> au(frame,frame+total);
        if (!publish(d,es,lock,au,frame_pts,frame_dts,frame_cookie)) return false;
        if (!es->active || d->stop || old_generation!=es->generation) return true;
        es->pending.erase(es->pending.begin(),es->pending.begin()+total); es->pending_offset+=total;
    }
    return es->pending.size()<=0x4000;
}
bool flush_video(const std::shared_ptr<Dmux>& d,std::unique_lock<std::mutex>& lock) {
    const auto streams=d->streams;
    for (const auto& es:streams) if (es->active) {
        if (es->filter.audio()) {
            if (!es->pending.empty()) return false; // An incomplete codec frame is not decoded successfully.
        } else {
            const uint32_t generation=es->generation;
            if (!publish(d,es,lock,es->pending,es->pts,es->dts,es->cookie)) return false;
            if (generation==es->generation) { es->pending.clear(); es->began=false; }
        }
    }
    return true;
}
bool parse(const std::shared_ptr<Dmux>& d,std::unique_lock<std::mutex>& lock,const Input& input) {
    if (input.discontinuity) {
        d->tail.clear(); d->fatal=false; d->program_ended=false;
        for (auto& es:d->streams) reset_assembler(*es);
    }
    d->tail.insert(d->tail.end(),input.bytes.begin(),input.bytes.end());
    size_t off=0;
    while (!d->stop && off+4<=d->tail.size()) {
        const auto* p=d->tail.data()+off; const size_t left=d->tail.size()-off;
        if (p[0] || p[1] || p[2]!=1) {
            // Sector stuffing after a program end code may be 0x00 or 0xff.
            if (d->program_ended && (p[0]==0 || p[0]==0xff)) { ++off; continue; }
            return false;
        }
        const uint8_t id=p[3]; size_t length=0;
        if (id==0xb9) {
            if (!flush_video(d,lock)) return false;
            d->program_ended=true;
            off+=4; callback_unlocked(lock,[&]{dmux_callback(d,2,input.cookie);}); continue;
        }
        if (id==0xba) {
            if (left<14) break;
            if ((p[4]&0xc4)!=0x44 || !(p[6]&4) || !(p[8]&4) || !(p[9]&1) || !(p[12]&3)) return false;
            length=14+(p[13]&7); if (left<length) break;
        } else {
            if (id<0xbb || left<6) { if (left<6) break; return false; }
            length=6+be16(p+4);
            if (length==6 && id>=0xe0 && id<=0xef) {
                // MPEG PS permits an unbounded video PES. Only another system
                // packet prefix terminates it, never a picture/slice prefix.
                size_t next=6;
                for (;next+4<=left;++next)
                    if (!p[next] && !p[next+1] && p[next+2]==1 && p[next+3]>=0xb9) break;
                if (next+4>left) break;
                length=next;
            }
            if (left<length) break;
            if (id==0xbd || (id>=0xe0 && id<=0xef)) {
                if (length<9 || (p[6]&0xc0)!=0x80) return false;
                const uint8_t flags=p[7]; const size_t begin=9+p[8];
                if (begin>length || (flags&0xc0)==0x40) return false;
                uint64_t pts=unknown_ts,dts=unknown_ts;
                if ((flags&0x80) && (p[8]<5 || !timestamp(p+9,(flags&0x40)?3:2,pts))) return false;
                if ((flags&0x40) && (p[8]<10 || !timestamp(p+14,1,dts))) return false;
                const auto streams=d->streams;
                for (const auto& es:streams) if (es->active && es->filter.major==id) {
                    // publish() may run guest callbacks. Keep the packet payload
                    // stable even if that callback changes stream registrations.
                    if (es->filter.audio()) {
                        if (length-begin>=1 && p[begin]==es->filter.minor &&
                            !audio_payload(d,es,lock,p+begin,length-begin,pts,dts,input.cookie)) return false;
                    } else if (!video_payload(d,es,lock,p+begin,length-begin,pts,dts,input.cookie)) return false;
                    if (d->stop) return true;
                }
            }
        }
        off+=length;
    }
    d->tail.erase(d->tail.begin(),d->tail.begin()+off);
    return d->tail.size()<=0x100000; // Reject an unbounded/malformed header, not endless growth.
}
void worker_loop(const std::shared_ptr<Dmux>& d) {
    std::unique_lock<std::mutex> lock(d->mutex);
    while (!d->stop) {
        d->changed.wait(lock,[&]{return d->stop || !d->inputs.empty();});
        if (d->stop) break;
        Input input=std::move(d->inputs.front()); d->inputs.pop_front();
        bool success=false;
        try { success=parse(d,lock,input); }
        catch (const std::exception& error) {
            std::fprintf(stderr,"[rr7-dmux] parser/guest callback exception: %s\n",error.what()); success=false;
        }
        if (d->stop) break;
        d->busy=false; d->fatal=!success;
        vm_write8(d->handle+36,0); vm_write32(d->handle+12,1);
        try {
            callback_unlocked(lock,[&] {
                if (!success) { std::fprintf(stderr,"[rr7-dmux] invalid/unsupported PAMF packet or AU workspace exhausted\n"); dmux_callback(d,1,err_fatal); }
                else dmux_callback(d,0,input.cookie);
            });
        } catch (const std::exception& error) {
            std::fprintf(stderr,"[rr7-dmux] guest completion callback exception: %s\n",error.what()); d->fatal=true;
        }
        d->changed.notify_all();
    }
}
void query_attr(ppu_context* c) {
    const uint32_t out=arg(c,4);
    if (!type_valid(arg(c,3)) || !range(out,12)) { result(c,err_arg); return; }
    vm_write32(out,dmux_workspace); vm_write32(out+4,version_upper); vm_write32(out+8,version_lower); result(c,0);
}
void query_es_attr(ppu_context* c) {
    Filter f; const uint32_t out=arg(c,6);
    if (!type_valid(arg(c,3)) || !read_filter(arg(c,4),f) || !range(out,4)) { result(c,err_arg); return; }
    // The advertised arena must include the padding consumed by this native
    // implementation's 128-byte ES alignment. A caller may supply a naturally
    // 16-byte-aligned malloc buffer of exactly the queried size. Primary SDK
    // QueryEsAttr likewise includes its context-alignment padding (+0xf).
    vm_write32(out,(f.audio()?audio_workspace:video_workspace)+127); result(c,0);
}
void open_dmux(ppu_context* c) {
    const uint32_t res=arg(c,4),cb=arg(c,5),out=arg(c,6);
    if (!type_valid(arg(c,3)) || !range(res,24) || !range(cb,8) || !range(out,4) || !vm_read32(cb)) { result(c,err_arg); return; }
    const uint32_t base=vm_read32(res),size=vm_read32(res+4);
    if (!range(base,size) || base>UINT32_MAX-15 || size<dmux_workspace || size==UINT32_MAX ||
        vm_read32(res+12)==UINT32_MAX) { result(c,err_arg); return; }
    const uint32_t handle=(base+15)&~15u,delta=handle-base;
    if (size-delta<dmux_workspace) { result(c,err_arg); return; }
    auto d=std::make_shared<Dmux>(); d->handle=handle; d->size=size-delta;
    d->callback=vm_read32(cb); d->cb_arg=vm_read32(cb+4);
    {
        std::lock_guard<std::mutex> registry(registry_mutex);
        for (const auto& p:demuxers) if (overlaps(handle,d->size,p.second->handle,p.second->size)) { result(c,err_busy); return; }
        demuxers.emplace(handle,d);
    }
    std::memset(vm_base+handle,0,0xd0);
    vm_write32(handle,handle); vm_write32(handle+4,d->size); vm_write32(handle+8,version_upper);
    vm_write32(handle+12,1); std::memcpy(vm_base+handle+16,vm_base+arg(c,3),12);
    vm_write32(handle+28,d->callback); vm_write32(handle+32,d->cb_arg); vm_write32(handle+56,16);
    // Capture a weak reference to avoid a shared_ptr/thread ownership cycle.
    std::weak_ptr<Dmux> weak=d;
    d->worker=std::thread([weak] { if (auto owned=weak.lock()) worker_loop(owned); });
    vm_write32(out,handle); result(c,0);
}
void enable_es(ppu_context* c) {
    auto d=find_dmux(arg(c,3)); Filter f;
    const uint32_t res=arg(c,5),cb=arg(c,6),out=arg(c,8);
    if(trace.admit<50>()) {
        const bool f_ok=range(arg(c,4),16),r_ok=range(res,8),c_ok=range(cb,8);
        trace.line("EnableEs guest filter=%08x readable=%u words=%08x/%08x/%08x/%08x resource=%08x readable=%u base=%08x size=%08x callback=%08x readable=%u opd=%08x arg=%08x out=%08x",arg(c,4),unsigned(f_ok),f_ok?vm_read32(arg(c,4)):0,f_ok?vm_read32(arg(c,4)+4):0,f_ok?vm_read32(arg(c,4)+8):0,f_ok?vm_read32(arg(c,4)+12):0,res,unsigned(r_ok),r_ok?vm_read32(res):0,r_ok?vm_read32(res+4):0,cb,unsigned(c_ok),c_ok?vm_read32(cb):0,c_ok?vm_read32(cb+4):0,out);
    }
    if (!d || !read_filter(arg(c,4),f) || !range(res,8) || !range(cb,8) || !range(out,4) || !vm_read32(cb)) { result(c,err_arg); return; }
    const uint32_t base=vm_read32(res),size=vm_read32(res+4),needed=f.audio()?audio_workspace:video_workspace;
    if (!range(base,size) || base>UINT32_MAX-127 || size<needed || size==UINT32_MAX) { result(c,err_arg); return; }
    const uint32_t handle=(base+127)&~127u,delta=handle-base;
    if(trace.admit<51>())trace.line("EnableEs arena base=%08x size=%08x aligned=%08x padding=%u usable=%08x required=%08x",base,size,handle,delta,size-delta,needed);
    if (size-delta<needed) { result(c,err_arg); return; }
    std::unique_lock<std::mutex> lock(d->mutex);
    if (d->stop || d->streams.size()>=16 || overlaps(handle,size-delta,d->handle,d->size)) { result(c,err_seq); return; }
    for (auto& old:d->streams) if (old->active && (overlaps(handle,size-delta,old->handle,old->size) ||
        (old->filter.major==f.major && old->filter.minor==f.minor))) { result(c,err_busy); return; }
    auto es=std::make_shared<Es>(); es->handle=handle; es->size=size-delta; es->filter=f;
    es->callback=vm_read32(cb); es->cb_arg=vm_read32(cb+4);
    std::memset(vm_base+handle,0,128);
    vm_write32(handle+4,1); vm_write32(handle+20,handle); vm_write32(handle+24,es->size);
    vm_write32(handle+28,uint32_t(d->streams.size())); vm_write32(handle+32,d->handle);
    vm_write32(handle+36,es->callback); vm_write32(handle+40,es->cb_arg); vm_write32(handle+52,UINT32_MAX);
    reset_queue(*es); d->streams.push_back(es); vm_write32(d->handle+60,uint32_t(d->streams.size()));
    { std::lock_guard<std::mutex> registry(registry_mutex); elementary.emplace(handle,EsRef{d,es}); }
    vm_write32(out,handle); result(c,0);
}
void set_stream(ppu_context* c) {
    auto d=find_dmux(arg(c,3)); const uint32_t ea=arg(c,4),size=arg(c,5);
    if (!d || !size || size==UINT32_MAX || !range(ea,size)) { result(c,err_arg); return; }
    std::lock_guard<std::mutex> lock(d->mutex);
    if (d->stop || (d->fatal && !arg(c,6))) { result(c,err_seq); return; }
    if (d->busy) { result(c,err_busy); return; }
    try {
        Input input; input.bytes.assign(vm_base+ea,vm_base+uint64_t(ea)+size);
        input.discontinuity=uint8_t(arg(c,6))!=0; input.cookie=c->gpr[7];
        d->inputs.push_back(std::move(input));
    } catch (const std::exception&) { result(c,err_fatal); return; }
    d->busy=true; vm_write8(d->handle+36,1); vm_write32(d->handle+12,2); vm_write64(d->handle+48,c->gpr[7]);
    d->changed.notify_all(); result(c,0);
}
void get_au(ppu_context* c) {
    auto refs=find_es(arg(c,3)); auto d=refs.first; auto es=refs.second;
    const uint32_t out=arg(c,4),specific=arg(c,5);
    if (!d || !es || (out && !range(out,4)) || (specific && !range(specific,4))) { result(c,err_arg); return; }
    std::lock_guard<std::mutex> lock(d->mutex);
    if (!es->active) { result(c,err_seq); return; }
    for (auto& au:es->aus) if (!au.read) {
        au.read=true; if (out) vm_write32(out,au.info); if (specific) vm_write32(specific,au.info+40);
        queue_state(*es); result(c,0); return;
    }
    result(c,err_empty);
}
void release_au(ppu_context* c) {
    auto refs=find_es(arg(c,3)); auto d=refs.first; auto es=refs.second;
    if (!d || !es) { result(c,err_arg); return; }
    std::lock_guard<std::mutex> lock(d->mutex);
    if (!es->active || es->aus.empty()) { result(c,err_seq); return; }
    const auto au=es->aus.front(); es->aus.pop_front(); release_range(*es,au.block,au.length);
    queue_state(*es); d->changed.notify_all(); result(c,0);
}
void reset_es(ppu_context* c) {
    auto refs=find_es(arg(c,3)); auto d=refs.first; auto es=refs.second;
    if (!d || !es) { result(c,err_arg); return; }
    std::unique_lock<std::mutex> lock(d->mutex);
    if (!es->active) { result(c,err_seq); return; }
    if (d->worker.get_id()!=std::this_thread::get_id())
        d->changed.wait(lock,[&]{return !es->callback_inflight || d->stop;});
    reset_assembler(*es); reset_queue(*es); d->changed.notify_all(); result(c,0);
}
void disable_es(ppu_context* c) {
    auto refs=find_es(arg(c,3)); auto d=refs.first; auto es=refs.second;
    if (!d || !es) { result(c,err_arg); return; }
    std::unique_lock<std::mutex> lock(d->mutex);
    es->active=false; ++es->generation; d->changed.notify_all();
    if (d->worker.get_id()!=std::this_thread::get_id())
        d->changed.wait(lock,[&]{return !es->callback_inflight || d->stop;});
    reset_assembler(*es); reset_queue(*es); vm_write32(es->handle+4,0);
    d->streams.erase(std::remove(d->streams.begin(),d->streams.end(),es),d->streams.end());
    vm_write32(d->handle+60,uint32_t(d->streams.size()));
    { std::lock_guard<std::mutex> registry(registry_mutex); elementary.erase(es->handle); }
    d->changed.notify_all(); result(c,0);
}
void close_dmux(ppu_context* c) {
    auto d=find_dmux(arg(c,3)); if (!d) { result(c,err_arg); return; }
    if (d->worker.get_id()==std::this_thread::get_id()) { result(c,err_busy); return; }
    {
        std::lock_guard<std::mutex> lock(d->mutex); d->stop=true;
        for (auto& es:d->streams) { es->active=false; ++es->generation; }
        d->changed.notify_all();
    }
    if (d->worker.joinable()) d->worker.join();
    {
        std::lock_guard<std::mutex> registry(registry_mutex);
        for (auto& es:d->streams) elementary.erase(es->handle);
        demuxers.erase(d->handle);
    }
    vm_write32(d->handle+12,0); vm_write8(d->handle+36,0); result(c,0);
}
} // namespace
extern "C" void rr7_register_dmux_overrides(void) {
    static bool registered=false; if (registered) return; registered=true;
    ps3_hle_register_ctx(0x02170d1a,"cellDmuxQueryEsAttr",traced_api<0,0x02170d1a,query_es_attr>);
    ps3_hle_register_ctx(0x04e7499f,"cellDmuxSetStream",traced_api<1,0x04e7499f,set_stream>);
    ps3_hle_register_ctx(0x05371c8d,"cellDmuxDisableEs",traced_api<2,0x05371c8d,disable_es>);
    ps3_hle_register_ctx(0x21d424f0,"cellDmuxResetEs",traced_api<3,0x21d424f0,reset_es>);
    ps3_hle_register_ctx(0x24ea6474,"cellDmuxReleaseAu",traced_api<4,0x24ea6474,release_au>);
    ps3_hle_register_ctx(0x42c716b5,"cellDmuxGetAu",traced_api<5,0x42c716b5,get_au>);
    ps3_hle_register_ctx(0x68492de9,"cellDmuxOpen",traced_api<6,0x68492de9,open_dmux>);
    ps3_hle_register_ctx(0x7b56dc3f,"cellDmuxEnableEs",traced_api<7,0x7b56dc3f,enable_es>);
    ps3_hle_register_ctx(0x8c692521,"cellDmuxClose",traced_api<8,0x8c692521,close_dmux>);
    ps3_hle_register_ctx(0xa2d4189b,"cellDmuxQueryAttr",traced_api<9,0xa2d4189b,query_attr>);
}
// Call before releasing guest VM memory on an orderly host shutdown, including
// when the game exits without closing its codec modules.
extern "C" void rr7_shutdown_dmux_overrides(void) {
    std::vector<uint32_t> handles;
    { std::lock_guard<std::mutex> lock(registry_mutex); for (const auto& d:demuxers) handles.push_back(d.first); }
    for (uint32_t h:handles) { ppu_context context{}; context.gpr[3]=h; close_dmux(&context); }
}
