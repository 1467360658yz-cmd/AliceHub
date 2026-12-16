#ifndef SDL_MAIN_HANDLED
#define SDL_MAIN_HANDLED
#endif
#include <SDL.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "hub/model.h"
#include "hub/fs_util.h"
#include "hub/controller_runtime.h"
#include "launcher.h"
#include "picker_art.h"
#include "picker_renderer.h"

#define ROOT "sdmc:/switch/alicehub/" ALICEHUB_ENGINE
#define GAMES ROOT "/games"
#define SAVES ROOT "/saves"

int alicehub_switch_engine_main(int argc, char **argv);

#if defined(__SWITCH__) && defined(ALICEHUB_SWITCH_XSYSTEM4)
/* Double libnx's default 8 MiB nvdrv TransferMemory for Mesa/Nouveau GLES under stock 307 MHz GPU. */
u32 __nx_nv_transfermem_size = 0x1000000;
#endif

#ifdef __SWITCH__
__attribute__((aligned(16))) char __libnx_exception_stack[0x1000];
u64 __libnx_exception_stack_size = sizeof(__libnx_exception_stack);

static char *crash_append_str(char *p, char *end, const char *s)
{
    while (*s && p < end)
        *p++ = *s++;
    return p;
}

static char *crash_append_hex(char *p, char *end, u64 v)
{
    static const char hex[] = "0123456789abcdef";
    p = crash_append_str(p, end, "0x");
    for (int shift = 60; shift >= 0 && p < end; shift -= 4)
        *p++ = hex[(v >> shift) & 0xfu];
    return p;
}

void __libnx_exception_handler(ThreadExceptionDump *ctx)
{
    char buf[512];
    char *p = buf;
    char *end = buf + sizeof(buf) - 1;
    p = crash_append_str(p, end, "AliceHub Switch Crash (" ALICEHUB_ENGINE ")\nerror_desc=");
    p = crash_append_hex(p, end, ctx ? ctx->error_desc : 0);
    p = crash_append_str(p, end, "\npc=");
    p = crash_append_hex(p, end, ctx ? ctx->pc.x : 0);
    p = crash_append_str(p, end, "\nlr=");
    p = crash_append_hex(p, end, ctx ? ctx->lr.x : 0);
    p = crash_append_str(p, end, "\nsp=");
    p = crash_append_hex(p, end, ctx ? ctx->sp.x : 0);
    p = crash_append_str(p, end, "\nfar=");
    p = crash_append_hex(p, end, ctx ? ctx->far.x : 0);
    p = crash_append_str(p, end, "\n");
    int fd = open("sdmc:/switch/alicehub/crash.log", O_WRONLY | O_CREAT | O_TRUNC, 0666);
    if (fd >= 0) {
        ssize_t ignored = write(fd, buf, (size_t)(p - buf));
        (void)ignored;
        close(fd);
    }
}
#endif

static char launch_error[512];
static bool romfs_mounted;

static void exit_romfs(void)
{
    if (romfs_mounted) {
        romfs_mounted = false;
        romfsExit();
    }
}

void alicehub_switch_set_launch_error(const char *message)
{
    size_t length = strcspn(message, "\r\n");
    if (length)
        snprintf(launch_error, sizeof(launch_error), "%.*s", (int)length, message);
    else
        snprintf(launch_error, sizeof(launch_error), "Engine startup failed");
}

static void picker_draw(Picker *picker, char **names, size_t count, size_t selected,
                        const u16 *logo, u16 *const covers[CARD_COUNT],
                        const char *error_game, const char *error)
{
    for (int y = 0; y < PICKER_HEIGHT; ++y)
        picker_panel(picker, 0, y, PICKER_WIDTH, 1, 0, picker_mix(0x171C2E, 0x0E1014, y * 255 / PICKER_HEIGHT));
    picker_panel(picker, 0, 0, PICKER_WIDTH, 106, 0, SURFACE);
    picker_panel(picker, 0, 106, PICKER_WIDTH, 1, 0, OUTLINE);
    if (logo)
        picker_image(picker, 64, 23, 58, 58, 15, logo);
    picker_label(picker, 141, 65, 470, 36, INK, "AliceHub");
    picker_panel(picker, 944, 32, 272, 42, 21, CHIP);
    picker_label(picker, 969, 60, 1202, 21, PRIMARY, ALICEHUB_ENGINE "  /  SWITCH");

    picker_label(picker, 64, 151, 450, 17, PRIMARY, "LOCAL LIBRARY");
    picker_label(picker, 64, 203, 825, 44, INK, "Your games");
    if (count) {
        char position[64];
        snprintf(position, sizeof(position), "%zu of %zu", selected + 1, count);
        picker_label(picker, 1070, 200, 1216, 21, MUTED, position);
        size_t first = selected / CARD_COUNT * CARD_COUNT;
        for (size_t i = first; i < count && i < first + CARD_COUNT; ++i) {
            int x = 64 + (int)(i - first) * (CARD_WIDTH + 18);
            bool focus = i == selected;
            picker_panel(picker, x, 242, CARD_WIDTH, 334, 22, focus ? PRIMARY : OUTLINE);
            picker_panel(picker, x + 3, 245, CARD_WIDTH - 6, 328, 19, focus ? 0x252C47 : SURFACE);
            if (covers[i - first])
                picker_image(picker, x + 12, 254, ART_WIDTH, ART_HEIGHT, 16, covers[i - first]);
            else
                picker_placeholder(picker, x + 12, 254, names[i]);
            picker_label(picker, x + 18, 492, x + CARD_WIDTH - 15, 25, INK, names[i]);
            if (focus) {
                picker_panel(picker, x + 17, 518, 117, 34, 17, CHIP);
                picker_label(picker, x + 31, 542, x + 129, 17, PRIMARY, "SELECTED");
            } else {
                picker_label(picker, x + 18, 542, x + CARD_WIDTH - 15, 17, MUTED, "LOCAL GAME");
            }
        }
    } else {
        picker_panel(picker, 64, 242, 1152, 334, 22, OUTLINE);
        picker_panel(picker, 65, 243, 1150, 332, 21, SURFACE);
        picker_panel(picker, 596, 272, 88, 88, 23, CHIP);
        picker_panel(picker, 615, 300, 23, 12, 4, PRIMARY);
        picker_panel(picker, 615, 308, 50, 29, 6, PRIMARY);
        picker_label(picker, 484, 408, 900, 32, INK, "Your library is empty");
        picker_label(picker, 398, 447, 1080, 22, MUTED, "Copy each game into its own folder here:");
        picker_panel(picker, 288, 471, 704, 54, 15, VARIANT);
        picker_label(picker, 316, 505, 960, 21, PRIMARY, GAMES);
    }
    picker_panel(picker, 0, 628, PICKER_WIDTH, 1, 0, OUTLINE);
    picker_panel(picker, 0, 629, PICKER_WIDTH, 91, 0, SURFACE);
    if (count) {
        picker_panel(picker, 64, 652, 92, 34, 17, VARIANT);
        picker_label(picker, 78, 676, 150, 18, INK, "D-pad");
        picker_label(picker, 170, 676, 450, 21, MUTED, "Browse games");
        picker_hint(picker, 930, "A", error ? "Dismiss" : "Start", true);
    }
    picker_hint(picker, 1110, "B", "Exit", false);

    if (error) {
        for (int y = 107; y < 628; ++y) {
            u16 *row = picker->pixels + y * picker->stride;
            for (int x = 0; x < PICKER_WIDTH; ++x)
                row[x] = (row[x] & 0xf7de) >> 1;
        }
        picker_panel(picker, 222, 242, 836, 286, 23, OUTLINE);
        picker_panel(picker, 224, 244, 832, 282, 21, VARIANT);
        picker_panel(picker, 258, 274, 43, 43, 14, 0x3A2A0A);
        picker_label(picker, 274, 306, 295, 27, WARN, "!");
        picker_label(picker, 318, 305, 1022, 28, WARN, "Unable to start game");
        picker_label(picker, 259, 365, 1020, 32, INK, error_game);
        picker_label(picker, 259, 410, 1020, 21, MUTED, error);
        picker_panel(picker, 258, 450, 177, 46, 16, PRIMARY);
        picker_label(picker, 279, 479, 415, 20, ON_PRIMARY, "A   Dismiss");
    }
}

static int compare_names(const void *a, const void *b)
{
    return strcasecmp(*(const char *const *)a, *(const char *const *)b);
}

static const char *resolve_game(const char *game, char target[HUB_PATH_SIZE], bool *uses_dsr)
{
#if defined(ALICEHUB_SWITCH_XSYSTEM4)
    return hub_system4_resolve(game, target, uses_dsr) ? NULL : "No readable System 4 launcher or script";
#else
    strcpy(target, game);
    *uses_dsr = false;
    DIR *dir = opendir(game);
    if (!dir)
        return "Cannot open the game folder";
    bool found = false;
    for (struct dirent *ent = readdir(dir); ent; ent = readdir(dir)) {
        const char *name = ent->d_name;
#if defined(ALICEHUB_SWITCH_XSYSTEM35)
        if (strcasecmp(name, "xsystem35.gr") && strcasecmp(name, "adisk.ald")) {
            size_t len = strlen(name);
            size_t suffix = len >= 10 && !strcasecmp(name + len - 8, "_chs.ald") ? 8 : 4;
            if (len < suffix + 2 || strcasecmp(name + len - 4, ".ald") ||
                toupper((unsigned char)name[len - suffix - 2]) != 'S' ||
                toupper((unsigned char)name[len - suffix - 1]) < 'A' ||
                toupper((unsigned char)name[len - suffix - 1]) > 'Z')
                continue;
        }
#else
        if (strcasecmp(name, "ADISK.DAT") && strcasecmp(name, "GDISK.DAT") && strcasecmp(name, "AGAME.DAT"))
            continue;
#endif
        char path[768];
        struct stat st;
        if ((size_t)snprintf(path, sizeof(path), "%s/%s", game, name) >= sizeof(path) ||
            stat(path, &st) || !S_ISREG(st.st_mode))
            continue;
        FILE *fp = fopen(path, "rb");
        if (!fp)
            continue;
#if !defined(ALICEHUB_SWITCH_XSYSTEM35)
        unsigned char header[4];
        if (fread(header, 1, sizeof(header), fp) == sizeof(header)) {
            int link = header[0] | header[1] << 8;
            int data = header[2] | header[3] << 8;
            found = link > 0 && data > link && (data - 1) * 256L < st.st_size;
        }
#else
        found = fgetc(fp) != EOF;
#endif
        fclose(fp);
        if (found)
            break;
    }
    closedir(dir);
    if (found)
        return NULL;
#if defined(ALICEHUB_SWITCH_XSYSTEM35)
    return "No readable scenario ALD or xsystem35.gr";
#else
    return "Missing or invalid System 3 scenario disk (ADISK.DAT, GDISK.DAT, or AGAME.DAT)";
#endif
#endif
}

static int choose_game(Picker *picker, char game[HUB_PATH_SIZE], char target[HUB_PATH_SIZE],
                       bool *uses_dsr, const char *initial_error)
{
    char error_game[512];
    const char *error = initial_error;
    if (error)
        snprintf(error_game, sizeof(error_game), "%s", strrchr(game, '/') + 1);
    DIR *dir = opendir(GAMES);
    char **names = NULL;
    size_t count = 0;
    if (dir) {
        for (struct dirent *ent; (ent = readdir(dir));) {
            struct stat st;
            if (ent->d_name[0] == '.' ||
                (size_t)snprintf(game, HUB_PATH_SIZE, GAMES "/%s", ent->d_name) >= HUB_PATH_SIZE ||
                stat(game, &st) || !S_ISDIR(st.st_mode))
                continue;
            char *name = strdup(ent->d_name);
            char **next = name ? realloc(names, (count + 1) * sizeof(*names)) : NULL;
            if (!next) {
                free(name);
                break;
            }
            names = next;
            names[count++] = name;
        }
        closedir(dir);
    }
    if (count > 1)
        qsort(names, count, sizeof(*names), compare_names);

    const u64 directions = HidNpadButton_Up | HidNpadButton_Down | HidNpadButton_Left | HidNpadButton_Right;
    PadState pad;
    PadRepeater repeater;
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&pad);
    padRepeaterInitialize(&repeater, 18, 6);
    size_t selected = 0;
    for (size_t i = 0; error && i < count; ++i)
        if (!strcmp(names[i], error_game)) {
            selected = i;
            break;
        }
    u16 *logo = picker_art_load("romfs:/alicehub.png", 58, 58);
    u16 *covers[CARD_COUNT] = {0};
    size_t page = selected / CARD_COUNT * CARD_COUNT, loaded = 0;
    int accepted = 0;
    bool redraw = true;
    bool wait_for_a_release = initial_error != NULL;
    while (appletMainLoop()) {
        padUpdate(&pad);
        u64 keys = padGetButtonsDown(&pad);
        u64 held = padGetButtons(&pad);
        if (keys & (HidNpadButton_B | HidNpadButton_Plus))
            break;
        if (wait_for_a_release) {
            keys &= ~HidNpadButton_A;
            wait_for_a_release = (held & HidNpadButton_A) != 0;
        }
        padRepeaterUpdate(&repeater, held & directions);
        keys |= padRepeaterGetButtons(&repeater);
        if (count && (keys & HidNpadButton_A)) {
            if (error) {
                error = NULL;
            } else {
                snprintf(game, HUB_PATH_SIZE, GAMES "/%s", names[selected]);
                error = resolve_game(game, target, uses_dsr);
                if (!error) {
                    accepted = 1;
                    break;
                }
                snprintf(error_game, sizeof(error_game), "%s", names[selected]);
            }
            redraw = true;
        }
        if (count && (keys & directions)) {
            size_t next = keys & (HidNpadButton_Up | HidNpadButton_Left)
                ? (selected + count - 1) % count : (selected + 1) % count;
            redraw |= selected != next || error != NULL;
            selected = next;
            error = NULL;
        }
        size_t first = selected / CARD_COUNT * CARD_COUNT;
        if (first != page) {
            for (size_t i = 0; i < loaded; ++i) {
                free(covers[i]);
                covers[i] = NULL;
            }
            page = first;
            loaded = 0;
        }
        if (!redraw && loaded < CARD_COUNT && first + loaded < count) {
            char path[512];
            if ((size_t)snprintf(path, sizeof(path), GAMES "/%s", names[first + loaded]) < sizeof(path)) {
                covers[loaded] = picker_art_cover(path, ART_WIDTH, ART_HEIGHT);
                redraw = covers[loaded] != NULL;
            }
            ++loaded;
        }
        // The linear framebuffer retains its pixels between presentations.
        picker_begin(picker, false);
        if (redraw) {
            picker_draw(picker, names, count, selected, logo, covers, error_game, error);
            redraw = false;
        }
        framebufferEnd(&picker->fb);
        svcSleepThread(16000000);
    }
    free(logo);
    for (size_t i = 0; i < loaded; ++i)
        free(covers[i]);
    for (size_t i = 0; i < count; ++i)
        free(names[i]);
    free(names);
    return accepted;
}

static bool ensure_save_dir(const char *path)
{
    struct stat st;
    return (!mkdir(path, 0777) || errno == EEXIST) && !lstat(path, &st) && S_ISDIR(st.st_mode);
}

static bool prepare_save(const char *game, const char *target, char *save, size_t size)
{
    const char *name = strrchr(game, '/') + 1;
    char key[HUB_PATH_SIZE];
#if defined(ALICEHUB_SWITCH_XSYSTEM4)
    HubGame checked;
    if (!hub_game_init(&checked, HUB_XSYSTEM4, name) ||
        !hub_system4_save_key(checked.name, game, target, key))
        return false;
#else
    (void)target;
    if ((size_t)snprintf(key, sizeof(key), "%s", name) >= sizeof(key))
        return false;
#endif
    if ((size_t)snprintf(save, size, SAVES "/%s", key) >= size || !ensure_save_dir(SAVES))
        return false;
    for (char *slash = strchr(save + sizeof(SAVES), '/'); slash; slash = strchr(slash + 1, '/')) {
        *slash = '\0';
        bool ok = ensure_save_dir(save);
        *slash = '/';
        if (!ok)
            return false;
    }
    return hub_save_recover(save) && ensure_save_dir(save);
}

#if defined(ALICEHUB_SWITCH_XSYSTEM35)
static bool contains_icase(const char *hay, const char *needle)
{
    if (!hay || !needle || !*needle)
        return false;
    size_t nlen = strlen(needle);
    for (const char *p = hay; *p; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)needle[i]))
            ++i;
        if (i == nlen)
            return true;
    }
    return false;
}

static bool has_word_icase(const char *hay, const char *word)
{
    if (!hay || !word || !*word)
        return false;
    size_t wlen = strlen(word);
    for (const char *p = hay; *p; ++p) {
        if (p > hay && isalnum((unsigned char)p[-1]))
            continue;
        size_t i = 0;
        while (i < wlen && p[i] &&
               tolower((unsigned char)p[i]) == tolower((unsigned char)word[i]))
            ++i;
        if (i == wlen && !isalnum((unsigned char)p[wlen]))
            return true;
    }
    return false;
}

static const char *match_xsystem35_modifier_game(const char *text)
{
    if (!text || !*text)
        return NULL;
    if (contains_icase(text, "kichiku") || strstr(text, "鬼畜王"))
        return "kichikuou";
    if ((contains_icase(text, "kaeru") || contains_icase(text, "panyo") ||
         strstr(text, "かえるにょ") || strstr(text, "ぱにょ") || strstr(text, "青蛙")) &&
        !contains_icase(text, "alice") && !strstr(text, "アリス") &&
        !strstr(text, "国にょ") && !strstr(text, "蛙国") && !strstr(text, "蛙國"))
        return "kaerunyo";
    if ((contains_icase(text, "escalayer") || contains_icase(text, "doki_sa") ||
         strstr(text, "エスカレイヤー") || strstr(text, "超昂")) &&
        !contains_icase(text, "reboot") && !contains_icase(text, "ixseal") &&
        !strstr(text, "エスカレイヤーR") && !strstr(text, "超昂神") &&
        !strstr(text, "超昂閃") && !strstr(text, "超昂闪") && !strstr(text, "超昂大"))
        return "escalayer";
    if (contains_icase(text, "daiakuji") || contains_icase(text, "daiaku") ||
        strstr(text, "大悪司") || strstr(text, "大恶司"))
        return "daiakuji";
    if (contains_icase(text, "rance5d") || contains_icase(text, "rance_5d") ||
        contains_icase(text, "r5d_") ||
        strstr(text, "兰斯5D") || strstr(text, "兰斯5d") ||
        strstr(text, "ランス5D") || strstr(text, "ランス5d"))
        return "rance5d";
    if (contains_icase(text, "tsumamigui2") || contains_icase(text, "tsumamigui_2") ||
        contains_icase(text, "tsumamigui 2") ||
        strstr(text, "妻みぐい2") || strstr(text, "妻みぐい２") ||
        strstr(text, "妻中蜜2") || strstr(text, "妻中蜜２"))
        return "tsumamigui2";
    if ((contains_icase(text, "tsumamigui") || strstr(text, "妻みぐい") || strstr(text, "妻中蜜")) &&
        !contains_icase(text, "tsumamigui2") && !contains_icase(text, "tsumamigui_2") &&
        !contains_icase(text, "tsumamigui 2") &&
        !contains_icase(text, "tsumamigui3") && !contains_icase(text, "tsumamigui_3") &&
        !contains_icase(text, "tsumamigui 3") &&
        !strstr(text, "妻みぐい2") && !strstr(text, "妻みぐい２") &&
        !strstr(text, "妻みぐい3") && !strstr(text, "妻みぐい３") &&
        !strstr(text, "妻中蜜2") && !strstr(text, "妻中蜜２") &&
        !strstr(text, "妻中蜜3") && !strstr(text, "妻中蜜３"))
        return "tsumamigui";
    if ((contains_icase(text, "rance04") || contains_icase(text, "rance_04") ||
         contains_icase(text, "rance4") || contains_icase(text, "rance_4") ||
         contains_icase(text, "rance 4") || contains_icase(text, "ranceiv") ||
         contains_icase(text, "rance iv") || contains_icase(text, "rance_iv") ||
         strstr(text, "兰斯4") || strstr(text, "兰斯04") ||
         strstr(text, "兰斯IV") || strstr(text, "兰斯iv") || strstr(text, "兰斯Ⅳ") ||
         strstr(text, "ランス4") || strstr(text, "ランス04") ||
         strstr(text, "ランスIV") || strstr(text, "ランスiv") || strstr(text, "ランスⅣ")) &&
        !contains_icase(text, "rance41") && !contains_icase(text, "rance42") &&
        !contains_icase(text, "rance_41") && !contains_icase(text, "rance_42") &&
        !contains_icase(text, "rance 41") && !contains_icase(text, "rance 42") &&
        !strstr(text, "兰斯41") && !strstr(text, "兰斯42") &&
        !strstr(text, "ランス41") && !strstr(text, "ランス42") &&
        !contains_icase(text, "4.1") && !contains_icase(text, "4.2") &&
        !contains_icase(text, "4_1") && !contains_icase(text, "4_2") &&
        !strstr(text, "４．１") && !strstr(text, "４．２") &&
        !contains_icase(text, "opt") && !contains_icase(text, "hint") &&
        !contains_icase(text, "5d"))
        return "rance04";
    if ((contains_icase(text, "tt2sa") || contains_icase(text, "toushin2") ||
         contains_icase(text, "toushin_2") || contains_icase(text, "toushin 2") ||
         contains_icase(text, "toushintoshi2") ||
         strstr(text, "闘神都市2") || strstr(text, "闘神都市２") || contains_icase(text, "闘神都市ii") ||
         strstr(text, "斗神都市2") || strstr(text, "斗神都市２") || contains_icase(text, "斗神都市ii")) &&
        !contains_icase(text, "toushin2sp") && !contains_icase(text, "toushin2_sp") &&
        !contains_icase(text, "toushin2-sp") && !contains_icase(text, "toushin 2 sp") &&
        !contains_icase(text, "2sp") && !contains_icase(text, "toushin2gd") &&
        !contains_icase(text, "toushin2_gd") && !contains_icase(text, "soshite") &&
        !strstr(text, "そして") && !strstr(text, "然后") && !strstr(text, "然後") &&
        !contains_icase(text, "iii"))
        return "toushin2";
    if ((contains_icase(text, "toushinsa") || contains_icase(text, "toushin1") ||
         contains_icase(text, "toushin_1") || contains_icase(text, "toushin 1") ||
         contains_icase(text, "toushintoshi") ||
         strstr(text, "闘神都市") || strstr(text, "斗神都市")) &&
        !contains_icase(text, "toushin2") && !contains_icase(text, "toushin_2") &&
        !contains_icase(text, "toushin 2") && !contains_icase(text, "toushin3") &&
        !contains_icase(text, "toushin_3") && !contains_icase(text, "toushin 3") &&
        !contains_icase(text, "tt2sa") && !contains_icase(text, "soshite") &&
        !contains_icase(text, "hint") &&
        !strstr(text, "2") && !strstr(text, "２") &&
        !strstr(text, "3") && !strstr(text, "３") &&
        !contains_icase(text, "ii") && !contains_icase(text, "iii"))
        return "toushin1";
    if (contains_icase(text, "onlyyourecross") || contains_icase(text, "onlyyou_recross") ||
        contains_icase(text, "recross") || contains_icase(text, "re-cross") ||
        contains_icase(text, "オンリーsa") ||
        strstr(text, "リ・クルス") || strstr(text, "リクルス"))
        return "onlyyourecross";
    if ((contains_icase(text, "pastelchime") || contains_icase(text, "pastel_chime") ||
         contains_icase(text, "pastel chime") || contains_icase(text, "ぱすてるsa") ||
         strstr(text, "ぱすてるチャイム") || strstr(text, "パステルチャイム") ||
         strstr(text, "粉彩铃音") || strstr(text, "帕斯蒂尔的铃音")) &&
        !contains_icase(text, "continue") && !contains_icase(text, "cpp") &&
        !contains_icase(text, "c++") && !strstr(text, "++") &&
        !contains_icase(text, "bind") &&
        !strstr(text, "2") && !strstr(text, "２") &&
        !strstr(text, "3") && !strstr(text, "３"))
        return "pastelchime";
    if ((has_word_icase(text, "dalk") || contains_icase(text, "dalk_sa") ||
         contains_icase(text, "dalk_base") || strstr(text, "ダルク")) &&
        !contains_icase(text, "gaiden") && !contains_icase(text, "hint") &&
        !strstr(text, "外伝") && !strstr(text, "外传") && !strstr(text, "外傳"))
        return "dalk";
    if (contains_icase(text, "oudouyuusha") || contains_icase(text, "oudou_yuusha") ||
        contains_icase(text, "oudou") || contains_icase(text, "王道sa") ||
        strstr(text, "王道勇者"))
        return "oudouyuusha";
    return NULL;
}

static const char *resolve_xsystem35_modifier_game(const char *game_dir, char buf[64])
{
    char marker[HUB_PATH_SIZE];
    if ((size_t)snprintf(marker, sizeof(marker), "%s/.alicehub-online-v1", game_dir) < sizeof(marker)) {
        FILE *fp = fopen(marker, "rb");
        if (fp) {
            size_t n = fread(buf, 1, 63, fp);
            fclose(fp);
            buf[n] = '\0';
            buf[strcspn(buf, "\r\n")] = '\0';
            if (buf[0])
                return buf;
        }
    }
    const char *base = strrchr(game_dir, '/');
    const char *matched = match_xsystem35_modifier_game(base ? base + 1 : game_dir);
    if (matched)
        return matched;
    DIR *dir = opendir(game_dir);
    if (!dir)
        return NULL;
    for (struct dirent *ent; (ent = readdir(dir)); ) {
        matched = match_xsystem35_modifier_game(ent->d_name);
        if (matched)
            break;
    }
    closedir(dir);
    return matched;
}
#endif

static int launch_game(const char *game, char *target, char *save)
{
    SDL_SetMainReady();
    setenv("ALICEHUB_GAME_DIR", game, 1);
    switch_controls_load(ALICEHUB_ENGINE, game);
    HubSettings settings = {0};
    hub_settings_load(HUB_ROOT, &settings);
    if (settings.target_fps > 0) {
        char fps_val[16];
        snprintf(fps_val, sizeof(fps_val), "%d", settings.target_fps);
        setenv("ALICEHUB_TARGET_FPS", fps_val, 1);
    } else {
        unsetenv("ALICEHUB_TARGET_FPS");
    }
    if (settings.vsync_mode == HUB_VSYNC_ON)
        setenv("ALICEHUB_FORCE_VSYNC", "on", 1);
    else if (settings.vsync_mode == HUB_VSYNC_OFF)
        setenv("ALICEHUB_FORCE_VSYNC", "off", 1);
    else
        unsetenv("ALICEHUB_FORCE_VSYNC");
    HubUpscalingConfig upscaler = hub_game_upscaler_config_get(game);
    setenv("ALICEHUB_UPSCALER", hub_upscaler_value(upscaler.mode), 1);
    if (upscaler.mode != HUB_UPSCALER_DEFAULT) {
        char num[16];
        if (hub_upscaler_supports_strength(upscaler.mode)) {
            snprintf(num, sizeof(num), "%d", upscaler.strength);
            setenv("ALICEHUB_UPSCALER_STRENGTH", num, 1);
        } else {
            unsetenv("ALICEHUB_UPSCALER_STRENGTH");
        }
        if (hub_upscaler_supports_deblur(upscaler.mode)) {
            snprintf(num, sizeof(num), "%d", upscaler.deblur);
            setenv("ALICEHUB_UPSCALER_DEBLUR", num, 1);
        } else {
            unsetenv("ALICEHUB_UPSCALER_DEBLUR");
        }
        if (hub_upscaler_supports_edge_threshold(upscaler.mode)) {
            snprintf(num, sizeof(num), "%d", upscaler.edge_threshold);
            setenv("ALICEHUB_UPSCALER_EDGE_THRESHOLD", num, 1);
        } else {
            unsetenv("ALICEHUB_UPSCALER_EDGE_THRESHOLD");
        }
        if (hub_upscaler_supports_softness(upscaler.mode)) {
            snprintf(num, sizeof(num), "%d", upscaler.softness);
            setenv("ALICEHUB_UPSCALER_SOFTNESS", num, 1);
        } else {
            unsetenv("ALICEHUB_UPSCALER_SOFTNESS");
        }
        if (hub_upscaler_supports_anti_ring(upscaler.mode)) {
            setenv("ALICEHUB_UPSCALER_ANTI_RING", upscaler.anti_ring ? "1" : "0", 1);
        } else {
            unsetenv("ALICEHUB_UPSCALER_ANTI_RING");
        }
        snprintf(num, sizeof(num), "%d", upscaler.vibrance);
        setenv("ALICEHUB_UPSCALER_VIBRANCE", num, 1);
        snprintf(num, sizeof(num), "%d", upscaler.gamma_pct);
        setenv("ALICEHUB_UPSCALER_GAMMA", num, 1);
        snprintf(num, sizeof(num), "%d", upscaler.min_scale_pct);
        setenv("ALICEHUB_UPSCALER_MIN_SCALE", num, 1);
    } else {
        unsetenv("ALICEHUB_UPSCALER_STRENGTH");
        unsetenv("ALICEHUB_UPSCALER_DEBLUR");
        unsetenv("ALICEHUB_UPSCALER_EDGE_THRESHOLD");
        unsetenv("ALICEHUB_UPSCALER_SOFTNESS");
        unsetenv("ALICEHUB_UPSCALER_ANTI_RING");
        unsetenv("ALICEHUB_UPSCALER_VIBRANCE");
        unsetenv("ALICEHUB_UPSCALER_GAMMA");
        unsetenv("ALICEHUB_UPSCALER_MIN_SCALE");
    }
    HubAudioMixerConfig audio_mixer = hub_game_audio_mixer_get(game);
    if (!hub_audio_mixer_is_default(&audio_mixer)) {
        char mix_val[64];
        snprintf(mix_val, sizeof(mix_val), "%d,%d,%d,%d,%u",
                 audio_mixer.master_pct, audio_mixer.bgm_pct,
                 audio_mixer.se_pct, audio_mixer.voice_pct, audio_mixer.mute_mask);
        setenv("ALICEHUB_AUDIO_MIXER", mix_val, 1);
    } else {
        unsetenv("ALICEHUB_AUDIO_MIXER");
    }
#if defined(ALICEHUB_SWITCH_XSYSTEM4)
    setenv("XSYSTEM4_HOME", ROOT, 1);
    setenv("XSYS4_MOD_CONFIG_FILE", ROOT "/modifier_config.json", 1);
    HubSettings hub_cfg = {0};
    (void)hub_settings_load(ROOT, &hub_cfg);
    setenv("ALICEHUB_SHADER_CACHE", hub_cfg.shader_cache_disabled ? "0" : "1", 1);
    char shader_cache_dir[HUB_PATH_SIZE] = {0};
    if (!hub_cfg.shader_cache_disabled && hub_shader_cache_dir(ROOT, shader_cache_dir))
        setenv("ALICEHUB_SHADER_CACHE_DIR", shader_cache_dir, 1);
    else
        unsetenv("ALICEHUB_SHADER_CACHE_DIR");
    const char *enc = hub_text_encoding_cli(hub_game_encoding_get(game));
    char *args[10];
    int argc = 0;
    args[argc++] = ALICEHUB_ENGINE;
    args[argc++] = "--save-folder";
    args[argc++] = save;
    args[argc++] = "--save-format=rsm";
    args[argc++] = "--joypad";
    if (enc) {
        args[argc++] = "--encoding";
        args[argc++] = (char *)enc;
    }
    args[argc++] = target;
    args[argc] = NULL;
    return alicehub_switch_engine_main(argc, args);
#elif defined(ALICEHUB_SWITCH_XSYSTEM35)
    setenv("XSYSTEM35_SOUNDFONT", "romfs:/soundfonts/TimGM6mb.sf2", 1);
    char mod_game_buf[64];
    const char *mod_game = resolve_xsystem35_modifier_game(game, mod_game_buf);
    if (mod_game && *mod_game)
        setenv("XSYSTEM35_MODIFIER_GAME", mod_game, 1);
    else
        unsetenv("XSYSTEM35_MODIFIER_GAME");
    int font_scale = hub_game_font_scale_get(game);
    if (font_scale != HUB_FONT_SCALE_DEFAULT) {
        char fs_val[16];
        snprintf(fs_val, sizeof(fs_val), "%d", font_scale);
        setenv("XSYS35_FONT_SCALE", fs_val, 1);
    } else {
        unsetenv("XSYS35_FONT_SCALE");
    }
    const char *enc = hub_text_encoding_cli(hub_game_encoding_get(game));
    char *args[10];
    int argc = 0;
    args[argc++] = ALICEHUB_ENGINE;
    args[argc++] = "-gamedir";
    args[argc++] = target;
    args[argc++] = "-savedir";
    args[argc++] = save;
    if (enc) {
        args[argc++] = "-encoding";
        args[argc++] = (char *)enc;
    }
    args[argc] = NULL;
    return alicehub_switch_engine_main(argc, args);
#else
    exit_romfs(); // System 3 mounts its own ROMFS at entry.
    char literal_save[HUB_PATH_SIZE + 1];
    snprintf(literal_save, sizeof(literal_save), "%s/", save);
    char *args[] = { ALICEHUB_ENGINE, "-gamedir", target, "-savedir", literal_save, "-fullscreen", NULL };
    return alicehub_switch_engine_main(SDL_arraysize(args) - 1, args);
#endif
}

static int standalone_main(void)
{
    char game[HUB_PATH_SIZE], target[HUB_PATH_SIZE], save[HUB_PATH_SIZE];
    bool uses_dsr;
    if (!romfs_mounted) {
        if (R_FAILED(romfsInit()))
            return 1;
        romfs_mounted = true;
    }
    static bool romfs_atexit;
    if (!romfs_atexit) {
        if (atexit(exit_romfs)) {
            exit_romfs();
            return 1;
        }
        romfs_atexit = true;
    }
    bool retained_nv = false;
    int result = 1;
    for (;;) {
        Picker picker = {0};
        if (!picker_open(&picker)) {
            picker_close(&picker);
            break;
        }
        bool selected;
        while ((selected = choose_game(&picker, game, target, &uses_dsr, *launch_error ? launch_error : NULL)) &&
               !prepare_save(game, target, save, sizeof(save)))
            alicehub_switch_set_launch_error("Cannot create a writable save folder under " SAVES);
        if (!selected) {
            picker_close(&picker);
            result = 0;
            break;
        }
        // The picker and EGL share nvdrv. Keep it open while switching framebuffers.
        if (!retained_nv) {
            if (R_FAILED(nvInitialize())) {
                picker_close(&picker);
                break;
            }
            if (atexit(nvExit)) {
                picker_close(&picker);
                nvExit();
                break;
            }
            retained_nv = true;
        }
        picker_close(&picker);
        *launch_error = '\0';
        result = launch_game(game, target, save);
#if !defined(ALICEHUB_SWITCH_XSYSTEM4) && !defined(ALICEHUB_SWITCH_XSYSTEM35)
        if (!*launch_error)
            return result;
        if (R_FAILED(romfsInit()))
            return result;
        romfs_mounted = true;
#endif
        if (!*launch_error)
            break;
        SDL_Quit();
    }
    exit_romfs();
    return result;
}

static HubHandoff request;

static void return_to_hub(void)
{
    /* Stop any lingering SDL audio/timer threads before hbloader unmaps this NRO. */
    if (SDL_WasInit(0) != 0)
        SDL_Quit();
    if (!envHasNextLoad() || access(HUB_NRO, R_OK) != 0)
        return;
    snprintf(request.error, sizeof(request.error), "%s", launch_error);
    if (!hub_handoff_write(HUB_ROOT, true, &request))
        hub_handoff_clear(HUB_ROOT, true);
    if (R_FAILED(envSetNextLoad(HUB_NRO, HUB_NRO " " HUB_RETURN_ARG)))
        hub_handoff_clear(HUB_ROOT, true);
}

int main(int argc, char **argv)
{
    if (argc != 2 || strcmp(argv[1], HUB_REQUEST_ARG))
        return standalone_main();
    if (!hub_handoff_take(HUB_ROOT, false, &request) ||
        strcmp(hub_engines[request.game.engine].id, ALICEHUB_ENGINE))
        return standalone_main();
    if (atexit(return_to_hub))
        return 1;
    char game[HUB_PATH_SIZE], target[HUB_PATH_SIZE], save[HUB_PATH_SIZE];
    if (!hub_game_path(HUB_ROOT, &request.game, game)) {
        alicehub_switch_set_launch_error("Game path is too long");
        return 1;
    }
    bool uses_dsr;
    const char *reason = resolve_game(game, target, &uses_dsr);
    if (reason) {
        alicehub_switch_set_launch_error(reason);
        return 1;
    }
    if (!prepare_save(game, target, save, sizeof(save))) {
        alicehub_switch_set_launch_error("Cannot create a writable save folder under " SAVES);
        return 1;
    }
    if (R_FAILED(romfsInit())) {
        alicehub_switch_set_launch_error("Cannot open engine resources");
        return 1;
    }
    romfs_mounted = true;
    if (atexit(exit_romfs)) {
        exit_romfs();
        alicehub_switch_set_launch_error("Cannot register engine resource cleanup");
        return 1;
    }
    int result = launch_game(game, target, save);
    exit_romfs();
    return result;
}
