/* Regression tests for independent MG capture and visible R line breaks.
 * Graphics and string storage are boundary stubs; message.c is linked unchanged.
 * SPDX-License-Identifier: GPL-2.0-or-later
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "nact.h"
#include "font.h"
#include "input.h"
#include "msgskip.h"
#include "texthook.h"
#include "utfsjis.h"
#include "variable.h"

static NACTINFO state;
NACTINFO *nact = &state;
static char strings[16][512];
static SDL_Point drawn[16];
static int drawn_size[16];
static int draws, updates, waits, fills;
static int test_font_scale_pct = FONT_USER_SCALE_DEFAULT;
static int test_letter_spacing_pct = FONT_USER_LETTER_SPACING_DEFAULT;
static int test_line_spacing_pct = FONT_USER_LINE_SPACING_DEFAULT;
static bool test_overflow_guard = true;

void font_set_user_scale(int pct) {
	if (pct < FONT_USER_SCALE_MIN) pct = FONT_USER_SCALE_MIN;
	if (pct > FONT_USER_SCALE_MAX) pct = FONT_USER_SCALE_MAX;
	test_font_scale_pct = pct;
}
int font_get_user_scale(void) { return test_font_scale_pct; }
int font_scale_size(int base_size) {
	if (base_size <= 0 || test_font_scale_pct == 100) return base_size;
	int scaled = (base_size * test_font_scale_pct + 50) / 100;
	return scaled < 6 ? 6 : scaled;
}
void font_set_user_letter_spacing(int pct) {
	if (pct < FONT_USER_LETTER_SPACING_MIN) pct = FONT_USER_LETTER_SPACING_MIN;
	if (pct > FONT_USER_LETTER_SPACING_MAX) pct = FONT_USER_LETTER_SPACING_MAX;
	test_letter_spacing_pct = pct;
}
int font_get_user_letter_spacing(void) { return test_letter_spacing_pct; }
void font_set_user_line_spacing(int pct) {
	if (pct < FONT_USER_LINE_SPACING_MIN) pct = FONT_USER_LINE_SPACING_MIN;
	if (pct > FONT_USER_LINE_SPACING_MAX) pct = FONT_USER_LINE_SPACING_MAX;
	test_line_spacing_pct = pct;
}
int font_get_user_line_spacing(void) { return test_line_spacing_pct; }
int font_line_height(FontSpec spec) { return spec.size; }
void font_set_overflow_guard_enabled(bool enabled) { test_overflow_guard = enabled; }
bool font_overflow_guard_enabled(void) { return test_overflow_guard; }
char *advance_char(const char *s, CharacterEncoding enc) {
	(void)enc;
	if (!s || !*s) return (char *)s;
	unsigned char b = (unsigned char)*s;
	if (b >= 0x81 && s[1]) return (char *)(s + 2);
	return (char *)(s + 1);
}

size_t svar_length(int no) { return strlen(strings[no]); }
void svar_set(int no, const char *s) { snprintf(strings[no], sizeof(strings[no]), "%s", s ? s : ""); }
void svar_append(int no, const char *s) {
	assert(strlen(strings[no]) + strlen(s) < sizeof(strings[no]));
	strcat(strings[no], s);
}
void texthook_message(const char *s) { (void)s; }
void texthook_newline(void) {}
void texthook_nextpage(void) {}
bool msgskip_isSkipping(void) { return false; }
int sys_getInputInfo(void) { return 0; }
void sys_hit_any_key(void) { waits++; }
void sys_sleep(int ms) { (void)ms; }
int ags_drawString(int x, int y, const char *s, int col, int size, SDL_Rect *r) {
	(void)col;
	assert(draws < 16);
	drawn[draws] = (SDL_Point){x, y};
	drawn_size[draws] = size;
	draws++;
	int w = (int)strlen(s) * ((size + 1) / 2);
	if (w < 24) w = 24;
	*r = (SDL_Rect){x, y, w, size};
	return r->w;
}
void ags_updateArea(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; updates++; }
void ags_fillRectangle(int x, int y, int w, int h, int col) { (void)x; (void)y; (void)w; (void)h; (void)col; fills++; }
void ags_drawRectangle(int x, int y, int w, int h, int col) { (void)x; (void)y; (void)w; (void)h; (void)col; }
void ags_wrapColor(int x, int y, int w, int h, int p1, int p2) { (void)x; (void)y; (void)w; (void)h; (void)p1; (void)p2; }
void ags_delRegion(void *r) { (void)r; }
void ags_putRegion(void *r, int x, int y) { (void)r; (void)x; (void)y; }
void *ags_saveRegion(int x, int y, int w, int h) { (void)x; (void)y; (void)w; (void)h; return NULL; }

static void reset(bool capture, bool display, int policy_r) {
	memset(&state, 0, sizeof(state));
	memset(strings, 0, sizeof(strings));
	draws = updates = waits = fills = 0;
	font_set_user_scale(FONT_USER_SCALE_DEFAULT);
	font_set_user_letter_spacing(FONT_USER_LETTER_SPACING_DEFAULT);
	font_set_user_line_spacing(FONT_USER_LINE_SPACING_DEFAULT);
	font_set_overflow_guard_enabled(true);
	msg_init();
	state.msg.mg_getString = capture;
	state.msg.mg_dspMsg = display;
	state.msg.mg_policyR = policy_r;
	state.msg.win->x = 40;
	state.msg.win->y = 250;
	state.msg.win->height = 100;
	msg_setMessageLocation(40, 250);
}

static void visible_lines_test(bool capture, int policy_r) {
	reset(capture, true, policy_r);
	// Three text runs separated by R, as in the reported prologue dialogue.
	const char *lines[] = {"first", "second", "third"};
	for (int i = 0; i < 3; i++) {
		if (i) msg_nextLine();
		msg_putMessage(lines[i]);
		assert(drawn[i].x == 40);
		assert(drawn[i].y == 250 + i * 18);
	}
	assert(draws == 3 && updates == 3 && waits == 0);
	if (capture && policy_r == 1) {
		assert(!strcmp(strings[1], "firstsecondthird"));
		assert(state.msg.mg_curStrVarNo == 1);
	} else if (capture) {
		for (int i = 0; i < 3; i++) assert(!strcmp(strings[i + 1], lines[i]));
		assert(state.msg.mg_curStrVarNo == 3);
	} else {
		assert(strings[1][0] == '\0');
	}
}

static void hidden_capture_test(int policy_r) {
	reset(true, false, policy_r);
	state.msg.win->height = 16;
	for (int i = 0; i < 3; i++) {
		msg_putMessage("hidden");
		msg_nextLine();
	}
	SDL_Point loc;
	msg_getMessageLocation(&loc);
	assert(loc.x == 40 && loc.y == 250);
	assert(draws == 0 && updates == 0 && waits == 0 && fills == 0);
	assert(state.msg.mg_curStrVarNo == (policy_r == 1 ? 1 : 4));
	assert(!strcmp(strings[1], policy_r == 1 ? "hiddenhiddenhidden" : "hidden"));
}

static void visible_page_test(bool capture) {
	reset(capture, true, 1);
	state.msg.win->height = 16;
	msg_putMessage("before");
	msg_nextLine();
	msg_putMessage("after");
	assert(waits == 1 && fills == 1 && draws == 2);
	assert(drawn[1].x == 40 && drawn[1].y == 252);
	assert(!capture || !strcmp(strings[1], "beforeafter"));
}

static void font_scale_non_overlap_and_wrap_test(void) {
	// Enlarged 150% font scales both drawn glyph size and line pitch without overlapping,
	// while keeping msg.MsgFontSize untouched for save compatibility.
	reset(false, true, 0);
	state.msg.win->width = 200;
	state.msg.win->height = 120;
	font_set_user_scale(150);
	msg_putMessage("line1");
	msg_nextLine();
	msg_putMessage("line2");
	assert(state.msg.MsgFontSize == 16);
	assert(draws == 2);
	assert(drawn_size[0] == 24 && drawn_size[1] == 24);
	assert(drawn[1].y >= drawn[0].y + drawn_size[0] + 2);

	// Soft auto-wrap when an enlarged line exceeds window width.
	reset(false, true, 0);
	state.msg.win->width = 100;
	state.msg.win->height = 120;
	font_set_user_scale(160); // 16 -> 26px (half-width ~13px, 10 chars > 100px)
	msg_putMessage("0123456789ABCDEF");
	assert(draws >= 2);
	assert(drawn[0].x == 40 && drawn[1].x == 40);
	assert(drawn[1].y >= drawn[0].y + drawn_size[0] + 2);

	// Shrinking to 75% scales down cleanly.
	reset(false, true, 0);
	font_set_user_scale(75);
	msg_putMessage("small");
	assert(draws == 1 && drawn_size[0] == 12);
	font_set_user_scale(100);

	// Line spacing scales line advance at 100% font size.
	reset(false, true, 0);
	font_set_user_line_spacing(150);
	msg_putMessage("a");
	msg_nextLine();
	msg_putMessage("b");
	assert(draws == 2);
	assert(drawn[1].y == 250 + 27); // round((16 + 2) * 1.5) = 27

	// Letter spacing > 100% triggers soft wrap when overflow guard is enabled,
	// and skips wrap when overflow guard is disabled.
	reset(false, true, 0);
	state.msg.win->width = 100;
	state.msg.win->height = 120;
	font_set_user_letter_spacing(150); // 16px half-width 8 -> 12px/char, 10 chars = 120px > 100px
	msg_putMessage("0123456789AB");
	assert(draws >= 2);

	reset(false, true, 0);
	state.msg.win->width = 100;
	state.msg.win->height = 120;
	font_set_user_letter_spacing(150);
	font_set_overflow_guard_enabled(false);
	msg_putMessage("0123456789AB");
	assert(draws == 1);
}

int main(void) {
	visible_lines_test(false, 0);
	visible_lines_test(true, 0);
	visible_lines_test(true, 1);
	hidden_capture_test(0);
	hidden_capture_test(1);
	visible_page_test(false);
	visible_page_test(true);
	font_scale_non_overlap_and_wrap_test();
	puts("8 message capture/display/font-scale regression cases passed");
	return 0;
}
