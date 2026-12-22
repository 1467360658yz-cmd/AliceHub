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
bool game_evenicle_rance = false;
bool game_evenicle_gaiden = false;
struct config config = { .view_width = 1280, .view_height = 720 };
static struct parts items[5];
static struct parts_scrollbar scrollbar;

struct parts *parts_get(int no) { return &items[no]; }
struct parts *parts_try_get(int no) { return &items[no]; }
void parts_get_layout_size(struct parts *p, int *w, int *h) { abort(); }
const char *parts_utf8_to_cjk_literal_enc(const char *s, bool gbk) {
    static char bufs[16][128];
    static int next = 0;
    char *encoded = utf2cjk(s, strlen(s), gbk);
    char *slot = bufs[next++ & 15];
    snprintf(slot, 128, "%s", encoded);
    free(encoded);
    return slot;
}
const char *parts_utf8_to_cjk_literal(const char *s) {
    return parts_utf8_to_cjk_literal_enc(s, sys4_text_is_gbk);
}
""" + extract_function("src/parts/parts.c", "PE_GetPartsWidth") + r"""
enum pact_name_encoding {
    PACT_ENC_SJIS,
    PACT_ENC_GBK,
    PACT_ENC_UTF8,
};

static void check(bool gbk, enum pact_name_encoding pact_enc, int title_kind)
{
    sys4_set_text_gbk(gbk);
    game_evenicle = (title_kind == 0);
    game_evenicle_rance = (title_kind == 1);
    game_evenicle_gaiden = (title_kind == 2);

    struct activity a = {0};
    struct activity_part nodes[4] = {0};
    const char *names[] = {"SYS_通常テキスト", "SYS_縦スクロールバー", "SYS_戻る", "SYS_音声ありテキスト"};
    for (int i = 0; i < 4; i++) {
        nodes[i].no = i + 1;
        const char *enc = (pact_enc == PACT_ENC_UTF8)
            ? names[i]
            : parts_utf8_to_cjk_literal_enc(names[i], pact_enc == PACT_ENC_GBK);
        nodes[i].name = cstr_to_string(enc);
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

    bool saved_ev = game_evenicle, saved_rance = game_evenicle_rance, saved_gaiden = game_evenicle_gaiden;
    game_evenicle = game_evenicle_rance = game_evenicle_gaiden = false;
    limit_evenicle_backlog_width(&a);
    assert(PE_GetPartsWidth(1, 1) == 1140);
    game_evenicle = saved_ev;
    game_evenicle_rance = saved_rance;
    game_evenicle_gaiden = saved_gaiden;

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
int main(void) {
    // JP Evenicle (SJIS PACT), CN Evenicle with GBK PACT, CN Evenicle with original SJIS PACT,
    // UTF-8 PACT, and Evenicle 1 spin-offs (Evenicle Rance / Evenicle Gaiden).
    check(false, PACT_ENC_SJIS, 0);
    check(true,  PACT_ENC_GBK,  0);
    check(true,  PACT_ENC_SJIS, 0);
    check(true,  PACT_ENC_UTF8, 0);
    check(true,  PACT_ENC_SJIS, 1);
    check(false, PACT_ENC_SJIS, 2);
    return 0;
}
"""
        gc = "-Wl,-dead_strip" if sys.platform == "darwin" else "-Wl,--gc-sections"
        compile_and_run(source, LIBSYS4_CORE, ["-ffunction-sections", "-fdata-sections", gc, "-lm", "-lz"])


if __name__ == "__main__":
    unittest.main()
