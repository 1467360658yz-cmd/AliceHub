#pragma once

#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SWITCH_MENU_ROWS 36
#define SWITCH_MENU_STATUS 160
#define SWITCH_MENU_QUICKSAVE_SLOTS 10
#define SWITCH_MENU_H_I18N 1

typedef enum {
    SWITCH_MENU_LANG_EN = 0,
    SWITCH_MENU_LANG_JA = 1,
    SWITCH_MENU_LANG_ZH = 2,
} SwitchMenuLang;

typedef enum {
    SWITCH_MENU_PAGE_MAIN = 0,
    SWITCH_MENU_PAGE_MODIFIERS = 1,
    SWITCH_MENU_PAGE_QUICKSAVE = 2,
    SWITCH_MENU_PAGE_AUDIO_MIXER = 3,
    SWITCH_MENU_PAGE_TYPOGRAPHY = 4,
    SWITCH_MENU_PAGE_LIVE_EDIT = 5,
    SWITCH_MENU_PAGE_AI_TRANSLATE = 6,
    SWITCH_MENU_PAGE_MENU_ORDER = 7,
} SwitchMenuPage;

typedef enum {
    SWITCH_MENU_QS_LOAD = 0,
    SWITCH_MENU_QS_SAVE = 1,
    SWITCH_MENU_QS_DELETE = 2,
} SwitchMenuQuickSaveOp;

typedef struct {
    int slot;
    bool exists;
    bool compatible;
    double timestamp_ms;
    char thumb_path[512];
} SwitchMenuQuickSaveSlot;

// Engine action IDs are private to each adapter. These roles let the shared
// menu insert its pages without depending on row indices or translated labels.
typedef enum {
    SWITCH_MENU_ROW_DEFAULT = 0,
    SWITCH_MENU_ROW_SPEED,
    SWITCH_MENU_ROW_RESTART,
} SwitchMenuRowRole;

typedef struct {
    const char *label;
    int action;
    bool adjustable;
    char value[32];
    bool confirm;
    bool close_after;
    SwitchMenuRowRole role;
} SwitchMenuRow;

typedef struct {
    const char *font;
    const char *capture_extension;
    bool (*present)(void *, SDL_Surface *);
    bool (*capture)(void *, const char *);
    size_t (*options)(void *, bool modifiers, SwitchMenuRow rows[SWITCH_MENU_ROWS]);
    void (*activate)(void *, int action, int direction, char status[SWITCH_MENU_STATUS]);
    size_t (*page_options)(void *, SwitchMenuPage page, SwitchMenuRow rows[SWITCH_MENU_ROWS]);
    size_t (*quicksave_slots)(void *, SwitchMenuQuickSaveSlot slots[SWITCH_MENU_QUICKSAVE_SLOTS],
                              bool *movie_playing_out);
    bool (*quicksave_action)(void *, SwitchMenuQuickSaveOp op, int slot,
                             char status[SWITCH_MENU_STATUS], bool *close_after_out);
    bool (*quicksave_supported)(void *);
} SwitchMenu;

/* Self-contained Hub language resolution shared by runtime_menu and all 3 engine adapters
 * without introducing extra link dependencies on model.c or platform_*.c. */

static inline int switch_menu_ascii_lower(int c)
{
    return (c >= 'A' && c <= 'Z') ? (c + ('a' - 'A')) : c;
}

static inline bool switch_menu_ieq_n(const char *s, size_t len, const char *lit)
{
    size_t i = 0;
    for (; i < len && lit[i]; ++i) {
        if (switch_menu_ascii_lower((unsigned char)s[i]) !=
            switch_menu_ascii_lower((unsigned char)lit[i]))
            return false;
    }
    return i == len && lit[i] == '\0';
}

/* Returns 2 = ZH, 1 = JA, 0 = explicit EN, -1 = empty / auto / C / POSIX, -2 = other explicit lang. */
static inline int switch_menu_parse_lang_token(const char *s, size_t len)
{
    if (!s)
        return -1;
    while (len > 0 && isspace((unsigned char)*s)) {
        ++s;
        --len;
    }
    while (len > 0 && isspace((unsigned char)s[len - 1]))
        --len;
    if (len == 0)
        return -1;

    /* Strip encoding (.UTF-8) and modifier (@euro) suffixes for locale strings. */
    size_t base_len = 0;
    while (base_len < len && s[base_len] != '.' && s[base_len] != '@')
        ++base_len;
    if (base_len == 0)
        return -1;

    if (switch_menu_ieq_n(s, base_len, "auto") ||
        switch_menu_ieq_n(s, base_len, "c") ||
        switch_menu_ieq_n(s, base_len, "posix"))
        return -1;

    /* Extract primary subtag before '-' or '_'. */
    size_t primary_len = 0;
    while (primary_len < base_len && s[primary_len] != '-' && s[primary_len] != '_')
        ++primary_len;
    if (switch_menu_ieq_n(s, primary_len, "zh"))
        return 2;
    if (switch_menu_ieq_n(s, primary_len, "ja") || switch_menu_ieq_n(s, primary_len, "jp"))
        return 1;
    if (switch_menu_ieq_n(s, primary_len, "en"))
        return 0;
    return -2;
}

static inline bool switch_menu_is_strict_c_locale(const char *val)
{
    if (!val || !*val)
        return false;
    size_t len = strlen(val);
    size_t base_len = 0;
    while (base_len < len && val[base_len] != '.' && val[base_len] != '@')
        ++base_len;
    return switch_menu_ieq_n(val, base_len, "c") ||
           switch_menu_ieq_n(val, base_len, "posix");
}

static inline int switch_menu_detect_posix_lang(void)
{
    const char *msg_vars[3] = {"LC_ALL", "LC_MESSAGES", "LANG"};
    for (size_t i = 0; i < 3; ++i) {
        const char *val = getenv(msg_vars[i]);
        if (val && *val) {
            if (switch_menu_is_strict_c_locale(val))
                return 0;
            break;
        }
    }
    const char *language = getenv("LANGUAGE");
    if (language && *language) {
        bool saw_explicit = false;
        const char *p = language;
        while (*p) {
            const char *colon = strchr(p, ':');
            size_t len = colon ? (size_t)(colon - p) : strlen(p);
            int parsed = switch_menu_parse_lang_token(p, len);
            if (parsed >= 0)
                return parsed;
            if (parsed == -2)
                saw_explicit = true;
            if (!colon)
                break;
            p = colon + 1;
        }
        if (saw_explicit)
            return 0;
    }
    const char *vars[4] = {"LC_ALL", "LC_MESSAGES", "LANG", "LC_CTYPE"};
    for (size_t i = 0; i < 4; ++i) {
        const char *val = getenv(vars[i]);
        if (!val || !*val)
            continue;
        int parsed = switch_menu_parse_lang_token(val, strlen(val));
        if (parsed >= 0)
            return parsed;
    }
    return 0;
}

static inline bool switch_menu_read_text_line(FILE *fp, char *buf, size_t cap)
{
    if (!fp || !buf || cap < 2)
        return false;
    if (!fgets(buf, (int)cap, fp))
        return false;
    size_t n = strlen(buf);
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r'))
        buf[--n] = '\0';
    return true;
}

static inline bool switch_menu_parse_settings_file(const char *path, int *out_lang)
{
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return false;
    char l1[64], l2[64], l3[64];
    bool ok = switch_menu_read_text_line(fp, l1, sizeof(l1)) &&
              strcmp(l1, "alicehub-settings 1") == 0 &&
              switch_menu_read_text_line(fp, l2, sizeof(l2));
    bool found = false;
    if (ok && switch_menu_read_text_line(fp, l3, sizeof(l3))) {
        if (strcmp(l3, "zh") == 0) {
            *out_lang = 2;
            found = true;
        } else if (strcmp(l3, "ja") == 0) {
            *out_lang = 1;
            found = true;
        } else if (strcmp(l3, "en") == 0) {
            *out_lang = 0;
            found = true;
        } else if (strcmp(l3, "auto") == 0) {
            *out_lang = -1;
            found = true;
        }
    }
    fclose(fp);
    return found;
}

static inline bool switch_menu_parse_settings_json(const char *path, int *out_lang)
{
    FILE *fp = fopen(path, "rb");
    if (!fp)
        return false;
    char buf[8192];
    size_t len = fread(buf, 1, sizeof(buf) - 1, fp);
    fclose(fp);
    buf[len] = '\0';

    /* Scan JSON string literals for a top-level "Language" / "language" key followed by ": \"...\"". */
    int depth = 0;
    size_t i = 0;
    while (i < len) {
        char c = buf[i];
        if (c == '{') {
            ++depth;
            ++i;
            continue;
        }
        if (c == '}') {
            if (depth > 0)
                --depth;
            ++i;
            continue;
        }
        if (c != '"') {
            ++i;
            continue;
        }
        size_t key_start = ++i;
        while (i < len && buf[i] != '"') {
            if (buf[i] == '\\' && i + 1 < len)
                i += 2;
            else
                ++i;
        }
        if (i >= len)
            break;
        size_t key_len = i - key_start;
        ++i; /* skip closing '"' */
        size_t j = i;
        while (j < len && isspace((unsigned char)buf[j]))
            ++j;
        if (depth == 1 && j < len && buf[j] == ':' &&
            switch_menu_ieq_n(buf + key_start, key_len, "language")) {
            ++j;
            while (j < len && isspace((unsigned char)buf[j]))
                ++j;
            if (j < len && buf[j] == '"') {
                size_t val_start = ++j;
                while (j < len && buf[j] != '"') {
                    if (buf[j] == '\\' && j + 1 < len)
                        j += 2;
                    else
                        ++j;
                }
                if (j < len) {
                    size_t val_len = j - val_start;
                    if (switch_menu_ieq_n(buf + val_start, val_len, "auto")) {
                        *out_lang = -1;
                        return true;
                    }
                    int parsed = switch_menu_parse_lang_token(buf + val_start, val_len);
                    if (parsed >= 0) {
                        *out_lang = parsed;
                        return true;
                    }
                }
            }
        }
    }
    return false;
}

static inline bool switch_menu_read_hub_lang_from_root(const char *root, int *out_lang)
{
    if (!root || !*root || !out_lang)
        return false;
    char path[512];
    int n = snprintf(path, sizeof(path), "%s/settings", root);
    if (n > 0 && (size_t)n < sizeof(path) && switch_menu_parse_settings_file(path, out_lang))
        return true;
    n = snprintf(path, sizeof(path), "%s/settings.bak", root);
    if (n > 0 && (size_t)n < sizeof(path) && switch_menu_parse_settings_file(path, out_lang))
        return true;
    n = snprintf(path, sizeof(path), "%s/settings.json", root);
    if (n > 0 && (size_t)n < sizeof(path) && switch_menu_parse_settings_json(path, out_lang))
        return true;
    return false;
}

/* Thread-safe runtime menu language state implemented in runtime_menu.c
 * (avoids mutating process environment via setenv/unsetenv from runtime threads). */
int switch_menu_get_session_lang_override(void);
int switch_menu_get_cached_sys_lang(void);
#if !defined(SWITCH_MENU_LANG_STATE_IMPL) && (defined(__GNUC__) || defined(__clang__)) && !defined(_WIN32)
__attribute__((weak)) int switch_menu_get_session_lang_override(void)
{
    return -1;
}
__attribute__((weak)) int switch_menu_get_cached_sys_lang(void)
{
    return -1;
}
#endif

static inline SwitchMenuLang switch_menu_resolve_lang(const char *root, int system_lang)
{
    const char *env_lang = getenv("ALICEHUB_LANG");
    if (env_lang && *env_lang) {
        size_t elen = strlen(env_lang);
        if (switch_menu_ieq_n(env_lang, elen, "auto")) {
            return system_lang == 2 ? SWITCH_MENU_LANG_ZH
                 : system_lang == 1 ? SWITCH_MENU_LANG_JA
                                    : SWITCH_MENU_LANG_EN;
        }
        int parsed = switch_menu_parse_lang_token(env_lang, elen);
        if (parsed >= 0) {
            return parsed == 2 ? SWITCH_MENU_LANG_ZH
                 : parsed == 1 ? SWITCH_MENU_LANG_JA
                               : SWITCH_MENU_LANG_EN;
        }
    }
    int session_override = switch_menu_get_session_lang_override();
    if (session_override >= 0) {
        return session_override == 2 ? SWITCH_MENU_LANG_ZH
             : session_override == 1 ? SWITCH_MENU_LANG_JA
                                     : SWITCH_MENU_LANG_EN;
    }
    const char *session_lang = getenv("ALICEHUB_RUNTIME_MENU_SESSION_LANG");
    if (session_lang && *session_lang) {
        int parsed = switch_menu_parse_lang_token(session_lang, strlen(session_lang));
        if (parsed >= 0) {
            return parsed == 2 ? SWITCH_MENU_LANG_ZH
                 : parsed == 1 ? SWITCH_MENU_LANG_JA
                               : SWITCH_MENU_LANG_EN;
        }
    }
    int cfg_lang = -1;
    if (root && *root && switch_menu_read_hub_lang_from_root(root, &cfg_lang) && cfg_lang >= 0) {
        return cfg_lang == 2 ? SWITCH_MENU_LANG_ZH
             : cfg_lang == 1 ? SWITCH_MENU_LANG_JA
                             : SWITCH_MENU_LANG_EN;
    }
    return system_lang == 2 ? SWITCH_MENU_LANG_ZH
         : system_lang == 1 ? SWITCH_MENU_LANG_JA
                            : SWITCH_MENU_LANG_EN;
}

static inline const char *switch_menu_resolve_hub_root(char *root_buf, size_t cap)
{
    const char *env_data = getenv("ALICEHUB_DATA_DIR");
    const char *env_root = getenv("ALICEHUB_ROOT");
    if (env_data && *env_data)
        return env_data;
    if (env_root && *env_root)
        return env_root;
#ifdef ALICEHUB_LINUX
    const char *xdg = getenv("XDG_DATA_HOME");
    const char *home = getenv("HOME");
    int n = 0;
    if (root_buf && cap > 1) {
        if (xdg && xdg[0] == '/') {
            n = snprintf(root_buf, cap, "%s/AliceHub", xdg);
        } else if (home && home[0] == '/') {
#ifdef ALICEHUB_MACOS
            n = snprintf(root_buf, cap, "%s/Library/Application Support/AliceHub", home);
#else
            n = snprintf(root_buf, cap, "%s/.local/share/AliceHub", home);
#endif
        }
        if (n > 0 && (size_t)n < cap)
            return root_buf;
    }
    return NULL;
#else
    (void)root_buf;
    (void)cap;
    return "sdmc:/switch/alicehub";
#endif
}

static inline SwitchMenuLang switch_menu_current_lang(void)
{
    char root_buf[512];
    const char *root = switch_menu_resolve_hub_root(root_buf, sizeof(root_buf));

    int sys_lang = 0;
    int cached_sys_override = switch_menu_get_cached_sys_lang();
    if (cached_sys_override >= 0) {
        sys_lang = cached_sys_override;
    } else {
        const char *cached_sys = getenv("ALICEHUB_RUNTIME_MENU_SYS_LANG");
        if (cached_sys && *cached_sys) {
            int parsed = switch_menu_parse_lang_token(cached_sys, strlen(cached_sys));
            if (parsed >= 0)
                sys_lang = parsed;
        } else {
#ifdef ALICEHUB_LINUX
            sys_lang = switch_menu_detect_posix_lang();
#endif
        }
    }
    return switch_menu_resolve_lang(root, sys_lang);
}

static inline const char *switch_menu_tr_lang(SwitchMenuLang lang, const char *zh,
                                              const char *ja, const char *en)
{
    return lang == SWITCH_MENU_LANG_ZH ? zh
         : lang == SWITCH_MENU_LANG_JA ? ja
                                       : en;
}

static inline const char *switch_menu_tr(const char *zh, const char *ja, const char *en)
{
    return switch_menu_tr_lang(switch_menu_current_lang(), zh, ja, en);
}

// Runs on the engine thread; returns true if menu input was consumed.
bool switch_menu_poll(const SwitchMenu *menu, void *context);
bool switch_menu_lifecycle_pending(void);
bool switch_menu_present_sdl(SDL_Renderer *renderer, SDL_Surface *panel);
bool switch_menu_capture(const SwitchMenu *menu, void *context, char *filename, size_t size);
bool switch_menu_confirm_dialog(const SwitchMenu *menu, void *context,
                                const char *title, const char *message,
                                const char *ok_label, const char *cancel_label,
                                bool *confirmed_out);
bool switch_menu_info_dialog(const SwitchMenu *menu, void *context,
                             const char *title, const char *message,
                             const char *ok_label);

#ifdef __cplusplus
}
#endif
