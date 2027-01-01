#pragma once
#include <pthread.h>
#include <time.h>

// A mailbox exists only while a finished worker is waiting. Never enqueue
// behind a running task, since its completion may depend on the new task.
// Busy workers leave the existing create-detach path completely available.
// Retain room for the next burst without setting a concurrency limit.
// Only parked workers occupy a mailbox and unused stacks expire in 0.5 s.
enum { SEVEN_IDLE_WORKERS=12 };
typedef struct {
    pthread_cond_t ready;
    void *job;
    int idle;
} SevenWorker;
#define SEVEN_EMPTY_WORKER {PTHREAD_COND_INITIALIZER,NULL,0}
static SevenWorker seven_workers[SEVEN_IDLE_WORKERS]={
    SEVEN_EMPTY_WORKER, SEVEN_EMPTY_WORKER, SEVEN_EMPTY_WORKER,
    SEVEN_EMPTY_WORKER, SEVEN_EMPTY_WORKER, SEVEN_EMPTY_WORKER,
    SEVEN_EMPTY_WORKER, SEVEN_EMPTY_WORKER, SEVEN_EMPTY_WORKER,
    SEVEN_EMPTY_WORKER, SEVEN_EMPTY_WORKER, SEVEN_EMPTY_WORKER
};
#undef SEVEN_EMPTY_WORKER
static pthread_mutex_t seven_mail_lock=PTHREAD_MUTEX_INITIALIZER;

static int seven_handoff(void *job) {
    if (!job) return 0;
    int sent=0;
    pthread_mutex_lock(&seven_mail_lock);
    for (unsigned i=0;i<SEVEN_IDLE_WORKERS;i++) {
        SevenWorker *w=&seven_workers[i];
        if (!w->idle || w->job) continue;
        w->job=job;
        pthread_cond_signal(&w->ready);
        sent=1;
        break;
    }
    pthread_mutex_unlock(&seven_mail_lock);
    return sent;
}

// Detached workers are never cancelled by the dispatcher. Retire during
// pauses or in menus, and cap the number that can hold a stack between jobs.
static void *seven_next_task(long timeout_ns) {
    struct timespec until;
    clock_gettime(CLOCK_REALTIME,&until);
    until.tv_nsec+=timeout_ns;
    if (until.tv_nsec>=1000000000L) { ++until.tv_sec; until.tv_nsec-=1000000000L; }
    void *job=NULL;
    pthread_mutex_lock(&seven_mail_lock);
    for (unsigned i=0;i<SEVEN_IDLE_WORKERS;i++) {
        SevenWorker *w=&seven_workers[i];
        if (w->idle) continue;
        w->idle=1;
        while (!w->job && !pthread_cond_timedwait(&w->ready,&seven_mail_lock,&until)) {}
        // A timeout can race a signal before the mutex is reacquired.
        // Ownership follows the protected slot, regardless of return code.
        job=w->job;
        w->job=NULL;
        w->idle=0;
        break;
    }
    pthread_mutex_unlock(&seven_mail_lock);
    return job;
}
