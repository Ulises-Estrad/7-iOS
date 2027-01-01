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
            SevenWaitPut();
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
    puts("PASS: 128 command bank handoffs and stalled reader timeout");
}
