#ifndef ALICEHUB_GAME_AUDIO_H
#define ALICEHUB_GAME_AUDIO_H
#include <stdbool.h>
// Called from the visibility bridge before acknowledging suspension/resumption.
bool alicehub_audio_set_suspended(bool suspended);
#endif
