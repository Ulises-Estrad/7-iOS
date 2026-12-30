/* Bounded read-only timing observation. No audio/guest synchronization is
 * added: hot paths publish fixed records, and an independent collector writes
 * one complete JSON after both arrays are ready. */
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <atomic>
#include "../toolkit/ps3recomp/runtime/ppu/ppu_context.h"
#include "../toolkit/ps3recomp/libs/audio/audio_period_observer.h"
extern "C" {
extern uint8_t* vm_base;
extern uint32_t ppu_vm_size;
extern void (*sys_event_queue_receive_observer)(const ppu_context*);
}
namespace {
constexpr unsigned cap=512, block_bytes=8192, ring_bytes=block_bytes*8;
struct Sample {uint64_t hash=0;uint32_t nonzero=0,finite=0,nonfinite=0;};
struct Record {
    uint64_t seq=0,tid=0,start_qpc=0,end_qpc=0,index_before=0,index_after=0;
    uint64_t mix_seq=0,wake_seq=0,batch_index=0,mix_qpc=0,wake_qpc=0,notify_qpc=0,native_index=0;
    uint32_t lr=0,state=0,engine=0,port=0,queue=0,ring=0,index_ea=0;
    uint32_t slot=0,destination=0,source=0,source_after=0,elapsed_us=0,status=0;
    int32_t room=0;uint32_t capacity=0,wait_result=UINT32_MAX;
    Sample source_sample,destination_sample,destination_second;
};
struct Slot {Record record;std::atomic<bool> ready{false};};
Slot producer[cap],consumer[cap];
std::atomic<unsigned> producer_next{0},consumer_next{0},producer_ready{0},consumer_ready{0};
std::atomic<uint64_t> port_geometry[8];
std::atomic<uint64_t> epoch{0};uint64_t frequency=0,delay_ticks=0;
std::atomic<bool> enabled{false},written{false};
char output[MAX_PATH*4];
#ifdef RR7_AUDIO_PERIOD_TEST
std::atomic<uint64_t> fake_qpc{0};
#endif
uint64_t clock_qpc(){
#ifdef RR7_AUDIO_PERIOD_TEST
    return ++fake_qpc;
#else
    LARGE_INTEGER q;QueryPerformanceCounter(&q);return uint64_t(q.QuadPart);
#endif
}
bool active(uint64_t q){auto e=epoch.load(std::memory_order_acquire);return enabled.load(std::memory_order_relaxed)&&e&&q>=e&&q-e>=delay_ticks;}
unsigned reserve(std::atomic<unsigned>& next){
    unsigned n=next.load(std::memory_order_relaxed);
    while(n<cap&&!next.compare_exchange_weak(n,n+1,std::memory_order_relaxed)){}
    return n;
}
/* VirtualQuery validates EVERY committed region in the full guest range.
 * ReadProcessMemory provides a safe failure result if protection changes after
 * validation; no SEH handler, page commitment, or guest read/write helper. */
bool readable(uint32_t ea,size_t bytes){
    uint64_t end=uint64_t(ea)+bytes;
    if(!vm_base||!ea||!bytes||end>0x100000000ULL||(ppu_vm_size&&end>ppu_vm_size))return false;
    uintptr_t p=(uintptr_t)vm_base+ea,finish=p+bytes;
    if(finish<p)return false;
    while(p<finish){MEMORY_BASIC_INFORMATION m{};
        if(!VirtualQuery((void*)p,&m,sizeof(m))||m.State!=MEM_COMMIT||
           (m.Protect&(PAGE_GUARD|PAGE_NOACCESS))||
           !(m.Protect&(PAGE_READONLY|PAGE_READWRITE|PAGE_WRITECOPY|
                         PAGE_EXECUTE_READ|PAGE_EXECUTE_READWRITE|PAGE_EXECUTE_WRITECOPY)))return false;
        uintptr_t region_end=(uintptr_t)m.BaseAddress+m.RegionSize;
        if(region_end<=p)return false;p=region_end<finish?region_end:finish;
    }return true;
}
bool read(uint32_t ea,void* out,size_t size){SIZE_T got=0;return readable(ea,size)&&
    ReadProcessMemory(GetCurrentProcess(),vm_base+uint64_t(ea),out,size,&got)&&got==size;}
uint32_t be32(const uint8_t* p){return uint32_t(p[0])<<24|uint32_t(p[1])<<16|uint32_t(p[2])<<8|p[3];}
uint64_t be64(const uint8_t* p){return uint64_t(be32(p))<<32|be32(p+4);}
bool index(uint32_t ea,uint64_t& value){uint8_t b[8];if(!read(ea,b,8))return false;value=be64(b);return true;}
bool sample(uint32_t ea,Sample& out){
    uint8_t bytes[block_bytes];if(!read(ea,bytes,sizeof(bytes)))return false;
    Sample v;v.hash=1469598103934665603ULL;
    for(auto b:bytes){v.hash^=b;v.hash*=1099511628211ULL;}
    for(unsigned i=0;i<sizeof(bytes);i+=4){uint32_t word=be32(bytes+i);
        if(word&0x7FFFFFFF)++v.nonzero;
        if((word&0x7F800000)==0x7F800000)++v.nonfinite;else ++v.finite;}
    out=v;return true;
}
void initialized(){uint64_t zero=0;epoch.compare_exchange_strong(zero,clock_qpc(),std::memory_order_release);}
void observe_producer(const ppu_context* c){
    if(!c||uint32_t(c->lr)!=0x391C30||c->gpr[31]>UINT32_MAX)return;
    uint64_t start=clock_qpc();if(!active(start)||producer_next.load(std::memory_order_relaxed)>=cap)return;
    uint32_t state=uint32_t(c->gpr[31]);uint8_t state_bytes[0x50];
    if(!read(state,state_bytes,sizeof(state_bytes)))return;
    uint32_t queue=be32(state_bytes+0x10);
    if(!queue||c->gpr[3]!=queue)return;
    unsigned n=reserve(producer_next);if(n>=cap)return;
    Record r;r.seq=n;r.start_qpc=start;r.tid=c->thread_id;r.lr=uint32_t(c->lr);
    r.state=state;r.queue=queue;r.port=be32(state_bytes+4);r.ring=be32(state_bytes+8);
    r.index_ea=be32(state_bytes+12);r.engine=be32(state_bytes);
    /* Identity guards passed. Invalid later ranges are retained explicitly. */
    if(r.port<8&&port_geometry[r.port].load(std::memory_order_acquire)==
         (uint64_t(r.ring)<<32|r.index_ea)&&readable(r.ring,ring_bytes)&&readable(r.index_ea,8)&&
         c->gpr[29]<=UINT32_MAX&&c->gpr[29]>=r.ring&&
         c->gpr[29]<uint64_t(r.ring)+ring_bytes&&((c->gpr[29]-r.ring)%block_bytes)==0){
        r.status|=1;r.destination=uint32_t(c->gpr[29]);r.slot=(r.destination-r.ring)/block_bytes;
        uint8_t engine[0xD8];
        if(read(r.engine,engine,sizeof(engine))){r.source=be32(engine+0x64);r.elapsed_us=be32(engine+0xD4);r.status|=2;}
        if(index(r.index_ea,r.index_before))r.status|=4;
        if(sample(r.source,r.source_sample))r.status|=8;
        if(sample(r.destination,r.destination_sample))r.status|=16;
        if(sample(r.destination,r.destination_second))r.status|=32;
        if(index(r.index_ea,r.index_after))r.status|=64;
        uint8_t source_after[4];if(uint64_t(r.engine)+0x68<=0x100000000ULL&&read(r.engine+0x64,source_after,4)){r.source_after=be32(source_after);r.status|=128;}
    }
    r.end_qpc=clock_qpc();producer[n].record=r;
    producer[n].ready.store(true,std::memory_order_release);producer_ready.fetch_add(1,std::memory_order_release);
}
uint32_t observe_consumer(const audio_period_observation* o){
    if(consumer_next.load(std::memory_order_relaxed)>=cap)return 0;
    if(!o||o->channels!=8||o->blocks!=8||o->port>=8||o->slot>=8||
       uint64_t(o->ring_ea)+ring_bytes>0x100000000ULL||!readable(o->ring_ea,ring_bytes)||!readable(o->index_ea,8))return 0;
    port_geometry[o->port].store(uint64_t(o->ring_ea)<<32|o->index_ea,std::memory_order_release);
    uint64_t start=clock_qpc();if(!active(start)||consumer_next.load(std::memory_order_relaxed)>=cap)return 0;
    unsigned n=reserve(consumer_next);if(n>=cap)return 0;
    Record r;r.seq=n;r.tid=GetCurrentThreadId();r.start_qpc=start;
    r.port=o->port;r.ring=o->ring_ea;r.index_ea=o->index_ea;r.slot=o->slot;
    r.destination=o->ring_ea+o->slot*block_bytes;r.source=r.destination;
    r.native_index=o->native_read_index;r.room=o->backend_room;r.capacity=o->backend_capacity;
    r.wait_result=o->backend_wait_result;
    r.mix_seq=o->mix_sequence;r.wake_seq=o->wake_sequence;r.batch_index=o->batch_index;
    r.mix_qpc=o->mix_qpc;r.wake_qpc=o->wake_qpc;r.notify_qpc=o->preceding_notification_qpc;
    r.status=1;if(index(r.index_ea,r.index_before))r.status|=4;
    if(sample(r.source,r.source_sample))r.status|=8;
    consumer[n].record=r;return n+1;
}
void consumer_finished(uint32_t token){
    if(!token||token>cap)return;auto& slot=consumer[token-1];
    if(slot.ready.load(std::memory_order_relaxed))return;
    auto& r=slot.record;if(index(r.index_ea,r.index_after))r.status|=64;
    r.end_qpc=clock_qpc();slot.ready.store(true,std::memory_order_release);
    consumer_ready.fetch_add(1,std::memory_order_release);
}
void print_sample(FILE* f,const Sample& s){fprintf(f,"{\"hash_fnv64\":\"%016llX\",\"nonzero\":%u,\"finite\":%u,\"nonfinite\":%u}",
    (unsigned long long)s.hash,s.nonzero,s.finite,s.nonfinite);}
void print_record(FILE* f,const Record& r){
    fprintf(f,"{\"seq\":%llu,\"thread\":%llu,\"start_qpc\":%llu,\"end_qpc\":%llu,\"lr\":%u,\"state\":%u,\"engine\":%u,\"queue\":%u,\"port\":%u,\"ring_ea\":%u,\"index_ea\":%u,\"slot\":%u,\"destination_ea\":%u,\"source_ea\":%u,\"source_after_ea\":%u,\"elapsed_us\":%u,\"status_bits\":%u,\"guest_index_before\":%llu,\"guest_index_after\":%llu,\"native_index\":%llu,\"mix_sequence\":%llu,\"wake_sequence\":%llu,\"batch_index\":%llu,\"mix_qpc\":%llu,\"wake_qpc\":%llu,\"preceding_notification_qpc\":%llu,\"backend_room\":%d,\"backend_capacity\":%u,\"source_sample\":",
       (unsigned long long)r.seq,(unsigned long long)r.tid,(unsigned long long)r.start_qpc,(unsigned long long)r.end_qpc,
       r.lr,r.state,r.engine,r.queue,r.port,r.ring,r.index_ea,r.slot,r.destination,r.source,r.source_after,r.elapsed_us,r.status,
       (unsigned long long)r.index_before,(unsigned long long)r.index_after,(unsigned long long)r.native_index,
       (unsigned long long)r.mix_seq,(unsigned long long)r.wake_seq,(unsigned long long)r.batch_index,
       (unsigned long long)r.mix_qpc,(unsigned long long)r.wake_qpc,(unsigned long long)r.notify_qpc,r.room,r.capacity);
    print_sample(f,r.source_sample);fprintf(f,",\"backend_wait_result\":%u,\"destination_sample\":",r.wait_result);print_sample(f,r.destination_sample);
    fprintf(f,",\"destination_second_sample\":");print_sample(f,r.destination_second);
    fprintf(f,",\"destination_scan_changed\":%s,\"source_pointer_changed\":%s,\"source_matches_destination_observation\":%s}",
       (r.status&48)==48&&r.destination_sample.hash!=r.destination_second.hash?"true":"false",
       (r.status&130)==130&&r.source!=r.source_after?"true":"false",
       (r.status&24)==24&&r.source_sample.hash==r.destination_sample.hash?"true":"false");
}
bool write_snapshot(){
    if(producer_ready.load(std::memory_order_acquire)!=cap||consumer_ready.load(std::memory_order_acquire)!=cap)return false;
    for(unsigned i=0;i<cap;++i)if(!producer[i].ready.load(std::memory_order_acquire)||!consumer[i].ready.load(std::memory_order_acquire))return false;
    char temp[sizeof(output)+8];snprintf(temp,sizeof(temp),"%s.tmp",output);
    FILE* f=fopen(temp,"wb");if(!f)return false;
    fprintf(f,"{\"complete\":true,\"capacity_each\":512,\"qpc_frequency\":%llu,\"epoch_qpc\":%llu,\"gate_ticks\":%llu,\"source_elf_sha256\":\"689f9704ee9dbd982c48de646f07d69c193a46513d75b6f95f20a206c7754831\",\"consumer_sample_site\":\"post_mix_pre_clear\",\"producer_site\":\"next_q2_entry_LR391C30_after_voice_callbacks\",\"status_bits\":{\"geometry\":1,\"engine\":2,\"index_before\":4,\"source_scan\":8,\"destination_scan\":16,\"second_destination_scan\":32,\"index_after\":64,\"source_after_pointer\":128},\"producer\":[",
      (unsigned long long)frequency,(unsigned long long)epoch.load(std::memory_order_acquire),(unsigned long long)delay_ticks);
    for(unsigned i=0;i<cap;++i){if(i)fputc(',',f);print_record(f,producer[i].record);}fprintf(f,"],\"consumer\":[");
    for(unsigned i=0;i<cap;++i){if(i)fputc(',',f);print_record(f,consumer[i].record);}fprintf(f,"]}\n");
    bool ok=!ferror(f);if(fclose(f))ok=false;
    if(ok)ok=MoveFileExA(temp,output,MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH)!=0;
    if(ok)written.store(true,std::memory_order_release);return ok;
}
DWORD WINAPI collector(void*){
    /* Collector alone waits and writes files. Neither producer nor mixer waits,
     * logs, allocates, sends a guest event, or signals an observer event. */
    while(enabled.load(std::memory_order_acquire)&&!written.load(std::memory_order_acquire)){
        if(write_snapshot())break;Sleep(25);
    }return 0;
}
}
extern "C" void rr7_register_audio_period_observer(void){
    const char* path=getenv("RR7_AUDIO_PERIOD_JSON");if(!path||!*path||strlen(path)>=sizeof(output))return;
    if(enabled.load(std::memory_order_relaxed))return;
    LARGE_INTEGER f;QueryPerformanceFrequency(&f);frequency=uint64_t(f.QuadPart);
    unsigned long delay=45000;const char* ms=getenv("RR7_AUDIO_PERIOD_START_MS");
    if(ms&&*ms){char* end=nullptr;unsigned long v=strtoul(ms,&end,10);if(end&&!*end&&v<=3600000)delay=v;}
    delay_ticks=frequency*delay/1000;strcpy(output,path);
    enabled.store(true,std::memory_order_release);
    HANDLE thread=CreateThread(nullptr,0,collector,nullptr,0,nullptr);
    if(!thread){enabled.store(false,std::memory_order_release);return;}CloseHandle(thread);
    cellAudio_period_observer_init=initialized;
    cellAudio_period_observer_begin=observe_consumer;
    cellAudio_period_observer_end=consumer_finished;
    sys_event_queue_receive_observer=observe_producer;
}
