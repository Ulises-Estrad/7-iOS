// Host regression test for the iPhone TTFontRender startup handoff.
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <pthread.h>
#include <sched.h>
#define SYS_SEMAPHORE_MAX 1
#define CELL_OK 0
#define CELL_EBUSY 1
#define CELL_EAGAIN 2
#define CELL_ETIMEDOUT 3
#define CELL_EINVAL 4
typedef struct {
    int active, value, max_value, waiters, protocol;
    pthread_mutex_t mtx;
} sys_semaphore_info;
static sys_semaphore_info g_sys_semaphores[1];
static void sem_table_lock(void) {}
static void sem_table_unlock(void) {}
#include "SevenSemaphore.h"

static void *waiter(void *arg) {
    sys_semaphore_info *s = seven_lock_sem(1);
    assert(seven_wait_locked(s, 3000000, (int)(intptr_t)arg) == CELL_OK);
    pthread_mutex_unlock(&s->mtx);
    return NULL;
}

static pthread_t queue(int priority, int n) {
    pthread_t t;
    assert(!pthread_create(&t, NULL, waiter, (void *)(intptr_t)priority));
    for (;;) {
        sys_semaphore_info *s = seven_lock_sem(1);
        int ready = s->waiters == n;
        pthread_mutex_unlock(&s->mtx);
        if (ready) return t;
        sched_yield();
    }
}

int main(void) {
    sys_semaphore_info *s = g_sys_semaphores;
    s->active = s->max_value = 1;
    pthread_mutex_init(&s->mtx, NULL);
    for (int i = 0; i < 100; i++) {
        pthread_t main_thread = queue(1000, 1);
        pthread_mutex_lock(&s->mtx);
        assert(seven_post_locked(s, 1) == CELL_OK);
        // Before the main thread can resume, its grant must be unreachable.
        assert(!s->value && !seven_queues[0] && s->waiters == 1);
        assert(seven_wait_locked(s, 500, 2000) == CELL_ETIMEDOUT);
        pthread_mutex_unlock(&s->mtx);
        pthread_join(main_thread, NULL);
        assert(!s->waiters && !seven_queues[0]);
    }
    s->protocol = 2;
    pthread_t a = queue(2000, 1), b = queue(500, 2);
    pthread_mutex_lock(&s->mtx);
    assert(seven_queues[0]->priority == 500);
    assert(seven_post_locked(s, 4) == CELL_EBUSY && !s->value);
    assert(seven_post_locked(s, 3) == CELL_OK && s->value == 1);
    assert(seven_wait_locked(s, 0, 0) == CELL_OK && !s->value);
    pthread_mutex_unlock(&s->mtx);
    pthread_join(a, NULL);
    pthread_join(b, NULL);
    assert(!s->waiters && !seven_queues[0]);
    pthread_mutex_destroy(&s->mtx);
    puts("PASS: 100 font handoffs, timeout cleanup, priority, overflow, multi-post");
}
