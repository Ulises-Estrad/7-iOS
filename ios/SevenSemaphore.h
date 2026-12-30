// Included by the iOS build of sys_semaphore.c after the table lock helpers.
// TTFontRender posts its ready signal then immediately waits on the same
// semaphore for work. Reserve each grant for a specific waiting thread.
#include <errno.h>
#include <pthread.h>
#include <time.h>

typedef struct SevenWaiter {
    struct SevenWaiter *next;
    pthread_cond_t ready;
    int granted;
    int32_t priority;
} SevenWaiter;

static SevenWaiter *seven_queues[SYS_SEMAPHORE_MAX];

// Prevent destroy/recreate between looking up the slot and locking it.
static sys_semaphore_info *seven_lock_sem(uint32_t id) {
    sem_table_lock();
    sys_semaphore_info *s = &g_sys_semaphores[id - 1];
    if (s->active) pthread_mutex_lock(&s->mtx);
    else s = NULL;
    sem_table_unlock();
    return s;
}

static int64_t seven_wait_locked(sys_semaphore_info *s, uint64_t us, int32_t priority) {
    if (s->value) {
        --s->value;
        return CELL_OK;
    }

    struct timespec end;
    if (us) {
        clock_gettime(CLOCK_REALTIME, &end);
        end.tv_sec += us / 1000000;
        end.tv_nsec += (us % 1000000) * 1000;
        if (end.tv_nsec >= 1000000000L) {
            ++end.tv_sec;
            end.tv_nsec -= 1000000000L;
        }
    }

    SevenWaiter w = {.priority = priority};
    if (pthread_cond_init(&w.ready, NULL)) return (int32_t)CELL_EAGAIN;
    SevenWaiter **head = &seven_queues[s - g_sys_semaphores];
    SevenWaiter **link = head;
    // SYS_SYNC_PRIORITY is 2; equal priorities retain arrival order.
    while (*link && (s->protocol != 2 || (*link)->priority <= priority))
        link = &(*link)->next;
    w.next = *link;
    *link = &w;
    ++s->waiters;
    int rc = 0;
    while (!w.granted && !rc) {
        rc = us ? pthread_cond_timedwait(&w.ready, &s->mtx, &end)
                : pthread_cond_wait(&w.ready, &s->mtx);
    }
    // A concurrent grant wins even if timedwait reported expiration.
    if (!w.granted) {
        link = head;
        while (*link != &w) link = &(*link)->next;
        *link = w.next;
    }
    --s->waiters;
    pthread_cond_destroy(&w.ready);
    if (w.granted) return CELL_OK;
    return rc == ETIMEDOUT ? (int32_t)CELL_ETIMEDOUT : (int32_t)CELL_EINVAL;
}

static int64_t seven_post_locked(sys_semaphore_info *s, int32_t count) {
    SevenWaiter **head = &seven_queues[s - g_sys_semaphores];
    int32_t spare = count;
    for (SevenWaiter *w = *head; w && spare; w = w->next) --spare;
    // Reject an oversized batch without partially granting it.
    if (spare > s->max_value - s->value) return (int32_t)CELL_EBUSY;
    while (count > spare) {
        SevenWaiter *w = *head;
        *head = w->next;
        w->granted = 1;
        pthread_cond_signal(&w->ready);
        --count;
    }
    s->value += spare;
    return CELL_OK;
}
