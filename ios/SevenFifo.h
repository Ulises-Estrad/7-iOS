// Included by cellGcmSys.c and the standalone publication test.
#include <pthread.h>
#include <stdint.h>
#include <time.h>

static pthread_mutex_t publication = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t consumed = PTHREAD_COND_INITIALIZER;
static int pending;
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
    int rc = 0;
    while (pending && !rc)
        rc = pthread_cond_timedwait(&consumed, &publication, &limit);
    int done = !pending;
    pending = 0;
    pthread_mutex_unlock(&publication);
    return done;
}
