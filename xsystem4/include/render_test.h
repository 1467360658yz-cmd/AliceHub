// SPDX-License-Identifier: GPL-2.0-or-later
#ifndef XSYSTEM4_RENDER_TEST_H
#define XSYSTEM4_RENDER_TEST_H

#include <stdint.h>

// Protocol v2, shared with RenderBenchmark.kt. 50 s at 144 FPS = 7200 rows.
// Send integer microseconds to Android in one bounded array, never per frame.
enum render_phase { BASELINE, DRAW_CALLS, OVERDRAW, UPLOAD, REPEAT, PHASE_COUNT };
enum render_field { PHASE, INTERVAL_US, DRAW_US, THREAD_US, SWAP_US, GPU_US, RETRIES, FIELDS };
enum { RENDER_MAX_FRAMES = 10000 };

struct render_report {
	int32_t samples[RENDER_MAX_FRAMES * FIELDS];
	int count;
	char renderer[160];
};

// Discard the entire report if a phase fails or the process loses its surface.
int render_test_run(int height, int sprite_count, struct render_report *report,
	                void (*on_phase)(void *, int), void *userdata);

#endif
