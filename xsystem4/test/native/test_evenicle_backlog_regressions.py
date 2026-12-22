"""Regression for Evenicle's backlog rows covering the close button and scrollbar."""

import sys
import unittest

from test_evenicle2_regressions import LIBSYS4_CORE, compile_and_run
from test_rance03_enemy_regressions import extract_function


class EvenicleBacklogTests(unittest.TestCase):
    def test_backlog_row_width_follows_controls(self):
        source = r"""
#include <assert.h>
#include "parts/activity.c"

static struct ain script = { .version = 6 };
struct ain *ain = &script;
bool parts_v2 = true;
bool game_evenicle = true;
struct config config = { .view_width = 1280, .view_height = 720 };
static struct parts items[5];
static struct parts_scrollbar scrollbar;

struct parts *parts_get(int no) { return &items[no]; }
struct parts *parts_try_get(int no) { return &items[no]; }
void parts_get_layout_size(struct parts *p, int *w, int *h) { abort(); }
const char *parts_utf8_to_cjk_literal(const char *s) {
    static char buf[128];
    char *encoded = utf2cjk(s, strlen(s), sys4_text_is_gbk);
    strcpy(buf, encoded);
    free(encoded);
    return buf;
}
""" + extract_function("src/parts/parts.c", "PE_GetPartsWidth") + r"""
static void check(bool gbk)
{
    sys4_set_text_gbk(gbk);
    struct activity a = {0};
    struct activity_part nodes[4] = {0};
    const char *names[] = {"SYS_通常テキスト", "SYS_縦スクロールバー", "SYS_戻る", "SYS_音声ありテキスト"};
    for (int i = 0; i < 4; i++) {
        nodes[i].no = i + 1;
        nodes[i].name = cstr_to_string(parts_utf8_to_cjk_literal(names[i]));
        nodes[i].next = a.parts;
        a.parts = &nodes[i];
    }
    memset(items, 0, sizeof(items));
    struct parts *text = &items[1], *bar = &items[2], *close = &items[3];
    text->states[0].type = PARTS_TEXT;
    text->local.pos = (SDL_FPoint){111, 31};
    bar->scrollbar = &scrollbar;
    bar->local.pos = (SDL_FPoint){962, 23};
    close->local.pos = (SDL_FPoint){1061, 13};
    struct parts_common *metrics = &text->states[0].common;
    metrics->w = 1140;
    game_evenicle = false;
    limit_evenicle_backlog_width(&a);
    assert(PE_GetPartsWidth(1, 1) == 1140);
    game_evenicle = true;
    scrollbar.horizontal = true;
    limit_evenicle_backlog_width(&a);
    assert(PE_GetPartsWidth(1, 1) == 1140);
    scrollbar.horizontal = false;
    metrics->w = 798;
    limit_evenicle_backlog_width(&a);
    assert(PE_GetPartsWidth(1, 1) == 798);

    // The game builds higher-z clickable rows using the hidden template's width.
    // A font change after loading the activity must still respect the column.
    metrics->w = 1140;
    int width = PE_GetPartsWidth(1, 1);
    assert(width == 851 && metrics->w == 1140);
    SDL_Rect row = {text->local.pos.x, text->local.pos.y, width, 53};
    SDL_Rect back = {close->local.pos.x, close->local.pos.y, 198, 56};
    SDL_Point taps[] = {{1171, 55}, {1170, 59}, {1165, 68}, {1153, 32}};
    for (int i = 0; i < 4; i++) {
        taps[i].y -= 19; // top letterbox of the 1280x758 recording
        assert(SDL_PointInRect(&taps[i], &back));
        assert(!SDL_PointInRect(&taps[i], &row));
    }
    assert(SDL_PointInRect((&(SDL_Point){961, 40}), &row));
    assert(!SDL_PointInRect((&(SDL_Point){962, 40}), &row));

    bar->local.pos.x = 903;
    limit_evenicle_backlog_width(&a);
    assert(PE_GetPartsWidth(1, 1) == 792);
    for (int i = 0; i < 4; i++) free_string(nodes[i].name);
}
int main(void) { check(false); check(true); return 0; }
"""
        gc = "-Wl,-dead_strip" if sys.platform == "darwin" else "-Wl,--gc-sections"
        compile_and_run(source, LIBSYS4_CORE, ["-ffunction-sections", "-fdata-sections", gc, "-lm", "-lz"])


if __name__ == "__main__":
    unittest.main()
