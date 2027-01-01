#include "spu_context.h"
#include <assert.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

enum { workers=12, contexts=96 };
static spu_context *jobs;

// More contenders than the old eight slots. Migrate every context to a
// different thread halfway through and recheck its queue and tag state.
static void *transfer(void *arg) {
    unsigned id=(unsigned)(uintptr_t)arg;
    unsigned phase=id/workers;
    for (unsigned i=(id+phase)%workers; i<contexts; i+=workers) {
        spu_context *ctx=&jobs[i];
        mfc_engine *m=mfc_for(ctx);
        if (!phase) {
            assert(m->queue_count==0 && m->tag_completed==UINT32_MAX);
            for (unsigned j=0;j<MFC_QUEUE_DEPTH;++j) {
                m->queue[j].ea=UINT64_C(0x123400000000) + 256*i + j;
                m->queue[j].active=1;
                m->queue_count++;
            }
            m->tag_completed=0x10000u+i;
        } else {
            assert(m->queue_count==MFC_QUEUE_DEPTH && m->tag_completed==0x10000u+i);
            for (unsigned j=0;j<MFC_QUEUE_DEPTH;++j) {
                assert(m->queue[j].ea==UINT64_C(0x123400000000) + 256*i + j);
                assert(m->queue[j].active==1);
            }
            spu_context_init(ctx,i);
            assert(mfc_for(ctx)->tag_completed==UINT32_MAX && !mfc_for(ctx)->queue_count);
            for (unsigned j=0;j<MFC_QUEUE_DEPTH;++j) assert(!mfc_for(ctx)->queue[j].active);
        }
    }
    return NULL;
}

int main(void) {
    jobs=calloc(contexts,sizeof *jobs);
    assert(jobs);
    for (unsigned i=0;i<contexts;++i) spu_context_init(&jobs[i],i);
    for (unsigned n=0;n<2;++n) {
        pthread_t threads[workers];
        for (uintptr_t i=0;i<workers;++i)
            assert(!pthread_create(&threads[i],NULL,transfer,(void*)(i+n*workers)));
        for (unsigned i=0;i<workers;++i) assert(!pthread_join(threads[i],NULL));
    }
    free(jobs);
    puts("PASS 96 private DMA queues across 12 workers, migration and reset");
    return 0;
}
