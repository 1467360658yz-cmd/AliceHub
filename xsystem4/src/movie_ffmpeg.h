// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef XSYSTEM4_MOVIE_FFMPEG_H
#define XSYSTEM4_MOVIE_FFMPEG_H

#include <stdbool.h>
#include <stdint.h>

struct ff_movie;
struct sact_sprite;

// ASF playback only. The public movie API owns registration and skip state.
struct ff_movie *ff_movie_load(const char *path);
void ff_movie_free(struct ff_movie *mc);
void ff_movie_play(struct ff_movie *mc, int volume);
void ff_movie_stop(struct ff_movie *mc);
bool ff_movie_draw(struct ff_movie *mc, struct sact_sprite *sprite);
bool ff_movie_is_end(struct ff_movie *mc);
int ff_movie_get_position(struct ff_movie *mc);
int ff_movie_get_width(struct ff_movie *mc);
int ff_movie_get_height(struct ff_movie *mc);
void ff_movie_set_volume(struct ff_movie *mc, int volume);
void ff_movie_resume(struct ff_movie *mc, uint32_t delta, uint32_t now);

#endif
