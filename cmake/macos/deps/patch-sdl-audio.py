#!/usr/bin/env python3
"""macOS-only SDL hooks: retain AudioQueue playback position across SIGSTOP.
Idempotent; fail on upstream drift. SDL's existing license remains unchanged.
"""
from pathlib import Path
import sys
p=Path(sys.argv[1])/'src/audio/coreaudio/SDL_coreaudio.m'
s=p.read_text()
if 'ALICEHUB_AUDIO_QUEUE_HOOKS' in s: sys.exit(0)
def replace(old,new):
 global s
 assert s.count(old)==1, ('SDL audio patch marker mismatch',old)
 s=s.replace(old,new)
replace('static void COREAUDIO_CloseDevice(_THIS)', '''/* ALICEHUB_AUDIO_QUEUE_HOOKS: optional host hooks, macOS only. */
#ifdef MACOSX_COREAUDIO
extern void alicehub_audio_queue_opened(AudioQueueRef) __attribute__((weak_import));
extern void alicehub_audio_queue_closed(AudioQueueRef) __attribute__((weak_import));
#endif

static void COREAUDIO_CloseDevice(_THIS)''')
replace('        AudioQueueFlush(this->hidden->audioQueue);', '''#ifdef MACOSX_COREAUDIO
        if (!this->iscapture && alicehub_audio_queue_closed) alicehub_audio_queue_closed(this->hidden->audioQueue);
#endif
        AudioQueueFlush(this->hidden->audioQueue);''')
replace('    /* We\'re running! */', '''#ifdef MACOSX_COREAUDIO
    if (!this->iscapture && alicehub_audio_queue_opened) alicehub_audio_queue_opened(this->hidden->audioQueue);
#endif
    /* We're running! */''')
p.write_text(s)
