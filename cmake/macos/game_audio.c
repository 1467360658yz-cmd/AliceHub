#include "game_audio.h"
#include <AudioToolbox/AudioToolbox.h>
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>

#define ALICEHUB_AUDIO_INLINE_CAP 16

struct queue_entry {
    AudioQueueRef queue;
    struct queue_entry *next;
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static AudioQueueRef inline_queues[ALICEHUB_AUDIO_INLINE_CAP];
static size_t inline_count;
static struct queue_entry *overflow_queues;
static size_t untracked_queues;
static bool suspended;

static bool queue_is_tracked_locked(AudioQueueRef queue)
{
    for (size_t i = 0; i < inline_count; i++) {
        if (inline_queues[i] == queue) return true;
    }
    for (struct queue_entry *entry = overflow_queues; entry; entry = entry->next) {
        if (entry->queue == queue) return true;
    }
    return false;
}

static bool status_is_nonfatal(OSStatus status)
{
    return status == noErr
        || status == kAudioQueueErr_InvalidRunState
        || status == kAudioQueueErr_InvalidDevice
        || status == kAudioQueueErr_CannotStart
        || status == kAudioQueueErr_DisposalPending
        || status == kAudioQueueErr_QueueInvalidated
        || status == kAudio_ParamError;
}

// SDL registers only playback queues after they have started. Do not touch mixer
// channels or user volume: those retain their own pause/mute and playback cursor.
void alicehub_audio_queue_opened(AudioQueueRef queue)
{
    if (!queue) return;
    bool should_pause = false;
    bool need_overflow = false;

    pthread_mutex_lock(&lock);
    if (queue_is_tracked_locked(queue)) {
        should_pause = suspended;
    } else if (inline_count < ALICEHUB_AUDIO_INLINE_CAP) {
        inline_queues[inline_count++] = queue;
        should_pause = suspended;
    } else {
        need_overflow = true;
    }
    pthread_mutex_unlock(&lock);

    if (need_overflow) {
        struct queue_entry *entry = malloc(sizeof(*entry));
        struct queue_entry *unused_entry = NULL;
        pthread_mutex_lock(&lock);
        if (!queue_is_tracked_locked(queue)) {
            if (inline_count < ALICEHUB_AUDIO_INLINE_CAP) {
                inline_queues[inline_count++] = queue;
                unused_entry = entry;
            } else if (entry) {
                entry->queue = queue;
                entry->next = overflow_queues;
                overflow_queues = entry;
            } else {
                untracked_queues++;
            }
        } else {
            unused_entry = entry;
        }
        should_pause = suspended;
        pthread_mutex_unlock(&lock);
        free(unused_entry);
    }

    if (should_pause) {
        (void)AudioQueuePause(queue);
        // If resumed concurrently while we were pausing, restore playback.
        pthread_mutex_lock(&lock);
        bool should_resume = !suspended && queue_is_tracked_locked(queue);
        pthread_mutex_unlock(&lock);
        if (should_resume) {
            (void)AudioQueueStart(queue, NULL);
        }
    }
}

void alicehub_audio_queue_closed(AudioQueueRef queue)
{
    if (!queue) return;
    struct queue_entry *to_free = NULL;

    pthread_mutex_lock(&lock);
    bool removed = false;
    for (size_t i = 0; i < inline_count; i++) {
        if (inline_queues[i] == queue) {
            inline_queues[i] = inline_queues[--inline_count];
            if (overflow_queues) {
                struct queue_entry *promoted = overflow_queues;
                overflow_queues = promoted->next;
                inline_queues[inline_count++] = promoted->queue;
                to_free = promoted;
            }
            removed = true;
            break;
        }
    }
    if (!removed) {
        struct queue_entry **link = &overflow_queues;
        while (*link) {
            if ((*link)->queue == queue) {
                struct queue_entry *entry = *link;
                *link = entry->next;
                to_free = entry;
                removed = true;
                break;
            }
            link = &(*link)->next;
        }
    }
    if (!removed && untracked_queues > 0) {
        untracked_queues--;
    }
    pthread_mutex_unlock(&lock);
    free(to_free);
}

bool alicehub_audio_set_suspended(bool value)
{
    AudioQueueRef stack_buf[ALICEHUB_AUDIO_INLINE_CAP];
    AudioQueueRef *snapshot = stack_buf;
    size_t count = 0;
    bool ok = true;

    pthread_mutex_lock(&lock);
    suspended = value;
    size_t total = inline_count;
    for (struct queue_entry *entry = overflow_queues; entry; entry = entry->next) {
        total++;
    }
    if (untracked_queues > 0) {
        ok = false;
    }
    if (total > ALICEHUB_AUDIO_INLINE_CAP) {
        AudioQueueRef *heap_buf = malloc(total * sizeof(*heap_buf));
        if (heap_buf) {
            snapshot = heap_buf;
        } else {
            total = ALICEHUB_AUDIO_INLINE_CAP;
            ok = false;
        }
    }
    for (size_t i = 0; i < inline_count && count < total; i++) {
        snapshot[count++] = inline_queues[i];
    }
    for (struct queue_entry *entry = overflow_queues; entry && count < total; entry = entry->next) {
        snapshot[count++] = entry->queue;
    }
    pthread_mutex_unlock(&lock);

    // Invoke CoreAudio outside lock so synchronous callbacks into
    // alicehub_audio_queue_closed() cannot deadlock.
    for (size_t i = 0; i < count; i++) {
        pthread_mutex_lock(&lock);
        bool active = queue_is_tracked_locked(snapshot[i]) && (suspended == value);
        pthread_mutex_unlock(&lock);
        if (!active) continue;
        OSStatus result = value ? AudioQueuePause(snapshot[i]) : AudioQueueStart(snapshot[i], NULL);
        if (!status_is_nonfatal(result)) {
            ok = false;
        }
    }

    if (snapshot != stack_buf) {
        free(snapshot);
    }
    return ok;
}
