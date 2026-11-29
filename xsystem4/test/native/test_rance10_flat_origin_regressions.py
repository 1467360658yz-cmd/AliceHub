#!/usr/bin/env python3
"""Regression tests for PartsEngine v2 low-level FLAT origin alignment (Rance 10 RankUpBase::CardEffect)."""

from pathlib import Path
import os
import subprocess
import tempfile
import unittest

from test_modifier_injected_key_regressions import extract_function

ROOT = Path(__file__).resolve().parents[2]


HARNESS_PREFIX = r"""
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct { int x, y; } Point;
typedef struct { float x, y; } SDL_FPoint;
typedef struct { int x, y, w, h; } Rectangle;
typedef Rectangle SDL_Rect;

#define max(a, b) ((a) > (b) ? (a) : (b))
#define min(a, b) ((a) < (b) ? (a) : (b))

enum parts_type {
	PARTS_UNINITIALIZED = 0,
	PARTS_CG = 1,
	PARTS_RECT_DETECTION = 2,
	PARTS_FLAT = 3,
	PARTS_LAYOUT_BOX = 4,
};
#define PARTS_STATE_DEFAULT 0
#define PARTS_NR_STATES 3

struct parts_common {
	int w, h;
	Point origin_offset;
	Rectangle hitbox;
	Rectangle surface_area;
};

struct parts_rect {
	struct parts_common common;
	bool custom;
	Point points[4];
};

struct parts_state {
	enum parts_type type;
	union {
		struct parts_common common;
		struct parts_rect rect;
	};
};

struct parts_params {
	SDL_FPoint pos;
};

struct parts_widget {
	struct parts_state label;
	int width, height;
};

struct parts {
	struct parts_state states[PARTS_NR_STATES];
	struct parts_params local;
	int origin_mode;
	int component_type;
	struct parts_widget *widget;
	void *panel;
	void *scrollbar;
	void *message_box;
};

static bool parts_v2 = false;
static uint64_t parts_render_gen = 1;

static void parts_widget_get_size(struct parts *parts, int *w, int *h) {
	*w = parts->widget ? parts->widget->width : 0;
	*h = parts->widget ? parts->widget->height : 0;
}

static bool SDL_IntersectRect(const Rectangle *a, const Rectangle *b, Rectangle *res) {
	int x0 = max(a->x, b->x);
	int y0 = max(a->y, b->y);
	int x1 = min(a->x + a->w, b->x + b->w);
	int y1 = min(a->y + a->h, b->y + b->h);
	if (x1 <= x0 || y1 <= y0) {
		*res = (Rectangle){ 0, 0, 0, 0 };
		return false;
	}
	*res = (Rectangle){ x0, y0, x1 - x0, y1 - y0 };
	return true;
}
"""


TESTS_MAIN = r"""
int main(void) {
	/* 1. Rance 10 RankUpBase::CardEffect: low-level PARTS_FLAT in parts_v2 with
	 *    pos=(960, 490), origin_mode=5, hdr=960x540 -> origin_offset MUST stay (0, 0)
	 *    regardless of whether origin_mode or dims is set first, while preserving dims. */
	parts_v2 = true;
	struct parts card_fx;
	memset(&card_fx, 0, sizeof(card_fx));
	card_fx.local.pos = (SDL_FPoint){ 960.0f, 490.0f };
	card_fx.origin_mode = 5;
	card_fx.states[PARTS_STATE_DEFAULT].type = PARTS_FLAT;
	card_fx.states[PARTS_STATE_DEFAULT].common.w = 960;
	card_fx.states[PARTS_STATE_DEFAULT].common.h = 540;
	parts_common_recalculate_hitbox(&card_fx, &card_fx.states[PARTS_STATE_DEFAULT].common);
	assert(card_fx.states[PARTS_STATE_DEFAULT].common.origin_offset.x == 0);
	assert(card_fx.states[PARTS_STATE_DEFAULT].common.origin_offset.y == 0);
	assert(card_fx.states[PARTS_STATE_DEFAULT].common.w == 960);
	assert(card_fx.states[PARTS_STATE_DEFAULT].common.h == 540);
	assert(card_fx.states[PARTS_STATE_DEFAULT].common.hitbox.x == 0);
	assert(card_fx.states[PARTS_STATE_DEFAULT].common.hitbox.y == 0);

	/* Changing origin_mode after loading FLAT (via parts_recalculate_hitbox) also keeps (0, 0). */
	card_fx.origin_mode = 9;
	parts_recalculate_hitbox(&card_fx);
	assert(card_fx.states[PARTS_STATE_DEFAULT].common.origin_offset.x == 0);
	assert(card_fx.states[PARTS_STATE_DEFAULT].common.origin_offset.y == 0);

	/* 2. Widget button with FLAT skin (e.g. BattleInfoView::Button, CountryButton, SeekButton):
	 *    MUST keep origin_offset = (-w/2, -h/2) for origin_mode = 5! */
	struct parts_widget btn_widget;
	memset(&btn_widget, 0, sizeof(btn_widget));
	struct parts btn;
	memset(&btn, 0, sizeof(btn));
	btn.widget = &btn_widget;
	btn.component_type = 0;
	btn.origin_mode = 5;
	btn.states[PARTS_STATE_DEFAULT].type = PARTS_FLAT;
	btn.states[PARTS_STATE_DEFAULT].common.w = 274;
	btn.states[PARTS_STATE_DEFAULT].common.h = 274;
	parts_recalculate_hitbox(&btn);
	assert(btn.states[PARTS_STATE_DEFAULT].common.origin_offset.x == -137);
	assert(btn.states[PARTS_STATE_DEFAULT].common.origin_offset.y == -137);

	/* 3. Scrollbar / panel / message-box FLAT skins keep origin_offset = (-w/2, -h/2). */
	int dummy = 1;
	struct parts sb;
	memset(&sb, 0, sizeof(sb));
	sb.scrollbar = &dummy;
	sb.origin_mode = 5;
	sb.states[PARTS_STATE_DEFAULT].type = PARTS_FLAT;
	sb.states[PARTS_STATE_DEFAULT].common.w = 100;
	sb.states[PARTS_STATE_DEFAULT].common.h = 40;
	parts_recalculate_hitbox(&sb);
	assert(sb.states[PARTS_STATE_DEFAULT].common.origin_offset.x == -50);
	assert(sb.states[PARTS_STATE_DEFAULT].common.origin_offset.y == -20);

	struct parts pnl;
	memset(&pnl, 0, sizeof(pnl));
	pnl.panel = &dummy;
	pnl.origin_mode = 5;
	pnl.states[PARTS_STATE_DEFAULT].type = PARTS_FLAT;
	pnl.states[PARTS_STATE_DEFAULT].common.w = 200;
	pnl.states[PARTS_STATE_DEFAULT].common.h = 100;
	parts_recalculate_hitbox(&pnl);
	assert(pnl.states[PARTS_STATE_DEFAULT].common.origin_offset.x == -100);
	assert(pnl.states[PARTS_STATE_DEFAULT].common.origin_offset.y == -50);

	struct parts msg;
	memset(&msg, 0, sizeof(msg));
	msg.message_box = &dummy;
	msg.origin_mode = 5;
	msg.states[PARTS_STATE_DEFAULT].type = PARTS_FLAT;
	msg.states[PARTS_STATE_DEFAULT].common.w = 600;
	msg.states[PARTS_STATE_DEFAULT].common.h = 180;
	parts_recalculate_hitbox(&msg);
	assert(msg.states[PARTS_STATE_DEFAULT].common.origin_offset.x == -300);
	assert(msg.states[PARTS_STATE_DEFAULT].common.origin_offset.y == -90);

	/* 4. Low-level PARTS_CG in parts_v2 (e.g. RankUpBase::DescBase) MUST keep origin_offset. */
	struct parts cg_part;
	memset(&cg_part, 0, sizeof(cg_part));
	cg_part.origin_mode = 5;
	cg_part.states[PARTS_STATE_DEFAULT].type = PARTS_CG;
	cg_part.states[PARTS_STATE_DEFAULT].common.w = 640;
	cg_part.states[PARTS_STATE_DEFAULT].common.h = 60;
	parts_recalculate_hitbox(&cg_part);
	assert(cg_part.states[PARTS_STATE_DEFAULT].common.origin_offset.x == -320);
	assert(cg_part.states[PARTS_STATE_DEFAULT].common.origin_offset.y == -30);

	/* 5. Explicit surface_area on a low-level v2 PARTS_FLAT still applies surface_area origin. */
	struct parts cropped_flat;
	memset(&cropped_flat, 0, sizeof(cropped_flat));
	cropped_flat.origin_mode = 5;
	cropped_flat.states[PARTS_STATE_DEFAULT].type = PARTS_FLAT;
	cropped_flat.states[PARTS_STATE_DEFAULT].common.w = 960;
	cropped_flat.states[PARTS_STATE_DEFAULT].common.h = 540;
	cropped_flat.states[PARTS_STATE_DEFAULT].common.surface_area = (Rectangle){ 10, 20, 200, 100 };
	parts_recalculate_hitbox(&cropped_flat);
	assert(cropped_flat.states[PARTS_STATE_DEFAULT].common.origin_offset.x == -110);
	assert(cropped_flat.states[PARTS_STATE_DEFAULT].common.origin_offset.y == -70);

	/* 6. Pre-v12 games (parts_v2 = false) keep existing origin_offset behavior for PARTS_FLAT. */
	parts_v2 = false;
	struct parts legacy_flat;
	memset(&legacy_flat, 0, sizeof(legacy_flat));
	legacy_flat.local.pos = (SDL_FPoint){ 400.0f, 300.0f };
	legacy_flat.origin_mode = 5;
	legacy_flat.states[PARTS_STATE_DEFAULT].type = PARTS_FLAT;
	legacy_flat.states[PARTS_STATE_DEFAULT].common.w = 200;
	legacy_flat.states[PARTS_STATE_DEFAULT].common.h = 100;
	parts_recalculate_hitbox(&legacy_flat);
	assert(legacy_flat.states[PARTS_STATE_DEFAULT].common.origin_offset.x == -100);
	assert(legacy_flat.states[PARTS_STATE_DEFAULT].common.origin_offset.y == -50);

	puts("rance10 flat origin regression tests passed");
	return 0;
}
"""


class Rance10FlatOriginRegressionTests(unittest.TestCase):
    def test_v2_unboxed_flat_origin_offset_and_widget_preservation(self):
        source = "\n\n".join([
            HARNESS_PREFIX,
            extract_function("src/parts/parts.c", "calculate_offset"),
            extract_function("src/parts/parts.c", "parts_common_recalculate_hitbox"),
            extract_function("src/parts/parts.c", "parts_recalculate_hitbox"),
            TESTS_MAIN,
        ])
        cc = os.environ.get("CC", "cc")
        with tempfile.TemporaryDirectory(prefix="r10_flat_origin_") as tmp:
            src_path = Path(tmp) / "test_r10_flat_origin.c"
            bin_path = Path(tmp) / "test_r10_flat_origin"
            src_path.write_text(source, encoding="utf-8")
            subprocess.run(
                [cc, "-std=gnu11", "-Wall", "-Wextra", "-Werror",
                 str(src_path), "-o", str(bin_path)],
                check=True,
            )
            out = subprocess.run([str(bin_path)], check=True, capture_output=True, text=True)
            self.assertIn("rance10 flat origin regression tests passed", out.stdout)


if __name__ == "__main__":
    unittest.main()
