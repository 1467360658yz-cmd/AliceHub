/* Copyright (C) 2026 AliceHub Contributors
 *
 * Unified PlayStation Vita engine bootstrapper for xsystem4.self,
 * xsystem35.self, and system3.self. Reads the Hub handoff request from
 * ux0:data/AliceHub, configures engine environment variables & arguments,
 * invokes alicehub_switch_engine_main(), and chain-loads back to
 * app0:/eboot.bin on exit or startup failure.
 */

#ifndef SDL_MAIN_HANDLED
#define SDL_MAIN_HANDLED
#endif

#include <SDL.h>
#include <dirent.h>
#include <errno.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <unistd.h>

#include <psp2/appmgr.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>

#include "controller_runtime.h"
#include "model.h"
#include "platform.h"

int alicehub_switch_engine_main(int argc, char **argv);
void hub_vita_init_runtime(void);
const char *hub_vita_get_launch_error(void);
void hub_vita_clear_launch_error(void);

/* 2 MiB main thread stack for deep VM / FreeType / save serialization call chains. */
unsigned int sceUserMainThreadStackSize = 2 * 1024 * 1024;

#ifdef ALICEHUB_VITA_XSYSTEM4
/* Leave generous LPDDR + CDRAM headroom for vitaGL textures, FBOs, and runtime shader compiler. */
int _newlib_heap_size_user = 128 * 1024 * 1024;
#else
int _newlib_heap_size_user = 192 * 1024 * 1024;
#endif

static HubHandoff g_vita_return_handoff;
static bool g_vita_have_request = false;
static atomic_bool g_vita_in_main = false;
static atomic_bool g_vita_returning = false;
static atomic_bool g_vita_exit_entered = false;

static void vita_set_env_if(const char *key, const char *val)
{
    if (!key || !*key)
        return;
    if (val && *val)
        setenv(key, val, 1);
    else
        unsetenv(key);
}

static bool vita_file_exists(const char *path)
{
    SceIoStat st;
    return path && *path && sceIoGetstat(path, &st) >= 0;
}

static const char *vita_optional_asset(char out[HUB_PATH_SIZE], const char *rel, const char *fallback_rel)
{
    if (rel && hub_asset_path(out, rel) && vita_file_exists(out))
        return out;
    if (fallback_rel && hub_asset_path(out, fallback_rel) && vita_file_exists(out))
        return out;
    out[0] = '\0';
    return NULL;
}

static bool vita_mkdir_p_local(const char *path)
{
    if (!path || !*path)
        return false;
    char buf[HUB_PATH_SIZE];
    int n = snprintf(buf, sizeof(buf), "%s", path);
    if (n < 0 || (size_t)n >= sizeof(buf))
        return false;
    char *p = buf;
    char *colon = strchr(buf, ':');
    if (colon) {
        p = colon + 1;
        if (*p == '/')
            p++;
    } else if (buf[0] == '/') {
        p = buf + 1;
    }
    struct stat st;
    for (; *p; ++p) {
        if (*p == '/') {
            *p = '\0';
            if (mkdir(buf, 0777) != 0 && errno != EEXIST &&
                !(stat(buf, &st) == 0 && S_ISDIR(st.st_mode)))
                return false;
            *p = '/';
        }
    }
    if (mkdir(buf, 0777) != 0 && errno != EEXIST &&
        !(stat(buf, &st) == 0 && S_ISDIR(st.st_mode)))
        return false;
    return stat(buf, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool vita_find_xsystem35_descriptor(const char *dir, char out[256])
{
    DIR *d = opendir(dir);
    if (!d)
        return false;
    bool found = false;
    struct dirent *e;
    while ((e = readdir(d)) != NULL) {
        const char *name = e->d_name;
        if (!strcasecmp(name, "xsystem35.gr")) {
            snprintf(out, 256, "%s", name);
            found = true;
            break;
        }
        size_t len = strlen(name);
        if (!found && len > 3 && !strcasecmp(name + len - 3, ".gr")) {
            snprintf(out, 256, "%s", name);
            found = true;
        }
    }
    closedir(d);
    return found;
}

static void vita_return_to_hub(void)
{
    if (atomic_exchange(&g_vita_returning, true))
        return;

    if (g_vita_have_request) {
        const char *err = hub_vita_get_launch_error();
        if (err && *err)
            snprintf(g_vita_return_handoff.error, sizeof(g_vita_return_handoff.error), "%s", err);
        (void)hub_handoff_write(hub_root(), true, &g_vita_return_handoff);
    }

    fflush(NULL);
    char *ret_argv[] = { (char *)HUB_RETURN_ARG, NULL };
    sceAppMgrLoadExec("app0:/eboot.bin", ret_argv, NULL);
    sceKernelExitProcess(0);
}

void __real_exit(int status) __attribute__((noreturn));
void __real__exit(int status) __attribute__((noreturn));

void __wrap_exit(int status)
{
    if (atomic_load(&g_vita_in_main)) {
        if (!atomic_exchange(&g_vita_exit_entered, true))
            __real_exit(status);
        vita_return_to_hub();
        __real__exit(status);
    }
    __real_exit(status);
}

void __wrap__exit(int status)
{
    if (atomic_load(&g_vita_exit_entered))
        vita_return_to_hub();
    __real__exit(status);
}

int main(int argc, char **argv)
{
    (void)argc;
    (void)argv;

    atomic_store(&g_vita_in_main, true);
    hub_vita_init_runtime();
    hub_vita_clear_launch_error();
    atexit(vita_return_to_hub);

    HubHandoff request = {0};
    if (!hub_handoff_take(hub_root(), false, &request) || !request.game.name[0]) {
        /* No handoff request (launched directly or stale): return cleanly to Hub. */
        vita_return_to_hub();
        return 0;
    }

    g_vita_have_request = true;
    g_vita_return_handoff = (HubHandoff){0};
    g_vita_return_handoff.game = request.game;

    const HubGame *game = &request.game;
    char game_dir[HUB_PATH_SIZE] = {0};
    char save_dir[HUB_PATH_SIZE] = {0};
    char target[HUB_PATH_SIZE] = {0};
    if (!hub_game_path(hub_root(), game, game_dir) ||
        !hub_game_save_path(hub_root(), game, save_dir)) {
        hub_report_launch_error("Failed to resolve game or save directory on ux0:");
        return 1;
    }
    bool uses_dsr = false;
    if (game->engine == HUB_XSYSTEM4) {
        if (!hub_system4_resolve(game_dir, target, &uses_dsr))
            snprintf(target, sizeof(target), "%s", game_dir);
    } else {
        snprintf(target, sizeof(target), "%s", game_dir);
    }
    (void)uses_dsr;
    (void)vita_mkdir_p_local(save_dir);

    HubSettings settings = {0};
    (void)hub_settings_load(hub_root(), &settings);

    char target_fps_str[16] = {0};
    if (settings.target_fps > 0)
        snprintf(target_fps_str, sizeof(target_fps_str), "%d", settings.target_fps);
    const char *force_vsync = settings.vsync_mode == HUB_VSYNC_ON ? "on"
                            : settings.vsync_mode == HUB_VSYNC_OFF ? "off" : NULL;
    char shader_cache_dir[HUB_PATH_SIZE] = {0};
    bool shader_cache_on = !settings.shader_cache_disabled &&
                           hub_shader_cache_dir(hub_root(), shader_cache_dir);

    HubUpscalingConfig upscaler = hub_game_upscaler_config_get(game_dir);
    char up_strength[16] = {0}, up_deblur[16] = {0}, up_edge[16] = {0}, up_soft[16] = {0};
    char up_vibrance[16] = {0}, up_gamma[16] = {0}, up_min_scale[16] = {0};
    const char *up_anti_ring = NULL;
    if (upscaler.mode != HUB_UPSCALER_DEFAULT) {
        if (hub_upscaler_supports_strength(upscaler.mode))
            snprintf(up_strength, sizeof(up_strength), "%d", upscaler.strength);
        if (hub_upscaler_supports_deblur(upscaler.mode))
            snprintf(up_deblur, sizeof(up_deblur), "%d", upscaler.deblur);
        if (hub_upscaler_supports_edge_threshold(upscaler.mode))
            snprintf(up_edge, sizeof(up_edge), "%d", upscaler.edge_threshold);
        if (hub_upscaler_supports_softness(upscaler.mode))
            snprintf(up_soft, sizeof(up_soft), "%d", upscaler.softness);
        if (hub_upscaler_supports_anti_ring(upscaler.mode))
            up_anti_ring = upscaler.anti_ring ? "1" : "0";
        snprintf(up_vibrance, sizeof(up_vibrance), "%d", upscaler.vibrance);
        snprintf(up_gamma, sizeof(up_gamma), "%d", upscaler.gamma_pct);
        snprintf(up_min_scale, sizeof(up_min_scale), "%d", upscaler.min_scale_pct);
    }

    char xs4_home[HUB_PATH_SIZE] = {0};
    snprintf(xs4_home, sizeof(xs4_home), "%s/xsystem4", hub_root());
    (void)vita_mkdir_p_local(xs4_home);

    char xs4_mod_cfg[HUB_PATH_SIZE] = {0};
    bool has_xs4_mod_cfg = (game->engine == HUB_XSYSTEM4) &&
                           ((size_t)snprintf(xs4_mod_cfg, sizeof(xs4_mod_cfg), "%s/modifier_config.json", xs4_home) < sizeof(xs4_mod_cfg));

    char xs4_font_scale[16] = {0}, xs4_letter[16] = {0}, xs4_line[16] = {0};
    const char *xs4_overflow = NULL;
    char xs35_font_scale[16] = {0}, xs35_letter[16] = {0}, xs35_line[16] = {0};
    const char *xs35_overflow = NULL;
    if (game->engine == HUB_XSYSTEM4) {
        HubFontAdjustmentConfig fadj = hub_game_font_adj_get(game_dir, "default");
        if (fadj.font_scale_pct != HUB_FONT_SCALE_DEFAULT)
            snprintf(xs4_font_scale, sizeof(xs4_font_scale), "%d", fadj.font_scale_pct);
        if (fadj.letter_spacing_pct != HUB_FONT_SPACING_DEFAULT)
            snprintf(xs4_letter, sizeof(xs4_letter), "%d", fadj.letter_spacing_pct);
        if (fadj.line_spacing_pct != HUB_FONT_SPACING_DEFAULT)
            snprintf(xs4_line, sizeof(xs4_line), "%d", fadj.line_spacing_pct);
        if (!fadj.overflow_guard)
            xs4_overflow = "0";
    } else if (game->engine == HUB_XSYSTEM35) {
        HubFontAdjustmentConfig fadj = hub_game_font_adj_get(game_dir, "default");
        int font_scale = fadj.font_scale_pct != HUB_FONT_SCALE_DEFAULT
            ? fadj.font_scale_pct : hub_game_font_scale_get(game_dir);
        if (font_scale != HUB_FONT_SCALE_DEFAULT)
            snprintf(xs35_font_scale, sizeof(xs35_font_scale), "%d", font_scale);
        if (fadj.letter_spacing_pct != HUB_FONT_SPACING_DEFAULT)
            snprintf(xs35_letter, sizeof(xs35_letter), "%d", fadj.letter_spacing_pct);
        if (fadj.line_spacing_pct != HUB_FONT_SPACING_DEFAULT)
            snprintf(xs35_line, sizeof(xs35_line), "%d", fadj.line_spacing_pct);
        if (!fadj.overflow_guard)
            xs35_overflow = "0";
    }

    char audio_mixer_env[64] = {0};
    if (game->engine == HUB_XSYSTEM4 || game->engine == HUB_XSYSTEM35) {
        HubAudioMixerConfig mixer = hub_game_audio_mixer_get(game_dir);
        if (!hub_audio_mixer_is_default(&mixer)) {
            snprintf(audio_mixer_env, sizeof(audio_mixer_env), "%d,%d,%d,%d,%u",
                     mixer.master_pct, mixer.bgm_pct,
                     mixer.se_pct, mixer.voice_pct, mixer.mute_mask);
        }
    }

    char xs4_gothic[HUB_PATH_SIZE], xs4_mincho[HUB_PATH_SIZE], xs4_fallback[HUB_PATH_SIZE];
    char xs4_gothic_sc[HUB_PATH_SIZE], xs4_mincho_sc[HUB_PATH_SIZE];
    char xs35_sf[HUB_PATH_SIZE], xs35_gothic[HUB_PATH_SIZE], xs35_mincho[HUB_PATH_SIZE], xs35_fallback[HUB_PATH_SIZE];
    const char *mod_game = (game->engine == HUB_XSYSTEM35)
        ? ah_resolve_xsystem35_modifier_game(game_dir) : NULL;

    vita_set_env_if("ALICEHUB_ROOT", hub_root());
    vita_set_env_if("ALICEHUB_ASSET_DIR", "app0:/assets");
    vita_set_env_if("ALICEHUB_GAME_DIR", game_dir);
    vita_set_env_if("ALICEHUB_UPSCALER", hub_upscaler_value(upscaler.mode));
    vita_set_env_if("ALICEHUB_UPSCALER_STRENGTH", up_strength[0] ? up_strength : NULL);
    vita_set_env_if("ALICEHUB_UPSCALER_DEBLUR", up_deblur[0] ? up_deblur : NULL);
    vita_set_env_if("ALICEHUB_UPSCALER_EDGE_THRESHOLD", up_edge[0] ? up_edge : NULL);
    vita_set_env_if("ALICEHUB_UPSCALER_SOFTNESS", up_soft[0] ? up_soft : NULL);
    vita_set_env_if("ALICEHUB_UPSCALER_ANTI_RING", up_anti_ring);
    vita_set_env_if("ALICEHUB_UPSCALER_VIBRANCE", up_vibrance[0] ? up_vibrance : NULL);
    vita_set_env_if("ALICEHUB_UPSCALER_GAMMA", up_gamma[0] ? up_gamma : NULL);
    vita_set_env_if("ALICEHUB_UPSCALER_MIN_SCALE", up_min_scale[0] ? up_min_scale : NULL);
    vita_set_env_if("XSYSTEM4_HOME", xs4_home);
    vita_set_env_if("XSYS4_MOD_CONFIG_FILE", has_xs4_mod_cfg ? xs4_mod_cfg : NULL);
    vita_set_env_if("XSYS4_DATA_DIR", "app0:/assets/xsystem4");
    vita_set_env_if("XSYSTEM4_FONT_GOTHIC", vita_optional_asset(xs4_gothic, "fonts/VL-Gothic-Regular.ttf", NULL));
    vita_set_env_if("XSYSTEM4_FONT_MINCHO", vita_optional_asset(xs4_mincho, "fonts/HanaMinA.ttf", NULL));
    vita_set_env_if("XSYSTEM4_FONT_GOTHIC_SC", vita_optional_asset(xs4_gothic_sc, "fonts/HanaMinA.ttf", "fonts/VL-Gothic-Regular.ttf"));
    vita_set_env_if("XSYSTEM4_FONT_MINCHO_SC", vita_optional_asset(xs4_mincho_sc, "fonts/HanaMinA.ttf", "fonts/VL-Gothic-Regular.ttf"));
    vita_set_env_if("XSYSTEM4_FONT_FALLBACK", vita_optional_asset(xs4_fallback, "fonts/HanaMinA.ttf", NULL));
    vita_set_env_if("XSYSTEM35_SOUNDFONT", vita_optional_asset(xs35_sf, "soundfonts/TimGM6mb.sf2", NULL));
    vita_set_env_if("XSYSTEM35_FONT_GOTHIC", vita_optional_asset(xs35_gothic, "fonts/MTLc3m.ttf", "fonts/VL-Gothic-Regular.ttf"));
    vita_set_env_if("XSYSTEM35_FONT_MINCHO", vita_optional_asset(xs35_mincho, "fonts/mincho.ttf", "fonts/HanaMinA.ttf"));
    vita_set_env_if("XSYSTEM35_FONT_FALLBACK", vita_optional_asset(xs35_fallback, "fonts/HanaMinA.ttf", NULL));
    vita_set_env_if("XSYSTEM35_MODIFIER_GAME", (mod_game && *mod_game) ? mod_game : NULL);
    vita_set_env_if("XSYS4_FONT_SCALE", xs4_font_scale[0] ? xs4_font_scale : NULL);
    vita_set_env_if("XSYS4_LETTER_SPACING", xs4_letter[0] ? xs4_letter : NULL);
    vita_set_env_if("XSYS4_LINE_SPACING", xs4_line[0] ? xs4_line : NULL);
    vita_set_env_if("XSYS4_OVERFLOW_GUARD", xs4_overflow);
    vita_set_env_if("XSYS35_FONT_SCALE", xs35_font_scale[0] ? xs35_font_scale : NULL);
    vita_set_env_if("XSYS35_LETTER_SPACING", xs35_letter[0] ? xs35_letter : NULL);
    vita_set_env_if("XSYS35_LINE_SPACING", xs35_line[0] ? xs35_line : NULL);
    vita_set_env_if("XSYS35_OVERFLOW_GUARD", xs35_overflow);
    vita_set_env_if("ALICEHUB_AUDIO_MIXER", audio_mixer_env[0] ? audio_mixer_env : NULL);
    vita_set_env_if("ALICEHUB_SYSTEM3_DATA_DIR", "app0:/assets");
    vita_set_env_if("ALICEHUB_TARGET_FPS", target_fps_str[0] ? target_fps_str : NULL);
    vita_set_env_if("ALICEHUB_FORCE_VSYNC", force_vsync);
    vita_set_env_if("ALICEHUB_SHADER_CACHE", settings.shader_cache_disabled ? "0" : "1");
    vita_set_env_if("ALICEHUB_SHADER_CACHE_DIR", shader_cache_on ? shader_cache_dir : NULL);

    /* Disable rear touchpad (port 1 / touchId 2) before SDL_Init so fingers resting on the back
     * never emit phantom multi-touch events, and route ONLY the front touchscreen ("0") to mouse. */
    SDL_setenv("VITA_DISABLE_TOUCH_BACK", "1", 1);
    /* System 3 handles SDL_FINGER* directly (including 2-finger right-click and tap latching);
     * synthetic touch->mouse events collide with wait_key_release() and stall right-clicks. */
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, game->engine == HUB_SYSTEM3 ? "0" : "1");
    SDL_SetHint("SDL_VITA_TOUCH_MOUSE_DEVICE", "0");
#ifndef ALICEHUB_VITA_XSYSTEM4
    /* Use native SceGxm 2D renderer for xsystem35 and system3 (zero vitaGL / libshacccg dependency). */
    SDL_SetHint(SDL_HINT_RENDER_DRIVER, "VITA gxm");
#endif

    const char *enc = (game->engine == HUB_XSYSTEM4 || game->engine == HUB_XSYSTEM35)
        ? hub_text_encoding_cli(hub_game_encoding_get(game_dir)) : NULL;

    char literal_save[HUB_PATH_SIZE + 2];
    snprintf(literal_save, sizeof(literal_save), "%s/", save_dir);
    char xs35_gr_name[256] = {0};

    char *eng_argv[12] = {0};
    int eng_argc = 0;
    if (game->engine == HUB_XSYSTEM4) {
        eng_argv[eng_argc++] = (char *)"xsystem4";
        eng_argv[eng_argc++] = (char *)"--save-folder";
        eng_argv[eng_argc++] = save_dir;
        eng_argv[eng_argc++] = (char *)"--save-format=rsm";
        eng_argv[eng_argc++] = (char *)"--joypad";
        eng_argv[eng_argc++] = (char *)"--fullscreen";
        if (enc) {
            eng_argv[eng_argc++] = (char *)"--encoding";
            eng_argv[eng_argc++] = (char *)enc;
        }
        eng_argv[eng_argc++] = target;
    } else if (game->engine == HUB_XSYSTEM35) {
        eng_argv[eng_argc++] = (char *)"xsystem35";
        eng_argv[eng_argc++] = (char *)"-gamedir";
        eng_argv[eng_argc++] = target;
        eng_argv[eng_argc++] = (char *)"-savedir";
        eng_argv[eng_argc++] = save_dir;
        if (vita_find_xsystem35_descriptor(game_dir, xs35_gr_name)) {
            eng_argv[eng_argc++] = (char *)"-gamefile";
            eng_argv[eng_argc++] = xs35_gr_name;
        }
        if (enc) {
            eng_argv[eng_argc++] = (char *)"-encoding";
            eng_argv[eng_argc++] = (char *)enc;
        }
    } else {
        eng_argv[eng_argc++] = (char *)"system3";
        eng_argv[eng_argc++] = (char *)"-fullscreen";
        eng_argv[eng_argc++] = (char *)"-gamedir";
        eng_argv[eng_argc++] = target;
        eng_argv[eng_argc++] = (char *)"-savedir";
        eng_argv[eng_argc++] = literal_save;
    }
    eng_argv[eng_argc] = NULL;

    int rc = alicehub_switch_engine_main(eng_argc, eng_argv);
    if (rc != 0 && !hub_vita_get_launch_error()[0])
        hub_report_launch_error("Engine exited unexpectedly");

    return rc;
}
