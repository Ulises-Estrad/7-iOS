#include <assert.h>
#include <stdio.h>
#include "SevenFifo.h"
#include "SevenReady.h"

enum { N = 128 };
static unsigned label, link, frames;
static void *ticker(void *arg) {
    (void)arg;
    for (;;) {
        pthread_mutex_lock(&publication);
        if (pending) {
            assert(link == publishedPut && label == 0);
            label = 1;
            ++frames;
            SevenDrainFinished(link);
            if (frames == N) return NULL;
        } else {
            pthread_mutex_unlock(&publication);
            SevenWaitPut(seven_now_ns()+16666667);
        }
    }
}

int main(void) {
    for (uint64_t thread=0;thread<3;++thread)
        for (uint64_t a=0x200007fc;a<=0x20000804;a+=4)
            for (uint64_t v=0;v<4;++v)
                assert(seven_ready_label(thread,a,v)==(thread==1 && a==0x20000800 && v==1));
    assert(!seven_ready_label(1,0x120000800ull,1));
    assert(!seven_ready_label(1,0x20000800u,0x100000001ull));
    unsigned phase=0;
    uint64_t tick=12345678900000ull, start=tick;
    for (unsigned i=1;i<=216000;i++) {
        tick=seven_next_tick(tick,&phase);
        assert(tick==start+(i*1000000000ull+59)/60);
        assert(!seven_poll_ns(tick,tick) && !seven_poll_ns(tick+1,tick));
        assert(seven_poll_ns(tick-1,tick)==1 && seven_poll_ns(tick-3000000,tick)==2000000);
    }
    assert(tick-start==3600000000000ull);
    assert(SevenWaitPut(start-1)>0);
    pthread_t worker;
    assert(!pthread_create(&worker, NULL, ticker, NULL));
    for (unsigned i = 0; i < N; ++i) {
        SevenBeginPut();
        link = (i & 1) ? 0xCB12C0 : 0x1490004;
        label = 0;
        assert(SevenEndPut(link));
        assert(label == 1);
    }
    assert(!pthread_join(worker, NULL));
    SevenBeginPut();
    assert(!SevenEndPut(123));
    assert(!pthread_mutex_trylock(&publication));
    pthread_mutex_unlock(&publication);
    puts("PASS 216000 exact vblanks, 128 bank handoffs and stalled reader timeout");
}
