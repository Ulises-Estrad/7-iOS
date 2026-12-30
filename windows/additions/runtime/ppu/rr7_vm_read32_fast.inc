struct rr7_read32_spin_state { uint32_t last, n; };
static PPU_THREAD_LOCAL rr7_read32_spin_state rr7_read32_spin={0xffffffffu,0};
/* The process fixes environment settings before startup. All optional read
 * diagnostics and device/bounds exceptions retain the complete reference.
 * A single atomic function pointer selects the active handler; normal reads
 * pay no per-call mode, environment or instrumentation branch. */
using rr7_vm_read32_fn=uint32_t(*)(uint64_t,void*);
static uint32_t rr7_vm_read32_reference(uint64_t,void*);
static uint32_t rr7_vm_read32_fast(uint64_t,void*);
static uint32_t rr7_vm_read32_profile_reference(uint64_t,void*);
static uint32_t rr7_vm_read32_profile_guard(uint64_t,void*);
static uint32_t rr7_vm_read32_profile_fast(uint64_t,void*);
static std::atomic<rr7_vm_read32_fn> rr7_read32_active{rr7_vm_read32_reference};
static std::atomic<int> rr7_read32_override{-1},rr7_read32_measure{0};
static std::atomic<unsigned long long> rr7_read32_entries[3];
static int rr7_read32_configured,rr7_read32_diagnostics;
static void rr7_vm_read32_publish(void) {
    int mode=rr7_read32_override.load(std::memory_order_acquire);
    int enabled=mode>=0?mode:rr7_read32_configured;
    rr7_vm_read32_fn fn;
    if(rr7_read32_measure.load(std::memory_order_acquire))
        fn=!enabled?rr7_vm_read32_profile_reference:(rr7_read32_diagnostics?rr7_vm_read32_profile_guard:rr7_vm_read32_profile_fast);
    else fn=enabled&&!rr7_read32_diagnostics?rr7_vm_read32_fast:rr7_vm_read32_reference;
    rr7_read32_active.store(fn,std::memory_order_release);
}
static void __attribute__((constructor)) rr7_read32_init(void) {
    const char* e=getenv("RR7_VM_READ32_FAST");
    rr7_read32_configured=e && strcmp(e,"1")==0;
    const char* flags[]={"PPU_RWATCH","PPU_FORCE_READ_ADDR","PPU_FORCE_READ_VAL","PT","YDKJ_RWATCH","PPU_RVAL","PPU_HOTMAP","PPU_SPINBT"};
    for(unsigned i=0;i<sizeof(flags)/sizeof(flags[0]);++i)if(getenv(flags[i]))rr7_read32_diagnostics=1;
#ifdef VM_SAMPLE_READS
    rr7_read32_diagnostics=1;
#endif
    rr7_vm_read32_publish();
}
void rr7_vm_read32_set_mode(int mode) {
    rr7_read32_override.store(mode>=-1&&mode<=1?mode:-1,std::memory_order_release);rr7_vm_read32_publish();
}
void rr7_vm_read32_set_measure(int measure) {
    rr7_read32_measure.store(measure==1,std::memory_order_release);rr7_vm_read32_publish();
}
unsigned long long rr7_vm_read32_get_entries(unsigned path) {
    return path<3?rr7_read32_entries[path].load(std::memory_order_acquire):0;
}
static void __attribute__((noinline)) rr7_vm_read32_hotread_report(uint64_t a,uint32_t v) {
    uint32_t& n=rr7_read32_spin.n;
    if (((uint32_t)a & ~0xFFFu) == (VM_HLE_INJECT_BASE + 0x2000u)) {
              /* A spin on the GCM control block is a fence/FIFO wait. Print the
               * WHOLE block: put vs get says whether the RSX side is behind or
               * whether the guest never submitted, which is the difference
               * between a stalled pump and a command that never arrived. */
              extern uint8_t* vm_base;
              uint32_t pu = 0, ge = 0, rf = 0;
              if (vm_base) {
                  const uint8_t* c = vm_base + (VM_HLE_INJECT_BASE + 0x2000u);
                  pu = ((uint32_t)c[0]<<24)|((uint32_t)c[1]<<16)|((uint32_t)c[2]<<8)|c[3];
                  ge = ((uint32_t)c[4]<<24)|((uint32_t)c[5]<<16)|((uint32_t)c[6]<<8)|c[7];
                  rf = ((uint32_t)c[8]<<24)|((uint32_t)c[9]<<16)|((uint32_t)c[10]<<8)|c[11];
              }
              fprintf(stderr, "[HOTREAD] GCM control spin: put=0x%08X get=0x%08X "
                      "ref=0x%08X (addr 0x%08X)\n", pu, ge, rf, (uint32_t)a);
          } else fprintf(stderr, "[HOTREAD] spinning on 0x%08X (=0x%08X) guest cia=0x%08X lr=0x%08X\n", (uint32_t)a, __builtin_bswap32(v),
          g_active_ctx?(uint32_t)g_active_ctx->cia:0, g_active_ctx?(uint32_t)g_active_ctx->lr:0); n=0;
}
static uint32_t rr7_vm_read32_reference(uint64_t a, void* ra) { if (vm_oob((uint32_t)a,4)) return 0; ppu_rwatch_hit((uint32_t)a, 4, ra);
    if ((uint32_t)a < 0x10000u) ppu_null_read_report((uint32_t)a, 4, ra);
    /* Raw SPU problem state: reading the outbound mailbox POPS it, so that one
     * cannot be served out of memory. Everything else in the window the SPU
     * thread keeps current, so it falls through to the plain load. */
    if (spu_raw_is_reg((uint32_t)a)) { uint32_t _rv;
        if (spu_raw_reg_load((uint32_t)a, &_rv)) return _rv; }
    /* PPU_FORCE_READ_ADDR=<hex>: force reads of one address to PPU_FORCE_READ_VAL (default 0)
     * -- diagnostic to break a completion spin and see whether the game proceeds.
     * (From eeff394; dropped by the runtime/spu consolidation, restored here.) */
    { static int64_t _fa=-2; static uint32_t _fv=0;
      if(_fa==-2){ const char* e=getenv("PPU_FORCE_READ_ADDR"); _fa=e?(int64_t)strtoul(e,0,16):-1;
                   const char* ev=getenv("PPU_FORCE_READ_VAL"); _fv=ev?(uint32_t)strtoul(ev,0,16):0; }
      if (_fa>=0 && (uint32_t)a==(uint32_t)_fa) return _fv; }
    /* GCM_REFPOLL: read-driven RSX fence publication. A spin-read of the ref
     * register (GCM_CONTROL+8 = 0x03002008) advances one queued fence (paced
     * <=1/ms), so cellGcmFinish makes progress even when the 60 Hz present
     * ticker is starved during heavy boot load (fixes the [finspin] crawl).
     * Publish BEFORE the read so this poll observes the freshly-advanced ref. */
    /* Default ON (GCM_REFPOLL=0 disables): with only the 60 Hz ticker
     * publishing, LBP's asset loading -- thousands of fence-waits -- crawled
     * at ~28 fences/s (minutes-to-hours of [finspin]); read-driven pacing
     * publishes at up to 1/ms and the loading progresses ~35x faster. */
    if ((uint32_t)a == (VM_HLE_INJECT_BASE + 0x2008u)) { static int _rp=-1;
        if(_rp<0){ const char* e=getenv("GCM_REFPOLL"); _rp=(e&&*e=='0')?0:1; }
        if(_rp){ extern void cellGcm_ref_on_poll(void); cellGcm_ref_on_poll(); } }
    uint32_t v; memcpy(&v, vm_base + (uint32_t)a, 4);
    g_last_rd_addr = (uint32_t)a; g_last_rd_val = __builtin_bswap32(v);
#ifdef _WIN32
    /* PT report: the hunted truncated value is being READ BACK from a slot we saw
     * get truncated and never restored -> this read (about to free it) is the bug's
     * consumption; print the ORIGINAL truncating writer we recorded. */
    if (g_pt_val>=0 && g_last_rd_val==(uint32_t)g_pt_val) {
        for (int i=0;i<g_pt_n;i++) if (g_pt_live[i] && g_pt_addr[i]==(uint32_t)a) {
            static int _rn=0; if (_rn++<6) { char rb[300]; pt_bt(rb,300);
                fprintf(stderr,"[PT-HIT] persistent trunc [0x%08X]=0x%08X\n  TRUNCATED-BY:%s\n  READ-BACK-BY:%s\n",
                        (uint32_t)a,(uint32_t)g_pt_val, g_pt_bt[i], rb); }
            g_pt_live[i]=0; break; } }
#endif
    { static int64_t rw=-2; if (rw==-2) { const char* e=getenv("YDKJ_RWATCH"); rw=e?(int64_t)strtoul(e,0,0):-1; }
      if (rw>=0) { uint32_t ea=(uint32_t)a; if (ea>=(uint32_t)rw && ea<(uint32_t)rw+0x80) {
        static int _n=0; if (_n<40) {
          char ln[820]; int p=snprintf(ln,sizeof ln,"[RWATCH] read32 0x%08X = 0x%08X guest:", ea, __builtin_bswap32(v));
          void* bt[24]; unsigned short fr=RtlCaptureStackBackTrace(0,24,bt,0);
          int guest=0;
          for(int i=0;i<fr;i++){ uintptr_t tgt=(uintptr_t)bt[i]; uint32_t bg=0; uintptr_t bh=0;
            for(uint64_t k=0;k<function_table_count;k++){ uintptr_t h=(uintptr_t)function_table[k].func; if(h<=tgt&&h>bh){bh=h;bg=function_table[k].addr;} }
            if(bg&&(tgt-bh)<0x2000){ p+=snprintf(ln+p,sizeof(ln)-p," func_%08X+0x%llX",bg,(unsigned long long)(tgt-bh)); guest=1; } }
          /* Host-side reads (our HLE bitset walks) drown the budget; only
           * GUEST-attributed reads name the actual polling game code. */
          if (guest) { _n++; fprintf(stderr,"%s\n",ln); } } } } }
    /* PPU_RVAL=<hex>: catch where a value is READ FROM memory (its source loc) —
     * the complement to PPU_WVAL, to find the origin of the 0xC708C708 poison. */
    { static int64_t rv=-2; if (rv==-2){ const char* e=getenv("PPU_RVAL"); rv=e?(int64_t)strtoul(e,0,16):-1; }
      if (rv>=0 && __builtin_bswap32(v)==(uint32_t)rv) { static int _n=0; if(_n++<8){
        char* mb=(char*)GetModuleHandleA(0); void* bt[20]; unsigned short fr=RtlCaptureStackBackTrace(0,20,bt,0);
        char ln[820]; int p=snprintf(ln,sizeof ln,"[RVAL] read 0x%08X = 0x%08X guest:",(uint32_t)a,(uint32_t)rv);
        for(int i=0;i<fr && i<10;i++){ uintptr_t tgt=(uintptr_t)bt[i]; uint32_t bg=0; uintptr_t bh=0;
          for(uint64_t k=0;k<function_table_count;k++){ uintptr_t h=(uintptr_t)function_table[k].func; if(h<=tgt&&h>bh){bh=h;bg=function_table[k].addr;} }
          if(bg&&(tgt-bh)<0x1400) p+=snprintf(ln+p,sizeof(ln)-p," func_%08X+0x%llX",bg,(unsigned long long)(tgt-bh)); }
        fprintf(stderr,"%s\n",ln); } } }
#ifdef VM_SAMPLE_READS
    { static uint64_t c=0; if ((++c % 4000000ull)==0) fprintf(stderr, "[sample] read32 0x%08X = 0x%08X\n", (uint32_t)a, __builtin_bswap32(v)); }
#endif
    /* Frequency histogram (PPU_HOTMAP): find busy-loop polled addresses even
     * when the loop reads several addresses per iteration (so the consecutive
     * HOTREAD detector resets). Dumps the hottest addresses periodically. */
    { static int en=-1; if (en<0) en = getenv("PPU_HOTMAP") ? 1 : 0;
      if (en) { enum { NB=2048 }; static uint32_t addr[NB]; static uint32_t cnt[NB];
        static uint64_t tot=0; uint32_t ea=(uint32_t)a; uint32_t h=(ea>>2)&(NB-1);
        if (addr[h]!=ea){addr[h]=ea;cnt[h]=0;} cnt[h]++;
        if ((++tot % 20000000ull)==0) {
          uint32_t bi=0; for(uint32_t i=0;i<NB;i++) if(cnt[i]>cnt[bi]) bi=i;
          uint32_t b2=(bi+1)&(NB-1); for(uint32_t i=0;i<NB;i++) if(i!=bi && cnt[i]>cnt[b2]) b2=i;
          fprintf(stderr,"[HOTMAP] hottest read32: 0x%08X (%ux)  2nd: 0x%08X (%ux)\n",
                  addr[bi],cnt[bi],addr[b2],cnt[b2]);
          for(uint32_t i=0;i<NB;i++) cnt[i]=0; } } }
    /* Hot-poll detector: a thread spinning on the same address (e.g. a GCM FIFO
     * get-pointer / label waiting on RSX) reads it thousands of times in a row. */
    { uint32_t& last=rr7_read32_spin.last; uint32_t& n=rr7_read32_spin.n;
      if ((uint32_t)a==last) { if (++n==200000) { if (((uint32_t)a & ~0xFFFu) == (VM_HLE_INJECT_BASE + 0x2000u)) {
              /* A spin on the GCM control block is a fence/FIFO wait. Print the
               * WHOLE block: put vs get says whether the RSX side is behind or
               * whether the guest never submitted, which is the difference
               * between a stalled pump and a command that never arrived. */
              extern uint8_t* vm_base;
              uint32_t pu = 0, ge = 0, rf = 0;
              if (vm_base) {
                  const uint8_t* c = vm_base + (VM_HLE_INJECT_BASE + 0x2000u);
                  pu = ((uint32_t)c[0]<<24)|((uint32_t)c[1]<<16)|((uint32_t)c[2]<<8)|c[3];
                  ge = ((uint32_t)c[4]<<24)|((uint32_t)c[5]<<16)|((uint32_t)c[6]<<8)|c[7];
                  rf = ((uint32_t)c[8]<<24)|((uint32_t)c[9]<<16)|((uint32_t)c[10]<<8)|c[11];
              }
              fprintf(stderr, "[HOTREAD] GCM control spin: put=0x%08X get=0x%08X "
                      "ref=0x%08X (addr 0x%08X)\n", pu, ge, rf, (uint32_t)a);
          } else fprintf(stderr, "[HOTREAD] spinning on 0x%08X (=0x%08X) guest cia=0x%08X lr=0x%08X\n", (uint32_t)a, __builtin_bswap32(v),
          g_active_ctx?(uint32_t)g_active_ctx->cia:0, g_active_ctx?(uint32_t)g_active_ctx->lr:0); n=0;
#ifdef _WIN32
        /* PPU_SPINBT=<addr>: one-shot host backtrace when the read32 hot spin
         * is on the watched address -- names the guest function containing the
         * spin loop + its callers (resolve RVAs against the linker map). Same
         * mechanism as the read64 variant below; LBP's GPU-ref wait
         * (0x03002008) is a read32 spin. */
        { static int64_t wa=-2; if(wa==-2){const char*e=getenv("PPU_SPINBT"); wa=e?(int64_t)strtoul(e,0,0):-1;}
          if(wa>=0 && (uint32_t)a==(uint32_t)wa){ static int once=0; if(!once){ once=1;
            void* bt[28]; unsigned short fr=RtlCaptureStackBackTrace(0,28,bt,0);
            char* mb=(char*)GetModuleHandleA(0); char line[800]; int p=snprintf(line,sizeof line,"[SPINBT32 0x%08X] rva:",(uint32_t)a);
            for(int i=0;i<fr;i++) p+=snprintf(line+p,sizeof(line)-p," %llX",(unsigned long long)((char*)bt[i]-mb));
            fprintf(stderr,"%s\n",line); fflush(stderr); } } }
#endif
      } }
      else { last=(uint32_t)a; n=0; } }
    return __builtin_bswap32(v); }
static inline bool rr7_vm_read32_admitted(uint32_t ea) {
    return ea>=0x10000u && (!ppu_vm_size || (uint64_t)ea+4<=ppu_vm_size) &&
           !spu_raw_is_reg(ea) && ea!=(VM_HLE_INJECT_BASE+0x2008u);
}
static inline uint32_t rr7_vm_read32_plain(uint64_t a) {
    uint32_t ea=(uint32_t)a,v;memcpy(&v,vm_base+ea,4);
    g_last_rd_addr=ea;g_last_rd_val=__builtin_bswap32(v);
    uint32_t& last=rr7_read32_spin.last;uint32_t& n=rr7_read32_spin.n;
    if(ea==last) {if(++n==200000)rr7_vm_read32_hotread_report(a,v);}
    else {last=ea;n=0;}
    return __builtin_bswap32(v);
}
static uint32_t rr7_vm_read32_fast(uint64_t a,void* ra) {
    if(!rr7_vm_read32_admitted((uint32_t)a))return rr7_vm_read32_reference(a,ra);
    return rr7_vm_read32_plain(a);
}
static uint32_t rr7_vm_read32_profile_reference(uint64_t a,void* ra) {
    rr7_read32_entries[0].fetch_add(1,std::memory_order_relaxed);return rr7_vm_read32_reference(a,ra);
}
static uint32_t rr7_vm_read32_profile_guard(uint64_t a,void* ra) {
    rr7_read32_entries[2].fetch_add(1,std::memory_order_relaxed);return rr7_vm_read32_reference(a,ra);
}
static uint32_t rr7_vm_read32_profile_fast(uint64_t a,void* ra) {
    bool admitted=rr7_vm_read32_admitted((uint32_t)a);
    rr7_read32_entries[admitted?1:2].fetch_add(1,std::memory_order_relaxed);
    return admitted?rr7_vm_read32_plain(a):rr7_vm_read32_reference(a,ra);
}
uint32_t vm_read32(uint64_t a) {
    return rr7_read32_active.load(std::memory_order_acquire)(a,__builtin_return_address(0));
}
int rr7_vm_read32_get_mode(void) {
    int mode=rr7_read32_override.load(std::memory_order_acquire);
    return mode>=0?mode:rr7_read32_configured;
}
int rr7_vm_read32_is_measuring(void) {
    return rr7_read32_measure.load(std::memory_order_acquire);
}
int rr7_vm_read32_diagnostics_active(void) { return rr7_read32_diagnostics; }
