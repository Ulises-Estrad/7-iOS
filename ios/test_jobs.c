#include <assert.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "spu_lifted_job.h"
#include "SevenWorkers.h"

// Exercise the byte cache against a predictable test function. The device
// keeps using the SDK's program registry and fingerprint implementation.
static uint64_t stamp(const void *data,size_t size) {
    const uint8_t *bytes=data;
    uint64_t value=0;
    for (size_t i=0;i<size;i++) value+=bytes[i];
    return value;
}
#define spu_workload_fingerprint stamp
#include "SevenProgram.h"
#undef spu_workload_fingerprint
static void programs(void) {
    rr7_image_table cache={0};
    uint8_t data[16384]={0};
    int hit;
    assert(!rr7_cached_fingerprint(&cache,data,sizeof data,&hit) && !hit);
    assert(!rr7_cached_fingerprint(&cache,data,sizeof data,&hit) && hit);
    for (unsigned i=0;i<sizeof data;i+=17) {
        data[i]=1;
        assert(rr7_cached_fingerprint(&cache,data,sizeof data,&hit)==1 && !hit);
        data[i]=0;
    }
    for (unsigned i=0;i<RR7_IMAGE_SLOTS;i++) free(atomic_load(&cache.slots[i]));
}
uint8_t *vm_base;
void (*g_spu_out_mbox_hook)(uint32_t,uint32_t,int,uint32_t);
void spu_thread_publish_ctx(uint32_t id,void *ctx) { assert(0); }
static unsigned completed;
void spu_coh_unregister(spu_context *ctx) {
    assert(ctx && ctx->ls==ctx->ls_store);
    ++completed;
}
int spu_run_with_halt(void (*entry)(spu_context*),spu_context *ctx) {
    entry(ctx);
    return 0;
}
static uint8_t initial[SPU_LS_SIZE], copy[SPU_LS_SIZE];
static spu_context owned;
static u128 reference[128];
static int first;
static void kernel(spu_context *ctx) {
    assert(ctx->ls==ctx->ls_store);
    assert(!memcmp(initial,ctx->ls,sizeof initial));
    if (first) memcpy(reference,ctx->gpr,sizeof reference);
    else assert(!memcmp(reference,ctx->gpr,sizeof reference));
    for (unsigned i=0;i<SPU_LS_SIZE;i+=37)
        ctx->ls[i]^=(uint8_t)(i+ctx->image_id);
    ctx->ls[SPU_LS_SIZE-1]^=0x77;
}
static void contexts(void) {
    for (unsigned n=1;n<=96;n++) {
        unsigned image=(n-1)%24+1;
        for (unsigned i=0;i<SPU_LS_SIZE;i++) initial[i]=(uint8_t)(n+i);
        memset(initial+0x2700,0,0x100);
        uint32_t r3[4]={0x40000000,0x49000000,0,1184};
        uint32_t *override=n%2?r3:NULL;
        memcpy(copy,initial,SPU_LS_SIZE);
        first=1;
        assert(!spu_run_lifted_job_abi(kernel,copy,0,image,1,override,NULL));
        first=0;
        spu_context_init(&owned,0);
        memcpy(owned.ls,initial,SPU_LS_SIZE);
        assert(!seven_job_abi(&owned,kernel,NULL,0,image,1,override,NULL));
        assert(!memcmp(owned.ls,copy,SPU_LS_SIZE));
    }
    assert(completed==192);
}

enum { JOBS=16384, SENDERS=4 };
static atomic_uint stop, ready, sent, hits[JOBS];
static unsigned items[JOBS];
static void consume(unsigned *p) {
    assert(p && p>=items && p<items+JOBS && *p==(unsigned)(p-items));
    assert(!atomic_fetch_add(&hits[*p],1));
}
static void *worker(void *unused) {
    atomic_fetch_add(&ready,1);
    unsigned n=0;
    while (!atomic_load(&stop)) {
        unsigned *p=seven_next_task(++n%5 ? 1000000L : 1L);
        if (p) consume(p);
    }
    return NULL;
}
static void *sender(void *ptr) {
    unsigned sentHere=0;
    for (unsigned i=*(unsigned*)ptr;i<JOBS;i+=SENDERS) {
        items[i]=i;
        if (seven_handoff(&items[i])) ++sentHere;
        else consume(&items[i]); // simulate independent fresh worker
        if (i%128<SENDERS) nanosleep(&(struct timespec){0,200000},NULL);
    }
    atomic_fetch_add(&sent,sentHere);
    return NULL;
}
int main(void) {
    programs();
    contexts();
    assert(!seven_handoff(items));
    assert(!seven_next_task(1000L));
    pthread_t pool[SEVEN_IDLE_WORKERS],producers[SENDERS];
    unsigned start[SENDERS];
    for (unsigned i=0;i<SEVEN_IDLE_WORKERS;i++)
        assert(!pthread_create(&pool[i],NULL,worker,NULL));
    while (atomic_load(&ready)<SEVEN_IDLE_WORKERS)
        nanosleep(&(struct timespec){0,1000000},NULL);
    for (unsigned i=0;i<SENDERS;i++) {
        start[i]=i;
        assert(!pthread_create(&producers[i],NULL,sender,&start[i]));
    }
    for (unsigned i=0;i<SENDERS;i++) assert(!pthread_join(producers[i],NULL));
    atomic_store(&stop,1);
    for (unsigned i=0;i<SEVEN_IDLE_WORKERS;i++) assert(!pthread_join(pool[i],NULL));
    for (unsigned i=0;i<JOBS;i++) assert(atomic_load(&hits[i])==1);
    assert(atomic_load(&sent) && !seven_handoff(items));
    printf("PASS 96 SPU contexts and %d tasks, %u idle handoffs, zero lost or duplicated\n",
           JOBS,atomic_load(&sent));
}
