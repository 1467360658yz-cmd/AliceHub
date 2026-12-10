/*
 * Copyright (C) 2020 <KichikuouChrome@gmail.com>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
 *
 */
#include "hankaku.h"
#include "utfsjis.h"
#include "unittest.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

typedef struct {
	const char *zen;
	const char *han;
} Zen2hanTestCase;

typedef struct {
	const char *han;
	const char *zen;
} Han2ZenTestCase;

static void zen2han_test(void) {
	const Zen2hanTestCase testcases[] = {
		{"", ""},
		{"　", " "},
		{"、。，．", "､｡,."},
		{"・：；？！", "･:;?!"},
		{"゛゜｀＾", "ﾞﾟ`^"},
		{"￣＿ー／｜", "~_ｰ/|"},
		{"’”", "'\""},
		{"（）［］｛｝「」", "()[]{}｢｣"},
		{"＋－＝＜＞￥＄％＃＆＊＠", "+-=<>\\$%#&*@"},
		{"０１２３４５６７８９", "0123456789"},
		{"ＡＢＣＤＥＦＧＨＩＪＫＬＭＮＯＰＱＲＳＴＵＶＷＸＹＺ", "ABCDEFGHIJKLMNOPQRSTUVWXYZ"},
		{"ａｂｃｄｅｆｇｈｉｊｋｌｍｎｏｐｑｒｓｔｕｖｗｘｙｚ", "abcdefghijklmnopqrstuvwxyz"},
		{"ァアィイゥウェエォオカキクケコサシスセソタチッツテトナニヌネノハヒフヘホマミムメモャヤュユョヨラリルレロワヲン", "ｧｱｨｲｩｳｪｴｫｵｶｷｸｹｺｻｼｽｾｿﾀﾁｯﾂﾃﾄﾅﾆﾇﾈﾉﾊﾋﾌﾍﾎﾏﾐﾑﾒﾓｬﾔｭﾕｮﾖﾗﾘﾙﾚﾛﾜｦﾝ"},
		{NULL, NULL},
	};
	const char unconvertable[] =
		"´¨ヽヾゝゞ〃仝々〆〇―‐＼～∥…‥‘“〔〕〈〉《》『』【】±×÷≠≦≧"
		"∞∴♂♀°′″℃￠￡§☆★○●◎◇◆□■△▲▽▼※〒→←↑↓〓∈∋⊆⊇"
		"⊂⊃∪∩∧∨￢⇒⇔∀∃∠⊥⌒∂∇≡≒≪≫√∽∝∵∫∬Å‰♯♭♪†‡¶◯"
		"ぁあぃいぅうぇえぉおかがきぎくぐけげこごさざしじすずせぜそぞただちぢっ"
		"つづてでとどなにぬねのはばぱひびぴふぶぷへべぺほぼぽまみむめもゃやゅゆ"
		"ょよらりるれろゎわゐゑをんゔガギグゲゴザジズゼゾダヂヅデドバパビピブプ"
		"ベペボポヮヰヱヴヵヶΑΒΓΔΕΖΗΘΙΚΛΜΝΞΟΠΡΣΤΥΦΧΨΩα"
		"βγδεζηθικλμνξοπρστυφχψω";
	for (const Zen2hanTestCase *tc = testcases; tc->zen; tc++) {
		ASSERT_STRCMP(sjis2utf(zen2han(utf2sjis(tc->zen), SHIFT_JIS)), tc->han);
		ASSERT_STRCMP(zen2han(tc->zen, UTF8), tc->han);
	}
	ASSERT_STRCMP(sjis2utf(zen2han(utf2sjis(unconvertable), SHIFT_JIS)), unconvertable);
	ASSERT_STRCMP(zen2han(unconvertable, UTF8), unconvertable);
}

static void han2zen_test(void) {
	const Han2ZenTestCase testcases[] = {
		{"", ""},
		{" ", "　"},
		{"ｧｱｨｲｩｳｪｴｫｵｶｷｸｹｺｻｼｽｾｿﾀﾁｯﾂﾃﾄﾅﾆﾇﾈﾉﾊﾋﾌﾍﾎﾏﾐﾑﾒﾓｬﾔｭﾕｮﾖﾗﾘﾙﾚﾛﾜｦﾝ", "ぁあぃいぅうぇえぉおかきくけこさしすせそたちっつてとなにぬねのはひふへほまみむめもゃやゅゆょよらりるれろわをん"},
		{"､｡｢｣･ﾞﾟ", "、。「」・゛゜"},
		{"0123456789", "0123456789"},
		{"ABCDEFGHIJKLMNOPQRSTUVWXYZ", "ABCDEFGHIJKLMNOPQRSTUVWXYZ"},
		{"abcdefghijklmnopqrstuvwxyz", "abcdefghijklmnopqrstuvwxyz"},
		{NULL, NULL},
	};
	for (const Han2ZenTestCase *tc = testcases; tc->han; tc++)
		ASSERT_STRCMP(sjis2utf(han2zen(utf2sjis(tc->han), SHIFT_JIS)), tc->zen);
}

static void format_number_test(void) {
	char buf[256];
	ASSERT_STRCMP(format_number(0, 0, buf), "0");
	ASSERT_STRCMP(format_number(42, 0, buf), "42");
	ASSERT_STRCMP(format_number(0, 3, buf), "  0");
	ASSERT_STRCMP(format_number(42, 3, buf), " 42");
	ASSERT_STRCMP(format_number(65535, 3, buf), "535");
}

static void format_number_zenkaku_test(void) {
	char buf[512];
	ASSERT_STRCMP(sjis2utf(format_number_zenkaku(0, 0, buf)), "０");
	ASSERT_STRCMP(sjis2utf(format_number_zenkaku(42, 0, buf)), "４２");
	ASSERT_STRCMP(sjis2utf(format_number_zenkaku(0, 3, buf)), "　　０");
	ASSERT_STRCMP(sjis2utf(format_number_zenkaku(42, 3, buf)), "　４２");
	ASSERT_STRCMP(sjis2utf(format_number_zenkaku(65535, 3, buf)), "５３５");
}

static void chs_tbl_test(void) {
	char dir_tmpl[] = "/tmp/xsys35_chs_tbl_XXXXXX";
	char *dir = mkdtemp(dir_tmpl);
	ASSERT_TRUE(dir != NULL);

	char tbl_path[256];
	snprintf(tbl_path, sizeof(tbl_path), "%s/chs.tbl", dir);
	uint8_t *buf = calloc(61440, 2);
	ASSERT_TRUE(buf != NULL);
	// Map SJIS 0x8141 -> GBK 0xD6D0 (U+4E2D "中"), SJIS 0x8142 -> ASCII '!'
	buf[0x8141 * 2] = 0xD0;
	buf[0x8141 * 2 + 1] = 0xD6;
	buf[0x8142 * 2] = '!';
	buf[0x8142 * 2 + 1] = 0x00;

	FILE *fp = fopen(tbl_path, "wb");
	ASSERT_TRUE(fp != NULL);
	ASSERT_EQUAL(fwrite(buf, 2, 61440, fp), 61440);
	fclose(fp);
	free(buf);

	ASSERT_TRUE(chs_tbl_load_from_dir(dir));
	ASSERT_TRUE(chs_tbl_is_loaded());

	// 0x8141 -> "中", 0x8142 -> "!", unmapped 0x82A0 -> SJIS "あ"
	const uint8_t sample[] = { 0x81, 0x41, 0x81, 0x42, 0x82, 0xA0, 0x00 };
	uint8_t *utf = sjis2utf(sample);
	ASSERT_STRCMP((const char *)utf, "中!あ");
	free(utf);

	chs_tbl_reset();
	ASSERT_TRUE(!chs_tbl_is_loaded());
	uint8_t *orig = sjis2utf(sample);
	ASSERT_STRCMP((const char *)orig, "、。あ");
	free(orig);

	unlink(tbl_path);
	rmdir(dir);
}

static void cjk_looks_like_gbk_test(void) {
	// Shift-JIS Gaiji/emoji (0xEB9F, used by Ikenai Katsumi Sensei) must NOT trigger GBK switch
	const uint8_t katsumi_emoji[] = { 0xeb, 0x9f, 0x00 };
	ASSERT_TRUE(!cjk_looks_like_gbk(katsumi_emoji));

	// Shift-JIS kana + Gaiji (even with trail byte >= 0xA1) must stay Shift-JIS
	const uint8_t jp_with_gaiji[] = { 0x82, 0xb1, 0x82, 0xf1, 0x82, 0xc9, 0x82, 0xbf, 0x82, 0xcd, 0xeb, 0xa5, 0x00 };
	ASSERT_TRUE(!cjk_looks_like_gbk(jp_with_gaiji));

	// Shift-JIS halfwidth kana sequence must stay Shift-JIS
	const uint8_t sjis_han[] = { 0x20, 0xb1, 0xc0, 0xbc, 0xaf, 0xc0, 0xd7, 0xa4, 0x00 };
	ASSERT_TRUE(!cjk_looks_like_gbk(sjis_han));

	// Genuine GBK Chinese strings (with GB2312 bytes invalid in Shift-JIS) must still detect GBK
	// "魅魔" in GBK: F7 C8 C4 A7
	const uint8_t gbk_cn[] = { 0xf7, 0xc8, 0xc4, 0xa7, 0x00 };
	ASSERT_TRUE(cjk_looks_like_gbk(gbk_cn));
}

static void sco_message_encoding_test(void) {
	// Yakata 456 Page 1 @ 0x0d23: Shift-JIS "Ｒａｎｃｅ" followed by '{'
	const uint8_t y456_rance[] = {
		0x82, 0x71, 0x82, 0x81, 0x82, 0x8e, 0x82, 0x83, 0x82, 0x85, '{'
	};
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(UTF8, y456_rance, 0, sizeof(y456_rance)), SHIFT_JIS);
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(GBK, y456_rance, 0, sizeof(y456_rance)), GBK);
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(SHIFT_JIS, y456_rance, 0, sizeof(y456_rance)), SHIFT_JIS);

	// Yakata 456 Page 1 @ 0x0147: Shift-JIS "Ｐｕｓｈ" followed by '>'
	const uint8_t y456_push[] = {
		0x82, 0x6f, 0x82, 0x95, 0x82, 0x93, 0x82, 0x88, '>'
	};
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(UTF8, y456_push, 0, sizeof(y456_push)), SHIFT_JIS);

	// Yakata 456 Page 1 @ 0x0e25: Shift-JIS "スタッフﾉコｰナｰ" followed by '{'
	// In GBK mode, pairing 0xc9+0x83 stops on 0x52 ('R') and then desyncs on 0x69 ('i').
	const uint8_t y456_staff[] = {
		0x83, 0x58, 0x83, 0x5e, 0x83, 0x62, 0x83, 0x74, 0xc9,
		0x83, 0x52, 0xb0, 0x83, 0x69, 0xb0, '{'
	};
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(UTF8, y456_staff, 0, sizeof(y456_staff)), SHIFT_JIS);
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(GBK, y456_staff, 0, sizeof(y456_staff)), SHIFT_JIS);

	// Yakata 456 Page 1 @ 0x0e54: Shift-JIS "女ﾉ子図鑑" followed by '{'
	// In GBK mode, pairing 0xc9+0x8e stops on invalid command 0x71 ('q').
	const uint8_t y456_zukan[] = {
		0x8f, 0x97, 0xc9, 0x8e, 0x71, 0x90, 0x7d, 0x8a, 0xd3, '{'
	};
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(UTF8, y456_zukan, 0, sizeof(y456_zukan)), SHIFT_JIS);
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(GBK, y456_zukan, 0, sizeof(y456_zukan)), SHIFT_JIS);

	// Yakata 456 Page 1 @ 0x0e7d: Shift-JIS "スクリｰンセｰバｰ" followed by '{'
	// In GBK mode, pairing stops on 'Z' followed by invalid subcommand 0xb0.
	const uint8_t y456_saver[] = {
		0x83, 0x58, 0x83, 0x4e, 0x83, 0x8a, 0xb0, 0x83, 0x93,
		0x83, 0x5a, 0xb0, 0x83, 0x6f, 0xb0, '{'
	};
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(UTF8, y456_saver, 0, sizeof(y456_saver)), SHIFT_JIS);
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(GBK, y456_saver, 0, sizeof(y456_saver)), SHIFT_JIS);

	// Genuine UTF-8 messages stay UTF-8 in UTF-8 mode
	const uint8_t utf8_cn[] = "\xe4\xb8\xad\xe6\x96\x87" "A"; // "中文" + 'A'
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(UTF8, utf8_cn, 0, sizeof(utf8_cn) - 1), UTF8);
	const uint8_t utf8_ru[] = "\xd0\x9f\xd1\x80\xd0\xb8\xd0\xb2\xd0\xb5\xd1\x82" "R"; // "Привет" + 'R'
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(UTF8, utf8_ru, 0, sizeof(utf8_ru) - 1), UTF8);

	// Genuine GBK messages stay GBK in GBK mode (and fall back to GBK in UTF-8 mode)
	// "我爱你" (CE D2 B0 AE C4 E3) + 'A': SJIS would swallow 'A' via 0xE3 0x41.
	const uint8_t gbk_love[] = { 0xce, 0xd2, 0xb0, 0xae, 0xc4, 0xe3, 'A' };
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(GBK, gbk_love, 0, sizeof(gbk_love)), GBK);
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(UTF8, gbk_love, 0, sizeof(gbk_love)), GBK);

	// GBK "魅魔" (F7 C8 C4 A7) + 'A'
	const uint8_t gbk_succubus[] = { 0xf7, 0xc8, 0xc4, 0xa7, 'A' };
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(GBK, gbk_succubus, 0, sizeof(gbk_succubus)), GBK);
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(UTF8, gbk_succubus, 0, sizeof(gbk_succubus)), GBK);
	ASSERT_TRUE(cjk_sco_probe_is_gbk(gbk_succubus, 0, sizeof(gbk_succubus)));
	ASSERT_TRUE(cjk_sco_probe_is_gbk(gbk_love, 0, sizeof(gbk_love)));

	// Yakata 456 Page 1 @ 0x01045: Shift-JIS kanji + odd count of halfwidth katakana
	// ("再度起動ｽﾙﾆﾊ､ﾓｳ一度ＣＤｦ入ﾚ直ｼﾃ頂ｸｶ" + 'R') must NEVER false-positive as GBK!
	const uint8_t y456_relaunch[] = {
		0x8d, 0xc4, 0x93, 0x78, 0x8b, 0x4e, 0x93, 0xae, 0xbd, 0xd9, 0xc6, 0xca,
		0xa4, 0xd3, 0xb3, 0x88, 0xea, 0x93, 0x78, 0x82, 0x62, 0x82, 0x63, 0xa6,
		0x93, 0xfc, 0xda, 0x92, 0xbc, 0xbc, 0xc3, 0x92, 0xb8, 0xb8, 0xb6, 'R'
	};
	ASSERT_TRUE(!cjk_sco_probe_is_gbk(y456_relaunch, 0, sizeof(y456_relaunch)));

	// Genuine extension-heavy GBK (Traditional Chinese "歡迎來這裡看看" + 'A') must still auto-detect as GBK.
	const uint8_t gbk_trad_cn[] = {
		0x9a, 0x67, 0xd3, 0xad, 0x81, 0xed, 0xdf, 0x40, 0xd1, 0x65, 0xbf, 0xb4, 0xbf, 0xb4, 0x00
	};
	ASSERT_TRUE(cjk_looks_like_gbk(gbk_trad_cn));
	const uint8_t gbk_trad_sco[] = {
		0x9a, 0x67, 0xd3, 0xad, 0x81, 0xed, 0xdf, 0x40, 0xd1, 0x65, 0xbf, 0xb4, 0xbf, 0xb4, 'A'
	};
	ASSERT_TRUE(cjk_sco_probe_is_gbk(gbk_trad_sco, 0, sizeof(gbk_trad_sco)));

	// Explicit GBK text whose extension bytes also resemble Shift-JIS kana ("偽識" + 'A')
	// must retain GBK tokenization when GBK reaches a valid command boundary.
	const uint8_t gbk_ext_valid[] = { 0x82, 0xce, 0xd7, 0x52, 'A' };
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(GBK, gbk_ext_valid, 0, sizeof(gbk_ext_valid)), GBK);

	// Valid GBK line followed by 'R' and a Shift-JIS line ("我爱你" + 'R' + "女ﾉ子図鑑" + '{'):
	// must preserve the GBK boundary at 'R' for the Chinese line rather than merging both lines.
	const uint8_t gbk_then_sjis[] = {
		0xce, 0xd2, 0xb0, 0xae, 0xc4, 0xe3, 'R',
		0x8f, 0x97, 0xc9, 0x8e, 0x71, 0x90, 0x7d, 0x8a, 0xd3, '{'
	};
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(GBK, gbk_then_sjis, 0, sizeof(gbk_then_sjis)), GBK);
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(GBK, gbk_then_sjis, 7, sizeof(gbk_then_sjis)), SHIFT_JIS);

	// Shift-JIS "ﾊﾞｰｼﾞｮﾝ、女ﾉ子図鑑" + '{': GBK stops inside '、' (0x81 0x41) on 'A'
	// with a non-GB2312 trailing pair (0xdd 0x81) and fails continuation on 'q' (0x71).
	// Must recover as Shift-JIS in both GBK mode and Auto-mode GBK probing.
	const uint8_t sjis_voiced_comma[] = {
		0xca, 0xde, 0xb0, 0xbc, 0xde, 0xae, 0xdd, 0x81, 0x41,
		0x8f, 0x97, 0xc9, 0x8e, 0x71, 0x90, 0x7d, 0x8a, 0xd3, '{'
	};
	ASSERT_EQUAL(cjk_detect_sco_message_encoding(GBK, sjis_voiced_comma, 0, sizeof(sjis_voiced_comma)), SHIFT_JIS);
	ASSERT_TRUE(!cjk_sco_probe_is_gbk(sjis_voiced_comma, 0, sizeof(sjis_voiced_comma)));

	// Rance 2 classic page 20 @ 0x0056a: Shift-JIS "ﾏだ､何ｶｱﾙﾉｶ？" + '!'. GBK pairs 0xb6 0x81
	// and stops on 0x48 (the trail byte of '？'); the cut-off 0x81 must not count as a
	// Shift-JIS error and switch the whole game to GBK.
	const uint8_t r2_question[] = {
		0xcf, 0x82, 0xbe, 0xa4, 0x89, 0xbd, 0xb6, 0xb1, 0xd9, 0xc9, 0xb6, 0x81, 0x48, '!'
	};
	ASSERT_TRUE(!cjk_sco_probe_is_gbk(r2_question, 0, sizeof(r2_question)));
	// GBK "魅魔測試" + 'R' + "好像沒問題" + 'A': Shift-JIS reads 0x87 0x52 as one character and runs
	// on into the second line. Only the byte that completes the cut character may be scored, not
	// the second line, so the first line stays GBK.
	const uint8_t gbk_two_lines[] = {
		0xf7, 0xc8, 0xc4, 0xa7, 0x9c, 0x79, 0xd4, 0x87, 'R',
		0xba, 0xc3, 0xcf, 0xf1, 0x9b, 0x5d, 0x86, 0x96, 0xee, 0x7d, 'A'
	};
	ASSERT_TRUE(cjk_sco_probe_is_gbk(gbk_two_lines, 0, sizeof(gbk_two_lines)));

	// Verify ZH 0 + Shift-JIS -> GBK transcoding renders recovered Yakata 456 staff label legibly.
	const uint8_t staff_sjis[] = {
		0x83, 0x58, 0x83, 0x5e, 0x83, 0x62, 0x83, 0x74, 0xc9,
		0x83, 0x52, 0xb0, 0x83, 0x69, 0xb0, 0x00
	};
	uint8_t *staff_zen = han2zen(staff_sjis, SHIFT_JIS);
	char *staff_gbk = codeconv(GBK, SHIFT_JIS, (const char *)staff_zen);
	uint8_t *staff_utf = gbk2utf((const uint8_t *)staff_gbk);
	ASSERT_STRCMP((const char *)staff_utf, "スタッフのコーナー");
	free(staff_zen);
	free(staff_gbk);
	free(staff_utf);
}

void hankaku_test(void) {
	zen2han_test();
	han2zen_test();
	format_number_test();
	format_number_zenkaku_test();
	chs_tbl_test();
	cjk_looks_like_gbk_test();
	sco_message_encoding_test();
}
