#include <assert.h>
#include <stdio.h>
#include "SevenFifo.h"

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
            struct timespec delay = {0, 100000};
            nanosleep(&delay, NULL);
        }
    }
}

int main(void) {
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
