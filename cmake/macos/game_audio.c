#include "game_audio.h"
#include <AudioToolbox/AudioToolbox.h>
#include <pthread.h>
#include <stdlib.h>

struct queue_entry { AudioQueueRef queue; struct queue_entry *next; };
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static struct queue_entry *queues;
static bool suspended;
static bool tracking_failed;

// SDL registers only playback queues after they have started. Do not touch mixer
// channels or user volume: those retain their own pause/mute and playback cursor.
void alicehub_audio_queue_opened(AudioQueueRef queue)
{
    struct queue_entry *entry = malloc(sizeof(*entry));
    if (!entry) {
        pthread_mutex_lock(&lock);
        tracking_failed = true;
        pthread_mutex_unlock(&lock);
        return;
    }
    entry->queue = queue;
    pthread_mutex_lock(&lock);
    entry->next = queues; queues = entry;
    if (suspended) AudioQueuePause(queue);
    pthread_mutex_unlock(&lock);
}
void alicehub_audio_queue_closed(AudioQueueRef queue)
{
    pthread_mutex_lock(&lock);
    struct queue_entry **link = &queues;
    while (*link) {
        if ((*link)->queue == queue) {
            struct queue_entry *entry = *link;
            *link = entry->next; free(entry); break;
        }
        link = &(*link)->next;
    }
    pthread_mutex_unlock(&lock);
}
bool alicehub_audio_set_suspended(bool value)
{
    bool ok = true;
    pthread_mutex_lock(&lock);
    suspended = value;
    if (tracking_failed) ok = false;
    for (struct queue_entry *entry = queues; entry; entry = entry->next) {
        OSStatus result = value ? AudioQueuePause(entry->queue) : AudioQueueStart(entry->queue, NULL);
        if (result != noErr) ok = false;
    }
    pthread_mutex_unlock(&lock);
    return ok;
}
