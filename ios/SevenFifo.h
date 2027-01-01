// Included by cellGcmSys.c and the standalone publication test.
#include <pthread.h>
#include <stdint.h>
#include <time.h>

static pthread_mutex_t publication = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t consumed = PTHREAD_COND_INITIALIZER;
static pthread_cond_t published = PTHREAD_COND_INITIALIZER;
static int pending;

// Guest submits can arrive between vertical blanks. Wake immediately for
// a fresh bank, with a timed poll for other writes to the FIFO.
#include "SevenClock.h"
uint64_t SevenWaitPut(uint64_t next_tick) {
    pthread_mutex_lock(&publication);
    if (!pending) {
        long remaining=seven_poll_ns(seven_now_ns(),next_tick);
        if (remaining) {
            // pthread's deadline uses real time. Only convert the bounded
            // relative wait. An overdue vblank never sleeps another 2 ms.
            struct timespec deadline;
            clock_gettime(CLOCK_REALTIME,&deadline);
            deadline.tv_nsec+=remaining;
            if (deadline.tv_nsec>=1000000000L) {
                deadline.tv_nsec-=1000000000L;
                ++deadline.tv_sec;
            }
            pthread_cond_timedwait(&published,&publication,&deadline);
        }
    }
    pthread_mutex_unlock(&publication);
    return seven_now_ns();
}
static uint32_t publishedPut;

// BC874 publishes PUT, BC880 clears the label that the GPU will signal.
// Do not let the ticker observe the first write without the second.
void SevenBeginPut(void) {
    pthread_mutex_lock(&publication);
}

static void SevenDrainFinished(uint32_t get) {
    if (pending && get == publishedPut) {
        pending = 0;
        pthread_cond_signal(&consumed);
    }
    pthread_mutex_unlock(&publication);
}

// Before BC894 recycles the other command bank, let the real FIFO reader
// follow the linking JUMP. Never move GET, synthesize a label or spin.
int SevenEndPut(uint32_t put) {
    struct timespec limit;
    clock_gettime(CLOCK_REALTIME, &limit);
    limit.tv_nsec += 100000000L;
    if (limit.tv_nsec >= 1000000000L) {
        limit.tv_nsec -= 1000000000L;
        ++limit.tv_sec;
    }
    publishedPut = put;
    pending = 1;
    pthread_cond_signal(&published);
    int rc = 0;
    while (pending && !rc)
        rc = pthread_cond_timedwait(&consumed, &publication, &limit);
    int done = !pending;
    pending = 0;
    pthread_mutex_unlock(&publication);
    return done;
}
