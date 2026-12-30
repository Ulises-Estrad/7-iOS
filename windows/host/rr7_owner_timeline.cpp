/* Isolated default-off owner observation. No guest writes or new GPU work. */
#include <ps3emu/rr7_owner_timeline.h>
#include <windows.h>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace {
constexpr unsigned ROWS=2048, FOREIGN=16;
const char* phases[RR7_O_PHASES]={"kick_wait","message_pump","guest_callback",
    "fifo_drain","fifo_lock_acquire","fetch_span_validation","coherent_copy_and_BE",
    "normal_packet_dispatch","verified_completion","backend_present"};
const char* counters[RR7_OC_COUNTERS]={"header_hit","header_miss","parameter_hit",
    "parameter_uncached","fill_requested_bytes","fill_retained_bytes","flow_clip",
    "fead_clip","unknown_clip","uncached_runs","io_spans","validation_requested_bytes",
    "VirtualQuery_calls","query_or_protection_rejected","coherent_attempts","coherent_success_bytes",
    "release_lookahead_fill","terminal_link_fetch","acquire_blocked","acquire_satisfied",
    "kick_wait_signaled","kick_wait_timeout","kick_wait_other","message_count","ticks",
    "max_due_lateness_ms","callback_vblank","callback_flip","callback_user",
    "normal_packet_methods","flow_reset","retired_flip"};
const char* stop_names[]={"caught-up","flip","semaphore-acquire","no-io-mapping",
    "prepared-header-invalid","prepared-packet-invalid","incomplete-method",
    "incomplete-flip","invalid-flip-buffer","unmapped-flip-data","budget-exhausted","other"};
struct Metric { uint64_t calls,ticks,min,max; };
struct Sampling { uint64_t seen=0,selected=0,skipped=0; };
struct Row { uint64_t begin,end; Metric metric[RR7_O_PHASES];
    uint64_t count[RR7_OC_COUNTERS],stop[12]; uint32_t get,put,flip,drains; };
struct ForeignSlot { std::atomic<unsigned> ready{0}; unsigned tid=0;
    std::atomic<uint64_t> attempts[RR7_OK_KINDS]{},success[RR7_OK_KINDS]{}; };
struct State {
    std::atomic<bool> enabled{false},running{false};
    bool initialized=false,started=false,closing=false,written=false,row_open=false;
    bool sample_mode=false;
    unsigned sample_stride=1;
    Sampling sampling[RR7_O_PHASES]{};
    unsigned owner=0,n=0,cap=ROWS,limit=65536,duration=5000,depth=0,maxdepth=0,reason=0;
    uint64_t frequency=0,start=0,end=0,last_poll=0,accepted=0,completed=0;
    unsigned gate_calls=0,clock_fail=0,foreign_overflow=0,overflow=0,protocol_error=0;
    char path[512]{},gate[512]{};
    Row rows[ROWS]{};
    ForeignSlot foreign[FOREIGN];
    std::atomic<unsigned> next_foreign{0},foreign_refused{0};
    uint64_t start_user=0,start_kernel=0,end_user=0,end_kernel=0;
    bool start_times_valid=false,end_times_valid=false;
} s;
thread_local bool owner_thread=false;
thread_local int foreign_slot=-2;
struct Errors { DWORD last; int error; Errors():last(GetLastError()),error(errno){}
    ~Errors(){errno=error;SetLastError(last);} };
uint64_t qpc(){LARGE_INTEGER v; if(!QueryPerformanceCounter(&v)||v.QuadPart<0){++s.clock_fail;return 0;}
    return static_cast<uint64_t>(v.QuadPart);}
uint64_t ft(FILETIME x){return (uint64_t(x.dwHighDateTime)<<32)|x.dwLowDateTime;}
bool times(uint64_t& user,uint64_t& kernel){FILETIME c,e,k,u;
    if(!GetThreadTimes(GetCurrentThread(),&c,&e,&k,&u))return false;
    user=ft(u);kernel=ft(k);return true;}
bool number(const char* name,unsigned fallback,unsigned lo,unsigned hi,unsigned& v){
    const char* t=std::getenv(name);if(!t){v=fallback;return true;}
    if(!*t||*t=='-')return false;char* end=nullptr;errno=0;
    unsigned long long x=std::strtoull(t,&end,10);
    if(errno||!end||*end||x<lo||x>hi)return false;v=unsigned(x);return true;}
bool current(){return owner_thread&&s.running.load(std::memory_order_relaxed)&&s.row_open&&(!s.closing||s.sample_mode);}
bool sampled_phase(unsigned phase){return phase==RR7_O_VALIDATION||phase==RR7_O_COHERENT_COPY_BE||phase==RR7_O_DISPATCH_PACKET;}
void add(uint64_t& x,uint64_t n){if(n>UINT64_MAX-x){x=UINT64_MAX;++s.overflow;}else x+=n;}
void write_sampling(FILE* f){
    if(!s.sample_mode)return;
    std::fprintf(f,"\"sample_stride\":%u,\"sampled_phase_indices\":[%u,%u,%u],\n",
        s.sample_stride,unsigned(RR7_O_VALIDATION),unsigned(RR7_O_COHERENT_COPY_BE),unsigned(RR7_O_DISPATCH_PACKET));
    std::fprintf(f,"\"sampling_policy\":\"Independent collection-wide owner begin ordinals per phase; select ordinal 1 then 1+N,1+2N for the three sampled phases; coarse phases request every ordinal. Selection additionally requires open-row protocol, remaining scope budget and successful start QPC. No scaled or extrapolated times.\",\n");
    std::fprintf(f,"\"phase_sampling_seen_selected_skipped\":[");
    for(unsigned i=0;i<RR7_O_PHASES;++i){const auto&x=s.sampling[i];
        std::fprintf(f,"%s[%llu,%llu,%llu]",i?",":"",(unsigned long long)x.seen,
            (unsigned long long)x.selected,(unsigned long long)x.skipped);}
    std::fprintf(f,"],\"counter_coverage\":\"Owner counts, max values and drain-stop snapshots cover every open outer row, including after scope-cap timing acceptance stops; counts are not sampled. Duration is checked only at outer boundaries and can overrun.\",\n");
}
void write(){
    if(s.written)return;s.written=true;
    /* Stop foreign acceptance before snapshots. Already entered increments may
     * finish; per-field atomic snapshots are explicitly not one instant. */
    s.running.store(false,std::memory_order_release);s.enabled.store(false,std::memory_order_release);
    FILE* f=std::fopen(s.path,"wbx");if(!f)return;
    std::fprintf(f,"{\n\"schema\":%u,\"complete\":%s,\"owner_tid\":%u,\"owner_role\":\"frame_clock initialization\",\"frequency\":%llu,\"start_qpc\":%llu,\"end_qpc\":%llu,\"requested_duration_ms\":%u,\"row_cap\":%u,\"scope_limit\":%u,\"accepted_scopes\":%llu,\"completed_scopes\":%llu,\"open_scopes\":%u,\"max_depth\":%u,\"stop\":\"%s\",\"gate_calls\":%u,\"clock_failures\":%u,\"counter_overflow\":%u,\"protocol_errors\":%u,\n",
        s.sample_mode?2u:1u,s.depth==0&&!s.protocol_error&&!s.clock_fail?"true":"false",s.owner,(unsigned long long)s.frequency,
        (unsigned long long)s.start,(unsigned long long)s.end,s.duration,s.cap,s.limit,
        (unsigned long long)s.accepted,(unsigned long long)s.completed,s.depth,s.maxdepth,
        s.reason==1?"duration":s.reason==2?"row_cap":s.reason==3?"scope_limit":"protocol",s.gate_calls,s.clock_fail,s.overflow,s.protocol_error);
    write_sampling(f);
    std::fprintf(f,"\"thread_cpu_100ns\":{\"start_valid\":%s,\"end_valid\":%s,\"start_user\":%llu,\"end_user\":%llu,\"start_kernel\":%llu,\"end_kernel\":%llu},\n",
        s.start_times_valid?"true":"false",s.end_times_valid?"true":"false",
        (unsigned long long)s.start_user,(unsigned long long)s.end_user,
        (unsigned long long)s.start_kernel,(unsigned long long)s.end_kernel);
    auto names=[&](const char* key,const char*const* v,unsigned n){std::fprintf(f,"\"%s\":[",key);
        for(unsigned i=0;i<n;++i)std::fprintf(f,"%s\"%s\"",i?",":"",v[i]);std::fprintf(f,"],\n");};
    names("phases",phases,RR7_O_PHASES);names("counters",counters,RR7_OC_COUNTERS);names("drain_stops",stop_names,12);
    std::fprintf(f,"\"rows\":[\n");
    for(unsigned i=0;i<s.n;++i){const Row& r=s.rows[i];std::fprintf(f,"%s{\"begin\":%llu,\"end\":%llu,\"get\":%u,\"put\":%u,\"flip_serial\":%u,\"drains\":%u,\"metrics_calls_ticks_min_max\":[",i?",\n":"",
        (unsigned long long)r.begin,(unsigned long long)r.end,r.get,r.put,r.flip,r.drains);
        for(unsigned j=0;j<RR7_O_PHASES;++j){const auto&m=r.metric[j];std::fprintf(f,"%s[%llu,%llu,%llu,%llu]",j?",":"",(unsigned long long)m.calls,(unsigned long long)m.ticks,(unsigned long long)m.min,(unsigned long long)m.max);}
        std::fprintf(f,"],\"counts\":[");for(unsigned j=0;j<RR7_OC_COUNTERS;++j)std::fprintf(f,"%s%llu",j?",":"",(unsigned long long)r.count[j]);
        std::fprintf(f,"],\"stop_counts\":[");for(unsigned j=0;j<12;++j)std::fprintf(f,"%s%llu",j?",":"",(unsigned long long)r.stop[j]);std::fprintf(f,"]}");}
    std::fprintf(f,"\n],\"foreign_kick_fields_non_atomic_cohort\":[");
    bool first=true;for(unsigned i=0;i<FOREIGN;++i){auto& x=s.foreign[i];if(x.ready.load(std::memory_order_acquire)!=2)continue;
        std::fprintf(f,"%s{\"tid\":%u,\"label_attempts\":%llu,\"label_success\":%llu,\"ref_dry_attempts\":%llu,\"ref_dry_success\":%llu}",first?"":",",x.tid,
            (unsigned long long)x.attempts[0].load(),(unsigned long long)x.success[0].load(),(unsigned long long)x.attempts[1].load(),(unsigned long long)x.success[1].load());first=false;}
    std::fprintf(f,"],\"foreign_slot_refused\":%u,\"coverage\":\"owner outer iterations and named source boundaries; nested times overlap; coherent copy includes BE conversion; packet dispatch includes backend work; foreign counters are per-field snapshots and source roles, not thread names; GetThreadTimes endpoints cover collector overhead; no per-word clocks or inferred GPU idle\"}\n",s.foreign_refused.load());
    std::fclose(f);
}
}
extern "C" void rr7_owner_init(){
    if(s.initialized)return;s.initialized=true;
    Errors preserve;
    const char* p=std::getenv("RR7_OWNER_TIMELINE_PATH");if(!p||!*p||std::strlen(p)>=sizeof s.path)return;
    const char* g=std::getenv("RR7_OWNER_TIMELINE_GATE");
    if(!g||!*g||std::strlen(g)>=sizeof s.gate||
       !number("RR7_OWNER_TIMELINE_MS",5000,1,60000,s.duration)||
       !number("RR7_OWNER_TIMELINE_ROWS",ROWS,1,ROWS,s.cap)||
       !number("RR7_OWNER_TIMELINE_SCOPES",65536,1,262144,s.limit))return;
    /* Explicit presence opts into schema2. Absent setting preserves schema1. */
    if(std::getenv("RR7_OWNER_TIMELINE_SAMPLE_STRIDE")){
        s.sample_mode=true;
        if(!number("RR7_OWNER_TIMELINE_SAMPLE_STRIDE",1,1,65536,s.sample_stride))return;
    }
    LARGE_INTEGER f;if(!QueryPerformanceFrequency(&f)||f.QuadPart<=0)return;
    s.frequency=uint64_t(f.QuadPart);s.owner=GetCurrentThreadId();owner_thread=true;
    std::strcpy(s.path,p);std::strcpy(s.gate,g);s.enabled.store(true,std::memory_order_release);
}
extern "C" void rr7_owner_outer_begin(){
    if(!owner_thread||!s.enabled.load(std::memory_order_relaxed))return;Errors preserve;
    if(s.row_open){++s.protocol_error;s.reason=4;s.closing=true;return;}
    uint64_t now=qpc();if(!now)return;
    if(!s.started){if(s.last_poll&&now-s.last_poll<s.frequency/4)return;s.last_poll=now;
        ++s.gate_calls;DWORD a=GetFileAttributesA(s.gate);
        if(a==INVALID_FILE_ATTRIBUTES||(a&FILE_ATTRIBUTE_DIRECTORY))return;
        s.started=true;s.start=now;s.start_times_valid=times(s.start_user,s.start_kernel);
        s.running.store(true,std::memory_order_release);}
    if((now-s.start)*1000/s.frequency>=s.duration){s.reason=1;s.closing=true;}
    if(s.n>=s.cap){s.reason=2;s.closing=true;}
    if(s.closing){s.end=now;s.end_times_valid=times(s.end_user,s.end_kernel);write();return;}
    s.rows[s.n].begin=now;++s.n;s.row_open=true;
}
extern "C" void rr7_owner_outer_end(){
    if(!owner_thread||!s.enabled.load(std::memory_order_relaxed)||!s.row_open)return;Errors preserve;
    s.end=qpc();s.rows[s.n-1].end=s.end;s.row_open=false;
    if(s.depth){++s.protocol_error;s.reason=4;s.closing=true;}
    if(s.end&&(s.end-s.start)*1000/s.frequency>=s.duration){s.closing=true;if(!s.reason)s.reason=1;}
    if(s.n>=s.cap){s.closing=true;if(!s.reason)s.reason=2;}
    if(s.closing){s.end_times_valid=times(s.end_user,s.end_kernel);write();}
}
extern "C" rr7_owner_scope rr7_owner_begin(unsigned phase){
    rr7_owner_scope t{0,phase,0};if(!current()||phase>=RR7_O_PHASES)return t;Errors preserve;
    if(s.sample_mode){
        auto&x=s.sampling[phase];
        if(x.seen==UINT64_MAX){++s.overflow;add(x.skipped,1);return t;}
        ++x.seen;
        if(s.closing||(sampled_phase(phase)&&(x.seen-1)%s.sample_stride!=0)){
            add(x.skipped,1);return t;
        }
    }
    if(s.accepted>=s.limit){s.reason=3;s.closing=true;
        if(s.sample_mode)add(s.sampling[phase].skipped,1);return t;}
    t.start=qpc();if(!t.start){if(s.sample_mode)add(s.sampling[phase].skipped,1);return t;}
    t.valid=1;++s.accepted;++s.depth;
    if(s.sample_mode)add(s.sampling[phase].selected,1);
    if(s.depth>s.maxdepth)s.maxdepth=s.depth;return t;
}
extern "C" void rr7_owner_end(rr7_owner_scope t){
    if(!t.valid||!owner_thread)return;Errors preserve;
    if(!s.row_open||!s.depth||t.phase>=RR7_O_PHASES){++s.protocol_error;return;}
    uint64_t now=qpc(),d=now>=t.start?now-t.start:0;auto&m=s.rows[s.n-1].metric[t.phase];
    ++m.calls;add(m.ticks,d);if(m.calls==1||d<m.min)m.min=d;if(d>m.max)m.max=d;
    ++s.completed;--s.depth;
}
extern "C" void rr7_owner_count(unsigned id,uint64_t n){if(current()&&id<RR7_OC_COUNTERS)add(s.rows[s.n-1].count[id],n);}
extern "C" void rr7_owner_max(unsigned id,uint64_t n){if(current()&&id<RR7_OC_COUNTERS){auto&x=s.rows[s.n-1].count[id];if(n>x)x=n;}}
extern "C" void rr7_owner_kick(unsigned kind,int ok){
    if(kind>=RR7_OK_KINDS||!s.running.load(std::memory_order_acquire))return;
    if(foreign_slot==-2){Errors preserve;unsigned i=s.next_foreign.fetch_add(1,std::memory_order_relaxed);
        if(i>=FOREIGN){foreign_slot=-1;s.foreign_refused.fetch_add(1);return;}
        foreign_slot=int(i);s.foreign[i].ready.store(1);s.foreign[i].tid=GetCurrentThreadId();s.foreign[i].ready.store(2,std::memory_order_release);}
    if(foreign_slot<0)return;auto&x=s.foreign[unsigned(foreign_slot)];x.attempts[kind].fetch_add(1,std::memory_order_relaxed);
    if(ok)x.success[kind].fetch_add(1,std::memory_order_relaxed);
}
extern "C" void rr7_owner_drain_stop(const char* why,uint32_t get,uint32_t put,uint32_t flip){
    if(!current())return;auto&r=s.rows[s.n-1];unsigned id=11;
    for(unsigned i=0;i<11;++i)if(std::strcmp(why,stop_names[i])==0){id=i;break;}
    ++r.drains;++r.stop[id];r.get=get;r.put=put;r.flip=flip;
}
