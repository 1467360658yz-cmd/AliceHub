#include "hub.h"

#include <pthread.h>
#include <stdatomic.h>
#include <string.h>
#ifdef ALICEHUB_LINUX
#include <SDL.h>
#endif

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static HubProgress tasks[16];
static atomic_uint_fast64_t redraw_generation;
#ifdef ALICEHUB_LINUX
static atomic_uint_fast32_t wakeup_event_type = (uint32_t)-1;
static atomic_bool wakeup_pending;

void hub_progress_set_wakeup(uint32_t sdl_event_type)
{
    atomic_store_explicit(&wakeup_pending, false, memory_order_release);
    atomic_store_explicit(&wakeup_event_type, sdl_event_type, memory_order_release);
}

void hub_progress_clear_wakeup(void)
{
    atomic_store_explicit(&wakeup_pending, false, memory_order_release);
}
#endif

void hub_notify_redraw(void)
{
    atomic_fetch_add_explicit(&redraw_generation, 1, memory_order_release);
#ifdef ALICEHUB_LINUX
    uint32_t event_type = atomic_load_explicit(&wakeup_event_type, memory_order_acquire);
    if (event_type != (uint32_t)-1 &&
        !atomic_exchange_explicit(&wakeup_pending, true, memory_order_acq_rel)) {
        SDL_Event ev;
        memset(&ev, 0, sizeof(ev));
        ev.type = event_type;
        if (SDL_PushEvent(&ev) <= 0)
            atomic_store_explicit(&wakeup_pending, false, memory_order_release);
    }
#endif
}

uint64_t hub_redraw_generation(void)
{
    return atomic_load_explicit(&redraw_generation, memory_order_acquire);
}

bool hub_progress_publish(const HubProgress *task)
{
    if (!*task->id || !memchr(task->id, 0, sizeof(task->id)))
        return false;
    pthread_mutex_lock(&lock);
    HubProgress *slot = NULL;
    for (size_t i = 0; i < sizeof(tasks) / sizeof(*tasks); ++i) {
        if (!strcmp(tasks[i].id, task->id)) {
            slot = &tasks[i];
            break;
        }
        if (!slot && !*tasks[i].id)
            slot = &tasks[i];
    }
    if (slot) {
        *slot = *task;
        slot->title[sizeof(slot->title) - 1] = 0;
        slot->detail[sizeof(slot->detail) - 1] = 0;
        if (slot->permille > 1000)
            slot->permille = 1000;
    }
    pthread_mutex_unlock(&lock);
    if (slot)
        hub_notify_redraw();
    return slot != NULL;
}

size_t hub_progress_snapshot(HubProgress *output, size_t capacity)
{
    size_t n = 0;
    pthread_mutex_lock(&lock);
    for (size_t i = 0; i < sizeof(tasks) / sizeof(*tasks) && n < capacity; ++i)
        if (*tasks[i].id)
            output[n++] = tasks[i];
    pthread_mutex_unlock(&lock);
    return n;
}

void hub_progress_remove(const char *id)
{
    bool removed = false;
    pthread_mutex_lock(&lock);
    for (size_t i = 0; i < sizeof(tasks) / sizeof(*tasks); ++i)
        if (!strcmp(tasks[i].id, id)) {
            tasks[i] = (HubProgress){0};
            removed = true;
        }
    pthread_mutex_unlock(&lock);
    if (removed)
        hub_notify_redraw();
}
