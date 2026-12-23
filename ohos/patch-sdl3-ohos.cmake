cmake_minimum_required(VERSION 3.16)

# HarmonyOS NEXT (OpenHarmony) patches for SDL3 (pinned commit b733aef37d2f4f48d201a2a98603160dde8b797e):
# 1. SDL_JS_ProvideArkTSObjects: accept 5 or 6 args (optional takeOverAbility, default true);
#    export explicit NAPI lifecycle/window functions matching libSDL3/Index.d.ts;
#    harden CallNapiMethod + all NAPI TSFN callbacks with handle scopes & exception clearing;
#    guard CallJSChangeSysBars/CallJSChangeScreenSaver/CallJSChangeMousePointer/RawFile APIs;
#    evaluate SDL_VIDEO_ALLOW_SCREENSAVER on the caller thread (never getenv() on UI thread).
# 2. Export SDL_OpenHarmonySetSurfaceCallbacks(on_created, on_destroyed) (SDL_DECLSPEC +
#    SDL_dynapi.sym) to let AliceHub own engine startup/teardown; never fall back to
#    SDL_OpenHarmonyMainSurfaceCreated() (dlopen("libmain.so") -> exit(1)) when
#    takeOverAbility == false; skip unused OnFrameCallback when takeOverAbility == false;
#    guard commonevent_subscriber registration across multi-session GamePage remounts.
# 3. Fix GetOpenHarmonyPath static buffer aliasing between storage path and cache path.
# 4. Add OPENHARMONY_Window null guards to Touch/Mouse/UIInput/Key/VideoSurfaceChanged handlers
#    and disable verbose mouse debug logging (#if 1 -> #if 0).
# 5. Add mutex-guarded surface/background lifecycle tracking across window/video/EGL/events
#    so multi-session SDL_CreateWindow() and background pause/resume never race OnSurfaceDestroyed,
#    guard 0x0 XComponent size in OPENHARMONY_CreateWindow, guard OHAudio fallback/0-frame
#    divide-by-zero, and synchronize pasteboard observer teardown.
# 6. Fix real-device HarmonyOS NEXT launch crashes:
#    - Auto-ready SDL_MainIsReady on the engine caller thread when takeOverAbility == false and
#      reset SDL_MainThreadID in SDL_QuitMainThread for clean multi-session relaunches.
#    - Enforce a 1 MiB minimum pthread stack size in SDL_systhread.c (musl defaults to 128 KiB,
#      overflowing inside OHAudio/libopus/libvorbis and async CG decode workers).
#    - Defer SDL_EVENT_WINDOW_RESIZED (OnSurfaceChanged) and SDL_SetSystemTheme
#      (OnConfigurationUpdate) from ArkUI/ArkTS UI thread to OPENHARMONY_PumpEvents on the engine
#      thread with ohos_activity_mutex unlocked.
#    - Retain/release OHNativeWindow* via OH_NativeWindow_NativeObjectReference/Unreference (linking
#      native_window) so EGL surfaces never UAF on OnSurfaceDestroyed.
#    - Return SDL_FULLSCREEN_SUCCEEDED immediately when !takeOverAbility, sync EGL surface inside
#      OPENHARMONY_GLES_MakeCurrent, remove unlocked OPENHARMONY_Window pre-reads in input handlers,
#      recreate fresh NORMAL-latency OHAudio builder on FAST failure, and check Start() result.
# 7. Fix real-device HarmonyOS NEXT EGL window surface creation failures:
#    - Set egl_surfacetype = EGL_WINDOW_BIT in OPENHARMONY_GLES_LoadLibrary, avoid duplicate
#      EGL_SURFACE_TYPE when is_offscreen, require EGL_RGB_BUFFER, and prefer RGBA8888 over
#      RGB888/RGBX888 in FAVOR_TRUECOLOR (fixing sdl2-compat's 3/3/2/0 default downgrade vs
#      OHNativeWindow's GRAPHIC_PIXEL_FMT_RGBA_8888).
#    - Fix upstream SDL_egl.c eglGetError() double-read bug that swallowed real EGL errors into
#      EGL_SUCCESS, omit EGL_GL_COLORSPACE_KHR by default on OpenHarmony (EglWrapperDisplay
#      hardcodes EGL_KHR_gl_colorspace while forwarding LINEAR raw to vendor GPU drivers), pass
#      NULL when no optional surface attributes are present, repair 0x0 OHNativeWindow geometry,
#      add a window-capable EGLConfig fallback sweep + detailed EGL error telemetry.
#    - Guard OPENHARMONY_CreateWindow against transient portrait->landscape surface replacement
#      races and handle window pointer updates in SDL_OpenHarmonyVideoSurfaceChanged.
# 8. Fix HarmonyOS NEXT game-exit teardown races and shutdown latency:
#    - When !sdl_take_over_ability, keep SDL_JS_UIAbility_OnBackground/OnForeground/OnMemoryLevel/
#      OnDestroy from calling unsynchronized SDL_OnApplication*/SDL_FlushEvents/SDL_SendQuit on the
#      ArkTS UI thread while game_thread_main() runs SDL_QuitVideo().
#    - Implement OPENHARMONY_VideoPreQuit to clear OPENHARMONY_Window under ohos_activity_mutex
#      before SDL_QuitTouch/Mouse/Keyboard/Events run in SDL_QuitVideo().
#    - Fix inverted OPENHARMONY_SuspendScreenSaver polarity and skip it when !takeOverAbility so
#      SDL_QuitVideo() never races GamePage.restoreWindowState()'s setWindowKeepScreenOn(false).
#    - Implement OHAUDIO_UnblockWaitDevice so SDL_CloseAudioDevice() wakes immediately instead of
#      stalling up to 100 ms in SDL_WaitSemaphoreTimeout().
# 9. Fix HarmonyOS NEXT silent audio after long backgrounding or audio focus interruptions:
#    - Drive OHAudio pause/resume on the audio thread from SDL_OpenHarmonySetBackgroundState()
#      (and SDL_OpenHarmonyNotifyAudioForeground()) via lock-free atomics + semaphore wakeups,
#      pausing/flushing OH_AudioRenderer on background instead of streaming silence to audioservice.
#    - Fix RecoverOHAudioDevice() missing OH_AudioRenderer_Start() on recreated streams, preserve
#      mixbuf/semaphore across recovery, retry transient post-freeze failures with NORMAL latency
#      fallback, and defer background errors until foreground return.
#    - Register optional OH_AudioRenderer interrupt & output-device-change callbacks and add a
#      post-resume / foreground stall watchdog using OH_AudioRenderer_GetCurrentState() + callback
#      progress tracking so silently paused, stopped, reclaimed, or zombie FAST streams recover.

if(NOT DEFINED SOURCE_DIR OR NOT EXISTS "${SOURCE_DIR}")
  message(FATAL_ERROR "SOURCE_DIR must point to the extracted SDL3 source tree")
endif()

function(sdl3_patch_exact file_path desc old_str new_str)
  if(NOT EXISTS "${file_path}")
    message(FATAL_ERROR "Missing SDL3 source file for patch (${desc}): ${file_path}")
  endif()
  file(READ "${file_path}" content)
  string(FIND "${content}" "${new_str}" already_pos)
  if(NOT already_pos EQUAL -1)
    return()
  endif()
  string(FIND "${content}" "${old_str}" old_pos)
  if(old_pos EQUAL -1)
    message(FATAL_ERROR "Expected SDL3 source pattern not found (${desc}) in ${file_path}:\n${old_str}")
  endif()
  string(REPLACE "${old_str}" "${new_str}" content "${content}")
  file(WRITE "${file_path}" "${content}")
endfunction()

function(sdl3_patch_exact_or_upgrade file_path desc old_str prev_str new_str)
  if(NOT EXISTS "${file_path}")
    message(FATAL_ERROR "Missing SDL3 source file for patch (${desc}): ${file_path}")
  endif()
  file(READ "${file_path}" content)
  string(FIND "${content}" "${new_str}" already_pos)
  if(NOT already_pos EQUAL -1)
    return()
  endif()
  string(FIND "${content}" "${prev_str}" prev_pos)
  if(NOT prev_pos EQUAL -1)
    string(REPLACE "${prev_str}" "${new_str}" content "${content}")
    file(WRITE "${file_path}" "${content}")
    return()
  endif()
  string(FIND "${content}" "${old_str}" old_pos)
  if(old_pos EQUAL -1)
    message(FATAL_ERROR "Expected SDL3 source pattern not found (${desc}) in ${file_path}:\n${old_str}")
  endif()
  string(REPLACE "${old_str}" "${new_str}" content "${content}")
  file(WRITE "${file_path}" "${content}")
endfunction()

function(sdl3_patch_exact_or_upgrade2 file_path desc old_str prev1_str prev2_str new_str)
  if(NOT EXISTS "${file_path}")
    message(FATAL_ERROR "Missing SDL3 source file for patch (${desc}): ${file_path}")
  endif()
  file(READ "${file_path}" content)
  string(FIND "${content}" "${new_str}" already_pos)
  if(NOT already_pos EQUAL -1)
    return()
  endif()
  string(FIND "${content}" "${prev2_str}" prev2_pos)
  if(NOT prev2_pos EQUAL -1)
    string(REPLACE "${prev2_str}" "${new_str}" content "${content}")
    file(WRITE "${file_path}" "${content}")
    return()
  endif()
  string(FIND "${content}" "${prev1_str}" prev1_pos)
  if(NOT prev1_pos EQUAL -1)
    string(REPLACE "${prev1_str}" "${new_str}" content "${content}")
    file(WRITE "${file_path}" "${content}")
    return()
  endif()
  string(FIND "${content}" "${old_str}" old_pos)
  if(old_pos EQUAL -1)
    message(FATAL_ERROR "Expected SDL3 source pattern not found (${desc}) in ${file_path}:\n${old_str}")
  endif()
  string(REPLACE "${old_str}" "${new_str}" content "${content}")
  file(WRITE "${file_path}" "${content}")
endfunction()

function(sdl3_patch_exact_or_upgrade3 file_path desc old_str prev1_str prev2_str prev3_str new_str)
  if(NOT EXISTS "${file_path}")
    message(FATAL_ERROR "Missing SDL3 source file for patch (${desc}): ${file_path}")
  endif()
  file(READ "${file_path}" content)
  string(FIND "${content}" "${new_str}" already_pos)
  if(NOT already_pos EQUAL -1)
    return()
  endif()
  foreach(candidate "${prev3_str}" "${prev2_str}" "${prev1_str}" "${old_str}")
    string(FIND "${content}" "${candidate}" cand_pos)
    if(NOT cand_pos EQUAL -1)
      string(REPLACE "${candidate}" "${new_str}" content "${content}")
      file(WRITE "${file_path}" "${content}")
      return()
    endif()
  endforeach()
  message(FATAL_ERROR "Expected SDL3 source pattern not found (${desc}) in ${file_path}:\n${old_str}")
endfunction()

function(sdl3_patch_exact_or_upgrade4 file_path desc old_str prev1_str prev2_str prev3_str prev4_str new_str)
  if(NOT EXISTS "${file_path}")
    message(FATAL_ERROR "Missing SDL3 source file for patch (${desc}): ${file_path}")
  endif()
  file(READ "${file_path}" content)
  string(FIND "${content}" "${new_str}" already_pos)
  if(NOT already_pos EQUAL -1)
    return()
  endif()
  foreach(candidate "${prev4_str}" "${prev3_str}" "${prev2_str}" "${prev1_str}" "${old_str}")
    string(FIND "${content}" "${candidate}" cand_pos)
    if(NOT cand_pos EQUAL -1)
      string(REPLACE "${candidate}" "${new_str}" content "${content}")
      file(WRITE "${file_path}" "${content}")
      return()
    endif()
  endforeach()
  message(FATAL_ERROR "Expected SDL3 source pattern not found (${desc}) in ${file_path}:\n${old_str}")
endfunction()

function(sdl3_patch_optional_replace file_path old_str new_str)
  if(NOT EXISTS "${file_path}")
    return()
  endif()
  file(READ "${file_path}" content)
  string(FIND "${content}" "${old_str}" old_pos)
  if(old_pos EQUAL -1)
    return()
  endif()
  string(REPLACE "${old_str}" "${new_str}" content "${content}")
  file(WRITE "${file_path}" "${content}")
endfunction()

# ---------------------------------------------------------------------------
# 1a. src/core/openharmony/SDL_openharmony.h (Fix 6: SDL_OpenHarmonyTakesOverAbility)
# ---------------------------------------------------------------------------
set(ohos_core_h "${SOURCE_DIR}/src/core/openharmony/SDL_openharmony.h")
sdl3_patch_exact("${ohos_core_h}" "Fix 6: Declare SDL_OpenHarmonyTakesOverAbility"
[=[bool SDL_OpenHarmonyToggleSystemBars(bool status_bar, bool navigation_bar);]=]
[=[bool SDL_OpenHarmonyTakesOverAbility(void);
bool SDL_OpenHarmonyToggleSystemBars(bool status_bar, bool navigation_bar);]=])

# ---------------------------------------------------------------------------
# 1. src/core/openharmony/SDL_openharmony.c
# ---------------------------------------------------------------------------
set(ohos_core_c "${SOURCE_DIR}/src/core/openharmony/SDL_openharmony.c")

# Fix 9: Include SDL_openharmonywindow.h in SDL_openharmony.c for OPENHARMONY_Window teardown guards
sdl3_patch_exact("${ohos_core_c}" "Fix 9: Include SDL_openharmonywindow.h in SDL_openharmony.c"
[=[#include "../../video/openharmony/SDL_openharmonyvideo.h"
#include "../../video/openharmony/SDL_openharmonyevents.h"]=]
[=[#include "../../video/openharmony/SDL_openharmonyvideo.h"
#include "../../video/openharmony/SDL_openharmonyevents.h"
#include "../../video/openharmony/SDL_openharmonywindow.h"]=])

# Fix 9: Guard IME callbacks under ohos_activity_mutex + SDL_OpenHarmonyIsVideoActive() && OPENHARMONY_Window
sdl3_patch_exact("${ohos_core_c}" "Fix 9: Guard IME insert/delete/show/hide callbacks against SDL_Quit teardown race"
[=[// Called by the IME controller for insertText events.
static napi_value SDL_JS_IME_Controller_OnInsertText(napi_env env, napi_callback_info info)
{
    SDL_JS_ENTRY(1);
    napi_value text = argv[0];
    char *utf8 = CreateSDLStringFromNAPIValue(env, text);
    if (utf8) {
        SDL_SendKeyboardText(utf8);
        SDL_free(utf8);
    }
    return GetNapiUndefined(env);
}

// Called by the IME controller for deleteLeft events.
static napi_value SDL_JS_IME_Controller_OnDeleteLeft(napi_env env, napi_callback_info info)
{
    SDL_JS_ENTRY(1);
    napi_value number = argv[0];
    const int total = GetNapiInt(env, number, 0);
    for (int i = 0; i < total; i++) {
        SDL_SendKeyboardKey(0, SDL_DEFAULT_KEYBOARD_ID, 0, SDL_SCANCODE_BACKSPACE, true);
        SDL_SendKeyboardKey(0, SDL_DEFAULT_KEYBOARD_ID, 0, SDL_SCANCODE_BACKSPACE, false);
    }
    return GetNapiUndefined(env);
}]=]
[=[// Called by the IME controller for insertText events.
static napi_value SDL_JS_IME_Controller_OnInsertText(napi_env env, napi_callback_info info)
{
    SDL_JS_ENTRY(1);
    napi_value text = argv[0];
    char *utf8 = CreateSDLStringFromNAPIValue(env, text);
    if (utf8) {
        SDL_OpenHarmonyLockActivityMutex();
        if (SDL_OpenHarmonyIsVideoActive() && OPENHARMONY_Window) {
            SDL_SendKeyboardText(utf8);
        }
        SDL_OpenHarmonyUnlockActivityMutex();
        SDL_free(utf8);
    }
    return GetNapiUndefined(env);
}

// Called by the IME controller for deleteLeft events.
static napi_value SDL_JS_IME_Controller_OnDeleteLeft(napi_env env, napi_callback_info info)
{
    SDL_JS_ENTRY(1);
    napi_value number = argv[0];
    const int total = GetNapiInt(env, number, 0);
    if (total > 0) {
        SDL_OpenHarmonyLockActivityMutex();
        if (SDL_OpenHarmonyIsVideoActive() && OPENHARMONY_Window) {
            for (int i = 0; i < total; i++) {
                SDL_SendKeyboardKey(0, SDL_DEFAULT_KEYBOARD_ID, 0, SDL_SCANCODE_BACKSPACE, true);
                SDL_SendKeyboardKey(0, SDL_DEFAULT_KEYBOARD_ID, 0, SDL_SCANCODE_BACKSPACE, false);
            }
        }
        SDL_OpenHarmonyUnlockActivityMutex();
    }
    return GetNapiUndefined(env);
}]=])

sdl3_patch_exact("${ohos_core_c}" "Fix 9: Guard SDL_SendScreenKeyboardShown against SDL_Quit teardown race"
[=[    SDL_SendScreenKeyboardShown();
    SDL_free(userdata);]=]
[=[    SDL_OpenHarmonyLockActivityMutex();
    if (SDL_OpenHarmonyIsVideoActive() && OPENHARMONY_Window) {
        SDL_SendScreenKeyboardShown();
    }
    SDL_OpenHarmonyUnlockActivityMutex();
    SDL_free(userdata);]=])

sdl3_patch_exact("${ohos_core_c}" "Fix 9: Guard SDL_SendScreenKeyboardHidden against SDL_Quit teardown race"
[=[    SDL_SendScreenKeyboardHidden();
    return GetNapiUndefined(env);]=]
[=[    SDL_OpenHarmonyLockActivityMutex();
    if (SDL_OpenHarmonyIsVideoActive() && OPENHARMONY_Window) {
        SDL_SendScreenKeyboardHidden();
    }
    SDL_OpenHarmonyUnlockActivityMutex();
    return GetNapiUndefined(env);]=])

# Fix 1 (NAPI safety): Harden CallNapiMethod against null/non-function targets & pending JS exceptions
sdl3_patch_exact("${ohos_core_c}" "Fix 1: CallNapiMethod function check and exception clearing"
[=[static napi_value CallNapiMethod(napi_env env, napi_value obj, const char *method, int num_args, napi_value *args)
{
    napi_value retval = NULL;
    if (napi_call_function(env, obj, GetNapiObjField(env, obj, method), num_args, args, &retval) != napi_ok) {
        return NULL;
    }
    return retval;
}]=]
[=[static void ClearPendingNapiException(napi_env env)
{
    bool pending = false;
    if (env && napi_is_exception_pending(env, &pending) == napi_ok && pending) {
        napi_value exc = NULL;
        napi_get_and_clear_last_exception(env, &exc);
    }
}

static napi_value CallNapiMethod(napi_env env, napi_value obj, const char *method, int num_args, napi_value *args)
{
    if (!env || !obj || !method) {
        return NULL;
    }
    napi_value fn = GetNapiObjField(env, obj, method);
    if (!fn) {
        ClearPendingNapiException(env);
        return NULL;
    }
    napi_valuetype fntype = napi_undefined;
    if (napi_typeof(env, fn, &fntype) != napi_ok || fntype != napi_function) {
        ClearPendingNapiException(env);
        return NULL;
    }
    napi_value retval = NULL;
    if (napi_call_function(env, obj, fn, num_args, args, &retval) != napi_ok) {
        ClearPendingNapiException(env);
        return NULL;
    }
    ClearPendingNapiException(env);
    return retval;
}]=])

# Fix 1 (RawFile null safety): Guard native_resource_mgr in Release builds where SDL_assert is compiled out
sdl3_patch_exact("${ohos_core_c}" "Fix 1: RawFile native_resource_mgr null guards"
[=[    SDL_assert(native_resource_mgr != NULL);   // ArkTS should have sent us this at startup.
    SDL_assert(puserdata != NULL);

    if (mode && (SDL_strcmp(mode, "r") != 0) && (SDL_strcmp(mode, "rb") != 0)) {
        return SDL_SetError("RawFile access is read-only");
    }

    RawFile64 *rf64 = OH_ResourceManager_OpenRawFile64(native_resource_mgr, fileName);]=]
[=[    if (!native_resource_mgr) {
        return SDL_SetError("OpenHarmony native_resource_mgr not initialized");
    }
    if (!puserdata) {
        return SDL_InvalidParamError("puserdata");
    }

    if (mode && (SDL_strcmp(mode, "r") != 0) && (SDL_strcmp(mode, "rb") != 0)) {
        return SDL_SetError("RawFile access is read-only");
    }

    RawFile64 *rf64 = OH_ResourceManager_OpenRawFile64(native_resource_mgr, fileName);]=])

sdl3_patch_exact("${ohos_core_c}" "Fix 1: RawDir native_resource_mgr null guard"
[=[    SDL_assert(native_resource_mgr != NULL);   // ArkTS should have sent us this at startup.
    RawDir *rawdir = OH_ResourceManager_OpenRawDir(native_resource_mgr, path);]=]
[=[    if (!native_resource_mgr) {
        return SDL_SetError("OpenHarmony native_resource_mgr not initialized");
    }
    RawDir *rawdir = OH_ResourceManager_OpenRawDir(native_resource_mgr, path);]=])

sdl3_patch_exact("${ohos_core_c}" "Fix 1: GetAssetPathInfo native_resource_mgr null guard"
[=[    SDL_assert(native_resource_mgr != NULL);   // ArkTS should have sent us this at startup.
    SDL_zerop(info);]=]
[=[    if (!native_resource_mgr) {
        return SDL_SetError("OpenHarmony native_resource_mgr not initialized");
    }
    SDL_zerop(info);]=])

# Fix 3: Separate static buffers for internal storage path vs internal cache path
sdl3_patch_exact("${ohos_core_c}" "Fix 3: GetOpenHarmonyPath separate static buffers"
[=[static const char *GetOpenHarmonyPath(GetOHPathFn getpathfn)
{
    static char *files_path = NULL;
    if (!files_path) {
        char *path = NULL;
        int32_t writelen = 0;
        size_t slen = 128;
        while (true) {
            void *ptr = SDL_realloc(path, slen + 1);  // +1 to save space for null terminator.
            if (!ptr) {
                SDL_free(path);
                return NULL;
            }
            path = (char *) ptr;

            const AbilityRuntime_ErrorCode rc = getpathfn(path, slen, &writelen);
            if (rc == ABILITY_RUNTIME_ERROR_CODE_NO_ERROR) {
                break;
            } else if (rc != ABILITY_RUNTIME_ERROR_CODE_PARAM_INVALID) {
                SDL_SetError("OH_AbilityRuntime_ApplicationContextGetFilesDir failed: %d", (int) rc);
                SDL_free(path);
                return NULL;
            }
            slen *= 2;  // try again with a bigger buffer.
        }

        files_path = (char *) SDL_realloc(path, SDL_strlen(path) + 1);  // shrink it down.
        if (!files_path) {
            files_path = path;  // oh well, _don't_ shrink it down...
        }
    }

    return files_path;
}

const char *SDL_GetOpenHarmonyInternalStoragePath(void)
{
    return GetOpenHarmonyPath(OH_AbilityRuntime_ApplicationContextGetFilesDir);
}

const char *SDL_GetOpenHarmonyInternalCachePath(void)
{
    return GetOpenHarmonyPath(OH_AbilityRuntime_ApplicationContextGetCacheDir);
}]=]
[=[static const char *GetOpenHarmonyPath(GetOHPathFn getpathfn, char **cached_path)
{
    if (!*cached_path) {
        char *path = NULL;
        int32_t writelen = 0;
        size_t slen = 128;
        while (true) {
            void *ptr = SDL_realloc(path, slen + 1);  // +1 to save space for null terminator.
            if (!ptr) {
                SDL_free(path);
                return NULL;
            }
            path = (char *) ptr;

            const AbilityRuntime_ErrorCode rc = getpathfn(path, slen, &writelen);
            if (rc == ABILITY_RUNTIME_ERROR_CODE_NO_ERROR) {
                if (writelen >= 0 && (size_t) writelen <= slen) {
                    path[writelen] = '\0';
                } else {
                    path[slen] = '\0';
                }
                break;
            } else if (rc != ABILITY_RUNTIME_ERROR_CODE_PARAM_INVALID) {
                SDL_SetError("OH_AbilityRuntime_ApplicationContextGetPath failed: %d", (int) rc);
                SDL_free(path);
                return NULL;
            }
            slen *= 2;  // try again with a bigger buffer.
        }

        *cached_path = (char *) SDL_realloc(path, SDL_strlen(path) + 1);  // shrink it down.
        if (!*cached_path) {
            *cached_path = path;  // oh well, _don't_ shrink it down...
        }
    }

    return *cached_path;
}

const char *SDL_GetOpenHarmonyInternalStoragePath(void)
{
    static char *files_path = NULL;
    return GetOpenHarmonyPath(OH_AbilityRuntime_ApplicationContextGetFilesDir, &files_path);
}

const char *SDL_GetOpenHarmonyInternalCachePath(void)
{
    static char *cache_path = NULL;
    return GetOpenHarmonyPath(OH_AbilityRuntime_ApplicationContextGetCacheDir, &cache_path);
}]=])

# Fix 1 (null ref safety + handle scopes + thread-safe screensaver env check + modern system bar API):
# Guard CallJSChangeSysBars, CallJSChangeScreenSaver, CallJSChangeMousePointer, and other TSFN callbacks
sdl3_patch_exact("${ohos_core_c}" "Fix 1: CallJSRequestPermissions & CallJSOpenURL handle scopes"
[=[// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSRequestPermissions(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    RequestPermissionData *data = (RequestPermissionData *) userdata;
    napi_value ability = GetNapiRefValue(env, ability_object_ref);
    napi_value atmanager = GetNapiRefValue(env, atmanager_ref);
    napi_value args[] = { GetNapiObjField(env, ability, "context"), CreateNapiArray(env, 1), CreateNapiFunction(env, NULL, SDL_JS_RequestPermissionResult, data) };
    SetNapiArrayElement(env, args[1], 0, CreateNapiString(env, data->permission));
    CallNapiMethod(env, atmanager, "requestPermissionsFromUser", SDL_arraysize(args), args);
    // okay, assuming this worked out, we'll get a callback to SDL_JS_RequestPermissionResult() at some point in the future (if we haven't already).
}]=]
[=[// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSRequestPermissions(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    RequestPermissionData *data = (RequestPermissionData *) userdata;
    if (!env || !ability_object_ref || !atmanager_ref) {
        if (data) {
            if (data->callback) {
                data->callback(data->callback_userdata, data->permission, false);
            }
            SDL_free(data->permission);
            SDL_free(data);
        }
        return;
    }
    napi_handle_scope scope = NULL;
    if (napi_open_handle_scope(env, &scope) != napi_ok || !scope) {
        return;
    }
    napi_value ability = GetNapiRefValue(env, ability_object_ref);
    napi_value atmanager = GetNapiRefValue(env, atmanager_ref);
    napi_value args[] = { GetNapiObjField(env, ability, "context"), CreateNapiArray(env, 1), CreateNapiFunction(env, NULL, SDL_JS_RequestPermissionResult, data) };
    SetNapiArrayElement(env, args[1], 0, CreateNapiString(env, data->permission));
    CallNapiMethod(env, atmanager, "requestPermissionsFromUser", SDL_arraysize(args), args);
    napi_close_handle_scope(env, scope);
}]=])

sdl3_patch_exact("${ohos_core_c}" "Fix 1: CallJSOpenURL handle scope"
[=[// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSOpenURL(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    char *url = (char *) userdata;
    napi_value ability = GetNapiRefValue(env, ability_object_ref);
    napi_value abcontext = GetNapiObjField(env, ability, "context");
    napi_value args[] = { CreateNapiString(env, url), CreateNapiFunction(env, NULL, SDL_JS_OpenURLResult, url) };
    CallNapiMethod(env, abcontext, "openLink", SDL_arraysize(args), args);
}]=]
[=[// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSOpenURL(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    char *url = (char *) userdata;
    if (!env || !ability_object_ref) {
        SDL_free(url);
        return;
    }
    napi_handle_scope scope = NULL;
    if (napi_open_handle_scope(env, &scope) != napi_ok || !scope) {
        SDL_free(url);
        return;
    }
    napi_value ability = GetNapiRefValue(env, ability_object_ref);
    napi_value abcontext = ability ? GetNapiObjField(env, ability, "context") : NULL;
    napi_value args[] = { CreateNapiString(env, url), CreateNapiFunction(env, NULL, SDL_JS_OpenURLResult, url) };
    CallNapiMethod(env, abcontext, "openLink", SDL_arraysize(args), args);
    napi_close_handle_scope(env, scope);
}]=])

sdl3_patch_exact_or_upgrade2("${ohos_core_c}" "Fix 1+6: CallJSChangeSysBars handle scope, AliceHub guard, takesOverAbility helper, and modern API"
[=[// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSChangeSysBars(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    const intptr_t flags = (const intptr_t) userdata;
    const bool status_bar = (flags & (1 << 0)) != 0;
    const bool navigation_bar = (flags & (1 << 1)) != 0;
    int arrlen = 0;
    if (status_bar) { arrlen++; }
    if (navigation_bar) { arrlen++; }

    napi_value arr = CreateNapiArray(env, arrlen);
    arrlen = 0;
    if (status_bar) {
        SetNapiArrayElement(env, arr, arrlen++, CreateNapiString(env, "status"));
    }
    if (navigation_bar) {
        SetNapiArrayElement(env, arr, arrlen++, CreateNapiString(env, "navigation"));
    }

    napi_value window = GetNapiRefValue(env, window_ref);
    napi_value args[] = { arr, CreateNapiFunction(env, NULL, SDL_JS_ChangeSysBarsResult, NULL) };
    CallNapiMethod(env, window, "setSystemBarEnable", SDL_arraysize(args), args);
}]=]
[=[// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSChangeSysBars(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    const intptr_t flags = (const intptr_t) userdata;
    const bool status_bar = (flags & (1 << 0)) != 0;
    const bool navigation_bar = (flags & (1 << 1)) != 0;
    int arrlen = 0;
    if (status_bar) { arrlen++; }
    if (navigation_bar) { arrlen++; }

    napi_value arr = CreateNapiArray(env, arrlen);
    arrlen = 0;
    if (status_bar) {
        SetNapiArrayElement(env, arr, arrlen++, CreateNapiString(env, "status"));
    }
    if (navigation_bar) {
        SetNapiArrayElement(env, arr, arrlen++, CreateNapiString(env, "navigation"));
    }

    if (!window_ref) {
        return;
    }
    napi_value window = GetNapiRefValue(env, window_ref);
    if (!window) {
        return;
    }
    napi_value args[] = { arr, CreateNapiFunction(env, NULL, SDL_JS_ChangeSysBarsResult, NULL) };
    CallNapiMethod(env, window, "setSystemBarEnable", SDL_arraysize(args), args);
}]=]
[=[static bool sdl_take_over_ability = true;

// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSChangeSysBars(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    if (!env || !window_ref || !sdl_take_over_ability) {
        return;
    }
    napi_handle_scope scope = NULL;
    if (napi_open_handle_scope(env, &scope) != napi_ok || !scope) {
        return;
    }
    const intptr_t flags = (const intptr_t) userdata;
    const bool status_bar = (flags & (1 << 0)) != 0;
    const bool navigation_bar = (flags & (1 << 1)) != 0;
    int arrlen = 0;
    if (status_bar) { arrlen++; }
    if (navigation_bar) { arrlen++; }

    napi_value arr = CreateNapiArray(env, arrlen);
    arrlen = 0;
    if (status_bar) {
        SetNapiArrayElement(env, arr, arrlen++, CreateNapiString(env, "status"));
    }
    if (navigation_bar) {
        SetNapiArrayElement(env, arr, arrlen++, CreateNapiString(env, "navigation"));
    }

    napi_value window = GetNapiRefValue(env, window_ref);
    if (window) {
        napi_value args[] = { arr, CreateNapiFunction(env, NULL, SDL_JS_ChangeSysBarsResult, NULL) };
        if (!CallNapiMethod(env, window, "setWindowSystemBarEnable", SDL_arraysize(args), args)) {
            CallNapiMethod(env, window, "setSystemBarEnable", SDL_arraysize(args), args);
        }
    }
    napi_close_handle_scope(env, scope);
}]=]
[=[static bool sdl_take_over_ability = true;

bool SDL_OpenHarmonyTakesOverAbility(void)
{
    return sdl_take_over_ability;
}

// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSChangeSysBars(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    if (!env || !window_ref || !sdl_take_over_ability) {
        return;
    }
    napi_handle_scope scope = NULL;
    if (napi_open_handle_scope(env, &scope) != napi_ok || !scope) {
        return;
    }
    const intptr_t flags = (const intptr_t) userdata;
    const bool status_bar = (flags & (1 << 0)) != 0;
    const bool navigation_bar = (flags & (1 << 1)) != 0;
    int arrlen = 0;
    if (status_bar) { arrlen++; }
    if (navigation_bar) { arrlen++; }

    napi_value arr = CreateNapiArray(env, arrlen);
    arrlen = 0;
    if (status_bar) {
        SetNapiArrayElement(env, arr, arrlen++, CreateNapiString(env, "status"));
    }
    if (navigation_bar) {
        SetNapiArrayElement(env, arr, arrlen++, CreateNapiString(env, "navigation"));
    }

    napi_value window = GetNapiRefValue(env, window_ref);
    if (window) {
        napi_value args[] = { arr, CreateNapiFunction(env, NULL, SDL_JS_ChangeSysBarsResult, NULL) };
        if (!CallNapiMethod(env, window, "setWindowSystemBarEnable", SDL_arraysize(args), args)) {
            CallNapiMethod(env, window, "setSystemBarEnable", SDL_arraysize(args), args);
        }
    }
    napi_close_handle_scope(env, scope);
}]=])

sdl3_patch_exact_or_upgrade("${ohos_core_c}" "Fix 1: CallJSChangeScreenSaver handle scope and engine-thread SDL_VIDEO_ALLOW_SCREENSAVER check"
[=[static void CallJSChangeScreenSaver(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    napi_value window = GetNapiRefValue(env, window_ref);
    napi_value args[] = { GetNapiBoolean(env, (userdata != NULL)), CreateNapiFunction(env, NULL, SDL_JS_ChangeScreenSaverResult, NULL) };
    CallNapiMethod(env, window, "setWindowKeepScreenOn", SDL_arraysize(args), args);
}

bool SDL_OpenHarmonyChangeScreenSaver(bool enable)
{
    if (!window_ref) {
        return SDL_SetError("Window not initialized");
    }
    return (CallNapiThreadsafeFunction(change_screensaver_threadsafefn, (void *) (size_t) (enable ? 0x1 : 0x0), napi_tsfn_nonblocking) == napi_ok);
}]=]
[=[static void CallJSChangeScreenSaver(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    if (!window_ref) {
        return;
    }
    napi_value window = GetNapiRefValue(env, window_ref);
    if (!window) {
        return;
    }
    bool keep_screen_on = (userdata != NULL);
    const char *allow_screensaver = getenv("SDL_VIDEO_ALLOW_SCREENSAVER");
    if (allow_screensaver && SDL_strcmp(allow_screensaver, "1") == 0) {
        keep_screen_on = false;
    }
    napi_value args[] = { GetNapiBoolean(env, keep_screen_on), CreateNapiFunction(env, NULL, SDL_JS_ChangeScreenSaverResult, NULL) };
    CallNapiMethod(env, window, "setWindowKeepScreenOn", SDL_arraysize(args), args);
}

bool SDL_OpenHarmonyChangeScreenSaver(bool enable)
{
    if (!window_ref) {
        return SDL_SetError("Window not initialized");
    }
    return (CallNapiThreadsafeFunction(change_screensaver_threadsafefn, (void *) (size_t) (enable ? 0x1 : 0x0), napi_tsfn_nonblocking) == napi_ok);
}]=]
[=[static void CallJSChangeScreenSaver(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    if (!env || !window_ref) {
        return;
    }
    napi_handle_scope scope = NULL;
    if (napi_open_handle_scope(env, &scope) != napi_ok || !scope) {
        return;
    }
    napi_value window = GetNapiRefValue(env, window_ref);
    if (window) {
        bool keep_screen_on = (userdata != NULL);
        napi_value args[] = { GetNapiBoolean(env, keep_screen_on), CreateNapiFunction(env, NULL, SDL_JS_ChangeScreenSaverResult, NULL) };
        CallNapiMethod(env, window, "setWindowKeepScreenOn", SDL_arraysize(args), args);
    }
    napi_close_handle_scope(env, scope);
}

bool SDL_OpenHarmonyChangeScreenSaver(bool enable)
{
    if (!window_ref || !change_screensaver_threadsafefn) {
        return SDL_SetError("Window not initialized");
    }
    /* Check SDL_VIDEO_ALLOW_SCREENSAVER on the engine caller thread (never via getenv()
     * on the ArkTS main thread, which would race game_thread_main's setenv()/unsetenv()). */
    const char *allow_screensaver = getenv("SDL_VIDEO_ALLOW_SCREENSAVER");
    if (allow_screensaver && SDL_strcmp(allow_screensaver, "1") == 0) {
        enable = false;
    }
    return (CallNapiThreadsafeFunction(change_screensaver_threadsafefn, (void *) (size_t) (enable ? 0x1 : 0x0), napi_tsfn_nonblocking) == napi_ok);
}]=])

sdl3_patch_exact("${ohos_core_c}" "Fix 1: Keyboard, MousePointer, and Locale TSFN handle scopes & safety"
[=[// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSShowScreenKeyboard(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    ShowKeyboardData *data = (ShowKeyboardData *) userdata;
    napi_value ime_controller = GetNapiRefValue(env, ime_controller_ref);

    napi_value inputAttribute = CreateNapiObject(env);
    SetNapiObjField(env, inputAttribute, "textInputType", CreateNapiInt(env, data->input_type));
    SetNapiObjField(env, inputAttribute, "capitalizeMode", CreateNapiInt(env, data->cap_type));
    SetNapiObjField(env, inputAttribute, "enterKeyType", CreateNapiInt(env, 0 /*inputMethod.enterKeyType.UNSPECIFIED*/));  // !!! FIXME

    napi_value attach_params = CreateNapiObject(env);
    SetNapiObjField(env, attach_params, "inputAttribute", inputAttribute);
    
    napi_value args[] = { GetNapiBoolean(env, true) /*showkeyboard*/, attach_params, CreateNapiFunction(env, NULL, SDL_JS_ShowScreenKeyboardResult, userdata) };
    CallNapiMethod(env, ime_controller, "attach", SDL_arraysize(args), args);
}]=]
[=[// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSShowScreenKeyboard(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    ShowKeyboardData *data = (ShowKeyboardData *) userdata;
    if (!env || !ime_controller_ref) {
        SDL_free(data);
        return;
    }
    napi_handle_scope scope = NULL;
    if (napi_open_handle_scope(env, &scope) != napi_ok || !scope) {
        SDL_free(data);
        return;
    }
    napi_value ime_controller = GetNapiRefValue(env, ime_controller_ref);
    if (ime_controller) {
        napi_value inputAttribute = CreateNapiObject(env);
        SetNapiObjField(env, inputAttribute, "textInputType", CreateNapiInt(env, data->input_type));
        SetNapiObjField(env, inputAttribute, "capitalizeMode", CreateNapiInt(env, data->cap_type));
        SetNapiObjField(env, inputAttribute, "enterKeyType", CreateNapiInt(env, 0 /*inputMethod.enterKeyType.UNSPECIFIED*/));  // !!! FIXME

        napi_value attach_params = CreateNapiObject(env);
        SetNapiObjField(env, attach_params, "inputAttribute", inputAttribute);

        napi_value args[] = { GetNapiBoolean(env, true) /*showkeyboard*/, attach_params, CreateNapiFunction(env, NULL, SDL_JS_ShowScreenKeyboardResult, userdata) };
        CallNapiMethod(env, ime_controller, "attach", SDL_arraysize(args), args);
    } else {
        SDL_free(data);
    }
    napi_close_handle_scope(env, scope);
}]=])

sdl3_patch_exact("${ohos_core_c}" "Fix 1: CallJSHideScreenKeyboard & CallJSChangeMousePointer handle scopes & pointer dispatch"
[=[// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSHideScreenKeyboard(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    napi_value ime_controller = GetNapiRefValue(env, ime_controller_ref);
    napi_value args[] = { CreateNapiFunction(env, NULL, SDL_JS_HideScreenKeyboardResult, userdata) };
    CallNapiMethod(env, ime_controller, "hideTextInput", SDL_arraysize(args), args);
}

bool SDL_OpenHarmonyHideScreenKeyboard(void)
{
    if (!ime_controller_ref) {
        return SDL_SetError("IME controller not initialized");
    }
    return (CallNapiThreadsafeFunction(hide_screenkeyboard_threadsafefn, NULL, napi_tsfn_nonblocking) == napi_ok);
}

// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSChangeMousePointer(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    const bool enable = (userdata != NULL);
    napi_value pointer = GetNapiRefValue(env, pointer_ref);
    napi_value args[] = { GetNapiBoolean(env, enable) };
//SDL_Log("%s MOUSE POINTER!", enable ? "SHOW" : "HIDE");
    CallNapiMethod(env, pointer, "setPointerVisibleSync", SDL_arraysize(args), args);
}]=]
[=[// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSHideScreenKeyboard(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    if (!env || !ime_controller_ref) {
        return;
    }
    napi_handle_scope scope = NULL;
    if (napi_open_handle_scope(env, &scope) != napi_ok || !scope) {
        return;
    }
    napi_value ime_controller = GetNapiRefValue(env, ime_controller_ref);
    if (ime_controller) {
        napi_value args[] = { CreateNapiFunction(env, NULL, SDL_JS_HideScreenKeyboardResult, userdata) };
        CallNapiMethod(env, ime_controller, "hideTextInput", SDL_arraysize(args), args);
    }
    napi_close_handle_scope(env, scope);
}

bool SDL_OpenHarmonyHideScreenKeyboard(void)
{
    if (!ime_controller_ref || !hide_screenkeyboard_threadsafefn) {
        return SDL_SetError("IME controller not initialized");
    }
    return (CallNapiThreadsafeFunction(hide_screenkeyboard_threadsafefn, NULL, napi_tsfn_nonblocking) == napi_ok);
}

// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSChangeMousePointer(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    if (!env || !pointer_ref) {
        return;
    }
    napi_handle_scope scope = NULL;
    if (napi_open_handle_scope(env, &scope) != napi_ok || !scope) {
        return;
    }
    const bool enable = (userdata != NULL);
    napi_value pointer = GetNapiRefValue(env, pointer_ref);
    if (pointer) {
        napi_value args[] = { GetNapiBoolean(env, enable) };
        napi_valuetype ptr_type = napi_undefined;
        if (napi_typeof(env, pointer, &ptr_type) == napi_ok && ptr_type == napi_function) {
            napi_value retval = NULL;
            if (napi_call_function(env, GetNapiUndefined(env), pointer, SDL_arraysize(args), args, &retval) != napi_ok) {
                ClearPendingNapiException(env);
            } else {
                ClearPendingNapiException(env);
            }
        } else {
            CallNapiMethod(env, pointer, "setPointerVisibleSync", SDL_arraysize(args), args);
        }
    }
    napi_close_handle_scope(env, scope);
}]=])

sdl3_patch_exact_or_upgrade("${ohos_core_c}" "Fix 1+9: CallJSSystemLocaleChanged handle scope and teardown guard"
[=[// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSSystemLocaleChanged(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    if (UpdateSystemLocale(env)) {
        SDL_SendLocaleChangedEvent();
    }
}]=]
[=[// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSSystemLocaleChanged(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    if (!env) {
        return;
    }
    napi_handle_scope scope = NULL;
    if (napi_open_handle_scope(env, &scope) != napi_ok || !scope) {
        return;
    }
    if (UpdateSystemLocale(env)) {
        SDL_SendLocaleChangedEvent();
    }
    napi_close_handle_scope(env, scope);
}]=]
[=[// this function is called from the main Javascript thread when it's convenient to fire it.
static void CallJSSystemLocaleChanged(napi_env env, napi_value js_callback, void *context, void *userdata)
{
    if (!env) {
        return;
    }
    napi_handle_scope scope = NULL;
    if (napi_open_handle_scope(env, &scope) != napi_ok || !scope) {
        return;
    }
    if (UpdateSystemLocale(env)) {
        SDL_OpenHarmonyLockActivityMutex();
        if (SDL_OpenHarmonyIsVideoActive() && OPENHARMONY_Window) {
            SDL_SendLocaleChangedEvent();
        }
        SDL_OpenHarmonyUnlockActivityMutex();
    }
    napi_close_handle_scope(env, scope);
}]=])

# Fix 2: Export SDL_OpenHarmonySetSurfaceCallbacks and dispatch custom surface callbacks
sdl3_patch_exact_or_upgrade("${ohos_core_c}" "Fix 2: SDL_OpenHarmonySetSurfaceCallbacks and XComponent hooks"
[=[// Callbacks into our custom XComponent.
static void SDL_XComponent_OnSurfaceCreatedCallback(OH_NativeXComponent* component, void* window)
{
    SDL_assert(native_resource_mgr != NULL);   // ArkTS should have sent us this at startup. Are you using our startup scripts?
    extern void SDL_OpenHarmonyMainSurfaceCreated(void);  // this is in src/main/openharmony/SDL_sysmain_runapp.c
    SDL_OpenHarmonyVideoSurfaceCreated(component, window);  // this is in src/video/openharmony/SDL_openharmonyvideo.c
    SDL_OpenHarmonyMainSurfaceCreated();  // start the actual native code app if this is the first surface.
}

static void SDL_XComponent_OnFrameCallback(OH_NativeXComponent* component, uint64_t timestamp, uint64_t targetTimestamp)
{
    extern void SDL_OpenHarmonyOnFrameCallback(void);  // this is in src/main/openharmony/SDL_sysmain_callbacks.c
    SDL_OpenHarmonyOnFrameCallback();  // This fires SDL_AppInterate.
}

static void SDL_XComponent_OnSurfaceChangedCallback(OH_NativeXComponent* component, void* window)
{
    SDL_OpenHarmonyVideoSurfaceChanged(component, window);  // this is in src/video/openharmony/SDL_openharmonyvideo.c
}

static void SDL_XComponent_OnSurfaceDestroyedCallback(OH_NativeXComponent* component, void* window)
{
    SDL_OpenHarmonyVideoSurfaceDestroyed(component, window);  // this is in src/video/openharmony/SDL_openharmonyvideo.c
}]=]
[=[static void (*alicehub_surface_created_cb)(void) = NULL;
static void (*alicehub_surface_destroyed_cb)(void) = NULL;

SDL_DECLSPEC void SDLCALL SDL_OpenHarmonySetSurfaceCallbacks(void (*on_created)(void), void (*on_destroyed)(void))
{
    bool already_valid = false;
    SDL_OpenHarmonyLockActivityMutex();
    alicehub_surface_created_cb = on_created;
    alicehub_surface_destroyed_cb = on_destroyed;
    already_valid = (on_created != NULL) && SDL_OpenHarmonyHasValidSurface();
    SDL_OpenHarmonyUnlockActivityMutex();
    if (already_valid) {
        on_created();
    }
}

// Callbacks into our custom XComponent.
static void SDL_XComponent_OnSurfaceCreatedCallback(OH_NativeXComponent* component, void* window)
{
    SDL_assert(native_resource_mgr != NULL);   // ArkTS should have sent us this at startup. Are you using our startup scripts?
    extern void SDL_OpenHarmonyMainSurfaceCreated(void);  // this is in src/main/openharmony/SDL_sysmain_runapp.c
    SDL_OpenHarmonyVideoSurfaceCreated(component, window);  // this is in src/video/openharmony/SDL_openharmonyvideo.c
    SDL_OpenHarmonyLockActivityMutex();
    void (*cb)(void) = alicehub_surface_created_cb;
    SDL_OpenHarmonyUnlockActivityMutex();
    if (cb) {
        cb();
    } else {
        SDL_OpenHarmonyMainSurfaceCreated();  // start the actual native code app if this is the first surface.
    }
}

static void SDL_XComponent_OnFrameCallback(OH_NativeXComponent* component, uint64_t timestamp, uint64_t targetTimestamp)
{
    extern void SDL_OpenHarmonyOnFrameCallback(void);  // this is in src/main/openharmony/SDL_sysmain_callbacks.c
    SDL_OpenHarmonyOnFrameCallback();  // This fires SDL_AppInterate.
}

static void SDL_XComponent_OnSurfaceChangedCallback(OH_NativeXComponent* component, void* window)
{
    SDL_OpenHarmonyVideoSurfaceChanged(component, window);  // this is in src/video/openharmony/SDL_openharmonyvideo.c
}

static void SDL_XComponent_OnSurfaceDestroyedCallback(OH_NativeXComponent* component, void* window)
{
    const bool matched_active = SDL_OpenHarmonyVideoSurfaceDestroyedMatched(component, window);  // this is in src/video/openharmony/SDL_openharmonyvideo.c
    if (!matched_active) {
        return;
    }
    SDL_OpenHarmonyLockActivityMutex();
    void (*cb)(void) = alicehub_surface_destroyed_cb;
    SDL_OpenHarmonyUnlockActivityMutex();
    if (cb) {
        cb();
    }
}]=]
[=[static void (*alicehub_surface_created_cb)(void) = NULL;
static void (*alicehub_surface_destroyed_cb)(void) = NULL;

SDL_DECLSPEC void SDLCALL SDL_OpenHarmonySetSurfaceCallbacks(void (*on_created)(void), void (*on_destroyed)(void))
{
    bool already_valid = false;
    SDL_OpenHarmonyLockActivityMutex();
    alicehub_surface_created_cb = on_created;
    alicehub_surface_destroyed_cb = on_destroyed;
    already_valid = (on_created != NULL) && SDL_OpenHarmonyHasValidSurface();
    SDL_OpenHarmonyUnlockActivityMutex();
    if (already_valid) {
        on_created();
    }
}

// Callbacks into our custom XComponent.
static void SDL_XComponent_OnSurfaceCreatedCallback(OH_NativeXComponent* component, void* window)
{
    extern void SDL_OpenHarmonyMainSurfaceCreated(void);  // this is in src/main/openharmony/SDL_sysmain_runapp.c
    SDL_OpenHarmonyVideoSurfaceCreated(component, window);  // this is in src/video/openharmony/SDL_openharmonyvideo.c
    SDL_OpenHarmonyLockActivityMutex();
    void (*cb)(void) = alicehub_surface_created_cb;
    SDL_OpenHarmonyUnlockActivityMutex();
    if (cb) {
        cb();
    } else if (sdl_take_over_ability) {
        SDL_OpenHarmonyMainSurfaceCreated();  // start the actual native code app if this is the first surface.
    } else {
        OH_LOG_Print(LOG_APP, LOG_WARN, LOG_DOMAIN, "SDL/STARTUP",
                     "XComponent surface created before custom surface callback was registered; deferring replay");
    }
}

static void SDL_XComponent_OnFrameCallback(OH_NativeXComponent* component, uint64_t timestamp, uint64_t targetTimestamp)
{
    extern void SDL_OpenHarmonyOnFrameCallback(void);  // this is in src/main/openharmony/SDL_sysmain_callbacks.c
    SDL_OpenHarmonyOnFrameCallback();  // This fires SDL_AppInterate.
}

static void SDL_XComponent_OnSurfaceChangedCallback(OH_NativeXComponent* component, void* window)
{
    SDL_OpenHarmonyVideoSurfaceChanged(component, window);  // this is in src/video/openharmony/SDL_openharmonyvideo.c
}

static void SDL_XComponent_OnSurfaceDestroyedCallback(OH_NativeXComponent* component, void* window)
{
    const bool matched_active = SDL_OpenHarmonyVideoSurfaceDestroyedMatched(component, window);  // this is in src/video/openharmony/SDL_openharmonyvideo.c
    if (!matched_active) {
        return;
    }
    SDL_OpenHarmonyLockActivityMutex();
    void (*cb)(void) = alicehub_surface_destroyed_cb;
    SDL_OpenHarmonyUnlockActivityMutex();
    if (cb) {
        cb();
    }
}]=])

# Fix 5 (background state tracking) + Fix 1 (setMainWindow) + Fix 8 (skip unsynchronized ArkTS SDL_OnApplication* when !sdl_take_over_ability)
sdl3_patch_exact_or_upgrade("${ohos_core_c}" "Fix 5+8: UIAbility lifecycle background state tracking and teardown race guard"
[=[// Our native version of UIAbility.onDestroy().
static napi_value SDL_JS_UIAbility_OnDestroy(napi_env env, napi_callback_info info)
{
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDL_SendQuit();
    SDL_OnApplicationWillTerminate();

    // !!! FIXME: clean this stuff up elsewhere (and maybe clean up more of it).
    // !!! FIXME: alternately: Clean up _none_ of it because the process is about to go away anyhow.
    if (commonevent_subscriber) {
        OH_CommonEvent_UnSubscribe(commonevent_subscriber);
        OH_CommonEvent_DestroySubscriber(commonevent_subscriber);
        commonevent_subscriber = NULL;
    }

    SDL_free(system_locale);
    system_locale = NULL;

    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onForeground().
// This is for older devices; on newer ones we use OnWillForeground and OnDidForeground instead.
static napi_value SDL_JS_UIAbility_OnForeground(napi_env env, napi_callback_info info)
{
    SDL_OnApplicationWillEnterForeground();
    SDL_OnApplicationDidEnterForeground();
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onWillForeground().
// This is for newer devices; on older ones we use OnForeground instead.
static napi_value SDL_JS_UIAbility_OnWillForeground(napi_env env, napi_callback_info info)
{
    SDL_OnApplicationWillEnterForeground();
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onDidForeground().
// This is for newer devices; on older ones we use OnForeground instead.
static napi_value SDL_JS_UIAbility_OnDidForeground(napi_env env, napi_callback_info info)
{
    SDL_OnApplicationDidEnterForeground();
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onBackground().
// This is for older devices; on newer ones we use OnWillBackground and OnDidBackground instead.
static napi_value SDL_JS_UIAbility_OnBackground(napi_env env, napi_callback_info info)
{
    SDL_OnApplicationWillEnterBackground();
    SDL_OnApplicationDidEnterBackground();
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onWillBackground().
// This is for newer devices; on older ones we use OnBackground instead.
static napi_value SDL_JS_UIAbility_OnWillBackground(napi_env env, napi_callback_info info)
{
    SDL_OnApplicationWillEnterBackground();
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onDidBackground().
// This is for newer devices; on older ones we use OnBackground instead.
static napi_value SDL_JS_UIAbility_OnDidBackground(napi_env env, napi_callback_info info)
{
    SDL_OnApplicationDidEnterBackground();
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onWindowStageCreate().
static napi_value SDL_JS_UIAbility_OnWindowStageCreate(napi_env env, napi_callback_info info)
{
    // grab the window object, load "pages/Index" to continue startup.
    //OH_LOG_Print(LOG_APP, LOG_FATAL, LOG_DOMAIN, "SDL/STARTUP", "%{public}s", SDL_FUNCTION);
    SDL_JS_ENTRY(1);
    napi_value windowStage = argv[0];
    napi_value window = CallNapiMethod(env, windowStage, "getMainWindowSync", 0, NULL);
    napi_create_reference(env, window, 1, &window_ref);

    napi_value args[] = { CreateNapiString(env, "pages/Index"), CreateNapiFunction(env, NULL, SDL_JS_LoadContentResult, NULL) };
    CallNapiMethod(env, windowStage, "loadContent", SDL_arraysize(args), args);

    return GetNapiUndefined(env);
}]=]
[=[// Our native version of UIAbility.onDestroy().
static napi_value SDL_JS_UIAbility_OnDestroy(napi_env env, napi_callback_info info)
{
    SDL_OpenHarmonySetBackgroundState(false);
    SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
    SDL_SendQuit();
    SDL_OnApplicationWillTerminate();

    // !!! FIXME: clean this stuff up elsewhere (and maybe clean up more of it).
    // !!! FIXME: alternately: Clean up _none_ of it because the process is about to go away anyhow.
    if (commonevent_subscriber) {
        OH_CommonEvent_UnSubscribe(commonevent_subscriber);
        OH_CommonEvent_DestroySubscriber(commonevent_subscriber);
        commonevent_subscriber = NULL;
    }

    SDL_free(system_locale);
    system_locale = NULL;

    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onForeground().
// This is for older devices; on newer ones we use OnWillForeground and OnDidForeground instead.
static napi_value SDL_JS_UIAbility_OnForeground(napi_env env, napi_callback_info info)
{
    SDL_OpenHarmonySetBackgroundState(false);
    SDL_OnApplicationWillEnterForeground();
    SDL_OnApplicationDidEnterForeground();
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onWillForeground().
// This is for newer devices; on older ones we use OnForeground instead.
static napi_value SDL_JS_UIAbility_OnWillForeground(napi_env env, napi_callback_info info)
{
    SDL_OpenHarmonySetBackgroundState(false);
    SDL_OnApplicationWillEnterForeground();
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onDidForeground().
// This is for newer devices; on older ones we use OnForeground instead.
static napi_value SDL_JS_UIAbility_OnDidForeground(napi_env env, napi_callback_info info)
{
    SDL_OpenHarmonySetBackgroundState(false);
    SDL_OnApplicationDidEnterForeground();
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onBackground().
// This is for older devices; on newer ones we use OnWillBackground and OnDidBackground instead.
static napi_value SDL_JS_UIAbility_OnBackground(napi_env env, napi_callback_info info)
{
    SDL_OpenHarmonySetBackgroundState(true);
    SDL_OnApplicationWillEnterBackground();
    SDL_OnApplicationDidEnterBackground();
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onWillBackground().
// This is for newer devices; on older ones we use OnBackground instead.
static napi_value SDL_JS_UIAbility_OnWillBackground(napi_env env, napi_callback_info info)
{
    SDL_OpenHarmonySetBackgroundState(true);
    SDL_OnApplicationWillEnterBackground();
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onDidBackground().
// This is for newer devices; on older ones we use OnBackground instead.
static napi_value SDL_JS_UIAbility_OnDidBackground(napi_env env, napi_callback_info info)
{
    SDL_OpenHarmonySetBackgroundState(true);
    SDL_OnApplicationDidEnterBackground();
    return GetNapiUndefined(env);
}

// Explicit ArkTS main window registration (used when takeOverAbility is false).
static napi_value SDL_JS_SetMainWindow(napi_env env, napi_callback_info info)
{
    SDL_JS_ENTRY(1);
    if (window_ref) {
        napi_delete_reference(env, window_ref);
        window_ref = NULL;
    }
    if (argc >= 1 && argv[0]) {
        napi_valuetype valtype = napi_undefined;
        if (napi_typeof(env, argv[0], &valtype) == napi_ok &&
            valtype != napi_null && valtype != napi_undefined) {
            napi_create_reference(env, argv[0], 1, &window_ref);
        }
    }
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onWindowStageCreate().
static napi_value SDL_JS_UIAbility_OnWindowStageCreate(napi_env env, napi_callback_info info)
{
    // grab the window object, load "pages/Index" to continue startup.
    //OH_LOG_Print(LOG_APP, LOG_FATAL, LOG_DOMAIN, "SDL/STARTUP", "%{public}s", SDL_FUNCTION);
    SDL_JS_ENTRY(1);
    napi_value windowStage = argv[0];
    napi_value window = CallNapiMethod(env, windowStage, "getMainWindowSync", 0, NULL);
    if (window_ref) {
        napi_delete_reference(env, window_ref);
        window_ref = NULL;
    }
    napi_create_reference(env, window, 1, &window_ref);

    napi_value args[] = { CreateNapiString(env, "pages/Index"), CreateNapiFunction(env, NULL, SDL_JS_LoadContentResult, NULL) };
    CallNapiMethod(env, windowStage, "loadContent", SDL_arraysize(args), args);

    return GetNapiUndefined(env);
}]=]
[=[// Our native version of UIAbility.onDestroy().
static napi_value SDL_JS_UIAbility_OnDestroy(napi_env env, napi_callback_info info)
{
    SDL_OpenHarmonySetBackgroundState(false);
    if (sdl_take_over_ability) {
        SDL_FlushEvents(SDL_EVENT_FIRST, SDL_EVENT_LAST);
        SDL_SendQuit();
        SDL_OnApplicationWillTerminate();
    }

    // !!! FIXME: clean this stuff up elsewhere (and maybe clean up more of it).
    // !!! FIXME: alternately: Clean up _none_ of it because the process is about to go away anyhow.
    if (commonevent_subscriber) {
        OH_CommonEvent_UnSubscribe(commonevent_subscriber);
        OH_CommonEvent_DestroySubscriber(commonevent_subscriber);
        commonevent_subscriber = NULL;
    }

    SDL_free(system_locale);
    system_locale = NULL;

    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onForeground().
// This is for older devices; on newer ones we use OnWillForeground and OnDidForeground instead.
static napi_value SDL_JS_UIAbility_OnForeground(napi_env env, napi_callback_info info)
{
    SDL_OpenHarmonySetBackgroundState(false);
    if (sdl_take_over_ability) {
        SDL_OnApplicationWillEnterForeground();
        SDL_OnApplicationDidEnterForeground();
    }
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onWillForeground().
// This is for newer devices; on older ones we use OnForeground instead.
static napi_value SDL_JS_UIAbility_OnWillForeground(napi_env env, napi_callback_info info)
{
    SDL_OpenHarmonySetBackgroundState(false);
    if (sdl_take_over_ability) {
        SDL_OnApplicationWillEnterForeground();
    }
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onDidForeground().
// This is for newer devices; on older ones we use OnForeground instead.
static napi_value SDL_JS_UIAbility_OnDidForeground(napi_env env, napi_callback_info info)
{
    SDL_OpenHarmonySetBackgroundState(false);
    if (sdl_take_over_ability) {
        SDL_OnApplicationDidEnterForeground();
    }
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onBackground().
// This is for older devices; on newer ones we use OnWillBackground and OnDidBackground instead.
static napi_value SDL_JS_UIAbility_OnBackground(napi_env env, napi_callback_info info)
{
    SDL_OpenHarmonySetBackgroundState(true);
    if (sdl_take_over_ability) {
        SDL_OnApplicationWillEnterBackground();
        SDL_OnApplicationDidEnterBackground();
    }
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onWillBackground().
// This is for newer devices; on older ones we use OnBackground instead.
static napi_value SDL_JS_UIAbility_OnWillBackground(napi_env env, napi_callback_info info)
{
    SDL_OpenHarmonySetBackgroundState(true);
    if (sdl_take_over_ability) {
        SDL_OnApplicationWillEnterBackground();
    }
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onDidBackground().
// This is for newer devices; on older ones we use OnBackground instead.
static napi_value SDL_JS_UIAbility_OnDidBackground(napi_env env, napi_callback_info info)
{
    SDL_OpenHarmonySetBackgroundState(true);
    if (sdl_take_over_ability) {
        SDL_OnApplicationDidEnterBackground();
    }
    return GetNapiUndefined(env);
}

// Explicit ArkTS main window registration (used when takeOverAbility is false).
static napi_value SDL_JS_SetMainWindow(napi_env env, napi_callback_info info)
{
    SDL_JS_ENTRY(1);
    if (window_ref) {
        napi_delete_reference(env, window_ref);
        window_ref = NULL;
    }
    if (argc >= 1 && argv[0]) {
        napi_valuetype valtype = napi_undefined;
        if (napi_typeof(env, argv[0], &valtype) == napi_ok &&
            valtype != napi_null && valtype != napi_undefined) {
            napi_create_reference(env, argv[0], 1, &window_ref);
        }
    }
    return GetNapiUndefined(env);
}

// Our native version of UIAbility.onWindowStageCreate().
static napi_value SDL_JS_UIAbility_OnWindowStageCreate(napi_env env, napi_callback_info info)
{
    // grab the window object, load "pages/Index" to continue startup.
    //OH_LOG_Print(LOG_APP, LOG_FATAL, LOG_DOMAIN, "SDL/STARTUP", "%{public}s", SDL_FUNCTION);
    SDL_JS_ENTRY(1);
    napi_value windowStage = argv[0];
    napi_value window = CallNapiMethod(env, windowStage, "getMainWindowSync", 0, NULL);
    if (window_ref) {
        napi_delete_reference(env, window_ref);
        window_ref = NULL;
    }
    napi_create_reference(env, window, 1, &window_ref);

    napi_value args[] = { CreateNapiString(env, "pages/Index"), CreateNapiFunction(env, NULL, SDL_JS_LoadContentResult, NULL) };
    CallNapiMethod(env, windowStage, "loadContent", SDL_arraysize(args), args);

    return GetNapiUndefined(env);
}]=])

# Fix 8: Guard SDL_JS_UIAbility_OnMemoryLevel against racing SDL_QuitVideo when !sdl_take_over_ability
sdl3_patch_exact("${ohos_core_c}" "Fix 8: Guard SDL_JS_UIAbility_OnMemoryLevel when !sdl_take_over_ability"
[=[// Our native version of UIAbility.onMemoryLevel().
static napi_value SDL_JS_UIAbility_OnMemoryLevel(napi_env env, napi_callback_info info)
{
    SDL_JS_ENTRY(1);
    if (GetNapiInt(env, argv[0], 0) == 2 /*MEMORY_LEVEL_CRITICAL*/) {
        SDL_OnApplicationDidReceiveMemoryWarning();
    }
    return GetNapiUndefined(env);
}]=]
[=[// Our native version of UIAbility.onMemoryLevel().
static napi_value SDL_JS_UIAbility_OnMemoryLevel(napi_env env, napi_callback_info info)
{
    SDL_JS_ENTRY(1);
    if (sdl_take_over_ability && GetNapiInt(env, argv[0], 0) == 2 /*MEMORY_LEVEL_CRITICAL*/) {
        SDL_OnApplicationDidReceiveMemoryWarning();
    }
    return GetNapiUndefined(env);
}]=])

# Fix 1: SDL_JS_ProvideArkTSObjects optional 6th arg takeOverAbility
sdl3_patch_exact_or_upgrade("${ohos_core_c}" "Fix 1: SDL_JS_ProvideArkTSObjects optional takeOverAbility"
[=[// ArkTS calls this once near startup to pass us the Ability, so we can call back into Javascript as necessary.
static napi_value SDL_JS_ProvideArkTSObjects(napi_env env, napi_callback_info info)
{
    SDL_assert(!native_resource_mgr);  // don't call this more than once!

    // we don't bother cleaning up most things in this function, because they are intended to live as long as the process.
    // !!! FIXME: but for completeness, maybe we should, in SDL_JS_UIAbility_OnDestroy().
    #define expected_argc 5
    SDL_JS_ENTRY(expected_argc);
    if (argc != expected_argc) {
        // if you hit this, we probably changed either this C code or the ArkTS code in EntryAbility.ets and you need to update one or both to get the back in sync.
        OH_LOG_Print(LOG_APP, LOG_FATAL, LOG_DOMAIN, "SDL/STARTUP", "ProvideArkTSObjects: expected %{public}d objects, but got %{public}d! Script is out of sync? Aborting!", (int) expected_argc, (int) argc);
        exit(1);
    }
    #undef expected_argc

    napi_value ability = argv[0];
    napi_value atmanager = argv[1];
    napi_value i18nsystem = argv[2];
    napi_value pointer = argv[3];
    napi_value ime_controller = argv[4];
    napi_create_reference(env, ability, 1, &ability_object_ref);
    napi_create_reference(env, atmanager, 1, &atmanager_ref);
    napi_create_reference(env, i18nsystem, 1, &i18nsystem_ref);
    napi_create_reference(env, pointer, 1, &pointer_ref);
    napi_create_reference(env, ime_controller, 1, &ime_controller_ref);

    TakeOverUIAbility(env, ability);]=]
[=[// ArkTS calls this once near startup to pass us the Ability, so we can call back into Javascript as necessary.
static napi_value SDL_JS_ProvideArkTSObjects(napi_env env, napi_callback_info info)
{
    if (native_resource_mgr) {
        return GetNapiUndefined(env);
    }

    // we don't bother cleaning up most things in this function, because they are intended to live as long as the process.
    // !!! FIXME: but for completeness, maybe we should, in SDL_JS_UIAbility_OnDestroy().
    SDL_JS_ENTRY(6);
    if (argc < 5 || argc > 6) {
        // if you hit this, we probably changed either this C code or the ArkTS code in EntryAbility.ets and you need to update one or both to get the back in sync.
        OH_LOG_Print(LOG_APP, LOG_FATAL, LOG_DOMAIN, "SDL/STARTUP", "ProvideArkTSObjects: expected 5 or 6 objects, but got %{public}d! Script is out of sync? Aborting!", (int) argc);
        exit(1);
    }

    bool take_over_ability = true;
    if (argc >= 6) {
        napi_valuetype argtype = napi_undefined;
        if (napi_typeof(env, argv[5], &argtype) == napi_ok && argtype == napi_boolean) {
            bool val = true;
            if (napi_get_value_bool(env, argv[5], &val) == napi_ok) {
                take_over_ability = val;
            }
        }
    }

    napi_value ability = argv[0];
    napi_value atmanager = argv[1];
    napi_value i18nsystem = argv[2];
    napi_value pointer = argv[3];
    napi_value ime_controller = argv[4];
    napi_create_reference(env, ability, 1, &ability_object_ref);
    napi_create_reference(env, atmanager, 1, &atmanager_ref);
    napi_create_reference(env, i18nsystem, 1, &i18nsystem_ref);
    napi_create_reference(env, pointer, 1, &pointer_ref);
    napi_create_reference(env, ime_controller, 1, &ime_controller_ref);

    if (take_over_ability) {
        TakeOverUIAbility(env, ability);
    }]=]
[=[// ArkTS calls this once near startup to pass us the Ability, so we can call back into Javascript as necessary.
static napi_value SDL_JS_ProvideArkTSObjects(napi_env env, napi_callback_info info)
{
    if (native_resource_mgr) {
        return GetNapiUndefined(env);
    }

    // we don't bother cleaning up most things in this function, because they are intended to live as long as the process.
    // !!! FIXME: but for completeness, maybe we should, in SDL_JS_UIAbility_OnDestroy().
    SDL_JS_ENTRY(6);
    if (argc < 5 || argc > 6) {
        // if you hit this, we probably changed either this C code or the ArkTS code in EntryAbility.ets and you need to update one or both to get the back in sync.
        OH_LOG_Print(LOG_APP, LOG_FATAL, LOG_DOMAIN, "SDL/STARTUP", "ProvideArkTSObjects: expected 5 or 6 objects, but got %{public}d! Script is out of sync? Aborting!", (int) argc);
        exit(1);
    }

    bool take_over_ability = true;
    if (argc >= 6) {
        napi_valuetype argtype = napi_undefined;
        if (napi_typeof(env, argv[5], &argtype) == napi_ok && argtype == napi_boolean) {
            bool val = true;
            if (napi_get_value_bool(env, argv[5], &val) == napi_ok) {
                take_over_ability = val;
            }
        }
    }

    sdl_take_over_ability = take_over_ability;

    napi_value ability = argv[0];
    napi_value atmanager = argv[1];
    napi_value i18nsystem = argv[2];
    napi_value pointer = argv[3];
    napi_value ime_controller = argv[4];
    napi_create_reference(env, ability, 1, &ability_object_ref);
    napi_create_reference(env, atmanager, 1, &atmanager_ref);
    napi_create_reference(env, i18nsystem, 1, &i18nsystem_ref);
    napi_create_reference(env, pointer, 1, &pointer_ref);
    napi_create_reference(env, ime_controller, 1, &ime_controller_ref);

    if (take_over_ability) {
        TakeOverUIAbility(env, ability);
    }]=])

# Fix 1 + Fix 2: Export all explicit NAPI functions & guard commonevent_subscriber once-init
sdl3_patch_exact_or_upgrade("${ohos_core_c}" "Fix 1+2: SDL_Init_Native_Interfaces NAPI exports & commonevent guard"
[=[    napi_property_descriptor desc[] = {
        { "provideArkTSObjects", NULL, SDL_JS_ProvideArkTSObjects, NULL, NULL, NULL, napi_default, NULL },
    };
    napi_define_properties(env, exports, SDL_arraysize(desc), desc);

    // Wire into our XComponent, so we can take control from C code. If any of this fails, I assume the app will either blow up or do nothing.
    napi_value xcompobj = GetNapiObjField(env, exports, OH_NATIVE_XCOMPONENT_OBJ);
    if (!xcompobj) {
        return exports;
    }

    OH_NativeXComponent *nativeXComponent = NULL;
    if (napi_unwrap(env, xcompobj, (void **) &nativeXComponent) != napi_ok) {
        return exports;
    }

    static OH_NativeXComponent_Callback xcomp_callbacks = {  // this MUST be static! It keeps a pointer to this, and doesn't make a copy, afaict!
        .OnSurfaceCreated = SDL_XComponent_OnSurfaceCreatedCallback,
        .OnSurfaceChanged = SDL_XComponent_OnSurfaceChangedCallback,
        .OnSurfaceDestroyed = SDL_XComponent_OnSurfaceDestroyedCallback,
        .DispatchTouchEvent = SDL_XComponent_DispatchTouchEventCallback
    };
    OH_NativeXComponent_RegisterCallback(nativeXComponent, &xcomp_callbacks);
    OH_NativeXComponent_RegisterOnFrameCallback(nativeXComponent, SDL_XComponent_OnFrameCallback);

    static OH_NativeXComponent_MouseEvent_Callback xcomp_mouse_callbacks = {
        .DispatchMouseEvent = SDL_XComponent_DispatchMouseEventCallback,
        .DispatchHoverEvent = SDL_XComponent_DispatchHoverEventCallback
    };
    OH_NativeXComponent_RegisterMouseEventCallback(nativeXComponent, &xcomp_mouse_callbacks);

    // only AXIS events supported here, at the moment, apparently, but most of the other things (mouse, touch, key) come through other supported callbacks.
    // "Axis" in this case only means mousewheel, afaict.
    OH_NativeXComponent_RegisterUIInputEventCallback(nativeXComponent, SDL_XComponent_DispatchUIInputEventCallback, ARKUI_UIINPUTEVENT_TYPE_AXIS);

    OH_NativeXComponent_RegisterKeyEventCallback(nativeXComponent, SDL_XComponent_DispatchKeyEventCallback);

    static const char * const common_events[] = { COMMON_EVENT_LOCALE_CHANGED };
    CommonEvent_SubscribeInfo *subinfo = OH_CommonEvent_CreateSubscribeInfo((const char **) common_events, SDL_arraysize(common_events));
    if (subinfo) {
        commonevent_subscriber = OH_CommonEvent_CreateSubscriber(subinfo, OpenHarmonyCommonEventReceiver);
        if (commonevent_subscriber) {
            OH_CommonEvent_Subscribe(commonevent_subscriber);
        }
        OH_CommonEvent_DestroySubscribeInfo(subinfo);
    }]=]
[=[    napi_property_descriptor desc[] = {
        { "provideArkTSObjects", NULL, SDL_JS_ProvideArkTSObjects, NULL, NULL, NULL, napi_default, NULL },
        { "setMainWindow", NULL, SDL_JS_SetMainWindow, NULL, NULL, NULL, napi_default, NULL },
        { "onForeground", NULL, SDL_JS_UIAbility_OnForeground, NULL, NULL, NULL, napi_default, NULL },
        { "onBackground", NULL, SDL_JS_UIAbility_OnBackground, NULL, NULL, NULL, napi_default, NULL },
        { "onWillForeground", NULL, SDL_JS_UIAbility_OnWillForeground, NULL, NULL, NULL, napi_default, NULL },
        { "onDidForeground", NULL, SDL_JS_UIAbility_OnDidForeground, NULL, NULL, NULL, napi_default, NULL },
        { "onWillBackground", NULL, SDL_JS_UIAbility_OnWillBackground, NULL, NULL, NULL, napi_default, NULL },
        { "onDidBackground", NULL, SDL_JS_UIAbility_OnDidBackground, NULL, NULL, NULL, napi_default, NULL },
        { "onDestroy", NULL, SDL_JS_UIAbility_OnDestroy, NULL, NULL, NULL, napi_default, NULL },
        { "onMemoryLevel", NULL, SDL_JS_UIAbility_OnMemoryLevel, NULL, NULL, NULL, napi_default, NULL },
        { "onConfigurationUpdate", NULL, SDL_JS_UIAbility_OnConfigurationUpdate, NULL, NULL, NULL, napi_default, NULL },
    };
    napi_define_properties(env, exports, SDL_arraysize(desc), desc);

    // Wire into our XComponent, so we can take control from C code. If any of this fails, I assume the app will either blow up or do nothing.
    napi_value xcompobj = GetNapiObjField(env, exports, OH_NATIVE_XCOMPONENT_OBJ);
    if (!xcompobj) {
        return exports;
    }

    OH_NativeXComponent *nativeXComponent = NULL;
    if (napi_unwrap(env, xcompobj, (void **) &nativeXComponent) != napi_ok || !nativeXComponent) {
        return exports;
    }

    static OH_NativeXComponent_Callback xcomp_callbacks = {  // this MUST be static! It keeps a pointer to this, and doesn't make a copy, afaict!
        .OnSurfaceCreated = SDL_XComponent_OnSurfaceCreatedCallback,
        .OnSurfaceChanged = SDL_XComponent_OnSurfaceChangedCallback,
        .OnSurfaceDestroyed = SDL_XComponent_OnSurfaceDestroyedCallback,
        .DispatchTouchEvent = SDL_XComponent_DispatchTouchEventCallback
    };
    OH_NativeXComponent_RegisterCallback(nativeXComponent, &xcomp_callbacks);
    OH_NativeXComponent_RegisterOnFrameCallback(nativeXComponent, SDL_XComponent_OnFrameCallback);

    static OH_NativeXComponent_MouseEvent_Callback xcomp_mouse_callbacks = {
        .DispatchMouseEvent = SDL_XComponent_DispatchMouseEventCallback,
        .DispatchHoverEvent = SDL_XComponent_DispatchHoverEventCallback
    };
    OH_NativeXComponent_RegisterMouseEventCallback(nativeXComponent, &xcomp_mouse_callbacks);

    // only AXIS events supported here, at the moment, apparently, but most of the other things (mouse, touch, key) come through other supported callbacks.
    // "Axis" in this case only means mousewheel, afaict.
    OH_NativeXComponent_RegisterUIInputEventCallback(nativeXComponent, SDL_XComponent_DispatchUIInputEventCallback, ARKUI_UIINPUTEVENT_TYPE_AXIS);

    OH_NativeXComponent_RegisterKeyEventCallback(nativeXComponent, SDL_XComponent_DispatchKeyEventCallback);

    if (!commonevent_subscriber) {
        static const char * const common_events[] = { COMMON_EVENT_LOCALE_CHANGED };
        CommonEvent_SubscribeInfo *subinfo = OH_CommonEvent_CreateSubscribeInfo((const char **) common_events, SDL_arraysize(common_events));
        if (subinfo) {
            commonevent_subscriber = OH_CommonEvent_CreateSubscriber(subinfo, OpenHarmonyCommonEventReceiver);
            if (commonevent_subscriber) {
                OH_CommonEvent_Subscribe(commonevent_subscriber);
            }
            OH_CommonEvent_DestroySubscribeInfo(subinfo);
        }
    }]=]
[=[    napi_property_descriptor desc[] = {
        { "provideArkTSObjects", NULL, SDL_JS_ProvideArkTSObjects, NULL, NULL, NULL, napi_default, NULL },
        { "setMainWindow", NULL, SDL_JS_SetMainWindow, NULL, NULL, NULL, napi_default, NULL },
        { "onForeground", NULL, SDL_JS_UIAbility_OnForeground, NULL, NULL, NULL, napi_default, NULL },
        { "onBackground", NULL, SDL_JS_UIAbility_OnBackground, NULL, NULL, NULL, napi_default, NULL },
        { "onWillForeground", NULL, SDL_JS_UIAbility_OnWillForeground, NULL, NULL, NULL, napi_default, NULL },
        { "onDidForeground", NULL, SDL_JS_UIAbility_OnDidForeground, NULL, NULL, NULL, napi_default, NULL },
        { "onWillBackground", NULL, SDL_JS_UIAbility_OnWillBackground, NULL, NULL, NULL, napi_default, NULL },
        { "onDidBackground", NULL, SDL_JS_UIAbility_OnDidBackground, NULL, NULL, NULL, napi_default, NULL },
        { "onDestroy", NULL, SDL_JS_UIAbility_OnDestroy, NULL, NULL, NULL, napi_default, NULL },
        { "onMemoryLevel", NULL, SDL_JS_UIAbility_OnMemoryLevel, NULL, NULL, NULL, napi_default, NULL },
        { "onConfigurationUpdate", NULL, SDL_JS_UIAbility_OnConfigurationUpdate, NULL, NULL, NULL, napi_default, NULL },
    };
    napi_define_properties(env, exports, SDL_arraysize(desc), desc);

    // Wire into our XComponent, so we can take control from C code. If any of this fails, I assume the app will either blow up or do nothing.
    napi_value xcompobj = GetNapiObjField(env, exports, OH_NATIVE_XCOMPONENT_OBJ);
    if (!xcompobj) {
        return exports;
    }

    OH_NativeXComponent *nativeXComponent = NULL;
    if (napi_unwrap(env, xcompobj, (void **) &nativeXComponent) != napi_ok || !nativeXComponent) {
        return exports;
    }

    static OH_NativeXComponent_Callback xcomp_callbacks = {  // this MUST be static! It keeps a pointer to this, and doesn't make a copy, afaict!
        .OnSurfaceCreated = SDL_XComponent_OnSurfaceCreatedCallback,
        .OnSurfaceChanged = SDL_XComponent_OnSurfaceChangedCallback,
        .OnSurfaceDestroyed = SDL_XComponent_OnSurfaceDestroyedCallback,
        .DispatchTouchEvent = SDL_XComponent_DispatchTouchEventCallback
    };
    OH_NativeXComponent_RegisterCallback(nativeXComponent, &xcomp_callbacks);
    if (sdl_take_over_ability) {
        OH_NativeXComponent_RegisterOnFrameCallback(nativeXComponent, SDL_XComponent_OnFrameCallback);
    }

    static OH_NativeXComponent_MouseEvent_Callback xcomp_mouse_callbacks = {
        .DispatchMouseEvent = SDL_XComponent_DispatchMouseEventCallback,
        .DispatchHoverEvent = SDL_XComponent_DispatchHoverEventCallback
    };
    OH_NativeXComponent_RegisterMouseEventCallback(nativeXComponent, &xcomp_mouse_callbacks);

    // only AXIS events supported here, at the moment, apparently, but most of the other things (mouse, touch, key) come through other supported callbacks.
    // "Axis" in this case only means mousewheel, afaict.
    OH_NativeXComponent_RegisterUIInputEventCallback(nativeXComponent, SDL_XComponent_DispatchUIInputEventCallback, ARKUI_UIINPUTEVENT_TYPE_AXIS);

    OH_NativeXComponent_RegisterKeyEventCallback(nativeXComponent, SDL_XComponent_DispatchKeyEventCallback);

    if (!commonevent_subscriber) {
        static const char * const common_events[] = { COMMON_EVENT_LOCALE_CHANGED };
        CommonEvent_SubscribeInfo *subinfo = OH_CommonEvent_CreateSubscribeInfo((const char **) common_events, SDL_arraysize(common_events));
        if (subinfo) {
            commonevent_subscriber = OH_CommonEvent_CreateSubscriber(subinfo, OpenHarmonyCommonEventReceiver);
            if (commonevent_subscriber) {
                OH_CommonEvent_Subscribe(commonevent_subscriber);
            }
            OH_CommonEvent_DestroySubscribeInfo(subinfo);
        }
    }]=])

# Fix 6: Never call SDL_SetSystemTheme() directly on the ArkTS UI thread; queue for engine PumpEvents
sdl3_patch_exact("${ohos_core_c}" "Fix 6: Defer SDL_SetSystemTheme from OnConfigurationUpdate to engine thread"
[=[static napi_value SDL_JS_UIAbility_OnConfigurationUpdate(napi_env env, napi_callback_info info)
{
    SDL_JS_ENTRY(1);
    system_theme = GetSDLSystemThemeFromAbilityConfig(env, argv[0]);
    SDL_SetSystemTheme(system_theme);
    return GetNapiUndefined(env);
}]=]
[=[static napi_value SDL_JS_UIAbility_OnConfigurationUpdate(napi_env env, napi_callback_info info)
{
    SDL_JS_ENTRY(1);
    system_theme = GetSDLSystemThemeFromAbilityConfig(env, argv[0]);
    SDL_OpenHarmonyQueueSystemTheme(system_theme);
    return GetNapiUndefined(env);
}]=])

# ---------------------------------------------------------------------------
# 1b. src/SDL.c & src/thread/pthread/SDL_systhread.c & CMakeLists.txt (Fix 6)
# ---------------------------------------------------------------------------
set(sdl_core_c "${SOURCE_DIR}/src/SDL.c")
sdl3_patch_exact("${sdl_core_c}" "Fix 6: Reset SDL_MainThreadID in SDL_QuitMainThread for multi-session relaunch"
[=[static void SDL_QuitMainThread(void)
{
    SDL_DestroyEventLock();
    SDL_QuitFilesystem();
    SDL_QuitTicks();
    SDL_QuitEnvironment();
    SDL_QuitTLSData();
}]=]
[=[static void SDL_QuitMainThread(void)
{
    SDL_DestroyEventLock();
    SDL_QuitFilesystem();
    SDL_QuitTicks();
    SDL_QuitEnvironment();
    SDL_QuitTLSData();
    SDL_MainThreadID = 0;
}]=])

sdl3_patch_exact("${sdl_core_c}" "Fix 6: Auto-ready SDL_MainIsReady on OpenHarmony when takeOverAbility is false"
[=[    if (!SDL_MainIsReady) {
        return SDL_SetError("Application didn't initialize properly, did you include SDL_main.h in the file containing your main() function?");
    }]=]
[=[    if (!SDL_MainIsReady) {
#ifdef SDL_PLATFORM_OPENHARMONY
        if (!SDL_OpenHarmonyTakesOverAbility()) {
            SDL_SetMainReady();
        }
#endif
        if (!SDL_MainIsReady) {
            return SDL_SetError("Application didn't initialize properly, did you include SDL_main.h in the file containing your main() function?");
        }
    }]=])

set(sdl_systhread_c "${SOURCE_DIR}/src/thread/pthread/SDL_systhread.c")
sdl3_patch_exact("${sdl_systhread_c}" "Fix 6: Enforce 1 MiB minimum pthread stack size on OpenHarmony (musl default is 128 KiB)"
[=[    // Set caller-requested stack size. Otherwise: use the system default.
    if (thread->stacksize) {
        pthread_attr_setstacksize(&type, thread->stacksize);
    }]=]
[=[    // Set caller-requested stack size. Otherwise: use the system default.
    size_t stacksize = thread->stacksize;
#ifdef SDL_PLATFORM_OPENHARMONY
    // HarmonyOS/OpenHarmony musl libc defaults to a 128 KiB pthread stack,
    // which overflows in OHAudio/libopus/libvorbis and async asset workers.
    const size_t min_ohos_stacksize = 1024 * 1024;
    if (stacksize < min_ohos_stacksize) {
        stacksize = min_ohos_stacksize;
    }
#endif
    if (stacksize) {
        pthread_attr_setstacksize(&type, stacksize);
    }]=])

set(sdl_root_cmake "${SOURCE_DIR}/CMakeLists.txt")
sdl3_patch_exact("${sdl_root_cmake}" "Fix 6: Link native_window for OH_NativeWindow refcounting"
[=[    sdl_link_dependency(openharmonyvideo LIBS native_display_manager pasteboard udmf)]=]
[=[    sdl_link_dependency(openharmonyvideo LIBS native_display_manager native_window pasteboard udmf)]=])

# ---------------------------------------------------------------------------
# 2. include/SDL3/SDL_system.h & src/dynapi/SDL_dynapi.sym (Fix 2 public export)
# ---------------------------------------------------------------------------
set(sdl_system_h "${SOURCE_DIR}/include/SDL3/SDL_system.h")
sdl3_patch_exact_or_upgrade3("${sdl_system_h}" "Fix 2+8+9+10: Declare OpenHarmony surface/lifecycle/pointer/video-active/audio-fg helpers in SDL_system.h"
[=[extern SDL_DECLSPEC bool SDLCALL SDL_RequestOpenHarmonyPermission(const char *permission, SDL_RequestOpenHarmonyPermissionCallback cb, void *userdata);

#endif /* SDL_PLATFORM_OPENHARMONY */]=]
[=[extern SDL_DECLSPEC bool SDLCALL SDL_RequestOpenHarmonyPermission(const char *permission, SDL_RequestOpenHarmonyPermissionCallback cb, void *userdata);
extern SDL_DECLSPEC void SDLCALL SDL_OpenHarmonySetSurfaceCallbacks(void (*on_created)(void), void (*on_destroyed)(void));

#endif /* SDL_PLATFORM_OPENHARMONY */]=]
[=[extern SDL_DECLSPEC bool SDLCALL SDL_RequestOpenHarmonyPermission(const char *permission, SDL_RequestOpenHarmonyPermissionCallback cb, void *userdata);
extern SDL_DECLSPEC void SDLCALL SDL_OpenHarmonySetSurfaceCallbacks(void (*on_created)(void), void (*on_destroyed)(void));
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsInBackground(void);
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyHasValidSurface(void);
extern SDL_DECLSPEC void SDLCALL SDL_OpenHarmonyGetLastPointerPosition(int *x, int *y);

#endif /* SDL_PLATFORM_OPENHARMONY */]=]
[=[extern SDL_DECLSPEC bool SDLCALL SDL_RequestOpenHarmonyPermission(const char *permission, SDL_RequestOpenHarmonyPermissionCallback cb, void *userdata);
extern SDL_DECLSPEC void SDLCALL SDL_OpenHarmonySetSurfaceCallbacks(void (*on_created)(void), void (*on_destroyed)(void));
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsInBackground(void);
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyHasValidSurface(void);
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsVideoActive(void);
extern SDL_DECLSPEC void SDLCALL SDL_OpenHarmonyGetLastPointerPosition(int *x, int *y);

#endif /* SDL_PLATFORM_OPENHARMONY */]=]
[=[extern SDL_DECLSPEC bool SDLCALL SDL_RequestOpenHarmonyPermission(const char *permission, SDL_RequestOpenHarmonyPermissionCallback cb, void *userdata);
extern SDL_DECLSPEC void SDLCALL SDL_OpenHarmonySetSurfaceCallbacks(void (*on_created)(void), void (*on_destroyed)(void));
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsInBackground(void);
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyHasValidSurface(void);
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsVideoActive(void);
extern SDL_DECLSPEC void SDLCALL SDL_OpenHarmonyGetLastPointerPosition(int *x, int *y);
extern SDL_DECLSPEC void SDLCALL SDL_OpenHarmonyNotifyAudioForeground(void);

#endif /* SDL_PLATFORM_OPENHARMONY */]=])

set(sdl_dynapi_sym "${SOURCE_DIR}/src/dynapi/SDL_dynapi.sym")
sdl3_patch_exact_or_upgrade3("${sdl_dynapi_sym}" "Fix 2+8+9+10: Export OpenHarmony surface/lifecycle/pointer/video-active/audio-fg helpers in SDL_dynapi.sym"
[=[    # extra symbols go here (don't modify this line)]=]
[=[    SDL_OpenHarmonySetSurfaceCallbacks;
    # extra symbols go here (don't modify this line)]=]
[=[    SDL_OpenHarmonySetSurfaceCallbacks;
    SDL_OpenHarmonyIsInBackground;
    SDL_OpenHarmonyHasValidSurface;
    SDL_OpenHarmonyGetLastPointerPosition;
    # extra symbols go here (don't modify this line)]=]
[=[    SDL_OpenHarmonySetSurfaceCallbacks;
    SDL_OpenHarmonyIsInBackground;
    SDL_OpenHarmonyHasValidSurface;
    SDL_OpenHarmonyIsVideoActive;
    SDL_OpenHarmonyGetLastPointerPosition;
    # extra symbols go here (don't modify this line)]=]
[=[    SDL_OpenHarmonySetSurfaceCallbacks;
    SDL_OpenHarmonyIsInBackground;
    SDL_OpenHarmonyHasValidSurface;
    SDL_OpenHarmonyIsVideoActive;
    SDL_OpenHarmonyGetLastPointerPosition;
    SDL_OpenHarmonyNotifyAudioForeground;
    # extra symbols go here (don't modify this line)]=])

# ---------------------------------------------------------------------------
# 3. src/video/openharmony/SDL_openharmonyvideo.h & .c (Fix 4 + Fix 5)
# ---------------------------------------------------------------------------
set(ohos_video_h "${SOURCE_DIR}/src/video/openharmony/SDL_openharmonyvideo.h")
sdl3_patch_exact_or_upgrade4("${ohos_video_h}" "Fix 5+6+8+9+10: Declare OpenHarmony activity mutex, surface state, deferred resize/theme, video-active & audio-fg helpers"
[=[// Get the app's current native window.
extern void SDL_OpenHarmonyGetNativeWindowPointers(void **xcomponent, void **window);]=]
[=[// Get the app's current native window.
extern void SDL_OpenHarmonyGetNativeWindowPointers(void **xcomponent, void **window);
extern void SDL_OpenHarmonyGetNativeWindowPointersLocked(void **xcomponent, void **window);
extern void SDL_OpenHarmonyLockActivityMutex(void);
extern void SDL_OpenHarmonyUnlockActivityMutex(void);
extern void SDL_OpenHarmonySetBackgroundState(bool in_background);
extern bool SDL_OpenHarmonyIsInBackground(void);
extern bool SDL_OpenHarmonyHasValidSurface(void);
extern bool SDL_OpenHarmonyConsumeSurfaceChanged(void);]=]
[=[// Get the app's current native window.
extern void SDL_OpenHarmonyGetNativeWindowPointers(void **xcomponent, void **window);
extern void SDL_OpenHarmonyGetNativeWindowPointersLocked(void **xcomponent, void **window);
extern void SDL_OpenHarmonyLockActivityMutex(void);
extern void SDL_OpenHarmonyUnlockActivityMutex(void);
extern void SDL_OpenHarmonySetBackgroundState(bool in_background);
extern bool SDL_OpenHarmonyIsInBackground(void);
extern bool SDL_OpenHarmonyHasValidSurface(void);
extern bool SDL_OpenHarmonyConsumeSurfaceChanged(void);
extern bool SDL_OpenHarmonyVideoSurfaceDestroyedMatched(void *component, void *window);]=]
[=[// Get the app's current native window.
extern void SDL_OpenHarmonyGetNativeWindowPointers(void **xcomponent, void **window);
extern void SDL_OpenHarmonyGetNativeWindowPointersLocked(void **xcomponent, void **window);
extern void SDL_OpenHarmonyLockActivityMutex(void);
extern void SDL_OpenHarmonyUnlockActivityMutex(void);
extern void SDL_OpenHarmonySetBackgroundState(bool in_background);
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsInBackground(void);
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyHasValidSurface(void);
extern bool SDL_OpenHarmonyConsumeSurfaceChanged(void);
extern bool SDL_OpenHarmonyVideoSurfaceDestroyedMatched(void *component, void *window);
extern void SDL_OpenHarmonyQueueSystemTheme(SDL_SystemTheme theme);
extern bool SDL_OpenHarmonyConsumePendingResizeLocked(int *w, int *h);
extern bool SDL_OpenHarmonyConsumePendingThemeLocked(SDL_SystemTheme *theme);
extern void SDL_OpenHarmonySetLastPointerPosition(int x, int y);
extern SDL_DECLSPEC void SDLCALL SDL_OpenHarmonyGetLastPointerPosition(int *x, int *y);]=]
[=[// Get the app's current native window.
extern void SDL_OpenHarmonyGetNativeWindowPointers(void **xcomponent, void **window);
extern void SDL_OpenHarmonyGetNativeWindowPointersLocked(void **xcomponent, void **window);
extern void SDL_OpenHarmonyLockActivityMutex(void);
extern void SDL_OpenHarmonyUnlockActivityMutex(void);
extern void SDL_OpenHarmonySetBackgroundState(bool in_background);
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsInBackground(void);
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyHasValidSurface(void);
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsVideoActive(void);
extern bool SDL_OpenHarmonyConsumeSurfaceChanged(void);
extern bool SDL_OpenHarmonyVideoSurfaceDestroyedMatched(void *component, void *window);
extern void SDL_OpenHarmonyQueueSystemTheme(SDL_SystemTheme theme);
extern bool SDL_OpenHarmonyConsumePendingResizeLocked(int *w, int *h);
extern bool SDL_OpenHarmonyConsumePendingThemeLocked(SDL_SystemTheme *theme);
extern void SDL_OpenHarmonySetLastPointerPosition(int x, int y);
extern SDL_DECLSPEC void SDLCALL SDL_OpenHarmonyGetLastPointerPosition(int *x, int *y);]=]
[=[// Get the app's current native window.
extern void SDL_OpenHarmonyGetNativeWindowPointers(void **xcomponent, void **window);
extern void SDL_OpenHarmonyGetNativeWindowPointersLocked(void **xcomponent, void **window);
extern void SDL_OpenHarmonyLockActivityMutex(void);
extern void SDL_OpenHarmonyUnlockActivityMutex(void);
extern void SDL_OpenHarmonySetBackgroundState(bool in_background);
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsInBackground(void);
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyHasValidSurface(void);
extern SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsVideoActive(void);
extern bool SDL_OpenHarmonyConsumeSurfaceChanged(void);
extern bool SDL_OpenHarmonyVideoSurfaceDestroyedMatched(void *component, void *window);
extern void SDL_OpenHarmonyQueueSystemTheme(SDL_SystemTheme theme);
extern bool SDL_OpenHarmonyConsumePendingResizeLocked(int *w, int *h);
extern bool SDL_OpenHarmonyConsumePendingThemeLocked(SDL_SystemTheme *theme);
extern void SDL_OpenHarmonySetLastPointerPosition(int x, int y);
extern SDL_DECLSPEC void SDLCALL SDL_OpenHarmonyGetLastPointerPosition(int *x, int *y);
extern SDL_DECLSPEC void SDLCALL SDL_OpenHarmonyNotifyAudioForeground(void);]=])

set(ohos_video_c "${SOURCE_DIR}/src/video/openharmony/SDL_openharmonyvideo.c")
sdl3_patch_exact_or_upgrade2("${ohos_video_c}" "Fix 5+6+10: Include pthread.h, external_window.h & SDL_ohaudio.h in SDL_openharmonyvideo.c"
[=[#include <window_manager/oh_display_manager.h>]=]
[=[#include <pthread.h>
#include <window_manager/oh_display_manager.h>]=]
[=[#include <pthread.h>
#include <native_window/external_window.h>
#include <window_manager/oh_display_manager.h>]=]
[=[#include <pthread.h>
#include <native_window/external_window.h>
#include <window_manager/oh_display_manager.h>
#include "../../audio/ohaudio/SDL_ohaudio.h"]=])

file(READ "${ohos_video_c}" _ohos_video_c_pre)
string(FIND "${_ohos_video_c_pre}" "SDL_OpenHarmonyNotifyAudioForeground" _ohos_video_has_fix10)
if(_ohos_video_has_fix10 EQUAL -1)
sdl3_patch_exact_or_upgrade4("${ohos_video_c}" "Fix 4+5+6+7+8: Atomic/mutex-guarded surface/background state, pointer tracking, OHNativeWindow refcount & deferred resize on surface create"
[=[static OH_NativeXComponent *native_xcomponent = NULL;
static void *native_window = NULL;

void SDL_OpenHarmonyGetNativeWindowPointers(void **xcomponent, void **window)
{
    *xcomponent = (void *) native_xcomponent;
    *window = (void *) native_window;
}

void SDL_OpenHarmonyVideoSurfaceDestroyed(void *component, void *window)
{
    SDL_assert(native_xcomponent == ((OH_NativeXComponent *) component));  // right now we assume one surface, one window.
    native_xcomponent = NULL;
    native_window = NULL;
}

void SDL_OpenHarmonyVideoSurfaceChanged(void *component, void *window)
{
    SDL_assert(native_xcomponent == ((OH_NativeXComponent *) component));  // right now we assume one surface, one window.
    uint64_t w, h;
    OH_NativeXComponent_GetXComponentSize(native_xcomponent, native_window, &w, &h);
    SDL_SendWindowEvent(OPENHARMONY_Window, SDL_EVENT_WINDOW_RESIZED, (int) w, (int) h);
}

void SDL_OpenHarmonyVideoSurfaceCreated(void *component, void *window)
{
    SDL_assert(native_xcomponent == NULL);  // right now we assume one surface, one window.
    native_xcomponent = (OH_NativeXComponent *) component;
    native_window = window;
}]=]
[=[static pthread_mutex_t ohos_activity_mutex = PTHREAD_MUTEX_INITIALIZER;
static OH_NativeXComponent *native_xcomponent = NULL;
static void *native_window = NULL;
static bool ohos_in_background = false;
static bool ohos_surface_valid = false;
static bool ohos_surface_changed = false;

void SDL_OpenHarmonyLockActivityMutex(void)
{
    pthread_mutex_lock(&ohos_activity_mutex);
}

void SDL_OpenHarmonyUnlockActivityMutex(void)
{
    pthread_mutex_unlock(&ohos_activity_mutex);
}

void SDL_OpenHarmonySetBackgroundState(bool in_background)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    ohos_in_background = in_background;
    pthread_mutex_unlock(&ohos_activity_mutex);
}

bool SDL_OpenHarmonyIsInBackground(void)
{
    return ohos_in_background;
}

bool SDL_OpenHarmonyHasValidSurface(void)
{
    return ohos_surface_valid && native_xcomponent != NULL && native_window != NULL;
}

bool SDL_OpenHarmonyConsumeSurfaceChanged(void)
{
    const bool changed = ohos_surface_changed;
    ohos_surface_changed = false;
    return changed;
}

void SDL_OpenHarmonyGetNativeWindowPointersLocked(void **xcomponent, void **window)
{
    *xcomponent = (void *) native_xcomponent;
    *window = (void *) native_window;
}

void SDL_OpenHarmonyGetNativeWindowPointers(void **xcomponent, void **window)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    *xcomponent = (void *) native_xcomponent;
    *window = (void *) native_window;
    pthread_mutex_unlock(&ohos_activity_mutex);
}

void SDL_OpenHarmonyVideoSurfaceDestroyed(void *component, void *window)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    if (native_xcomponent == ((OH_NativeXComponent *) component) || native_window == window) {
        native_xcomponent = NULL;
        native_window = NULL;
        ohos_surface_valid = false;
        if (OPENHARMONY_Window && OPENHARMONY_Window->internal) {
            SDL_WindowData *data = OPENHARMONY_Window->internal;
            data->native_xcomponent = NULL;
            data->native_window = NULL;
            ohos_surface_changed = true;
        }
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
}

void SDL_OpenHarmonyVideoSurfaceChanged(void *component, void *window)
{
    if (!OPENHARMONY_Window) {
        return;
    }
    pthread_mutex_lock(&ohos_activity_mutex);
    if (!OPENHARMONY_Window || !native_xcomponent || !native_window ||
        native_xcomponent != ((OH_NativeXComponent *) component)) {
        pthread_mutex_unlock(&ohos_activity_mutex);
        return;
    }
    uint64_t w = 0, h = 0;
    OH_NativeXComponent_GetXComponentSize(native_xcomponent, native_window, &w, &h);
    if (w > 0 && h > 0) {
        SDL_SendWindowEvent(OPENHARMONY_Window, SDL_EVENT_WINDOW_RESIZED, (int) w, (int) h);
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
}

void SDL_OpenHarmonyVideoSurfaceCreated(void *component, void *window)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    native_xcomponent = (OH_NativeXComponent *) component;
    native_window = window;
    ohos_surface_valid = (native_xcomponent != NULL && native_window != NULL);
    if (OPENHARMONY_Window && OPENHARMONY_Window->internal) {
        SDL_WindowData *data = OPENHARMONY_Window->internal;
        if (data->native_window != window) {
            ohos_surface_changed = true;
        }
        data->native_xcomponent = native_xcomponent;
        data->native_window = native_window;
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
}]=]
[=[static pthread_mutex_t ohos_activity_mutex = PTHREAD_MUTEX_INITIALIZER;
static OH_NativeXComponent *native_xcomponent = NULL;
static void *native_window = NULL;
static bool ohos_in_background = false;
static bool ohos_surface_valid = false;
static bool ohos_surface_changed = false;

void SDL_OpenHarmonyLockActivityMutex(void)
{
    pthread_mutex_lock(&ohos_activity_mutex);
}

void SDL_OpenHarmonyUnlockActivityMutex(void)
{
    pthread_mutex_unlock(&ohos_activity_mutex);
}

void SDL_OpenHarmonySetBackgroundState(bool in_background)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    ohos_in_background = in_background;
    pthread_mutex_unlock(&ohos_activity_mutex);
}

bool SDL_OpenHarmonyIsInBackground(void)
{
    return ohos_in_background;
}

bool SDL_OpenHarmonyHasValidSurface(void)
{
    return ohos_surface_valid && native_xcomponent != NULL && native_window != NULL;
}

bool SDL_OpenHarmonyConsumeSurfaceChanged(void)
{
    const bool changed = ohos_surface_changed;
    ohos_surface_changed = false;
    return changed;
}

void SDL_OpenHarmonyGetNativeWindowPointersLocked(void **xcomponent, void **window)
{
    *xcomponent = (void *) native_xcomponent;
    *window = (void *) native_window;
}

void SDL_OpenHarmonyGetNativeWindowPointers(void **xcomponent, void **window)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    *xcomponent = (void *) native_xcomponent;
    *window = (void *) native_window;
    pthread_mutex_unlock(&ohos_activity_mutex);
}

bool SDL_OpenHarmonyVideoSurfaceDestroyedMatched(void *component, void *window)
{
    bool matched = false;
    pthread_mutex_lock(&ohos_activity_mutex);
    if ((component != NULL && native_xcomponent == ((OH_NativeXComponent *) component)) ||
        (window != NULL && native_window == window)) {
        matched = true;
        native_xcomponent = NULL;
        native_window = NULL;
        ohos_surface_valid = false;
        if (OPENHARMONY_Window && OPENHARMONY_Window->internal) {
            SDL_WindowData *data = OPENHARMONY_Window->internal;
            data->native_xcomponent = NULL;
            data->native_window = NULL;
            ohos_surface_changed = true;
        }
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
    return matched;
}

void SDL_OpenHarmonyVideoSurfaceDestroyed(void *component, void *window)
{
    (void) SDL_OpenHarmonyVideoSurfaceDestroyedMatched(component, window);
}

void SDL_OpenHarmonyVideoSurfaceChanged(void *component, void *window)
{
    if (!OPENHARMONY_Window) {
        return;
    }
    pthread_mutex_lock(&ohos_activity_mutex);
    if (!OPENHARMONY_Window || !native_xcomponent || !native_window ||
        native_xcomponent != ((OH_NativeXComponent *) component)) {
        pthread_mutex_unlock(&ohos_activity_mutex);
        return;
    }
    uint64_t w = 0, h = 0;
    OH_NativeXComponent_GetXComponentSize(native_xcomponent, native_window, &w, &h);
    if (w > 0 && h > 0) {
        SDL_SendWindowEvent(OPENHARMONY_Window, SDL_EVENT_WINDOW_RESIZED, (int) w, (int) h);
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
}

void SDL_OpenHarmonyVideoSurfaceCreated(void *component, void *window)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    native_xcomponent = (OH_NativeXComponent *) component;
    native_window = window;
    ohos_surface_valid = (native_xcomponent != NULL && native_window != NULL);
    if (OPENHARMONY_Window && OPENHARMONY_Window->internal) {
        SDL_WindowData *data = OPENHARMONY_Window->internal;
        if (data->native_window != window) {
            ohos_surface_changed = true;
        }
        data->native_xcomponent = native_xcomponent;
        data->native_window = native_window;
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
}]=]
[=[static pthread_mutex_t ohos_activity_mutex = PTHREAD_MUTEX_INITIALIZER;
static OH_NativeXComponent *native_xcomponent = NULL;
static void *native_window = NULL;
static bool ohos_in_background = false;
static bool ohos_surface_valid = false;
static bool ohos_surface_changed = false;
static bool ohos_pending_resize = false;
static int ohos_pending_w = 0;
static int ohos_pending_h = 0;
static bool ohos_pending_theme_valid = false;
static SDL_SystemTheme ohos_pending_theme = SDL_SYSTEM_THEME_UNKNOWN;

void SDL_OpenHarmonyLockActivityMutex(void)
{
    pthread_mutex_lock(&ohos_activity_mutex);
}

void SDL_OpenHarmonyUnlockActivityMutex(void)
{
    pthread_mutex_unlock(&ohos_activity_mutex);
}

void SDL_OpenHarmonySetBackgroundState(bool in_background)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    ohos_in_background = in_background;
    pthread_mutex_unlock(&ohos_activity_mutex);
}

bool SDL_OpenHarmonyIsInBackground(void)
{
    return ohos_in_background;
}

bool SDL_OpenHarmonyHasValidSurface(void)
{
    return ohos_surface_valid && native_xcomponent != NULL && native_window != NULL;
}

bool SDL_OpenHarmonyConsumeSurfaceChanged(void)
{
    const bool changed = ohos_surface_changed;
    ohos_surface_changed = false;
    return changed;
}

void SDL_OpenHarmonyQueueSystemTheme(SDL_SystemTheme theme)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    ohos_pending_theme = theme;
    ohos_pending_theme_valid = true;
    pthread_mutex_unlock(&ohos_activity_mutex);
}

bool SDL_OpenHarmonyConsumePendingResizeLocked(int *w, int *h)
{
    if (!ohos_pending_resize) {
        return false;
    }
    ohos_pending_resize = false;
    if (w) {
        *w = ohos_pending_w;
    }
    if (h) {
        *h = ohos_pending_h;
    }
    return true;
}

bool SDL_OpenHarmonyConsumePendingThemeLocked(SDL_SystemTheme *theme)
{
    if (!ohos_pending_theme_valid) {
        return false;
    }
    ohos_pending_theme_valid = false;
    if (theme) {
        *theme = ohos_pending_theme;
    }
    return true;
}

void SDL_OpenHarmonyGetNativeWindowPointersLocked(void **xcomponent, void **window)
{
    *xcomponent = (void *) native_xcomponent;
    *window = (void *) native_window;
}

void SDL_OpenHarmonyGetNativeWindowPointers(void **xcomponent, void **window)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    *xcomponent = (void *) native_xcomponent;
    *window = (void *) native_window;
    pthread_mutex_unlock(&ohos_activity_mutex);
}

bool SDL_OpenHarmonyVideoSurfaceDestroyedMatched(void *component, void *window)
{
    bool matched = false;
    void *old_window = NULL;
    pthread_mutex_lock(&ohos_activity_mutex);
    if ((component != NULL && native_xcomponent == ((OH_NativeXComponent *) component)) ||
        (window != NULL && native_window == window)) {
        matched = true;
        old_window = native_window;
        native_xcomponent = NULL;
        native_window = NULL;
        ohos_surface_valid = false;
        ohos_pending_resize = false;
        if (OPENHARMONY_Window && OPENHARMONY_Window->internal) {
            ohos_surface_changed = true;
        }
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
    if (old_window) {
        OH_NativeWindow_NativeObjectUnreference(old_window);
    }
    return matched;
}

void SDL_OpenHarmonyVideoSurfaceDestroyed(void *component, void *window)
{
    (void) SDL_OpenHarmonyVideoSurfaceDestroyedMatched(component, window);
}

void SDL_OpenHarmonyVideoSurfaceChanged(void *component, void *window)
{
    (void) window;
    pthread_mutex_lock(&ohos_activity_mutex);
    if (!native_xcomponent || !native_window ||
        native_xcomponent != ((OH_NativeXComponent *) component)) {
        pthread_mutex_unlock(&ohos_activity_mutex);
        return;
    }
    uint64_t w = 0, h = 0;
    if (OH_NativeXComponent_GetXComponentSize(native_xcomponent, native_window, &w, &h) == OH_NATIVEXCOMPONENT_RESULT_SUCCESS &&
        w > 0 && h > 0) {
        ohos_pending_w = (int) w;
        ohos_pending_h = (int) h;
        ohos_pending_resize = true;
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
}

void SDL_OpenHarmonyVideoSurfaceCreated(void *component, void *window)
{
    void *old_window = NULL;
    pthread_mutex_lock(&ohos_activity_mutex);
    if (native_window != window) {
        old_window = native_window;
        if (window) {
            OH_NativeWindow_NativeObjectReference(window);
        }
        native_window = window;
    }
    native_xcomponent = (OH_NativeXComponent *) component;
    ohos_surface_valid = (native_xcomponent != NULL && native_window != NULL);
    if (OPENHARMONY_Window && OPENHARMONY_Window->internal) {
        SDL_WindowData *data = OPENHARMONY_Window->internal;
        if (data->native_window != window) {
            ohos_surface_changed = true;
        }
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
    if (old_window) {
        OH_NativeWindow_NativeObjectUnreference(old_window);
    }
}]=]
[=[static pthread_mutex_t ohos_activity_mutex = PTHREAD_MUTEX_INITIALIZER;
static OH_NativeXComponent *native_xcomponent = NULL;
static void *native_window = NULL;
static bool ohos_in_background = false;
static bool ohos_surface_valid = false;
static bool ohos_surface_changed = false;
static bool ohos_pending_resize = false;
static int ohos_pending_w = 0;
static int ohos_pending_h = 0;
static bool ohos_pending_theme_valid = false;
static SDL_SystemTheme ohos_pending_theme = SDL_SYSTEM_THEME_UNKNOWN;

void SDL_OpenHarmonyLockActivityMutex(void)
{
    pthread_mutex_lock(&ohos_activity_mutex);
}

void SDL_OpenHarmonyUnlockActivityMutex(void)
{
    pthread_mutex_unlock(&ohos_activity_mutex);
}

void SDL_OpenHarmonySetBackgroundState(bool in_background)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    ohos_in_background = in_background;
    pthread_mutex_unlock(&ohos_activity_mutex);
}

bool SDL_OpenHarmonyIsInBackground(void)
{
    return ohos_in_background;
}

bool SDL_OpenHarmonyHasValidSurface(void)
{
    return ohos_surface_valid && native_xcomponent != NULL && native_window != NULL;
}

bool SDL_OpenHarmonyConsumeSurfaceChanged(void)
{
    const bool changed = ohos_surface_changed;
    ohos_surface_changed = false;
    return changed;
}

void SDL_OpenHarmonyQueueSystemTheme(SDL_SystemTheme theme)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    ohos_pending_theme = theme;
    ohos_pending_theme_valid = true;
    pthread_mutex_unlock(&ohos_activity_mutex);
}

bool SDL_OpenHarmonyConsumePendingResizeLocked(int *w, int *h)
{
    if (!ohos_pending_resize) {
        return false;
    }
    ohos_pending_resize = false;
    if (w) {
        *w = ohos_pending_w;
    }
    if (h) {
        *h = ohos_pending_h;
    }
    return true;
}

bool SDL_OpenHarmonyConsumePendingThemeLocked(SDL_SystemTheme *theme)
{
    if (!ohos_pending_theme_valid) {
        return false;
    }
    ohos_pending_theme_valid = false;
    if (theme) {
        *theme = ohos_pending_theme;
    }
    return true;
}

void SDL_OpenHarmonyGetNativeWindowPointersLocked(void **xcomponent, void **window)
{
    *xcomponent = (void *) native_xcomponent;
    *window = (void *) native_window;
}

void SDL_OpenHarmonyGetNativeWindowPointers(void **xcomponent, void **window)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    *xcomponent = (void *) native_xcomponent;
    *window = (void *) native_window;
    pthread_mutex_unlock(&ohos_activity_mutex);
}

bool SDL_OpenHarmonyVideoSurfaceDestroyedMatched(void *component, void *window)
{
    bool matched = false;
    void *old_window = NULL;
    pthread_mutex_lock(&ohos_activity_mutex);
    if ((component != NULL && native_xcomponent == ((OH_NativeXComponent *) component)) ||
        (window != NULL && native_window == window)) {
        matched = true;
        old_window = native_window;
        native_xcomponent = NULL;
        native_window = NULL;
        ohos_surface_valid = false;
        ohos_pending_resize = false;
        if (OPENHARMONY_Window && OPENHARMONY_Window->internal) {
            ohos_surface_changed = true;
        }
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
    if (old_window) {
        OH_NativeWindow_NativeObjectUnreference(old_window);
    }
    return matched;
}

void SDL_OpenHarmonyVideoSurfaceDestroyed(void *component, void *window)
{
    (void) SDL_OpenHarmonyVideoSurfaceDestroyedMatched(component, window);
}

void SDL_OpenHarmonyVideoSurfaceChanged(void *component, void *window)
{
    void *old_window = NULL;
    pthread_mutex_lock(&ohos_activity_mutex);
    if (!native_xcomponent || native_xcomponent != ((OH_NativeXComponent *) component)) {
        pthread_mutex_unlock(&ohos_activity_mutex);
        return;
    }
    if (window && window != native_window) {
        old_window = native_window;
        OH_NativeWindow_NativeObjectReference(window);
        native_window = window;
        ohos_surface_valid = true;
        if (OPENHARMONY_Window && OPENHARMONY_Window->internal) {
            ohos_surface_changed = true;
        }
    }
    if (!native_window) {
        pthread_mutex_unlock(&ohos_activity_mutex);
        if (old_window) {
            OH_NativeWindow_NativeObjectUnreference(old_window);
        }
        return;
    }
    uint64_t w = 0, h = 0;
    if (OH_NativeXComponent_GetXComponentSize(native_xcomponent, native_window, &w, &h) == OH_NATIVEXCOMPONENT_RESULT_SUCCESS &&
        w > 0 && h > 0) {
        ohos_pending_w = (int) w;
        ohos_pending_h = (int) h;
        ohos_pending_resize = true;
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
    if (old_window) {
        OH_NativeWindow_NativeObjectUnreference(old_window);
    }
}

void SDL_OpenHarmonyVideoSurfaceCreated(void *component, void *window)
{
    void *old_window = NULL;
    pthread_mutex_lock(&ohos_activity_mutex);
    if (native_window != window) {
        old_window = native_window;
        if (window) {
            OH_NativeWindow_NativeObjectReference(window);
        }
        native_window = window;
    }
    native_xcomponent = (OH_NativeXComponent *) component;
    ohos_surface_valid = (native_xcomponent != NULL && native_window != NULL);
    if (OPENHARMONY_Window && OPENHARMONY_Window->internal) {
        SDL_WindowData *data = OPENHARMONY_Window->internal;
        if (data->native_window != window) {
            ohos_surface_changed = true;
        }
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
    if (old_window) {
        OH_NativeWindow_NativeObjectUnreference(old_window);
    }
}]=]
[=[static pthread_mutex_t ohos_activity_mutex = PTHREAD_MUTEX_INITIALIZER;
static OH_NativeXComponent *native_xcomponent = NULL;
static void *native_window = NULL;
static bool ohos_in_background = false;
static bool ohos_surface_valid = false;
static bool ohos_surface_changed = false;
static bool ohos_pending_resize = false;
static int ohos_pending_w = 0;
static int ohos_pending_h = 0;
static bool ohos_pending_theme_valid = false;
static SDL_SystemTheme ohos_pending_theme = SDL_SYSTEM_THEME_UNKNOWN;
static int ohos_last_pointer_x = 0;
static int ohos_last_pointer_y = 0;

void SDL_OpenHarmonyLockActivityMutex(void)
{
    pthread_mutex_lock(&ohos_activity_mutex);
}

void SDL_OpenHarmonyUnlockActivityMutex(void)
{
    pthread_mutex_unlock(&ohos_activity_mutex);
}

void SDL_OpenHarmonySetBackgroundState(bool in_background)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    __atomic_store_n(&ohos_in_background, in_background, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&ohos_activity_mutex);
}

SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsInBackground(void)
{
    return __atomic_load_n(&ohos_in_background, __ATOMIC_ACQUIRE);
}

SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyHasValidSurface(void)
{
    return __atomic_load_n(&ohos_surface_valid, __ATOMIC_ACQUIRE);
}

void SDL_OpenHarmonySetLastPointerPosition(int x, int y)
{
    __atomic_store_n(&ohos_last_pointer_x, x, __ATOMIC_RELAXED);
    __atomic_store_n(&ohos_last_pointer_y, y, __ATOMIC_RELAXED);
}

SDL_DECLSPEC void SDLCALL SDL_OpenHarmonyGetLastPointerPosition(int *x, int *y)
{
    if (x) {
        *x = __atomic_load_n(&ohos_last_pointer_x, __ATOMIC_RELAXED);
    }
    if (y) {
        *y = __atomic_load_n(&ohos_last_pointer_y, __ATOMIC_RELAXED);
    }
}

bool SDL_OpenHarmonyConsumeSurfaceChanged(void)
{
    const bool changed = ohos_surface_changed;
    ohos_surface_changed = false;
    return changed;
}

void SDL_OpenHarmonyQueueSystemTheme(SDL_SystemTheme theme)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    ohos_pending_theme = theme;
    ohos_pending_theme_valid = true;
    pthread_mutex_unlock(&ohos_activity_mutex);
}

bool SDL_OpenHarmonyConsumePendingResizeLocked(int *w, int *h)
{
    if (!ohos_pending_resize) {
        return false;
    }
    ohos_pending_resize = false;
    if (w) {
        *w = ohos_pending_w;
    }
    if (h) {
        *h = ohos_pending_h;
    }
    return true;
}

bool SDL_OpenHarmonyConsumePendingThemeLocked(SDL_SystemTheme *theme)
{
    if (!ohos_pending_theme_valid) {
        return false;
    }
    ohos_pending_theme_valid = false;
    if (theme) {
        *theme = ohos_pending_theme;
    }
    return true;
}

void SDL_OpenHarmonyGetNativeWindowPointersLocked(void **xcomponent, void **window)
{
    *xcomponent = (void *) native_xcomponent;
    *window = (void *) native_window;
}

void SDL_OpenHarmonyGetNativeWindowPointers(void **xcomponent, void **window)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    *xcomponent = (void *) native_xcomponent;
    *window = (void *) native_window;
    pthread_mutex_unlock(&ohos_activity_mutex);
}

bool SDL_OpenHarmonyVideoSurfaceDestroyedMatched(void *component, void *window)
{
    bool matched = false;
    void *old_window = NULL;
    pthread_mutex_lock(&ohos_activity_mutex);
    if ((component != NULL && native_xcomponent == ((OH_NativeXComponent *) component)) ||
        (window != NULL && native_window == window)) {
        matched = true;
        old_window = native_window;
        native_xcomponent = NULL;
        native_window = NULL;
        __atomic_store_n(&ohos_surface_valid, false, __ATOMIC_RELEASE);
        ohos_pending_resize = false;
        if (OPENHARMONY_Window && OPENHARMONY_Window->internal) {
            ohos_surface_changed = true;
        }
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
    if (old_window) {
        OH_NativeWindow_NativeObjectUnreference(old_window);
    }
    return matched;
}

void SDL_OpenHarmonyVideoSurfaceDestroyed(void *component, void *window)
{
    (void) SDL_OpenHarmonyVideoSurfaceDestroyedMatched(component, window);
}

void SDL_OpenHarmonyVideoSurfaceChanged(void *component, void *window)
{
    void *old_window = NULL;
    pthread_mutex_lock(&ohos_activity_mutex);
    if (!native_xcomponent || native_xcomponent != ((OH_NativeXComponent *) component)) {
        pthread_mutex_unlock(&ohos_activity_mutex);
        return;
    }
    if (window && window != native_window) {
        old_window = native_window;
        OH_NativeWindow_NativeObjectReference(window);
        native_window = window;
        __atomic_store_n(&ohos_surface_valid, native_xcomponent != NULL && native_window != NULL, __ATOMIC_RELEASE);
        if (OPENHARMONY_Window && OPENHARMONY_Window->internal) {
            ohos_surface_changed = true;
        }
    }
    if (!native_window) {
        pthread_mutex_unlock(&ohos_activity_mutex);
        if (old_window) {
            OH_NativeWindow_NativeObjectUnreference(old_window);
        }
        return;
    }
    uint64_t w = 0, h = 0;
    if (OH_NativeXComponent_GetXComponentSize(native_xcomponent, native_window, &w, &h) == OH_NATIVEXCOMPONENT_RESULT_SUCCESS &&
        w > 0 && h > 0) {
        ohos_pending_w = (int) w;
        ohos_pending_h = (int) h;
        ohos_pending_resize = true;
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
    if (old_window) {
        OH_NativeWindow_NativeObjectUnreference(old_window);
    }
}

void SDL_OpenHarmonyVideoSurfaceCreated(void *component, void *window)
{
    void *old_window = NULL;
    pthread_mutex_lock(&ohos_activity_mutex);
    if (native_window != window) {
        old_window = native_window;
        if (window) {
            OH_NativeWindow_NativeObjectReference(window);
        }
        native_window = window;
    }
    native_xcomponent = (OH_NativeXComponent *) component;
    const bool valid = (native_xcomponent != NULL && native_window != NULL);
    __atomic_store_n(&ohos_surface_valid, valid, __ATOMIC_RELEASE);
    if (OPENHARMONY_Window && OPENHARMONY_Window->internal) {
        SDL_WindowData *data = OPENHARMONY_Window->internal;
        if (data->native_window != window) {
            ohos_surface_changed = true;
        }
        if (valid) {
            uint64_t w = 0, h = 0;
            if (OH_NativeXComponent_GetXComponentSize(native_xcomponent, native_window, &w, &h) == OH_NATIVEXCOMPONENT_RESULT_SUCCESS &&
                w > 0 && h > 0 &&
                ((int) w != OPENHARMONY_Window->w || (int) h != OPENHARMONY_Window->h)) {
                ohos_pending_w = (int) w;
                ohos_pending_h = (int) h;
                ohos_pending_resize = true;
            }
        }
    }
    pthread_mutex_unlock(&ohos_activity_mutex);
    if (old_window) {
        OH_NativeWindow_NativeObjectUnreference(old_window);
    }
}]=])
endif()

sdl3_patch_exact("${ohos_video_c}" "Fix 10: Notify OHAudio on background/foreground state transitions"
[=[void SDL_OpenHarmonySetBackgroundState(bool in_background)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    __atomic_store_n(&ohos_in_background, in_background, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&ohos_activity_mutex);
}

SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsInBackground(void)]=]
[=[void SDL_OpenHarmonySetBackgroundState(bool in_background)
{
    pthread_mutex_lock(&ohos_activity_mutex);
    __atomic_store_n(&ohos_in_background, in_background, __ATOMIC_RELEASE);
    pthread_mutex_unlock(&ohos_activity_mutex);
    OHAUDIO_NotifyBackgroundState(in_background);
}

SDL_DECLSPEC void SDLCALL SDL_OpenHarmonyNotifyAudioForeground(void)
{
    if (!__atomic_load_n(&ohos_in_background, __ATOMIC_ACQUIRE)) {
        OHAUDIO_NotifyForegroundCheck();
    }
}

SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsInBackground(void)]=])

sdl3_patch_exact("${ohos_video_c}" "Fix 8: Fix OPENHARMONY_SuspendScreenSaver polarity and skip when !SDL_OpenHarmonyTakesOverAbility"
[=[static bool OPENHARMONY_SuspendScreenSaver(SDL_VideoDevice *_this)
{
    return SDL_OpenHarmonyChangeScreenSaver(!_this->suspend_screensaver);
}]=]
[=[static bool OPENHARMONY_SuspendScreenSaver(SDL_VideoDevice *_this)
{
    if (!SDL_OpenHarmonyTakesOverAbility()) {
        return true;
    }
    return SDL_OpenHarmonyChangeScreenSaver(_this->suspend_screensaver);
}]=])

sdl3_patch_exact("${ohos_video_c}" "Fix 9: Add atomic ohos_video_active and export SDL_OpenHarmonyIsVideoActive"
[=[#define OPENHARMONY_GLES_DestroyContext   SDL_EGL_DestroyContext]=]
[=[#define OPENHARMONY_GLES_DestroyContext   SDL_EGL_DestroyContext

static bool ohos_video_active = false;

SDL_DECLSPEC bool SDLCALL SDL_OpenHarmonyIsVideoActive(void)
{
    return __atomic_load_n(&ohos_video_active, __ATOMIC_ACQUIRE);
}]=])

sdl3_patch_exact("${ohos_video_c}" "Fix 9: Mark ohos_video_active true in OPENHARMONY_VideoInit"
[=[    OPENHARMONY_InitClipboard(_this);

    // We're done!
    return true;]=]
[=[    OPENHARMONY_InitClipboard(_this);

    SDL_OpenHarmonyLockActivityMutex();
    __atomic_store_n(&ohos_video_active, true, __ATOMIC_RELEASE);
    SDL_OpenHarmonyUnlockActivityMutex();

    // We're done!
    return true;]=])

sdl3_patch_exact_or_upgrade3("${ohos_video_c}" "Fix 5+6+8+9: Add OPENHARMONY_VideoPreQuit barrier with ohos_video_active reset and clean OPENHARMONY_VideoQuit"
[=[void OPENHARMONY_VideoQuit(SDL_VideoDevice *_this)
{
    OPENHARMONY_QuitClipboard(_this);]=]
[=[void OPENHARMONY_VideoQuit(SDL_VideoDevice *_this)
{
    SDL_OpenHarmonyLockActivityMutex();
    OPENHARMONY_Window = NULL;
    ohos_surface_changed = false;
    SDL_OpenHarmonyUnlockActivityMutex();

    OPENHARMONY_QuitClipboard(_this);]=]
[=[void OPENHARMONY_VideoQuit(SDL_VideoDevice *_this)
{
    SDL_OpenHarmonyLockActivityMutex();
    OPENHARMONY_Window = NULL;
    ohos_surface_changed = false;
    ohos_pending_resize = false;
    SDL_OpenHarmonyUnlockActivityMutex();

    OPENHARMONY_QuitClipboard(_this);]=]
[=[static void OPENHARMONY_VideoPreQuit(SDL_VideoDevice *_this)
{
    (void) _this;
    SDL_OpenHarmonyLockActivityMutex();
    OPENHARMONY_Window = NULL;
    ohos_surface_changed = false;
    ohos_pending_resize = false;
    SDL_OpenHarmonyUnlockActivityMutex();
}

void OPENHARMONY_VideoQuit(SDL_VideoDevice *_this)
{
    OPENHARMONY_VideoPreQuit(_this);
    OPENHARMONY_QuitClipboard(_this);]=]
[=[static void OPENHARMONY_VideoPreQuit(SDL_VideoDevice *_this)
{
    (void) _this;
    SDL_OpenHarmonyLockActivityMutex();
    __atomic_store_n(&ohos_video_active, false, __ATOMIC_RELEASE);
    OPENHARMONY_Window = NULL;
    ohos_surface_changed = false;
    ohos_pending_resize = false;
    SDL_OpenHarmonyUnlockActivityMutex();
}

void OPENHARMONY_VideoQuit(SDL_VideoDevice *_this)
{
    OPENHARMONY_VideoPreQuit(_this);
    OPENHARMONY_QuitClipboard(_this);]=])

sdl3_patch_exact("${ohos_video_c}" "Fix 8: Wire OPENHARMONY_VideoPreQuit on OpenHarmony video device"
[=[    // Set the function pointers
    device->VideoInit = OPENHARMONY_VideoInit;
    device->VideoQuit = OPENHARMONY_VideoQuit;]=]
[=[    // Set the function pointers
    device->VideoInit = OPENHARMONY_VideoInit;
    device->VideoPreQuit = OPENHARMONY_VideoPreQuit;
    device->VideoQuit = OPENHARMONY_VideoQuit;]=])

# ---------------------------------------------------------------------------
# 4. src/video/openharmony/SDL_openharmonywindow.c (Fix 5)
# ---------------------------------------------------------------------------
set(ohos_window_c "${SOURCE_DIR}/src/video/openharmony/SDL_openharmonywindow.c")

sdl3_patch_exact("${ohos_window_c}" "Fix 6: Include external_window.h in SDL_openharmonywindow.c"
[=[#include <ace/xcomponent/native_interface_xcomponent.h>]=]
[=[#include <ace/xcomponent/native_interface_xcomponent.h>
#include <native_window/external_window.h>]=])

sdl3_patch_exact_or_upgrade2("${ohos_window_c}" "Fix 5+7+8: Mutex-guarded OPENHARMONY_CreateWindow with transient surface wait and null-surface guard"
[=[    // !!! FIXME: Android has locking here; maybe it isn't necessary for OpenHarmony? What happens if we're in a background thread?
    //if (!OPENHARMONY_WaitActiveAndLockActivity()) {
    //    return false;
    //}

    if (OPENHARMONY_Window) {
        result = SDL_SetError("SDL on OpenHarmony (currently) only supports one window");
        goto endfunction;
    }

    void *voidxcomp, *native_window;
    SDL_OpenHarmonyGetNativeWindowPointers(&voidxcomp, &native_window);]=]
[=[    SDL_OpenHarmonyLockActivityMutex();

    if (OPENHARMONY_Window) {
        result = SDL_SetError("SDL on OpenHarmony (currently) only supports one window");
        goto endfunction;
    }

    void *voidxcomp = NULL, *native_window = NULL;
    SDL_OpenHarmonyGetNativeWindowPointersLocked(&voidxcomp, &native_window);]=]
[=[    SDL_OpenHarmonyLockActivityMutex();

    if (OPENHARMONY_Window) {
        result = SDL_SetError("SDL on OpenHarmony (currently) only supports one window");
        goto endfunction;
    }

    void *voidxcomp = NULL, *native_window = NULL;
    SDL_OpenHarmonyGetNativeWindowPointersLocked(&voidxcomp, &native_window);
    if (!voidxcomp || !native_window || !SDL_OpenHarmonyHasValidSurface()) {
        for (int wait_i = 0; wait_i < 20; wait_i++) {
            SDL_OpenHarmonyUnlockActivityMutex();
            SDL_Delay(25);
            SDL_OpenHarmonyLockActivityMutex();
            if (OPENHARMONY_Window) {
                result = SDL_SetError("SDL on OpenHarmony (currently) only supports one window");
                goto endfunction;
            }
            SDL_OpenHarmonyGetNativeWindowPointersLocked(&voidxcomp, &native_window);
            if (voidxcomp && native_window && SDL_OpenHarmonyHasValidSurface()) {
                break;
            }
        }
    }]=]
[=[    SDL_OpenHarmonyLockActivityMutex();

    if (OPENHARMONY_Window) {
        result = SDL_SetError("SDL on OpenHarmony (currently) only supports one window");
        goto endfunction;
    }

    void *voidxcomp = NULL, *native_window = NULL;
    SDL_OpenHarmonyGetNativeWindowPointersLocked(&voidxcomp, &native_window);
    if (!voidxcomp || !native_window || !SDL_OpenHarmonyHasValidSurface()) {
        for (int wait_i = 0; wait_i < 20; wait_i++) {
            SDL_OpenHarmonyUnlockActivityMutex();
            SDL_Delay(25);
            SDL_OpenHarmonyLockActivityMutex();
            if (OPENHARMONY_Window) {
                result = SDL_SetError("SDL on OpenHarmony (currently) only supports one window");
                goto endfunction;
            }
            SDL_OpenHarmonyGetNativeWindowPointersLocked(&voidxcomp, &native_window);
            if (voidxcomp && native_window && SDL_OpenHarmonyHasValidSurface()) {
                break;
            }
        }
    }
    if (!voidxcomp || !native_window || !SDL_OpenHarmonyHasValidSurface()) {
        result = SDL_SetError("OpenHarmony native window surface is not available");
        goto endfunction;
    }]=])

sdl3_patch_exact("${ohos_window_c}" "Fix 5: Guard 0x0 XComponent size in OPENHARMONY_CreateWindow"
[=[    uint64_t w, h;
    OH_NativeXComponent_GetXComponentSize(native_xcomponent, native_window, &w, &h);

    // Adjust the window data to match the screen
    window->x = 0;
    window->y = 0;
    window->w = (int) w;
    window->h = (int) h;]=]
[=[    uint64_t w = 0, h = 0;
    if (OH_NativeXComponent_GetXComponentSize(native_xcomponent, native_window, &w, &h) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS || w == 0 || h == 0) {
        SDL_VideoDisplay *dpy = SDL_GetPrimaryDisplay() ? SDL_GetVideoDisplay(SDL_GetPrimaryDisplay()) : NULL;
        if (dpy && dpy->desktop_mode.w > 0 && dpy->desktop_mode.h > 0) {
            w = (uint64_t) dpy->desktop_mode.w;
            h = (uint64_t) dpy->desktop_mode.h;
        } else {
            w = (window->w > 0) ? (uint64_t) window->w : 1280;
            h = (window->h > 0) ? (uint64_t) window->h : 720;
        }
    }

    // Adjust the window data to match the screen
    window->x = 0;
    window->y = 0;
    window->w = (int) w;
    window->h = (int) h;]=])

sdl3_patch_exact_or_upgrade2("${ohos_window_c}" "Fix 6+7+8: Reference OHNativeWindow, unlock activity mutex across EGL surface creation & retry on rotation"
[=[    data->native_xcomponent = native_xcomponent;
    data->native_window = native_window;
    SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, data->native_xcomponent);
    SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, data->native_window);

    /* Do not create EGLSurface for Vulkan window since it will then make the window
       incompatible with vkCreateAndroidSurfaceKHR */
#ifdef SDL_VIDEO_OPENGL_EGL
    if (window->flags & SDL_WINDOW_OPENGL) {
        data->egl_surface = SDL_EGL_CreateSurface(_this, window, (NativeWindowType)data->native_window);
        if (data->egl_surface == EGL_NO_SURFACE) {
            SDL_free(data);
            result = false;
            goto endfunction;
        }
    }]=]
[=[    data->native_xcomponent = native_xcomponent;
    data->native_window = native_window;
    if (data->native_window) {
        OH_NativeWindow_NativeObjectReference(data->native_window);
    }
    SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, data->native_xcomponent);
    SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, data->native_window);

    /* Do not create EGLSurface for Vulkan window since it will then make the window
       incompatible with vkCreateAndroidSurfaceKHR */
#ifdef SDL_VIDEO_OPENGL_EGL
    if (window->flags & SDL_WINDOW_OPENGL) {
        data->egl_surface = SDL_EGL_CreateSurface(_this, window, (NativeWindowType)data->native_window);
        if (data->egl_surface == EGL_NO_SURFACE) {
            if (data->native_window) {
                OH_NativeWindow_NativeObjectUnreference(data->native_window);
            }
            SDL_free(data);
            result = false;
            goto endfunction;
        }
    }]=]
[=[    data->native_xcomponent = native_xcomponent;
    data->native_window = native_window;
    if (data->native_window) {
        OH_NativeWindow_NativeObjectReference(data->native_window);
    }
    SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, data->native_xcomponent);
    SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, data->native_window);

    /* Do not create EGLSurface for Vulkan window since it will then make the window
       incompatible with vkCreateAndroidSurfaceKHR */
#ifdef SDL_VIDEO_OPENGL_EGL
    if (window->flags & SDL_WINDOW_OPENGL) {
        data->egl_surface = SDL_EGL_CreateSurface(_this, window, (NativeWindowType)data->native_window);
        if (data->egl_surface == EGL_NO_SURFACE) {
            char first_err_msg[512];
            SDL_strlcpy(first_err_msg, SDL_GetError(), sizeof(first_err_msg));
            void *cur_xcomp = NULL, *cur_win = NULL;
            SDL_OpenHarmonyGetNativeWindowPointersLocked(&cur_xcomp, &cur_win);
            if (!SDL_OpenHarmonyHasValidSurface() || cur_win != data->native_window) {
                void *stale_win = data->native_window;
                data->native_window = NULL;
                data->native_xcomponent = NULL;
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, NULL);
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, NULL);
                SDL_OpenHarmonyUnlockActivityMutex();
                if (stale_win) {
                    OH_NativeWindow_NativeObjectUnreference(stale_win);
                }
                bool retry_locked = false;
                cur_xcomp = NULL;
                cur_win = NULL;
                for (int retry = 0; retry < 20; retry++) {
                    if (retry > 0) {
                        SDL_Delay(25);
                    }
                    SDL_OpenHarmonyLockActivityMutex();
                    if (SDL_OpenHarmonyHasValidSurface()) {
                        SDL_OpenHarmonyGetNativeWindowPointersLocked(&cur_xcomp, &cur_win);
                        if (cur_xcomp && cur_win && (retry > 0 || cur_win != stale_win)) {
                            retry_locked = true;
                            break;
                        }
                    }
                    SDL_OpenHarmonyUnlockActivityMutex();
                }
                if (!retry_locked) {
                    SDL_OpenHarmonyLockActivityMutex();
                    SDL_OpenHarmonyGetNativeWindowPointersLocked(&cur_xcomp, &cur_win);
                }
                if (OPENHARMONY_Window) {
                    SDL_free(data);
                    result = SDL_SetError("SDL on OpenHarmony (currently) only supports one window");
                    goto endfunction;
                }
                if (cur_xcomp && cur_win && SDL_OpenHarmonyHasValidSurface()) {
                    data->native_xcomponent = (OH_NativeXComponent *) cur_xcomp;
                    data->native_window = cur_win;
                    OH_NativeWindow_NativeObjectReference(data->native_window);
                    uint64_t rw = 0, rh = 0;
                    if (OH_NativeXComponent_GetXComponentSize(data->native_xcomponent, data->native_window, &rw, &rh) == OH_NATIVEXCOMPONENT_RESULT_SUCCESS && rw > 0 && rh > 0) {
                        window->w = (int) rw;
                        window->h = (int) rh;
                    }
                    SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, data->native_xcomponent);
                    SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, data->native_window);
                    data->egl_surface = SDL_EGL_CreateSurface(_this, window, (NativeWindowType)data->native_window);
                } else {
                    SDL_SetError("%s", first_err_msg);
                }
            }
        }
        if (data->egl_surface == EGL_NO_SURFACE) {
            void *fail_win = data->native_window;
            data->native_window = NULL;
            data->native_xcomponent = NULL;
            SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, NULL);
            SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, NULL);
            SDL_free(data);
            SDL_OpenHarmonyUnlockActivityMutex();
            if (fail_win) {
                OH_NativeWindow_NativeObjectUnreference(fail_win);
            }
            return false;
        }
    }]=]
[=[    data->native_xcomponent = native_xcomponent;
    data->native_window = native_window;
    if (data->native_window) {
        OH_NativeWindow_NativeObjectReference(data->native_window);
    }
    SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, data->native_xcomponent);
    SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, data->native_window);

    /* Do not create EGLSurface for Vulkan window since it will then make the window
       incompatible with vkCreateAndroidSurfaceKHR */
#ifdef SDL_VIDEO_OPENGL_EGL
    if (window->flags & SDL_WINDOW_OPENGL) {
        void *create_win = data->native_window;
        SDL_OpenHarmonyUnlockActivityMutex();
        EGLSurface created_surface = SDL_EGL_CreateSurface(_this, window, (NativeWindowType)create_win);
        SDL_OpenHarmonyLockActivityMutex();
        if (OPENHARMONY_Window) {
            void *cleanup_win = data->native_window;
            data->native_window = NULL;
            data->native_xcomponent = NULL;
            SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, NULL);
            SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, NULL);
            SDL_OpenHarmonyUnlockActivityMutex();
            if (created_surface != EGL_NO_SURFACE) {
                SDL_EGL_DestroySurface(_this, created_surface);
            }
            if (cleanup_win) {
                OH_NativeWindow_NativeObjectUnreference(cleanup_win);
            }
            SDL_free(data);
            return SDL_SetError("SDL on OpenHarmony (currently) only supports one window");
        }
        void *cur_xcomp = NULL, *cur_win = NULL;
        SDL_OpenHarmonyGetNativeWindowPointersLocked(&cur_xcomp, &cur_win);
        if (created_surface != EGL_NO_SURFACE && (!SDL_OpenHarmonyHasValidSurface() || cur_win != create_win)) {
            SDL_OpenHarmonyUnlockActivityMutex();
            SDL_EGL_DestroySurface(_this, created_surface);
            created_surface = EGL_NO_SURFACE;
            SDL_OpenHarmonyLockActivityMutex();
            if (OPENHARMONY_Window) {
                void *cleanup_win = data->native_window;
                data->native_window = NULL;
                data->native_xcomponent = NULL;
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, NULL);
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, NULL);
                SDL_OpenHarmonyUnlockActivityMutex();
                if (cleanup_win) {
                    OH_NativeWindow_NativeObjectUnreference(cleanup_win);
                }
                SDL_free(data);
                return SDL_SetError("SDL on OpenHarmony (currently) only supports one window");
            }
            SDL_OpenHarmonyGetNativeWindowPointersLocked(&cur_xcomp, &cur_win);
            SDL_SetError("OpenHarmony surface changed during EGL surface creation");
        }
        data->egl_surface = created_surface;
        if (data->egl_surface == EGL_NO_SURFACE) {
            char first_err_msg[512];
            SDL_strlcpy(first_err_msg, SDL_GetError(), sizeof(first_err_msg));
            if (!SDL_OpenHarmonyHasValidSurface() || cur_win != data->native_window) {
                void *stale_win = data->native_window;
                data->native_window = NULL;
                data->native_xcomponent = NULL;
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, NULL);
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, NULL);
                SDL_OpenHarmonyUnlockActivityMutex();
                if (stale_win) {
                    OH_NativeWindow_NativeObjectUnreference(stale_win);
                }
                bool retry_locked = false;
                cur_xcomp = NULL;
                cur_win = NULL;
                for (int retry = 0; retry < 20; retry++) {
                    if (retry > 0) {
                        SDL_Delay(25);
                    }
                    SDL_OpenHarmonyLockActivityMutex();
                    if (SDL_OpenHarmonyHasValidSurface()) {
                        SDL_OpenHarmonyGetNativeWindowPointersLocked(&cur_xcomp, &cur_win);
                        if (cur_xcomp && cur_win && (retry > 0 || cur_win != stale_win)) {
                            retry_locked = true;
                            break;
                        }
                    }
                    SDL_OpenHarmonyUnlockActivityMutex();
                }
                if (!retry_locked) {
                    SDL_OpenHarmonyLockActivityMutex();
                    SDL_OpenHarmonyGetNativeWindowPointersLocked(&cur_xcomp, &cur_win);
                }
                if (OPENHARMONY_Window) {
                    SDL_free(data);
                    result = SDL_SetError("SDL on OpenHarmony (currently) only supports one window");
                    goto endfunction;
                }
                if (cur_xcomp && cur_win && SDL_OpenHarmonyHasValidSurface()) {
                    data->native_xcomponent = (OH_NativeXComponent *) cur_xcomp;
                    data->native_window = cur_win;
                    OH_NativeWindow_NativeObjectReference(data->native_window);
                    uint64_t rw = 0, rh = 0;
                    if (OH_NativeXComponent_GetXComponentSize(data->native_xcomponent, data->native_window, &rw, &rh) == OH_NATIVEXCOMPONENT_RESULT_SUCCESS && rw > 0 && rh > 0) {
                        window->w = (int) rw;
                        window->h = (int) rh;
                    }
                    SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, data->native_xcomponent);
                    SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, data->native_window);
                    void *retry_win = data->native_window;
                    SDL_OpenHarmonyUnlockActivityMutex();
                    EGLSurface retry_surface = SDL_EGL_CreateSurface(_this, window, (NativeWindowType)retry_win);
                    SDL_OpenHarmonyLockActivityMutex();
                    if (OPENHARMONY_Window) {
                        void *cleanup_win = data->native_window;
                        data->native_window = NULL;
                        data->native_xcomponent = NULL;
                        SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, NULL);
                        SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, NULL);
                        SDL_OpenHarmonyUnlockActivityMutex();
                        if (retry_surface != EGL_NO_SURFACE) {
                            SDL_EGL_DestroySurface(_this, retry_surface);
                        }
                        if (cleanup_win) {
                            OH_NativeWindow_NativeObjectUnreference(cleanup_win);
                        }
                        SDL_free(data);
                        return SDL_SetError("SDL on OpenHarmony (currently) only supports one window");
                    }
                    void *post_xcomp = NULL, *post_win = NULL;
                    SDL_OpenHarmonyGetNativeWindowPointersLocked(&post_xcomp, &post_win);
                    if (retry_surface != EGL_NO_SURFACE && (!SDL_OpenHarmonyHasValidSurface() || post_win != retry_win)) {
                        SDL_OpenHarmonyUnlockActivityMutex();
                        SDL_EGL_DestroySurface(_this, retry_surface);
                        retry_surface = EGL_NO_SURFACE;
                        SDL_OpenHarmonyLockActivityMutex();
                        SDL_SetError("OpenHarmony surface invalidated during EGL surface retry");
                    }
                    data->egl_surface = retry_surface;
                } else {
                    SDL_SetError("%s", first_err_msg);
                }
            }
        }
        if (data->egl_surface == EGL_NO_SURFACE) {
            void *fail_win = data->native_window;
            data->native_window = NULL;
            data->native_xcomponent = NULL;
            SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, NULL);
            SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, NULL);
            SDL_free(data);
            SDL_OpenHarmonyUnlockActivityMutex();
            if (fail_win) {
                OH_NativeWindow_NativeObjectUnreference(fail_win);
            }
            return false;
        }
    }]=])

sdl3_patch_exact_or_upgrade2("${ohos_window_c}" "Fix 5+6+9: Apply pending resize if dimensions changed during OPENHARMONY_CreateWindow & unlock mutex"
[=[    window->internal = data;
    OPENHARMONY_Window = window;

endfunction:

    // !!! FIXME: Android has locking here; maybe it isn't necessary for OpenHarmony? What happens if we're in a background thread?
    //Android_UnlockActivityMutex();

    return result;]=]
[=[    window->internal = data;
    OPENHARMONY_Window = window;
    (void) SDL_OpenHarmonyConsumeSurfaceChanged();

endfunction:

    SDL_OpenHarmonyUnlockActivityMutex();

    return result;]=]
[=[    window->internal = data;
    OPENHARMONY_Window = window;
    (void) SDL_OpenHarmonyConsumeSurfaceChanged();
    (void) SDL_OpenHarmonyConsumePendingResizeLocked(NULL, NULL);

endfunction:

    SDL_OpenHarmonyUnlockActivityMutex();

    return result;]=]
[=[    window->internal = data;
    OPENHARMONY_Window = window;
    (void) SDL_OpenHarmonyConsumeSurfaceChanged();
    {
        int pw = 0;
        int ph = 0;
        if (SDL_OpenHarmonyConsumePendingResizeLocked(&pw, &ph) &&
            pw > 0 && ph > 0 && (pw != window->w || ph != window->h)) {
            window->w = pw;
            window->h = ph;
        }
    }

endfunction:

    SDL_OpenHarmonyUnlockActivityMutex();

    return result;]=])

sdl3_patch_exact("${ohos_window_c}" "Fix 6: Complete SetWindowFullscreen immediately when !takeOverAbility"
[=[SDL_FullscreenResult OPENHARMONY_SetWindowFullscreen(SDL_VideoDevice *_this, SDL_Window *window, SDL_VideoDisplay *display, SDL_FullscreenOp fullscreen)
{
    if (window == OPENHARMONY_Window) {
        const bool show_bars = (fullscreen == SDL_FULLSCREEN_OP_LEAVE);
        if (!SDL_OpenHarmonyToggleSystemBars(show_bars, show_bars)) {
            return SDL_FULLSCREEN_FAILED;
        }
        // !!! FIXME: make sure this causes an XComponent resize event, that we can pick up later.
        return SDL_FULLSCREEN_PENDING;
    }
    return SDL_FULLSCREEN_FAILED;
}]=]
[=[SDL_FullscreenResult OPENHARMONY_SetWindowFullscreen(SDL_VideoDevice *_this, SDL_Window *window, SDL_VideoDisplay *display, SDL_FullscreenOp fullscreen)
{
    if (window == OPENHARMONY_Window) {
        if (!SDL_OpenHarmonyTakesOverAbility()) {
            return SDL_FULLSCREEN_SUCCEEDED;
        }
        const bool show_bars = (fullscreen == SDL_FULLSCREEN_OP_LEAVE);
        if (!SDL_OpenHarmonyToggleSystemBars(show_bars, show_bars)) {
            return SDL_FULLSCREEN_FAILED;
        }
        // !!! FIXME: make sure this causes an XComponent resize event, that we can pick up later.
        return SDL_FULLSCREEN_PENDING;
    }
    return SDL_FULLSCREEN_FAILED;
}]=])

sdl3_patch_exact_or_upgrade2("${ohos_window_c}" "Fix 5+6+8: Mutex-guarded OPENHARMONY_DestroyWindow with unlocked EGL teardown & native window release"
[=[void OPENHARMONY_DestroyWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    // !!! FIXME: Android has locking here; maybe it isn't necessary for OpenHarmony? What happens if we're in a background thread?
    //Android_LockActivityMutex();

    if (window == OPENHARMONY_Window) {
        OPENHARMONY_Window = NULL;

        if (window->internal) {
            SDL_WindowData *data = window->internal;

#ifdef SDL_VIDEO_OPENGL_EGL
            if (data->egl_surface != EGL_NO_SURFACE) {
                SDL_EGL_DestroySurface(_this, data->egl_surface);
            }
#endif

            // the XComponent and native window live past the SDL_Window; it can be reused for future windows.

            SDL_free(window->internal);
            window->internal = NULL;
        }
    }

    //Android_UnlockActivityMutex();
}]=]
[=[void OPENHARMONY_DestroyWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_OpenHarmonyLockActivityMutex();

    if (window == OPENHARMONY_Window) {
        OPENHARMONY_Window = NULL;
    }

    if (window && window->internal) {
        SDL_WindowData *data = window->internal;

#ifdef SDL_VIDEO_OPENGL_EGL
        if (data->egl_surface != EGL_NO_SURFACE) {
            SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
            SDL_EGL_DestroySurface(_this, data->egl_surface);
            data->egl_surface = EGL_NO_SURFACE;
        }
#endif

        // the XComponent and native window live past the SDL_Window; it can be reused for future windows.

        SDL_free(window->internal);
        window->internal = NULL;
    }

    SDL_OpenHarmonyUnlockActivityMutex();
}]=]
[=[void OPENHARMONY_DestroyWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    void *old_window = NULL;
    SDL_OpenHarmonyLockActivityMutex();

    if (window == OPENHARMONY_Window) {
        OPENHARMONY_Window = NULL;
    }

    if (window && window->internal) {
        SDL_WindowData *data = window->internal;

#ifdef SDL_VIDEO_OPENGL_EGL
        if (data->egl_surface != EGL_NO_SURFACE) {
            SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
            SDL_EGL_DestroySurface(_this, data->egl_surface);
            data->egl_surface = EGL_NO_SURFACE;
        }
#endif
        old_window = data->native_window;
        data->native_window = NULL;
        data->native_xcomponent = NULL;

        SDL_free(window->internal);
        window->internal = NULL;
    }

    SDL_OpenHarmonyUnlockActivityMutex();

    if (old_window) {
        OH_NativeWindow_NativeObjectUnreference(old_window);
    }
}]=]
[=[void OPENHARMONY_DestroyWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    void *old_window = NULL;
#ifdef SDL_VIDEO_OPENGL_EGL
    EGLSurface old_surface = EGL_NO_SURFACE;
#endif
    SDL_OpenHarmonyLockActivityMutex();

    if (window == OPENHARMONY_Window) {
        OPENHARMONY_Window = NULL;
    }

    if (window && window->internal) {
        SDL_WindowData *data = window->internal;

#ifdef SDL_VIDEO_OPENGL_EGL
        old_surface = data->egl_surface;
        data->egl_surface = EGL_NO_SURFACE;
#endif
        old_window = data->native_window;
        data->native_window = NULL;
        data->native_xcomponent = NULL;

        SDL_free(window->internal);
        window->internal = NULL;
    }

    SDL_OpenHarmonyUnlockActivityMutex();

#ifdef SDL_VIDEO_OPENGL_EGL
    if (old_surface != EGL_NO_SURFACE) {
        SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
        SDL_EGL_DestroySurface(_this, old_surface);
    }
#endif

    if (old_window) {
        OH_NativeWindow_NativeObjectUnreference(old_window);
    }
}]=])

# ---------------------------------------------------------------------------
# 5. src/video/openharmony/SDL_openharmonyopengl.h & .c (Fix 5)
# ---------------------------------------------------------------------------
set(ohos_opengl_h "${SOURCE_DIR}/src/video/openharmony/SDL_openharmonyopengl.h")
sdl3_patch_exact("${ohos_opengl_h}" "Fix 5: Declare OPENHARMONY_GLES_SyncSurfaceLocked"
[=[extern bool OPENHARMONY_GLES_LoadLibrary(SDL_VideoDevice *_this, const char *path);]=]
[=[extern bool OPENHARMONY_GLES_LoadLibrary(SDL_VideoDevice *_this, const char *path);
extern void OPENHARMONY_GLES_SyncSurfaceLocked(SDL_VideoDevice *_this, SDL_Window *window);]=])

set(ohos_opengl_c "${SOURCE_DIR}/src/video/openharmony/SDL_openharmonyopengl.c")
sdl3_patch_exact("${ohos_opengl_c}" "Fix 6: Include external_window.h in SDL_openharmonyopengl.c"
[=[#include "../SDL_egl_c.h"]=]
[=[#include <native_window/external_window.h>
#include "../SDL_egl_c.h"]=])

sdl3_patch_exact_or_upgrade3("${ohos_opengl_c}" "Fix 5+6+8+9: Unlock activity mutex across EGL IPC & sync SDL3 TLS GL context on detach/rebind"
[=[bool OPENHARMONY_GLES_MakeCurrent(SDL_VideoDevice *_this, SDL_Window *window, SDL_GLContext context)
{
    if (window && context) {
        return SDL_EGL_MakeCurrent(_this, window->internal->egl_surface, context);
    } else {
        return SDL_EGL_MakeCurrent(_this, NULL, NULL);
    }
}

SDL_GLContext OPENHARMONY_GLES_CreateContext(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_GLContext result;

    // !!! FIXME: Android has locking here; maybe it isn't necessary for OpenHarmony? What happens if we're in a background thread?
    //if (!OPENHARMONY_WaitActiveAndLockActivity()) {
    //    return NULL;
    //}

    result = SDL_EGL_CreateContext(_this, window->internal->egl_surface);

    //OPENHARMONY_UnlockActivityMutex();

    return result;
}

bool OPENHARMONY_GLES_SwapWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    bool result;

    // !!! FIXME: Android has locking here; maybe it isn't necessary for OpenHarmony? What happens if we're in a background thread?
    //OPENHARMONY_LockActivityMutex();

    result = SDL_EGL_SwapBuffers(_this, window->internal->egl_surface);

    //OPENHARMONY_UnlockActivityMutex();

    return result;
}]=]
[=[void OPENHARMONY_GLES_SyncSurfaceLocked(SDL_VideoDevice *_this, SDL_Window *window)
{
    if (!window || !window->internal || !(window->flags & SDL_WINDOW_OPENGL)) {
        return;
    }

    SDL_WindowData *data = window->internal;
    if (!SDL_OpenHarmonyHasValidSurface()) {
        if (data->egl_surface != EGL_NO_SURFACE) {
            SDL_GLContext cur_ctx = SDL_GL_GetCurrentContext();
            if (cur_ctx) {
                data->egl_context = (EGLContext) cur_ctx;
            }
            int interval = 0;
            if (SDL_EGL_GetSwapInterval(_this, &interval)) {
                data->has_swap_interval = 1;
                data->swap_interval = interval;
            }
            SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
            SDL_EGL_DestroySurface(_this, data->egl_surface);
            data->egl_surface = EGL_NO_SURFACE;
            SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_SURFACE_POINTER, data->egl_surface);
            data->backup_done = true;
        }
        return;
    }

    if (!SDL_OpenHarmonyIsInBackground() && data->native_window) {
        const bool surface_changed = SDL_OpenHarmonyConsumeSurfaceChanged();
        if (data->egl_surface == EGL_NO_SURFACE || surface_changed) {
            EGLContext prev_ctx = data->backup_done ? data->egl_context : (EGLContext) SDL_GL_GetCurrentContext();
            if (data->egl_surface != EGL_NO_SURFACE) {
                SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
                SDL_EGL_DestroySurface(_this, data->egl_surface);
                data->egl_surface = EGL_NO_SURFACE;
            }
            data->egl_surface = SDL_EGL_CreateSurface(_this, window, (NativeWindowType) data->native_window);
            SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_SURFACE_POINTER, data->egl_surface);
            if (data->egl_surface != EGL_NO_SURFACE) {
                if (prev_ctx) {
                    SDL_EGL_MakeCurrent(_this, data->egl_surface, (SDL_GLContext) prev_ctx);
                }
                if (data->has_swap_interval) {
                    SDL_EGL_SetSwapInterval(_this, data->swap_interval);
                }
                data->backup_done = false;
            }
        }
    }
}

bool OPENHARMONY_GLES_MakeCurrent(SDL_VideoDevice *_this, SDL_Window *window, SDL_GLContext context)
{
    bool result;
    SDL_OpenHarmonyLockActivityMutex();
    if (window && context) {
        SDL_WindowData *data = window->internal;
        if (!data || !SDL_OpenHarmonyHasValidSurface() || data->egl_surface == EGL_NO_SURFACE) {
            if (data && data->backup_done) {
                data->egl_context = (EGLContext) context;
                SDL_OpenHarmonyUnlockActivityMutex();
                return true;
            }
            result = SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
        } else {
            result = SDL_EGL_MakeCurrent(_this, data->egl_surface, context);
        }
    } else {
        result = SDL_EGL_MakeCurrent(_this, NULL, NULL);
    }
    SDL_OpenHarmonyUnlockActivityMutex();
    return result;
}

SDL_GLContext OPENHARMONY_GLES_CreateContext(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_GLContext result = NULL;
    if (!window || !window->internal) {
        SDL_SetError("Invalid OpenHarmony window");
        return NULL;
    }

    SDL_OpenHarmonyLockActivityMutex();
    OPENHARMONY_GLES_SyncSurfaceLocked(_this, window);
    if (window->internal && window->internal->egl_surface != EGL_NO_SURFACE) {
        result = SDL_EGL_CreateContext(_this, window->internal->egl_surface);
    } else {
        SDL_SetError("OpenHarmony EGL surface is not available");
    }
    SDL_OpenHarmonyUnlockActivityMutex();

    return result;
}

bool OPENHARMONY_GLES_SwapWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    bool result = true;
    if (!window || !window->internal) {
        return false;
    }

    SDL_OpenHarmonyLockActivityMutex();
    OPENHARMONY_GLES_SyncSurfaceLocked(_this, window);

    if (SDL_OpenHarmonyIsInBackground() || !SDL_OpenHarmonyHasValidSurface()) {
        SDL_OpenHarmonyUnlockActivityMutex();
        SDL_Delay(16);
        return true;
    }

    if (window->internal && window->internal->egl_surface != EGL_NO_SURFACE) {
        result = SDL_EGL_SwapBuffers(_this, window->internal->egl_surface);
    }

    SDL_OpenHarmonyUnlockActivityMutex();

    return result;
}]=]
[=[void OPENHARMONY_GLES_SyncSurfaceLocked(SDL_VideoDevice *_this, SDL_Window *window)
{
    if (!window || !window->internal || !(window->flags & SDL_WINDOW_OPENGL)) {
        return;
    }

    SDL_WindowData *data = window->internal;
    if (!SDL_OpenHarmonyHasValidSurface()) {
        if (data->egl_surface != EGL_NO_SURFACE) {
            SDL_GLContext cur_ctx = SDL_GL_GetCurrentContext();
            if (cur_ctx) {
                data->egl_context = (EGLContext) cur_ctx;
            }
            int interval = 0;
            if (SDL_EGL_GetSwapInterval(_this, &interval)) {
                data->has_swap_interval = 1;
                data->swap_interval = interval;
            }
            SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
            SDL_EGL_DestroySurface(_this, data->egl_surface);
            data->egl_surface = EGL_NO_SURFACE;
            SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_SURFACE_POINTER, data->egl_surface);
            data->backup_done = true;
        }
        if (data->native_window) {
            OH_NativeWindow_NativeObjectUnreference(data->native_window);
            data->native_window = NULL;
        }
        data->native_xcomponent = NULL;
        SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, NULL);
        SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, NULL);
        return;
    }

    if (!SDL_OpenHarmonyIsInBackground()) {
        void *cur_xcomp = NULL;
        void *cur_window = NULL;
        SDL_OpenHarmonyGetNativeWindowPointersLocked(&cur_xcomp, &cur_window);
        const bool surface_changed = SDL_OpenHarmonyConsumeSurfaceChanged();
        if (cur_window && (data->egl_surface == EGL_NO_SURFACE || surface_changed || data->native_window != cur_window)) {
            EGLContext prev_ctx = data->backup_done ? data->egl_context : (EGLContext) SDL_GL_GetCurrentContext();
            if (data->egl_surface != EGL_NO_SURFACE) {
                SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
                SDL_EGL_DestroySurface(_this, data->egl_surface);
                data->egl_surface = EGL_NO_SURFACE;
            }
            if (data->native_window != cur_window) {
                if (data->native_window) {
                    OH_NativeWindow_NativeObjectUnreference(data->native_window);
                }
                data->native_window = cur_window;
                OH_NativeWindow_NativeObjectReference(data->native_window);
                data->native_xcomponent = cur_xcomp;
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, data->native_xcomponent);
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, data->native_window);
            }
            data->egl_surface = SDL_EGL_CreateSurface(_this, window, (NativeWindowType) data->native_window);
            SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_SURFACE_POINTER, data->egl_surface);
            if (data->egl_surface != EGL_NO_SURFACE) {
                if (prev_ctx) {
                    SDL_EGL_MakeCurrent(_this, data->egl_surface, (SDL_GLContext) prev_ctx);
                }
                if (data->has_swap_interval) {
                    SDL_EGL_SetSwapInterval(_this, data->swap_interval);
                }
                data->backup_done = false;
            }
        }
    }
}

bool OPENHARMONY_GLES_MakeCurrent(SDL_VideoDevice *_this, SDL_Window *window, SDL_GLContext context)
{
    bool result;
    SDL_OpenHarmonyLockActivityMutex();
    if (window && context) {
        OPENHARMONY_GLES_SyncSurfaceLocked(_this, window);
        SDL_WindowData *data = window->internal;
        if (!data || !SDL_OpenHarmonyHasValidSurface() || data->egl_surface == EGL_NO_SURFACE) {
            if (data && data->backup_done) {
                data->egl_context = (EGLContext) context;
                SDL_OpenHarmonyUnlockActivityMutex();
                return true;
            }
            result = SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
        } else {
            result = SDL_EGL_MakeCurrent(_this, data->egl_surface, context);
        }
    } else {
        result = SDL_EGL_MakeCurrent(_this, NULL, NULL);
    }
    SDL_OpenHarmonyUnlockActivityMutex();
    return result;
}

SDL_GLContext OPENHARMONY_GLES_CreateContext(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_GLContext result = NULL;
    if (!window || !window->internal) {
        SDL_SetError("Invalid OpenHarmony window");
        return NULL;
    }

    SDL_OpenHarmonyLockActivityMutex();
    OPENHARMONY_GLES_SyncSurfaceLocked(_this, window);
    if (window->internal && window->internal->egl_surface != EGL_NO_SURFACE) {
        result = SDL_EGL_CreateContext(_this, window->internal->egl_surface);
    } else {
        SDL_SetError("OpenHarmony EGL surface is not available");
    }
    SDL_OpenHarmonyUnlockActivityMutex();

    return result;
}

bool OPENHARMONY_GLES_SwapWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    bool result = true;
    if (!window || !window->internal) {
        return false;
    }

    SDL_OpenHarmonyLockActivityMutex();
    OPENHARMONY_GLES_SyncSurfaceLocked(_this, window);

    if (SDL_OpenHarmonyIsInBackground() || !SDL_OpenHarmonyHasValidSurface()) {
        SDL_OpenHarmonyUnlockActivityMutex();
        SDL_Delay(16);
        return true;
    }

    if (window->internal && window->internal->egl_surface != EGL_NO_SURFACE) {
        result = SDL_EGL_SwapBuffers(_this, window->internal->egl_surface);
    }

    SDL_OpenHarmonyUnlockActivityMutex();

    return result;
}]=]
[=[void OPENHARMONY_GLES_SyncSurfaceLocked(SDL_VideoDevice *_this, SDL_Window *window)
{
    if (!window || !window->internal || !(window->flags & SDL_WINDOW_OPENGL)) {
        return;
    }

    SDL_WindowData *data = window->internal;
    for (int pass = 0; pass < 2; pass++) {
        if (!SDL_OpenHarmonyHasValidSurface()) {
            EGLSurface old_surface = data->egl_surface;
            void *old_window = data->native_window;
            if (old_surface != EGL_NO_SURFACE) {
                data->egl_surface = EGL_NO_SURFACE;
                data->backup_done = true;
            }
            data->native_window = NULL;
            data->native_xcomponent = NULL;
            if (old_surface != EGL_NO_SURFACE || old_window != NULL) {
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_SURFACE_POINTER, EGL_NO_SURFACE);
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, NULL);
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, NULL);
                SDL_OpenHarmonyUnlockActivityMutex();
                SDL_GLContext cur_ctx = NULL;
                int interval = 0;
                bool got_interval = false;
                if (old_surface != EGL_NO_SURFACE) {
                    cur_ctx = SDL_GL_GetCurrentContext();
                    got_interval = SDL_EGL_GetSwapInterval(_this, &interval);
                    SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
                    SDL_EGL_DestroySurface(_this, old_surface);
                }
                if (old_window) {
                    OH_NativeWindow_NativeObjectUnreference(old_window);
                }
                SDL_OpenHarmonyLockActivityMutex();
                if (cur_ctx) {
                    data->egl_context = (EGLContext) cur_ctx;
                }
                if (got_interval) {
                    data->has_swap_interval = 1;
                    data->swap_interval = interval;
                }
            }
            if (!SDL_OpenHarmonyHasValidSurface()) {
                return;
            }
            continue;
        }

        if (SDL_OpenHarmonyIsInBackground()) {
            return;
        }

        void *cur_xcomp = NULL;
        void *cur_window = NULL;
        SDL_OpenHarmonyGetNativeWindowPointersLocked(&cur_xcomp, &cur_window);
        const bool surface_changed = SDL_OpenHarmonyConsumeSurfaceChanged();
        if (!cur_window || (data->egl_surface != EGL_NO_SURFACE && !surface_changed && data->native_window == cur_window)) {
            return;
        }

        EGLSurface old_surface = data->egl_surface;
        void *old_window = NULL;
        void *target_window = cur_window;
        void *target_xcomp = cur_xcomp;

        data->egl_surface = EGL_NO_SURFACE;
        if (data->native_window != target_window) {
            old_window = data->native_window;
            data->native_window = target_window;
            OH_NativeWindow_NativeObjectReference(target_window);
            data->native_xcomponent = target_xcomp;
        }
        SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, data->native_xcomponent);
        SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, data->native_window);
        SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_SURFACE_POINTER, EGL_NO_SURFACE);

        const bool was_backup = data->backup_done;
        EGLContext saved_ctx = data->egl_context;
        const int has_swap_interval = data->has_swap_interval;
        const int swap_interval = data->swap_interval;

        SDL_OpenHarmonyUnlockActivityMutex();

        EGLContext prev_ctx = was_backup ? saved_ctx : (EGLContext) SDL_GL_GetCurrentContext();
        if (old_surface != EGL_NO_SURFACE) {
            SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
            SDL_EGL_DestroySurface(_this, old_surface);
        }
        if (old_window) {
            OH_NativeWindow_NativeObjectUnreference(old_window);
        }

        EGLSurface new_surface = SDL_EGL_CreateSurface(_this, window, (NativeWindowType) target_window);
        if (new_surface != EGL_NO_SURFACE) {
            if (prev_ctx) {
                SDL_EGL_MakeCurrent(_this, new_surface, (SDL_GLContext) prev_ctx);
            }
            if (has_swap_interval) {
                SDL_EGL_SetSwapInterval(_this, swap_interval);
            }
        }

        SDL_OpenHarmonyLockActivityMutex();

        void *post_xcomp = NULL;
        void *post_window = NULL;
        SDL_OpenHarmonyGetNativeWindowPointersLocked(&post_xcomp, &post_window);
        if (!SDL_OpenHarmonyHasValidSurface() || post_window != target_window) {
            if (new_surface != EGL_NO_SURFACE) {
                SDL_OpenHarmonyUnlockActivityMutex();
                if (prev_ctx) {
                    SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
                }
                SDL_EGL_DestroySurface(_this, new_surface);
                SDL_OpenHarmonyLockActivityMutex();
            }
            data->egl_surface = EGL_NO_SURFACE;
            if (prev_ctx) {
                data->egl_context = prev_ctx;
            }
            data->backup_done = true;
            SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_SURFACE_POINTER, EGL_NO_SURFACE);
            if (!SDL_OpenHarmonyHasValidSurface()) {
                void *stale_win = data->native_window;
                data->native_window = NULL;
                data->native_xcomponent = NULL;
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, NULL);
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, NULL);
                if (stale_win) {
                    SDL_OpenHarmonyUnlockActivityMutex();
                    OH_NativeWindow_NativeObjectUnreference(stale_win);
                    SDL_OpenHarmonyLockActivityMutex();
                }
                return;
            }
            continue;
        }

        data->egl_surface = new_surface;
        SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_SURFACE_POINTER, data->egl_surface);
        if (data->egl_surface != EGL_NO_SURFACE) {
            data->backup_done = false;
        } else {
            if (prev_ctx) {
                data->egl_context = prev_ctx;
            }
            data->backup_done = true;
        }
        return;
    }
}

bool OPENHARMONY_GLES_MakeCurrent(SDL_VideoDevice *_this, SDL_Window *window, SDL_GLContext context)
{
    if (!window || !context) {
        return SDL_EGL_MakeCurrent(_this, NULL, NULL);
    }

    EGLSurface surf = EGL_NO_SURFACE;
    void *pinned_win = NULL;
    SDL_OpenHarmonyLockActivityMutex();
    OPENHARMONY_GLES_SyncSurfaceLocked(_this, window);
    SDL_WindowData *data = window->internal;
    if (!data || !SDL_OpenHarmonyHasValidSurface() || data->egl_surface == EGL_NO_SURFACE) {
        if (data && data->backup_done) {
            data->egl_context = (EGLContext) context;
            SDL_OpenHarmonyUnlockActivityMutex();
            return true;
        }
        SDL_OpenHarmonyUnlockActivityMutex();
        return SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
    }
    surf = data->egl_surface;
    pinned_win = data->native_window;
    if (pinned_win) {
        OH_NativeWindow_NativeObjectReference(pinned_win);
    }
    SDL_OpenHarmonyUnlockActivityMutex();

    bool result = SDL_EGL_MakeCurrent(_this, surf, context);

    if (pinned_win) {
        OH_NativeWindow_NativeObjectUnreference(pinned_win);
    }
    return result;
}

SDL_GLContext OPENHARMONY_GLES_CreateContext(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_GLContext result = NULL;
    if (!window || !window->internal) {
        SDL_SetError("Invalid OpenHarmony window");
        return NULL;
    }

    EGLSurface surf = EGL_NO_SURFACE;
    void *pinned_win = NULL;
    SDL_OpenHarmonyLockActivityMutex();
    OPENHARMONY_GLES_SyncSurfaceLocked(_this, window);
    if (window->internal && SDL_OpenHarmonyHasValidSurface() &&
        window->internal->egl_surface != EGL_NO_SURFACE) {
        surf = window->internal->egl_surface;
        pinned_win = window->internal->native_window;
        if (pinned_win) {
            OH_NativeWindow_NativeObjectReference(pinned_win);
        }
    }
    SDL_OpenHarmonyUnlockActivityMutex();

    if (surf != EGL_NO_SURFACE) {
        result = SDL_EGL_CreateContext(_this, surf);
    } else {
        SDL_SetError("OpenHarmony EGL surface is not available");
    }

    if (pinned_win) {
        OH_NativeWindow_NativeObjectUnreference(pinned_win);
    }
    return result;
}

bool OPENHARMONY_GLES_SwapWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    bool result = true;
    if (!window || !window->internal) {
        return false;
    }

    EGLSurface surf = EGL_NO_SURFACE;
    void *pinned_win = NULL;
    bool skip_swap = false;

    SDL_OpenHarmonyLockActivityMutex();
    OPENHARMONY_GLES_SyncSurfaceLocked(_this, window);

    if (SDL_OpenHarmonyIsInBackground() || !SDL_OpenHarmonyHasValidSurface()) {
        skip_swap = true;
    } else if (window->internal && window->internal->egl_surface != EGL_NO_SURFACE) {
        surf = window->internal->egl_surface;
        pinned_win = window->internal->native_window;
        if (pinned_win) {
            OH_NativeWindow_NativeObjectReference(pinned_win);
        }
    }
    SDL_OpenHarmonyUnlockActivityMutex();

    if (skip_swap) {
        SDL_Delay(16);
        return true;
    }

    if (surf != EGL_NO_SURFACE) {
        result = SDL_EGL_SwapBuffers(_this, surf);
        if (!result) {
            SDL_OpenHarmonyLockActivityMutex();
            if (!SDL_OpenHarmonyHasValidSurface() && window->internal) {
                OPENHARMONY_GLES_SyncSurfaceLocked(_this, window);
                result = true;
            }
            SDL_OpenHarmonyUnlockActivityMutex();
        }
    }

    if (pinned_win) {
        OH_NativeWindow_NativeObjectUnreference(pinned_win);
    }

    return result;
}]=]
[=[static void OPENHARMONY_GLES_UpdateCurrentGLState(SDL_VideoDevice *_this, SDL_Window *window, SDL_GLContext context)
{
    if (!_this) {
        return;
    }
    _this->current_glwin = window;
    _this->current_glctx = context;
    SDL_SetTLS(&_this->current_glwin_tls, window, NULL);
    SDL_SetTLS(&_this->current_glctx_tls, context, NULL);
}

void OPENHARMONY_GLES_SyncSurfaceLocked(SDL_VideoDevice *_this, SDL_Window *window)
{
    if (!window || !window->internal || !(window->flags & SDL_WINDOW_OPENGL)) {
        return;
    }

    SDL_WindowData *data = window->internal;
    for (int pass = 0; pass < 2; pass++) {
        if (!SDL_OpenHarmonyHasValidSurface()) {
            EGLSurface old_surface = data->egl_surface;
            void *old_window = data->native_window;
            if (old_surface != EGL_NO_SURFACE) {
                data->egl_surface = EGL_NO_SURFACE;
                data->backup_done = true;
            }
            data->native_window = NULL;
            data->native_xcomponent = NULL;
            if (old_surface != EGL_NO_SURFACE || old_window != NULL) {
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_SURFACE_POINTER, EGL_NO_SURFACE);
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, NULL);
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, NULL);
                SDL_OpenHarmonyUnlockActivityMutex();
                SDL_GLContext cur_ctx = NULL;
                int interval = 0;
                bool got_interval = false;
                if (old_surface != EGL_NO_SURFACE) {
                    cur_ctx = SDL_GL_GetCurrentContext();
                    got_interval = SDL_EGL_GetSwapInterval(_this, &interval);
                    SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
                    OPENHARMONY_GLES_UpdateCurrentGLState(_this, NULL, NULL);
                    SDL_EGL_DestroySurface(_this, old_surface);
                }
                if (old_window) {
                    OH_NativeWindow_NativeObjectUnreference(old_window);
                }
                SDL_OpenHarmonyLockActivityMutex();
                if (cur_ctx) {
                    data->egl_context = (EGLContext) cur_ctx;
                }
                if (got_interval) {
                    data->has_swap_interval = 1;
                    data->swap_interval = interval;
                }
            }
            if (!SDL_OpenHarmonyHasValidSurface()) {
                return;
            }
            continue;
        }

        if (SDL_OpenHarmonyIsInBackground()) {
            return;
        }

        void *cur_xcomp = NULL;
        void *cur_window = NULL;
        SDL_OpenHarmonyGetNativeWindowPointersLocked(&cur_xcomp, &cur_window);
        const bool surface_changed = SDL_OpenHarmonyConsumeSurfaceChanged();
        if (!cur_window || (data->egl_surface != EGL_NO_SURFACE && !surface_changed && data->native_window == cur_window)) {
            return;
        }

        EGLSurface old_surface = data->egl_surface;
        void *old_window = NULL;
        void *target_window = cur_window;
        void *target_xcomp = cur_xcomp;

        data->egl_surface = EGL_NO_SURFACE;
        if (data->native_window != target_window) {
            old_window = data->native_window;
            data->native_window = target_window;
            OH_NativeWindow_NativeObjectReference(target_window);
            data->native_xcomponent = target_xcomp;
        }
        SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, data->native_xcomponent);
        SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, data->native_window);
        SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_SURFACE_POINTER, EGL_NO_SURFACE);

        const bool was_backup = data->backup_done;
        EGLContext saved_ctx = data->egl_context;
        const int has_swap_interval = data->has_swap_interval;
        const int swap_interval = data->swap_interval;

        SDL_OpenHarmonyUnlockActivityMutex();

        EGLContext prev_ctx = was_backup ? saved_ctx : (EGLContext) SDL_GL_GetCurrentContext();
        if (old_surface != EGL_NO_SURFACE) {
            SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
            OPENHARMONY_GLES_UpdateCurrentGLState(_this, NULL, NULL);
            SDL_EGL_DestroySurface(_this, old_surface);
        }
        if (old_window) {
            OH_NativeWindow_NativeObjectUnreference(old_window);
        }

        EGLSurface new_surface = SDL_EGL_CreateSurface(_this, window, (NativeWindowType) target_window);
        bool rebind_ok = true;
        if (new_surface != EGL_NO_SURFACE) {
            if (prev_ctx) {
                rebind_ok = SDL_EGL_MakeCurrent(_this, new_surface, (SDL_GLContext) prev_ctx);
                if (rebind_ok) {
                    OPENHARMONY_GLES_UpdateCurrentGLState(_this, window, (SDL_GLContext) prev_ctx);
                } else {
                    SDL_LogWarn(SDL_LOG_CATEGORY_VIDEO,
                                "OpenHarmony: failed to rebind GL context on resumed surface: %s",
                                SDL_GetError());
                    SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
                    OPENHARMONY_GLES_UpdateCurrentGLState(_this, NULL, NULL);
                }
            }
            if (rebind_ok && has_swap_interval) {
                SDL_EGL_SetSwapInterval(_this, swap_interval);
            }
        }

        SDL_OpenHarmonyLockActivityMutex();

        void *post_xcomp = NULL;
        void *post_window = NULL;
        SDL_OpenHarmonyGetNativeWindowPointersLocked(&post_xcomp, &post_window);
        if (!SDL_OpenHarmonyHasValidSurface() || post_window != target_window) {
            if (new_surface != EGL_NO_SURFACE) {
                SDL_OpenHarmonyUnlockActivityMutex();
                if (prev_ctx) {
                    SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
                    OPENHARMONY_GLES_UpdateCurrentGLState(_this, NULL, NULL);
                }
                SDL_EGL_DestroySurface(_this, new_surface);
                SDL_OpenHarmonyLockActivityMutex();
            }
            data->egl_surface = EGL_NO_SURFACE;
            if (prev_ctx) {
                data->egl_context = prev_ctx;
            }
            data->backup_done = true;
            SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_SURFACE_POINTER, EGL_NO_SURFACE);
            if (!SDL_OpenHarmonyHasValidSurface()) {
                void *stale_win = data->native_window;
                data->native_window = NULL;
                data->native_xcomponent = NULL;
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_XCOMPONENT_POINTER, NULL);
                SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_WINDOW_POINTER, NULL);
                if (stale_win) {
                    SDL_OpenHarmonyUnlockActivityMutex();
                    OH_NativeWindow_NativeObjectUnreference(stale_win);
                    SDL_OpenHarmonyLockActivityMutex();
                }
                return;
            }
            continue;
        }

        data->egl_surface = new_surface;
        SDL_SetPointerProperty(SDL_GetWindowProperties(window), SDL_PROP_WINDOW_OPENHARMONY_SURFACE_POINTER, data->egl_surface);
        if (data->egl_surface != EGL_NO_SURFACE && rebind_ok) {
            data->backup_done = false;
        } else {
            if (prev_ctx) {
                data->egl_context = prev_ctx;
            }
            data->backup_done = true;
        }
        return;
    }
}

bool OPENHARMONY_GLES_MakeCurrent(SDL_VideoDevice *_this, SDL_Window *window, SDL_GLContext context)
{
    if (!window || !context) {
        return SDL_EGL_MakeCurrent(_this, NULL, NULL);
    }

    EGLSurface surf = EGL_NO_SURFACE;
    void *pinned_win = NULL;
    SDL_OpenHarmonyLockActivityMutex();
    OPENHARMONY_GLES_SyncSurfaceLocked(_this, window);
    SDL_WindowData *data = window->internal;
    if (!data || !SDL_OpenHarmonyHasValidSurface() || data->egl_surface == EGL_NO_SURFACE) {
        if (data && data->backup_done) {
            data->egl_context = (EGLContext) context;
            SDL_OpenHarmonyUnlockActivityMutex();
            return true;
        }
        SDL_OpenHarmonyUnlockActivityMutex();
        return SDL_EGL_MakeCurrent(_this, EGL_NO_SURFACE, NULL);
    }
    surf = data->egl_surface;
    pinned_win = data->native_window;
    if (pinned_win) {
        OH_NativeWindow_NativeObjectReference(pinned_win);
    }
    SDL_OpenHarmonyUnlockActivityMutex();

    bool result = SDL_EGL_MakeCurrent(_this, surf, context);

    if (result) {
        SDL_OpenHarmonyLockActivityMutex();
        if (window->internal && window->internal->egl_surface == surf) {
            window->internal->backup_done = false;
        }
        SDL_OpenHarmonyUnlockActivityMutex();
    }

    if (pinned_win) {
        OH_NativeWindow_NativeObjectUnreference(pinned_win);
    }
    return result;
}

SDL_GLContext OPENHARMONY_GLES_CreateContext(SDL_VideoDevice *_this, SDL_Window *window)
{
    SDL_GLContext result = NULL;
    if (!window || !window->internal) {
        SDL_SetError("Invalid OpenHarmony window");
        return NULL;
    }

    EGLSurface surf = EGL_NO_SURFACE;
    void *pinned_win = NULL;
    SDL_OpenHarmonyLockActivityMutex();
    OPENHARMONY_GLES_SyncSurfaceLocked(_this, window);
    if (window->internal && SDL_OpenHarmonyHasValidSurface() &&
        window->internal->egl_surface != EGL_NO_SURFACE) {
        surf = window->internal->egl_surface;
        pinned_win = window->internal->native_window;
        if (pinned_win) {
            OH_NativeWindow_NativeObjectReference(pinned_win);
        }
    }
    SDL_OpenHarmonyUnlockActivityMutex();

    if (surf != EGL_NO_SURFACE) {
        result = SDL_EGL_CreateContext(_this, surf);
    } else {
        SDL_SetError("OpenHarmony EGL surface is not available");
    }

    if (pinned_win) {
        OH_NativeWindow_NativeObjectUnreference(pinned_win);
    }
    return result;
}

bool OPENHARMONY_GLES_SwapWindow(SDL_VideoDevice *_this, SDL_Window *window)
{
    bool result = true;
    if (!window || !window->internal) {
        return false;
    }

    EGLSurface surf = EGL_NO_SURFACE;
    void *pinned_win = NULL;
    bool skip_swap = false;

    SDL_OpenHarmonyLockActivityMutex();
    OPENHARMONY_GLES_SyncSurfaceLocked(_this, window);

    if (SDL_OpenHarmonyIsInBackground() || !SDL_OpenHarmonyHasValidSurface()) {
        skip_swap = true;
    } else if (window->internal && window->internal->egl_surface != EGL_NO_SURFACE) {
        surf = window->internal->egl_surface;
        pinned_win = window->internal->native_window;
        if (pinned_win) {
            OH_NativeWindow_NativeObjectReference(pinned_win);
        }
    }
    SDL_OpenHarmonyUnlockActivityMutex();

    if (skip_swap) {
        SDL_Delay(16);
        return true;
    }

    if (surf != EGL_NO_SURFACE) {
        result = SDL_EGL_SwapBuffers(_this, surf);
        if (!result) {
            SDL_OpenHarmonyLockActivityMutex();
            if (!SDL_OpenHarmonyHasValidSurface() && window->internal) {
                OPENHARMONY_GLES_SyncSurfaceLocked(_this, window);
                result = true;
            }
            SDL_OpenHarmonyUnlockActivityMutex();
        }
    }

    if (pinned_win) {
        OH_NativeWindow_NativeObjectUnreference(pinned_win);
    }

    return result;
}]=])

sdl3_patch_exact("${ohos_opengl_c}" "Fix 7: Request EGL_WINDOW_BIT surface type in OPENHARMONY_GLES_LoadLibrary"
[=[bool OPENHARMONY_GLES_LoadLibrary(SDL_VideoDevice *_this, const char *path)
{
    return SDL_EGL_LoadLibrary(_this, path, EGL_DEFAULT_DISPLAY);
}]=]
[=[bool OPENHARMONY_GLES_LoadLibrary(SDL_VideoDevice *_this, const char *path)
{
    if (!SDL_EGL_LoadLibrary(_this, path, EGL_DEFAULT_DISPLAY)) {
        return false;
    }
    if (_this->egl_data) {
        _this->egl_data->egl_surfacetype = EGL_WINDOW_BIT;
    }
    return true;
}]=])

# ---------------------------------------------------------------------------
# 5b. src/video/SDL_egl.c (Fix 7: HarmonyOS EGL config selection, colorspace & surface fallback)
# ---------------------------------------------------------------------------
set(sdl_egl_c "${SOURCE_DIR}/src/video/SDL_egl.c")

sdl3_patch_exact("${sdl_egl_c}" "Fix 7: Include external_window.h in SDL_egl.c on OpenHarmony"
[=[#ifdef SDL_VIDEO_DRIVER_ANDROID
#include <android/native_window.h>
#include "../video/android/SDL_androidvideo.h"
#endif]=]
[=[#ifdef SDL_VIDEO_DRIVER_ANDROID
#include <android/native_window.h>
#include "../video/android/SDL_androidvideo.h"
#endif
#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
#include <native_window/external_window.h>
#endif]=])

sdl3_patch_exact("${sdl_egl_c}" "Fix 7: Prefer RGBA8888, avoid duplicate EGL_SURFACE_TYPE, require RGB buffer on OpenHarmony"
[=[    int i, j, best_bitdiff = -1, best_truecolor_bitdiff = -1;
    int truecolor_config_idx = -1;]=]
[=[    int i, j, best_bitdiff = -1, best_truecolor_bitdiff = -1;
    int truecolor_config_idx = -1;
#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
    int best_rgba_bitdiff = -1;
    int rgba_config_idx = -1;
#endif]=])

sdl3_patch_exact("${sdl_egl_c}" "Fix 7: Avoid duplicate EGL_SURFACE_TYPE and require EGL_RGB_BUFFER on OpenHarmony"
[=[    if (_this->egl_data->is_offscreen) {
        attribs[i++] = EGL_SURFACE_TYPE;
        attribs[i++] = EGL_PBUFFER_BIT;
    }

    attribs[i++] = EGL_RENDERABLE_TYPE;
    if (_this->gl_config.profile_mask == SDL_GL_CONTEXT_PROFILE_ES) {
#ifdef EGL_KHR_create_context
        if (_this->gl_config.major_version >= 3 &&
            SDL_EGL_HasExtension(_this, SDL_EGL_DISPLAY_EXTENSION, "EGL_KHR_create_context")) {
            attribs[i++] = EGL_OPENGL_ES3_BIT_KHR;
        } else
#endif
            if (_this->gl_config.major_version >= 2) {
            attribs[i++] = EGL_OPENGL_ES2_BIT;
        } else {
            attribs[i++] = EGL_OPENGL_ES_BIT;
        }
        _this->egl_data->eglBindAPI(EGL_OPENGL_ES_API);
    } else {
        attribs[i++] = EGL_OPENGL_BIT;
        _this->egl_data->eglBindAPI(EGL_OPENGL_API);
    }

    if (_this->egl_data->egl_surfacetype) {
        attribs[i++] = EGL_SURFACE_TYPE;
        attribs[i++] = _this->egl_data->egl_surfacetype;
    }]=]
[=[    if (_this->egl_data->is_offscreen) {
        attribs[i++] = EGL_SURFACE_TYPE;
        attribs[i++] = EGL_PBUFFER_BIT;
    } else if (_this->egl_data->egl_surfacetype) {
        attribs[i++] = EGL_SURFACE_TYPE;
        attribs[i++] = _this->egl_data->egl_surfacetype;
    }
#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
    if (!_this->gl_config.floatbuffers) {
        attribs[i++] = EGL_COLOR_BUFFER_TYPE;
        attribs[i++] = EGL_RGB_BUFFER;
    }
#endif

    attribs[i++] = EGL_RENDERABLE_TYPE;
    if (_this->gl_config.profile_mask == SDL_GL_CONTEXT_PROFILE_ES) {
#ifdef EGL_KHR_create_context
        if (_this->gl_config.major_version >= 3 &&
            SDL_EGL_HasExtension(_this, SDL_EGL_DISPLAY_EXTENSION, "EGL_KHR_create_context")) {
            attribs[i++] = EGL_OPENGL_ES3_BIT_KHR;
        } else
#endif
            if (_this->gl_config.major_version >= 2) {
            attribs[i++] = EGL_OPENGL_ES2_BIT;
        } else {
            attribs[i++] = EGL_OPENGL_ES_BIT;
        }
        _this->egl_data->eglBindAPI(EGL_OPENGL_ES_API);
    } else {
        attribs[i++] = EGL_OPENGL_BIT;
        _this->egl_data->eglBindAPI(EGL_OPENGL_API);
    }]=])

sdl3_patch_exact("${sdl_egl_c}" "Fix 7: Prefer RGBA8888 truecolor config over RGB888/RGBX888 on OpenHarmony"
[=[        _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, configs[i], EGL_RED_SIZE, &value);
        if (value == 8) {
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, configs[i], EGL_GREEN_SIZE, &value);
            if (value == 8) {
                _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, configs[i], EGL_BLUE_SIZE, &value);
                if (value == 8) {
                    is_truecolor = true;
                }
            }
        }

        for (j = 0; j < SDL_arraysize(attribs) - 1; j += 2) {
            if (attribs[j] == EGL_NONE) {
                break;
            }

            if (attribs[j + 1] != EGL_DONT_CARE && (attribs[j] == EGL_RED_SIZE ||
                                                    attribs[j] == EGL_GREEN_SIZE ||
                                                    attribs[j] == EGL_BLUE_SIZE ||
                                                    attribs[j] == EGL_ALPHA_SIZE ||
                                                    attribs[j] == EGL_DEPTH_SIZE ||
                                                    attribs[j] == EGL_STENCIL_SIZE)) {
                _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, configs[i], attribs[j], &value);
                bitdiff += value - attribs[j + 1]; // value is always >= attrib
            }
        }

        if ((bitdiff < best_bitdiff) || (best_bitdiff == -1)) {
            _this->egl_data->egl_config = configs[i];
            best_bitdiff = bitdiff;
        }

        if (is_truecolor && ((bitdiff < best_truecolor_bitdiff) || (best_truecolor_bitdiff == -1))) {
            truecolor_config_idx = i;
            best_truecolor_bitdiff = bitdiff;
        }
    }

#define FAVOR_TRUECOLOR 1
#if FAVOR_TRUECOLOR
    /* Some apps request a low color depth, either because they _assume_
       they'll get a larger one but don't want to fail if only smaller ones
       are available, or they just never called SDL_GL_SetAttribute at all and
       got a tiny default. For these cases, a game that would otherwise run
       at 24-bit color might get dithered down to something smaller, which is
       worth avoiding. If the app requested <= 16 bit color and an exact 24-bit
       match is available, favor that. Otherwise, we look for the closest
       match. Note that while the API promises what you request _or better_,
       it's feasible this can be disastrous for performance for custom software
       on small hardware that all expected to actually get 16-bit color. In this
       case, turn off FAVOR_TRUECOLOR (and maybe send a patch to make this more
       flexible). */
    if (((_this->gl_config.red_size + _this->gl_config.blue_size + _this->gl_config.green_size) <= 16)) {
        if (truecolor_config_idx != -1) {
            _this->egl_data->egl_config = configs[truecolor_config_idx];
        }
    }
#endif]=]
[=[#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
        bool is_rgba8888 = false;
#endif
        _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, configs[i], EGL_RED_SIZE, &value);
        if (value == 8) {
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, configs[i], EGL_GREEN_SIZE, &value);
            if (value == 8) {
                _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, configs[i], EGL_BLUE_SIZE, &value);
                if (value == 8) {
                    is_truecolor = true;
#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
                    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, configs[i], EGL_ALPHA_SIZE, &value);
                    if (value == 8) {
                        is_rgba8888 = true;
                    }
#endif
                }
            }
        }

        for (j = 0; j < SDL_arraysize(attribs) - 1; j += 2) {
            if (attribs[j] == EGL_NONE) {
                break;
            }

            if (attribs[j + 1] != EGL_DONT_CARE && (attribs[j] == EGL_RED_SIZE ||
                                                    attribs[j] == EGL_GREEN_SIZE ||
                                                    attribs[j] == EGL_BLUE_SIZE ||
                                                    attribs[j] == EGL_ALPHA_SIZE ||
                                                    attribs[j] == EGL_DEPTH_SIZE ||
                                                    attribs[j] == EGL_STENCIL_SIZE)) {
                _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, configs[i], attribs[j], &value);
                bitdiff += value - attribs[j + 1]; // value is always >= attrib
            }
        }

        if ((bitdiff < best_bitdiff) || (best_bitdiff == -1)) {
            _this->egl_data->egl_config = configs[i];
            best_bitdiff = bitdiff;
        }

        if (is_truecolor && ((bitdiff < best_truecolor_bitdiff) || (best_truecolor_bitdiff == -1))) {
            truecolor_config_idx = i;
            best_truecolor_bitdiff = bitdiff;
        }
#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
        if (is_rgba8888 && ((bitdiff < best_rgba_bitdiff) || (best_rgba_bitdiff == -1))) {
            rgba_config_idx = i;
            best_rgba_bitdiff = bitdiff;
        }
#endif
    }

#define FAVOR_TRUECOLOR 1
#if FAVOR_TRUECOLOR
    /* Some apps request a low color depth, either because they _assume_
       they'll get a larger one but don't want to fail if only smaller ones
       are available, or they just never called SDL_GL_SetAttribute at all and
       got a tiny default. For these cases, a game that would otherwise run
       at 24-bit color might get dithered down to something smaller, which is
       worth avoiding. If the app requested <= 16 bit color and an exact 24-bit
       match is available, favor that. Otherwise, we look for the closest
       match. Note that while the API promises what you request _or better_,
       it's feasible this can be disastrous for performance for custom software
       on small hardware that all expected to actually get 16-bit color. In this
       case, turn off FAVOR_TRUECOLOR (and maybe send a patch to make this more
       flexible). */
    if (((_this->gl_config.red_size + _this->gl_config.blue_size + _this->gl_config.green_size) <= 16)) {
#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
        if (rgba_config_idx != -1) {
            _this->egl_data->egl_config = configs[rgba_config_idx];
        } else
#endif
        if (truecolor_config_idx != -1) {
            _this->egl_data->egl_config = configs[truecolor_config_idx];
        }
    }
#endif]=])

sdl3_patch_exact_or_upgrade("${sdl_egl_c}" "Fix 7+9: HarmonyOS EGL window surface creation, preserve existing EGLConfig compatibility, colorspace guard & fallback configs"
[=[    EGLSurface surface;

    if (!SDL_EGL_ChooseConfig(_this)) {
        return EGL_NO_SURFACE;
    }

#ifdef SDL_VIDEO_DRIVER_ANDROID
    /* On Android, EGL_NATIVE_VISUAL_ID is an attribute of the EGLConfig that is
     * guaranteed to be accepted by ANativeWindow_setBuffersGeometry(). */
    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display,
                                        _this->egl_data->egl_config,
                                        EGL_NATIVE_VISUAL_ID, &format_wanted);

    // Format based on selected egl config.
    ANativeWindow_setBuffersGeometry(nw, 0, 0, format_wanted);
#endif

#ifdef SDL_VIDEO_DRIVER_QNX
    // Wayland is also a supported platform on QNX, so we need to be specific.
    if (SDL_strcmp(_this->name, "qnx") == 0) {
        int format = QNX_ChooseFormat(_this, _this->egl_data->egl_config);

        if (screen_set_window_property_iv(nw, SCREEN_PROPERTY_FORMAT, &format) < 0) {
            return EGL_NO_SURFACE;
        }
    }
#endif

#ifdef EGL_KHR_gl_colorspace
    if (SDL_EGL_HasExtension(_this, SDL_EGL_DISPLAY_EXTENSION, "EGL_KHR_gl_colorspace")) {
        const char *srgbhint = SDL_GetHint(SDL_HINT_OPENGL_FORCE_SRGB_FRAMEBUFFER);
        if (srgbhint && *srgbhint) {
            if (SDL_strcmp(srgbhint, "skip") == 0) {
                // don't set an attribute at all.
            } else {
                attribs[attr++] = EGL_GL_COLORSPACE_KHR;
                attribs[attr++] = SDL_GetStringBoolean(srgbhint, false) ? EGL_GL_COLORSPACE_SRGB_KHR : EGL_GL_COLORSPACE_LINEAR_KHR;
            }
        } else if (_this->gl_config.framebuffer_srgb_capable >= 0) {  // default behavior without the hint.
            attribs[attr++] = EGL_GL_COLORSPACE_KHR;
            attribs[attr++] = _this->gl_config.framebuffer_srgb_capable ? EGL_GL_COLORSPACE_SRGB_KHR : EGL_GL_COLORSPACE_LINEAR_KHR;
        }
    }
#endif

    int opaque_ext_idx = -1;

#ifdef EGL_EXT_present_opaque
    if (SDL_EGL_HasExtension(_this, SDL_EGL_DISPLAY_EXTENSION, "EGL_EXT_present_opaque")) {
        opaque_ext_idx = attr;
        bool allow_transparent = false;
        if (window && (window->flags & SDL_WINDOW_TRANSPARENT)) {
            allow_transparent = true;
        }
        attribs[attr++] = EGL_PRESENT_OPAQUE_EXT;
        attribs[attr++] = allow_transparent ? EGL_FALSE : EGL_TRUE;
    }
#endif

    if (_this->egl_surfaceattrib_callback) {
        const int maxAttribs = SDL_arraysize(attribs);
        EGLint *userAttribs, *userAttribP;
        userAttribs = _this->egl_surfaceattrib_callback(_this->egl_attrib_callback_userdata, _this->egl_data->egl_display, _this->egl_data->egl_config);
        if (!userAttribs) {
            _this->gl_config.driver_loaded = 0;
            *_this->gl_config.driver_path = '\0';
            SDL_SetError("EGL surface attribute callback returned NULL pointer");
            return EGL_NO_SURFACE;
        }

        for (userAttribP = userAttribs; *userAttribP != EGL_NONE;) {
            if (attr + 3 >= maxAttribs) {
                _this->gl_config.driver_loaded = 0;
                *_this->gl_config.driver_path = '\0';
                SDL_SetError("EGL surface attribute callback returned too many attributes");
                return EGL_NO_SURFACE;
            }
            attribs[attr++] = *userAttribP++;
            attribs[attr++] = *userAttribP++;
        }
        SDL_free(userAttribs);
    }

    attribs[attr++] = EGL_NONE;

    surface = _this->egl_data->eglCreateWindowSurface(_this->egl_data->egl_display, _this->egl_data->egl_config, nw, &attribs[0]);
    if (surface == EGL_NO_SURFACE) {
        // we had a report of Nvidia drivers that report EGL_BAD_ATTRIBUTE if you try to
        //  use EGL_PRESENT_OPAQUE_EXT, even when EGL_EXT_present_opaque is reported as available.
        //  If we used it, try a second time without this attribute.
        if ((_this->egl_data->eglGetError() == EGL_BAD_ATTRIBUTE) && (opaque_ext_idx >= 0)) {
            SDL_memmove(&attribs[opaque_ext_idx], &attribs[opaque_ext_idx + 2], sizeof (attribs[0]) * ((attr - opaque_ext_idx) - 2));
            surface = _this->egl_data->eglCreateWindowSurface(_this->egl_data->egl_display, _this->egl_data->egl_config, nw, &attribs[0]);
        }
    }

    if (surface == EGL_NO_SURFACE) {
        SDL_EGL_SetError("unable to create an EGL window surface", "eglCreateWindowSurface");
    }]=]
[=[    EGLSurface surface;

#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
    int32_t ohos_nw_format = 0;
    int32_t ohos_geo_h = 0;
    int32_t ohos_geo_w = 0;
    bool ohos_set_req_visual = false;
    if (nw) {
        int32_t fmt = 0;
        if (OH_NativeWindow_NativeWindowHandleOpt((OHNativeWindow *)nw, GET_FORMAT, &fmt) == 0 && fmt > 0) {
            ohos_nw_format = fmt;
            if (_this->egl_data && _this->egl_data->egl_required_visual_id == 0) {
                _this->egl_data->egl_required_visual_id = fmt;
                ohos_set_req_visual = true;
            }
        }
        (void)OH_NativeWindow_NativeWindowHandleOpt((OHNativeWindow *)nw, GET_BUFFER_GEOMETRY, &ohos_geo_h, &ohos_geo_w);
        if ((ohos_geo_w <= 0 || ohos_geo_h <= 0) && window && window->w > 0 && window->h > 0) {
            if (OH_NativeWindow_NativeWindowHandleOpt((OHNativeWindow *)nw, SET_BUFFER_GEOMETRY, (int32_t)window->w, (int32_t)window->h) == 0) {
                ohos_geo_w = (int32_t)window->w;
                ohos_geo_h = (int32_t)window->h;
            }
        }
    }
#endif

    if (!SDL_EGL_ChooseConfig(_this)) {
#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
        if (ohos_set_req_visual && _this->egl_data) {
            _this->egl_data->egl_required_visual_id = 0;
        }
#endif
        return EGL_NO_SURFACE;
    }
#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
    if (ohos_set_req_visual && _this->egl_data) {
        _this->egl_data->egl_required_visual_id = 0;
    }
#endif

#ifdef SDL_VIDEO_DRIVER_ANDROID
    /* On Android, EGL_NATIVE_VISUAL_ID is an attribute of the EGLConfig that is
     * guaranteed to be accepted by ANativeWindow_setBuffersGeometry(). */
    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display,
                                        _this->egl_data->egl_config,
                                        EGL_NATIVE_VISUAL_ID, &format_wanted);

    // Format based on selected egl config.
    ANativeWindow_setBuffersGeometry(nw, 0, 0, format_wanted);
#endif

#ifdef SDL_VIDEO_DRIVER_QNX
    // Wayland is also a supported platform on QNX, so we need to be specific.
    if (SDL_strcmp(_this->name, "qnx") == 0) {
        int format = QNX_ChooseFormat(_this, _this->egl_data->egl_config);

        if (screen_set_window_property_iv(nw, SCREEN_PROPERTY_FORMAT, &format) < 0) {
            return EGL_NO_SURFACE;
        }
    }
#endif

#ifdef EGL_KHR_gl_colorspace
    if (SDL_EGL_HasExtension(_this, SDL_EGL_DISPLAY_EXTENSION, "EGL_KHR_gl_colorspace")) {
        const char *srgbhint = SDL_GetHint(SDL_HINT_OPENGL_FORCE_SRGB_FRAMEBUFFER);
        if (srgbhint && *srgbhint) {
            if (SDL_strcmp(srgbhint, "skip") == 0) {
                // don't set an attribute at all.
            } else {
                attribs[attr++] = EGL_GL_COLORSPACE_KHR;
                attribs[attr++] = SDL_GetStringBoolean(srgbhint, false) ? EGL_GL_COLORSPACE_SRGB_KHR : EGL_GL_COLORSPACE_LINEAR_KHR;
            }
#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
        } else if (_this->gl_config.framebuffer_srgb_capable > 0) {
            // OpenHarmony's EglWrapperDisplay hardcodes EGL_KHR_gl_colorspace while forwarding
            // EGL_GL_COLORSPACE_LINEAR_KHR directly to vendor GPU drivers that may reject it.
            // Omit the attribute for default linear surfaces (matching HarmonyOS NDK practice).
            attribs[attr++] = EGL_GL_COLORSPACE_KHR;
            attribs[attr++] = EGL_GL_COLORSPACE_SRGB_KHR;
        }
#else
        } else if (_this->gl_config.framebuffer_srgb_capable >= 0) {  // default behavior without the hint.
            attribs[attr++] = EGL_GL_COLORSPACE_KHR;
            attribs[attr++] = _this->gl_config.framebuffer_srgb_capable ? EGL_GL_COLORSPACE_SRGB_KHR : EGL_GL_COLORSPACE_LINEAR_KHR;
        }
#endif
    }
#endif

    int opaque_ext_idx = -1;

#ifdef EGL_EXT_present_opaque
    if (SDL_EGL_HasExtension(_this, SDL_EGL_DISPLAY_EXTENSION, "EGL_EXT_present_opaque")) {
        opaque_ext_idx = attr;
        bool allow_transparent = false;
        if (window && (window->flags & SDL_WINDOW_TRANSPARENT)) {
            allow_transparent = true;
        }
        attribs[attr++] = EGL_PRESENT_OPAQUE_EXT;
        attribs[attr++] = allow_transparent ? EGL_FALSE : EGL_TRUE;
    }
#endif

    if (_this->egl_surfaceattrib_callback) {
        const int maxAttribs = SDL_arraysize(attribs);
        EGLint *userAttribs, *userAttribP;
        userAttribs = _this->egl_surfaceattrib_callback(_this->egl_attrib_callback_userdata, _this->egl_data->egl_display, _this->egl_data->egl_config);
        if (!userAttribs) {
            _this->gl_config.driver_loaded = 0;
            *_this->gl_config.driver_path = '\0';
            SDL_SetError("EGL surface attribute callback returned NULL pointer");
            return EGL_NO_SURFACE;
        }

        for (userAttribP = userAttribs; *userAttribP != EGL_NONE;) {
            if (attr + 3 >= maxAttribs) {
                _this->gl_config.driver_loaded = 0;
                *_this->gl_config.driver_path = '\0';
                SDL_SetError("EGL surface attribute callback returned too many attributes");
                return EGL_NO_SURFACE;
            }
            attribs[attr++] = *userAttribP++;
            attribs[attr++] = *userAttribP++;
        }
        SDL_free(userAttribs);
    }

    attribs[attr++] = EGL_NONE;

    EGLint first_err = EGL_SUCCESS;
    EGLint last_err = EGL_SUCCESS;
    const EGLint *initial_attribs = (attr > 1) ? &attribs[0] : NULL;

    surface = _this->egl_data->eglCreateWindowSurface(_this->egl_data->egl_display, _this->egl_data->egl_config, nw, initial_attribs);
    if (surface == EGL_NO_SURFACE) {
        first_err = _this->egl_data->eglGetError();
        last_err = first_err;
        // we had a report of Nvidia drivers that report EGL_BAD_ATTRIBUTE if you try to
        //  use EGL_PRESENT_OPAQUE_EXT, even when EGL_EXT_present_opaque is reported as available.
        //  If we used it, try a second time without this attribute.
        if ((first_err == EGL_BAD_ATTRIBUTE) && (opaque_ext_idx >= 0)) {
            SDL_memmove(&attribs[opaque_ext_idx], &attribs[opaque_ext_idx + 2], sizeof (attribs[0]) * ((attr - opaque_ext_idx) - 2));
            attr -= 2;
            surface = _this->egl_data->eglCreateWindowSurface(_this->egl_data->egl_display, _this->egl_data->egl_config, nw, (attr > 1) ? &attribs[0] : NULL);
            if (surface == EGL_NO_SURFACE) {
                last_err = _this->egl_data->eglGetError();
            }
        }
        // Retry with NULL (no optional window surface attributes) if any optional attributes were supplied.
        if (surface == EGL_NO_SURFACE && attr > 1) {
            surface = _this->egl_data->eglCreateWindowSurface(_this->egl_data->egl_display, _this->egl_data->egl_config, nw, NULL);
            if (surface == EGL_NO_SURFACE) {
                last_err = _this->egl_data->eglGetError();
            }
        }
#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
        if (surface == EGL_NO_SURFACE && nw) {
#ifdef EGL_KHR_create_context
            const EGLint want_renderable =
                (_this->gl_config.profile_mask == SDL_GL_CONTEXT_PROFILE_ES &&
                 _this->gl_config.major_version >= 3 &&
                 SDL_EGL_HasExtension(_this, SDL_EGL_DISPLAY_EXTENSION, "EGL_KHR_create_context"))
                    ? EGL_OPENGL_ES3_BIT_KHR
                    : EGL_OPENGL_ES2_BIT;
#else
            const EGLint want_renderable = EGL_OPENGL_ES2_BIT;
#endif
            const EGLint fb_rgba_primary[] = {
                EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                EGL_COLOR_BUFFER_TYPE, EGL_RGB_BUFFER,
                EGL_RED_SIZE, 8,
                EGL_GREEN_SIZE, 8,
                EGL_BLUE_SIZE, 8,
                EGL_ALPHA_SIZE, 8,
                EGL_RENDERABLE_TYPE, want_renderable,
                EGL_NONE
            };
            const EGLint fb_rgba_es2[] = {
                EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                EGL_COLOR_BUFFER_TYPE, EGL_RGB_BUFFER,
                EGL_RED_SIZE, 8,
                EGL_GREEN_SIZE, 8,
                EGL_BLUE_SIZE, 8,
                EGL_ALPHA_SIZE, 8,
                EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                EGL_NONE
            };
            const EGLint fb_any_es2[] = {
                EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                EGL_NONE
            };
            const EGLint *const queries[] = { fb_rgba_primary, fb_rgba_es2, fb_any_es2 };
            for (size_t q = 0; q < SDL_arraysize(queries) && surface == EGL_NO_SURFACE; q++) {
                EGLConfig fb_configs[64];
                EGLint fb_count = 0;
                if (_this->egl_data->eglChooseConfig(_this->egl_data->egl_display, queries[q],
                                                     fb_configs, (EGLint)SDL_arraysize(fb_configs), &fb_count) == EGL_TRUE &&
                    fb_count > 0) {
                    for (EGLint ci = 0; ci < fb_count && surface == EGL_NO_SURFACE; ci++) {
                        if (fb_configs[ci] == _this->egl_data->egl_config) {
                            continue;
                        }
                        surface = _this->egl_data->eglCreateWindowSurface(_this->egl_data->egl_display, fb_configs[ci], nw, NULL);
                        if (surface != EGL_NO_SURFACE) {
                            _this->egl_data->egl_config = fb_configs[ci];
                        } else {
                            last_err = _this->egl_data->eglGetError();
                        }
                    }
                }
            }
            if (surface == EGL_NO_SURFACE) {
                EGLint cfg_visual = 0;
                _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_NATIVE_VISUAL_ID, &cfg_visual);
                if (cfg_visual > 0 && cfg_visual != ohos_nw_format) {
                    if (OH_NativeWindow_NativeWindowHandleOpt((OHNativeWindow *)nw, SET_FORMAT, (int32_t)cfg_visual) == 0) {
                        surface = _this->egl_data->eglCreateWindowSurface(_this->egl_data->egl_display, _this->egl_data->egl_config, nw, NULL);
                        if (surface == EGL_NO_SURFACE) {
                            last_err = _this->egl_data->eglGetError();
                            if (ohos_nw_format > 0) {
                                (void)OH_NativeWindow_NativeWindowHandleOpt((OHNativeWindow *)nw, SET_FORMAT, ohos_nw_format);
                            }
                        }
                    }
                }
            }
        }
#endif
    }

    if (surface == EGL_NO_SURFACE) {
#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
        EGLint c_id = 0, c_r = 0, c_g = 0, c_b = 0, c_a = 0, c_d = 0, c_st = 0, c_rt = 0, c_vid = 0;
        if (_this->egl_data && _this->egl_data->egl_config) {
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_CONFIG_ID, &c_id);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_RED_SIZE, &c_r);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_GREEN_SIZE, &c_g);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_BLUE_SIZE, &c_b);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_ALPHA_SIZE, &c_a);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_DEPTH_SIZE, &c_d);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_SURFACE_TYPE, &c_st);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_RENDERABLE_TYPE, &c_rt);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_NATIVE_VISUAL_ID, &c_vid);
        }
        const char *first_name = SDL_EGL_GetErrorName(first_err);
        const char *last_name = SDL_EGL_GetErrorName(last_err);
        SDL_SetError(
            "unable to create an EGL window surface (eglCreateWindowSurface failed: first=%s(0x%x) last=%s(0x%x) nw=%s fmt=%d geo=%dx%d cfg=%d rgba=%d/%d/%d/%d d=%d st=0x%x rt=0x%x vid=%d)",
            first_name[0] ? first_name : "UNKNOWN", (unsigned int)first_err,
            last_name[0] ? last_name : "UNKNOWN", (unsigned int)last_err,
            nw ? "valid" : "null", (int)ohos_nw_format, (int)ohos_geo_w, (int)ohos_geo_h,
            (int)c_id, (int)c_r, (int)c_g, (int)c_b, (int)c_a, (int)c_d,
            (unsigned int)c_st, (unsigned int)c_rt, (int)c_vid);
#else
        SDL_EGL_SetErrorEx("unable to create an EGL window surface", "eglCreateWindowSurface", last_err);
#endif
    }]=]
[=[    EGLSurface surface;

#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
    const bool ohos_had_existing_config = (_this->egl_data && _this->egl_data->egl_config != NULL);
    int32_t ohos_nw_format = 0;
    int32_t ohos_geo_h = 0;
    int32_t ohos_geo_w = 0;
    bool ohos_set_req_visual = false;
    if (nw) {
        int32_t fmt = 0;
        if (OH_NativeWindow_NativeWindowHandleOpt((OHNativeWindow *)nw, GET_FORMAT, &fmt) == 0 && fmt > 0) {
            ohos_nw_format = fmt;
            if (!ohos_had_existing_config && _this->egl_data && _this->egl_data->egl_required_visual_id == 0) {
                _this->egl_data->egl_required_visual_id = fmt;
                ohos_set_req_visual = true;
            }
        }
        (void)OH_NativeWindow_NativeWindowHandleOpt((OHNativeWindow *)nw, GET_BUFFER_GEOMETRY, &ohos_geo_h, &ohos_geo_w);
        if ((ohos_geo_w <= 0 || ohos_geo_h <= 0) && window && window->w > 0 && window->h > 0) {
            if (OH_NativeWindow_NativeWindowHandleOpt((OHNativeWindow *)nw, SET_BUFFER_GEOMETRY, (int32_t)window->w, (int32_t)window->h) == 0) {
                ohos_geo_w = (int32_t)window->w;
                ohos_geo_h = (int32_t)window->h;
            }
        }
    }
    if (!ohos_had_existing_config && !SDL_EGL_ChooseConfig(_this)) {
        if (ohos_set_req_visual && _this->egl_data) {
            _this->egl_data->egl_required_visual_id = 0;
        }
        return EGL_NO_SURFACE;
    }
    if (ohos_set_req_visual && _this->egl_data) {
        _this->egl_data->egl_required_visual_id = 0;
    }
#else
    if (!SDL_EGL_ChooseConfig(_this)) {
        return EGL_NO_SURFACE;
    }
#endif

#ifdef SDL_VIDEO_DRIVER_ANDROID
    /* On Android, EGL_NATIVE_VISUAL_ID is an attribute of the EGLConfig that is
     * guaranteed to be accepted by ANativeWindow_setBuffersGeometry(). */
    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display,
                                        _this->egl_data->egl_config,
                                        EGL_NATIVE_VISUAL_ID, &format_wanted);

    // Format based on selected egl config.
    ANativeWindow_setBuffersGeometry(nw, 0, 0, format_wanted);
#endif

#ifdef SDL_VIDEO_DRIVER_QNX
    // Wayland is also a supported platform on QNX, so we need to be specific.
    if (SDL_strcmp(_this->name, "qnx") == 0) {
        int format = QNX_ChooseFormat(_this, _this->egl_data->egl_config);

        if (screen_set_window_property_iv(nw, SCREEN_PROPERTY_FORMAT, &format) < 0) {
            return EGL_NO_SURFACE;
        }
    }
#endif

#ifdef EGL_KHR_gl_colorspace
    if (SDL_EGL_HasExtension(_this, SDL_EGL_DISPLAY_EXTENSION, "EGL_KHR_gl_colorspace")) {
        const char *srgbhint = SDL_GetHint(SDL_HINT_OPENGL_FORCE_SRGB_FRAMEBUFFER);
        if (srgbhint && *srgbhint) {
            if (SDL_strcmp(srgbhint, "skip") == 0) {
                // don't set an attribute at all.
            } else {
                attribs[attr++] = EGL_GL_COLORSPACE_KHR;
                attribs[attr++] = SDL_GetStringBoolean(srgbhint, false) ? EGL_GL_COLORSPACE_SRGB_KHR : EGL_GL_COLORSPACE_LINEAR_KHR;
            }
#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
        } else if (_this->gl_config.framebuffer_srgb_capable > 0) {
            // OpenHarmony's EglWrapperDisplay hardcodes EGL_KHR_gl_colorspace while forwarding
            // EGL_GL_COLORSPACE_LINEAR_KHR directly to vendor GPU drivers that may reject it.
            // Omit the attribute for default linear surfaces (matching HarmonyOS NDK practice).
            attribs[attr++] = EGL_GL_COLORSPACE_KHR;
            attribs[attr++] = EGL_GL_COLORSPACE_SRGB_KHR;
        }
#else
        } else if (_this->gl_config.framebuffer_srgb_capable >= 0) {  // default behavior without the hint.
            attribs[attr++] = EGL_GL_COLORSPACE_KHR;
            attribs[attr++] = _this->gl_config.framebuffer_srgb_capable ? EGL_GL_COLORSPACE_SRGB_KHR : EGL_GL_COLORSPACE_LINEAR_KHR;
        }
#endif
    }
#endif

    int opaque_ext_idx = -1;

#ifdef EGL_EXT_present_opaque
    if (SDL_EGL_HasExtension(_this, SDL_EGL_DISPLAY_EXTENSION, "EGL_EXT_present_opaque")) {
        opaque_ext_idx = attr;
        bool allow_transparent = false;
        if (window && (window->flags & SDL_WINDOW_TRANSPARENT)) {
            allow_transparent = true;
        }
        attribs[attr++] = EGL_PRESENT_OPAQUE_EXT;
        attribs[attr++] = allow_transparent ? EGL_FALSE : EGL_TRUE;
    }
#endif

    if (_this->egl_surfaceattrib_callback) {
        const int maxAttribs = SDL_arraysize(attribs);
        EGLint *userAttribs, *userAttribP;
        userAttribs = _this->egl_surfaceattrib_callback(_this->egl_attrib_callback_userdata, _this->egl_data->egl_display, _this->egl_data->egl_config);
        if (!userAttribs) {
            _this->gl_config.driver_loaded = 0;
            *_this->gl_config.driver_path = '\0';
            SDL_SetError("EGL surface attribute callback returned NULL pointer");
            return EGL_NO_SURFACE;
        }

        for (userAttribP = userAttribs; *userAttribP != EGL_NONE;) {
            if (attr + 3 >= maxAttribs) {
                _this->gl_config.driver_loaded = 0;
                *_this->gl_config.driver_path = '\0';
                SDL_SetError("EGL surface attribute callback returned too many attributes");
                return EGL_NO_SURFACE;
            }
            attribs[attr++] = *userAttribP++;
            attribs[attr++] = *userAttribP++;
        }
        SDL_free(userAttribs);
    }

    attribs[attr++] = EGL_NONE;

    EGLint first_err = EGL_SUCCESS;
    EGLint last_err = EGL_SUCCESS;
    const EGLint *initial_attribs = (attr > 1) ? &attribs[0] : NULL;

    surface = _this->egl_data->eglCreateWindowSurface(_this->egl_data->egl_display, _this->egl_data->egl_config, nw, initial_attribs);
    if (surface == EGL_NO_SURFACE) {
        first_err = _this->egl_data->eglGetError();
        last_err = first_err;
        // we had a report of Nvidia drivers that report EGL_BAD_ATTRIBUTE if you try to
        //  use EGL_PRESENT_OPAQUE_EXT, even when EGL_EXT_present_opaque is reported as available.
        //  If we used it, try a second time without this attribute.
        if ((first_err == EGL_BAD_ATTRIBUTE) && (opaque_ext_idx >= 0)) {
            SDL_memmove(&attribs[opaque_ext_idx], &attribs[opaque_ext_idx + 2], sizeof (attribs[0]) * ((attr - opaque_ext_idx) - 2));
            attr -= 2;
            surface = _this->egl_data->eglCreateWindowSurface(_this->egl_data->egl_display, _this->egl_data->egl_config, nw, (attr > 1) ? &attribs[0] : NULL);
            if (surface == EGL_NO_SURFACE) {
                last_err = _this->egl_data->eglGetError();
            }
        }
        // Retry with NULL (no optional window surface attributes) if any optional attributes were supplied.
        if (surface == EGL_NO_SURFACE && attr > 1) {
            surface = _this->egl_data->eglCreateWindowSurface(_this->egl_data->egl_display, _this->egl_data->egl_config, nw, NULL);
            if (surface == EGL_NO_SURFACE) {
                last_err = _this->egl_data->eglGetError();
            }
        }
#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
        if (surface == EGL_NO_SURFACE && nw) {
            // When recreating a surface for an already-selected EGLConfig (existing GL context),
            // try matching OHNativeWindow's buffer format to that config first before sweeping
            // alternate configs that might be incompatible with the live EGLContext.
            if (ohos_had_existing_config) {
                EGLint cfg_visual = 0;
                _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_NATIVE_VISUAL_ID, &cfg_visual);
                if (cfg_visual > 0 && cfg_visual != ohos_nw_format) {
                    if (OH_NativeWindow_NativeWindowHandleOpt((OHNativeWindow *)nw, SET_FORMAT, (int32_t)cfg_visual) == 0) {
                        surface = _this->egl_data->eglCreateWindowSurface(_this->egl_data->egl_display, _this->egl_data->egl_config, nw, NULL);
                        if (surface == EGL_NO_SURFACE) {
                            last_err = _this->egl_data->eglGetError();
                            if (ohos_nw_format > 0) {
                                (void)OH_NativeWindow_NativeWindowHandleOpt((OHNativeWindow *)nw, SET_FORMAT, ohos_nw_format);
                            }
                        }
                    }
                }
            }
            if (surface == EGL_NO_SURFACE) {
                EGLint orig_r = 0, orig_g = 0, orig_b = 0, orig_a = 0, orig_d = 0, orig_s = 0;
                if (ohos_had_existing_config) {
                    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_RED_SIZE, &orig_r);
                    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_GREEN_SIZE, &orig_g);
                    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_BLUE_SIZE, &orig_b);
                    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_ALPHA_SIZE, &orig_a);
                    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_DEPTH_SIZE, &orig_d);
                    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_STENCIL_SIZE, &orig_s);
                }
#ifdef EGL_KHR_create_context
                const EGLint want_renderable =
                    (_this->gl_config.profile_mask == SDL_GL_CONTEXT_PROFILE_ES &&
                     _this->gl_config.major_version >= 3 &&
                     SDL_EGL_HasExtension(_this, SDL_EGL_DISPLAY_EXTENSION, "EGL_KHR_create_context"))
                        ? EGL_OPENGL_ES3_BIT_KHR
                        : EGL_OPENGL_ES2_BIT;
#else
                const EGLint want_renderable = EGL_OPENGL_ES2_BIT;
#endif
                const EGLint fb_rgba_primary[] = {
                    EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                    EGL_COLOR_BUFFER_TYPE, EGL_RGB_BUFFER,
                    EGL_RED_SIZE, 8,
                    EGL_GREEN_SIZE, 8,
                    EGL_BLUE_SIZE, 8,
                    EGL_ALPHA_SIZE, 8,
                    EGL_RENDERABLE_TYPE, want_renderable,
                    EGL_NONE
                };
                const EGLint fb_rgba_es2[] = {
                    EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                    EGL_COLOR_BUFFER_TYPE, EGL_RGB_BUFFER,
                    EGL_RED_SIZE, 8,
                    EGL_GREEN_SIZE, 8,
                    EGL_BLUE_SIZE, 8,
                    EGL_ALPHA_SIZE, 8,
                    EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                    EGL_NONE
                };
                const EGLint fb_any_es2[] = {
                    EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
                    EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
                    EGL_NONE
                };
                const EGLint *const queries[] = { fb_rgba_primary, fb_rgba_es2, fb_any_es2 };
                // Pass 0 (when ohos_had_existing_config): prefer configs matching original RGBA/depth/stencil.
                // Pass 1: accept any working window config (checked MakeCurrent will trigger GL context recovery if incompatible).
                const int start_pass = ohos_had_existing_config ? 0 : 1;
                for (int compat_pass = start_pass; compat_pass < 2 && surface == EGL_NO_SURFACE; compat_pass++) {
                    for (size_t q = 0; q < SDL_arraysize(queries) && surface == EGL_NO_SURFACE; q++) {
                        EGLConfig fb_configs[64];
                        EGLint fb_count = 0;
                        if (_this->egl_data->eglChooseConfig(_this->egl_data->egl_display, queries[q],
                                                             fb_configs, (EGLint)SDL_arraysize(fb_configs), &fb_count) == EGL_TRUE &&
                            fb_count > 0) {
                            for (EGLint ci = 0; ci < fb_count && surface == EGL_NO_SURFACE; ci++) {
                                if (fb_configs[ci] == _this->egl_data->egl_config) {
                                    continue;
                                }
                                if (compat_pass == 0) {
                                    EGLint cr = 0, cg = 0, cb = 0, ca = 0, cd = 0, cs = 0;
                                    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, fb_configs[ci], EGL_RED_SIZE, &cr);
                                    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, fb_configs[ci], EGL_GREEN_SIZE, &cg);
                                    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, fb_configs[ci], EGL_BLUE_SIZE, &cb);
                                    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, fb_configs[ci], EGL_ALPHA_SIZE, &ca);
                                    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, fb_configs[ci], EGL_DEPTH_SIZE, &cd);
                                    _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, fb_configs[ci], EGL_STENCIL_SIZE, &cs);
                                    if (cr != orig_r || cg != orig_g || cb != orig_b || ca != orig_a || cd != orig_d || cs != orig_s) {
                                        continue;
                                    }
                                }
                                surface = _this->egl_data->eglCreateWindowSurface(_this->egl_data->egl_display, fb_configs[ci], nw, NULL);
                                if (surface != EGL_NO_SURFACE) {
                                    _this->egl_data->egl_config = fb_configs[ci];
                                } else {
                                    last_err = _this->egl_data->eglGetError();
                                }
                            }
                        }
                    }
                }
            }
            if (surface == EGL_NO_SURFACE && !ohos_had_existing_config) {
                EGLint cfg_visual = 0;
                _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_NATIVE_VISUAL_ID, &cfg_visual);
                if (cfg_visual > 0 && cfg_visual != ohos_nw_format) {
                    if (OH_NativeWindow_NativeWindowHandleOpt((OHNativeWindow *)nw, SET_FORMAT, (int32_t)cfg_visual) == 0) {
                        surface = _this->egl_data->eglCreateWindowSurface(_this->egl_data->egl_display, _this->egl_data->egl_config, nw, NULL);
                        if (surface == EGL_NO_SURFACE) {
                            last_err = _this->egl_data->eglGetError();
                            if (ohos_nw_format > 0) {
                                (void)OH_NativeWindow_NativeWindowHandleOpt((OHNativeWindow *)nw, SET_FORMAT, ohos_nw_format);
                            }
                        }
                    }
                }
            }
        }
#endif
    }

    if (surface == EGL_NO_SURFACE) {
#ifdef SDL_VIDEO_DRIVER_OPENHARMONY
        EGLint c_id = 0, c_r = 0, c_g = 0, c_b = 0, c_a = 0, c_d = 0, c_st = 0, c_rt = 0, c_vid = 0;
        if (_this->egl_data && _this->egl_data->egl_config) {
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_CONFIG_ID, &c_id);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_RED_SIZE, &c_r);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_GREEN_SIZE, &c_g);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_BLUE_SIZE, &c_b);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_ALPHA_SIZE, &c_a);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_DEPTH_SIZE, &c_d);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_SURFACE_TYPE, &c_st);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_RENDERABLE_TYPE, &c_rt);
            _this->egl_data->eglGetConfigAttrib(_this->egl_data->egl_display, _this->egl_data->egl_config, EGL_NATIVE_VISUAL_ID, &c_vid);
        }
        const char *first_name = SDL_EGL_GetErrorName(first_err);
        const char *last_name = SDL_EGL_GetErrorName(last_err);
        SDL_SetError(
            "unable to create an EGL window surface (eglCreateWindowSurface failed: first=%s(0x%x) last=%s(0x%x) nw=%s fmt=%d geo=%dx%d cfg=%d rgba=%d/%d/%d/%d d=%d st=0x%x rt=0x%x vid=%d)",
            first_name[0] ? first_name : "UNKNOWN", (unsigned int)first_err,
            last_name[0] ? last_name : "UNKNOWN", (unsigned int)last_err,
            nw ? "valid" : "null", (int)ohos_nw_format, (int)ohos_geo_w, (int)ohos_geo_h,
            (int)c_id, (int)c_r, (int)c_g, (int)c_b, (int)c_a, (int)c_d,
            (unsigned int)c_st, (unsigned int)c_rt, (int)c_vid);
#else
        SDL_EGL_SetErrorEx("unable to create an EGL window surface", "eglCreateWindowSurface", last_err);
#endif
    }]=])

# ---------------------------------------------------------------------------
# 6. src/video/openharmony/SDL_openharmonyevents.c (Fix 4 + Fix 5 + Fix 6)
# ---------------------------------------------------------------------------
set(ohos_events_c "${SOURCE_DIR}/src/video/openharmony/SDL_openharmonyevents.c")

sdl3_patch_exact("${ohos_events_c}" "Fix 4+5: Include SDL_openharmonyvideo.h and SDL_openharmonyopengl.h"
[=[#include "SDL_openharmonywindow.h"]=]
[=[#include "SDL_openharmonyvideo.h"
#include "SDL_openharmonyopengl.h"
#include "SDL_openharmonywindow.h"]=])

sdl3_patch_exact("${ohos_events_c}" "Fix 6: Include SDL_windowevents_c.h in SDL_openharmonyevents.c"
[=[#include "SDL_openharmonyvideo.h"
#include "SDL_openharmonyopengl.h"
#include "SDL_openharmonywindow.h"]=]
[=[#include "SDL_openharmonyvideo.h"
#include "SDL_openharmonyopengl.h"
#include "SDL_openharmonywindow.h"
#include "../../events/SDL_windowevents_c.h"]=])

sdl3_patch_optional_replace("${ohos_events_c}"
[=[void SDL_OpenHarmonyDispatchTouchEvent(void *component, void *window)
{
    if (!OPENHARMONY_Window) {
        return;
    }
    OH_NativeXComponent *xcomponent = (OH_NativeXComponent *) component;]=]
[=[void SDL_OpenHarmonyDispatchTouchEvent(void *component, void *window)
{
    OH_NativeXComponent *xcomponent = (OH_NativeXComponent *) component;]=])

sdl3_patch_exact_or_upgrade2("${ohos_events_c}" "Fix 4+5+6+8: Lock activity mutex & record last pointer position in DispatchTouchEvent"
[=[    const float normalized_x = OPENHARMONY_Window->w ? (event.x / ((float) OPENHARMONY_Window->w)) : 0.0f;
    const float normalized_y = OPENHARMONY_Window->h ? (event.y / ((float) OPENHARMONY_Window->h)) : 0.0f;

    if (tooltype == OH_NATIVEXCOMPONENT_TOOL_TYPE_FINGER) {
        const SDL_TouchID touchid = (SDL_TouchID)(((uintptr_t)event.deviceId) + 1);
        SDL_AddTouch(touchid, SDL_TOUCH_DEVICE_DIRECT, NULL);
        if (sdleventtype == SDL_EVENT_FINGER_MOTION) {
            SDL_SendTouchMotion((Uint64) event.timeStamp, touchid, (SDL_FingerID)(((uintptr_t)event.id)+1), OPENHARMONY_Window, normalized_x, normalized_y, event.force);
        } else {
            SDL_SendTouch((Uint64) event.timeStamp, touchid, (SDL_FingerID)(((uintptr_t)event.id)+1), OPENHARMONY_Window, sdleventtype, normalized_x, normalized_y, event.force);
        }
        return;
    }]=]
[=[    SDL_OpenHarmonyLockActivityMutex();
    if (!OPENHARMONY_Window) {
        SDL_OpenHarmonyUnlockActivityMutex();
        return;
    }

    const float normalized_x = OPENHARMONY_Window->w ? (event.x / ((float) OPENHARMONY_Window->w)) : 0.0f;
    const float normalized_y = OPENHARMONY_Window->h ? (event.y / ((float) OPENHARMONY_Window->h)) : 0.0f;

    if (tooltype == OH_NATIVEXCOMPONENT_TOOL_TYPE_FINGER) {
        const SDL_TouchID touchid = (SDL_TouchID)(((uintptr_t)event.deviceId) + 1);
        SDL_AddTouch(touchid, SDL_TOUCH_DEVICE_DIRECT, NULL);
        if (sdleventtype == SDL_EVENT_FINGER_MOTION) {
            SDL_SendTouchMotion((Uint64) event.timeStamp, touchid, (SDL_FingerID)(((uintptr_t)event.id)+1), OPENHARMONY_Window, normalized_x, normalized_y, event.force);
        } else {
            SDL_SendTouch((Uint64) event.timeStamp, touchid, (SDL_FingerID)(((uintptr_t)event.id)+1), OPENHARMONY_Window, sdleventtype, normalized_x, normalized_y, event.force);
        }
        SDL_OpenHarmonyUnlockActivityMutex();
        return;
    }
    SDL_OpenHarmonyUnlockActivityMutex();]=]
[=[    if (tooltype != OH_NATIVEXCOMPONENT_TOOL_TYPE_FINGER) {
        return;
    }

    SDL_OpenHarmonyLockActivityMutex();
    if (!OPENHARMONY_Window) {
        SDL_OpenHarmonyUnlockActivityMutex();
        return;
    }

    const float normalized_x = OPENHARMONY_Window->w ? (event.x / ((float) OPENHARMONY_Window->w)) : 0.0f;
    const float normalized_y = OPENHARMONY_Window->h ? (event.y / ((float) OPENHARMONY_Window->h)) : 0.0f;
    const SDL_TouchID touchid = (SDL_TouchID)(((uintptr_t)event.deviceId) + 1);
    SDL_AddTouch(touchid, SDL_TOUCH_DEVICE_DIRECT, NULL);
    if (sdleventtype == SDL_EVENT_FINGER_MOTION) {
        SDL_SendTouchMotion((Uint64) event.timeStamp, touchid, (SDL_FingerID)(((uintptr_t)event.id)+1), OPENHARMONY_Window, normalized_x, normalized_y, event.force);
    } else {
        SDL_SendTouch((Uint64) event.timeStamp, touchid, (SDL_FingerID)(((uintptr_t)event.id)+1), OPENHARMONY_Window, sdleventtype, normalized_x, normalized_y, event.force);
    }
    SDL_OpenHarmonyUnlockActivityMutex();
    return;]=]
[=[    if (tooltype != OH_NATIVEXCOMPONENT_TOOL_TYPE_FINGER) {
        return;
    }

    SDL_OpenHarmonyLockActivityMutex();
    if (!OPENHARMONY_Window) {
        SDL_OpenHarmonyUnlockActivityMutex();
        return;
    }

    SDL_OpenHarmonySetLastPointerPosition((int) event.x, (int) event.y);
    const float normalized_x = OPENHARMONY_Window->w ? (event.x / ((float) OPENHARMONY_Window->w)) : 0.0f;
    const float normalized_y = OPENHARMONY_Window->h ? (event.y / ((float) OPENHARMONY_Window->h)) : 0.0f;
    const SDL_TouchID touchid = (SDL_TouchID)(((uintptr_t)event.deviceId) + 1);
    SDL_AddTouch(touchid, SDL_TOUCH_DEVICE_DIRECT, NULL);
    if (sdleventtype == SDL_EVENT_FINGER_MOTION) {
        SDL_SendTouchMotion((Uint64) event.timeStamp, touchid, (SDL_FingerID)(((uintptr_t)event.id)+1), OPENHARMONY_Window, normalized_x, normalized_y, event.force);
    } else {
        SDL_SendTouch((Uint64) event.timeStamp, touchid, (SDL_FingerID)(((uintptr_t)event.id)+1), OPENHARMONY_Window, sdleventtype, normalized_x, normalized_y, event.force);
    }
    SDL_OpenHarmonyUnlockActivityMutex();
    return;]=])

sdl3_patch_exact_or_upgrade2("${ohos_events_c}" "Fix 4+6+8: Mutex-guarded null check, pointer tracking and disable mouse debug log in SDL_OpenHarmonyDispatchMouseEvent"
[=[void SDL_OpenHarmonyDispatchMouseEvent(void *component, void *window)
{
    OH_NativeXComponent *xcomponent = (OH_NativeXComponent *) component;
    OH_NativeXComponent_MouseEvent event;
    if (OH_NativeXComponent_GetMouseEvent(xcomponent, window, &event) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS) {
        return;  // oh well.
    }

#if 1
    SDL_Log("MOUSE EVENT! screenX=%f screenY=%f x=%f y=%f timestamp=%lld action=%d button=0x%X", event.screenX, event.screenY, event.x, event.y, (long long) event.timestamp, (int) event.action, (unsigned int) event.button);
#endif

    const SDL_MouseID mouseid = SDL_DEFAULT_MOUSE_ID;  // !!! FIXME: should this be SDL_GLOBAL_MOUSE_ID or SDL_DEFAULT_MOUSE_ID?
    bool down = false;
    switch (event.action) {
        case OH_NATIVEXCOMPONENT_MOUSE_PRESS:
            down = true;
            SDL_FALLTHROUGH;
        case OH_NATIVEXCOMPONENT_MOUSE_RELEASE:
            // these are bitmasks, so while I _assume_ you won't see more than one button per event, check them all separately, just in case.
            #define CHECK_BUTTON(ohos, sdl) if (event.button & OH_NATIVEXCOMPONENT_##ohos##_BUTTON) { SDL_SendMouseButton((Uint64) event.timestamp, OPENHARMONY_Window, mouseid, SDL_BUTTON_##sdl, down); }
            CHECK_BUTTON(LEFT, LEFT);
            CHECK_BUTTON(RIGHT, RIGHT);
            CHECK_BUTTON(MIDDLE, MIDDLE);
            CHECK_BUTTON(BACK, X1);
            CHECK_BUTTON(FORWARD, X2);
            #undef CHECK_BUTTON
            break;

        case OH_NATIVEXCOMPONENT_MOUSE_MOVE:
            SDL_SendMouseMotion((Uint64) event.timestamp, OPENHARMONY_Window, mouseid, false, event.x, event.y);
            break;

        default: break;  // nothing to do?
    }
}]=]
[=[void SDL_OpenHarmonyDispatchMouseEvent(void *component, void *window)
{
    if (!OPENHARMONY_Window) {
        return;
    }
    OH_NativeXComponent *xcomponent = (OH_NativeXComponent *) component;
    OH_NativeXComponent_MouseEvent event;
    if (OH_NativeXComponent_GetMouseEvent(xcomponent, window, &event) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS) {
        return;  // oh well.
    }

#if 0
    SDL_Log("MOUSE EVENT! screenX=%f screenY=%f x=%f y=%f timestamp=%lld action=%d button=0x%X", event.screenX, event.screenY, event.x, event.y, (long long) event.timestamp, (int) event.action, (unsigned int) event.button);
#endif

    SDL_OpenHarmonyLockActivityMutex();
    if (!OPENHARMONY_Window) {
        SDL_OpenHarmonyUnlockActivityMutex();
        return;
    }

    const SDL_MouseID mouseid = SDL_DEFAULT_MOUSE_ID;  // !!! FIXME: should this be SDL_GLOBAL_MOUSE_ID or SDL_DEFAULT_MOUSE_ID?
    bool down = false;
    switch (event.action) {
        case OH_NATIVEXCOMPONENT_MOUSE_PRESS:
            down = true;
            SDL_FALLTHROUGH;
        case OH_NATIVEXCOMPONENT_MOUSE_RELEASE:
            // these are bitmasks, so while I _assume_ you won't see more than one button per event, check them all separately, just in case.
            #define CHECK_BUTTON(ohos, sdl) if (event.button & OH_NATIVEXCOMPONENT_##ohos##_BUTTON) { SDL_SendMouseButton((Uint64) event.timestamp, OPENHARMONY_Window, mouseid, SDL_BUTTON_##sdl, down); }
            CHECK_BUTTON(LEFT, LEFT);
            CHECK_BUTTON(RIGHT, RIGHT);
            CHECK_BUTTON(MIDDLE, MIDDLE);
            CHECK_BUTTON(BACK, X1);
            CHECK_BUTTON(FORWARD, X2);
            #undef CHECK_BUTTON
            break;

        case OH_NATIVEXCOMPONENT_MOUSE_MOVE:
            SDL_SendMouseMotion((Uint64) event.timestamp, OPENHARMONY_Window, mouseid, false, event.x, event.y);
            break;

        default: break;  // nothing to do?
    }
    SDL_OpenHarmonyUnlockActivityMutex();
}]=]
[=[void SDL_OpenHarmonyDispatchMouseEvent(void *component, void *window)
{
    OH_NativeXComponent *xcomponent = (OH_NativeXComponent *) component;
    OH_NativeXComponent_MouseEvent event;
    if (OH_NativeXComponent_GetMouseEvent(xcomponent, window, &event) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS) {
        return;  // oh well.
    }

#if 0
    SDL_Log("MOUSE EVENT! screenX=%f screenY=%f x=%f y=%f timestamp=%lld action=%d button=0x%X", event.screenX, event.screenY, event.x, event.y, (long long) event.timestamp, (int) event.action, (unsigned int) event.button);
#endif

    SDL_OpenHarmonyLockActivityMutex();
    if (!OPENHARMONY_Window) {
        SDL_OpenHarmonyUnlockActivityMutex();
        return;
    }

    const SDL_MouseID mouseid = SDL_DEFAULT_MOUSE_ID;  // !!! FIXME: should this be SDL_GLOBAL_MOUSE_ID or SDL_DEFAULT_MOUSE_ID?
    bool down = false;
    switch (event.action) {
        case OH_NATIVEXCOMPONENT_MOUSE_PRESS:
            down = true;
            SDL_FALLTHROUGH;
        case OH_NATIVEXCOMPONENT_MOUSE_RELEASE:
            // these are bitmasks, so while I _assume_ you won't see more than one button per event, check them all separately, just in case.
            #define CHECK_BUTTON(ohos, sdl) if (event.button & OH_NATIVEXCOMPONENT_##ohos##_BUTTON) { SDL_SendMouseButton((Uint64) event.timestamp, OPENHARMONY_Window, mouseid, SDL_BUTTON_##sdl, down); }
            CHECK_BUTTON(LEFT, LEFT);
            CHECK_BUTTON(RIGHT, RIGHT);
            CHECK_BUTTON(MIDDLE, MIDDLE);
            CHECK_BUTTON(BACK, X1);
            CHECK_BUTTON(FORWARD, X2);
            #undef CHECK_BUTTON
            break;

        case OH_NATIVEXCOMPONENT_MOUSE_MOVE:
            SDL_SendMouseMotion((Uint64) event.timestamp, OPENHARMONY_Window, mouseid, false, event.x, event.y);
            break;

        default: break;  // nothing to do?
    }
    SDL_OpenHarmonyUnlockActivityMutex();
}]=]
[=[void SDL_OpenHarmonyDispatchMouseEvent(void *component, void *window)
{
    OH_NativeXComponent *xcomponent = (OH_NativeXComponent *) component;
    OH_NativeXComponent_MouseEvent event;
    if (OH_NativeXComponent_GetMouseEvent(xcomponent, window, &event) != OH_NATIVEXCOMPONENT_RESULT_SUCCESS) {
        return;  // oh well.
    }

#if 0
    SDL_Log("MOUSE EVENT! screenX=%f screenY=%f x=%f y=%f timestamp=%lld action=%d button=0x%X", event.screenX, event.screenY, event.x, event.y, (long long) event.timestamp, (int) event.action, (unsigned int) event.button);
#endif

    SDL_OpenHarmonyLockActivityMutex();
    if (!OPENHARMONY_Window) {
        SDL_OpenHarmonyUnlockActivityMutex();
        return;
    }

    SDL_OpenHarmonySetLastPointerPosition((int) event.x, (int) event.y);
    const SDL_MouseID mouseid = SDL_DEFAULT_MOUSE_ID;  // !!! FIXME: should this be SDL_GLOBAL_MOUSE_ID or SDL_DEFAULT_MOUSE_ID?
    bool down = false;
    switch (event.action) {
        case OH_NATIVEXCOMPONENT_MOUSE_PRESS:
            down = true;
            SDL_FALLTHROUGH;
        case OH_NATIVEXCOMPONENT_MOUSE_RELEASE:
            // these are bitmasks, so while I _assume_ you won't see more than one button per event, check them all separately, just in case.
            #define CHECK_BUTTON(ohos, sdl) if (event.button & OH_NATIVEXCOMPONENT_##ohos##_BUTTON) { SDL_SendMouseButton((Uint64) event.timestamp, OPENHARMONY_Window, mouseid, SDL_BUTTON_##sdl, down); }
            CHECK_BUTTON(LEFT, LEFT);
            CHECK_BUTTON(RIGHT, RIGHT);
            CHECK_BUTTON(MIDDLE, MIDDLE);
            CHECK_BUTTON(BACK, X1);
            CHECK_BUTTON(FORWARD, X2);
            #undef CHECK_BUTTON
            break;

        case OH_NATIVEXCOMPONENT_MOUSE_MOVE:
            SDL_SendMouseMotion((Uint64) event.timestamp, OPENHARMONY_Window, mouseid, false, event.x, event.y);
            break;

        default: break;  // nothing to do?
    }
    SDL_OpenHarmonyUnlockActivityMutex();
}]=])

sdl3_patch_exact_or_upgrade("${ohos_events_c}" "Fix 4+6: Mutex-guarded null check in SDL_OpenHarmonyDispatchUIInputEvent"
[=[void SDL_OpenHarmonyDispatchUIInputEvent(void *vcomponent, void *vevent, int32_t vtype)
{
//    OH_NativeXComponent *component = (OH_NativeXComponent *) vcomponent;
    ArkUI_UIInputEvent *event = (ArkUI_UIInputEvent *) vevent;
    const ArkUI_UIInputEvent_Type type = (const ArkUI_UIInputEvent_Type) vtype;

    if (type != ARKUI_UIINPUTEVENT_TYPE_AXIS) {
        return;  // this is all we handle here for now. Maybe more in the future!
    } else if (OH_ArkUI_UIInputEvent_GetSourceType(event) != UI_INPUT_EVENT_SOURCE_TYPE_MOUSE) {
        return;  // skip two-finger scrolling (...for now...?)
    }

    const SDL_MouseID mouseid = SDL_DEFAULT_MOUSE_ID;  // !!! FIXME: should this be SDL_GLOBAL_MOUSE_ID or SDL_DEFAULT_MOUSE_ID?
    const double vertical = OH_ArkUI_AxisEvent_GetVerticalAxisValue(event);
    if (vertical != 0.0) {
        // !!! FIXME: OpenHarmony has a system setting for "natural" scrolling we can use for SDL_MouseWheelDirection, but I
        // !!! FIXME: don't know how to access it right now.
        // a single "click" of the wheel on my mouse is 45 degrees (360 / 8 click positions), so let's assume that's normal (and what Windows would do with WHEEL_DELTA, which is a different value with the same concept).
        SDL_SendMouseWheel((Uint64) OH_ArkUI_UIInputEvent_GetEventTime(event), OPENHARMONY_Window, mouseid, 0.0f, -(vertical / 45.0f), SDL_MOUSEWHEEL_NORMAL);
    }]=]
[=[void SDL_OpenHarmonyDispatchUIInputEvent(void *vcomponent, void *vevent, int32_t vtype)
{
    if (!OPENHARMONY_Window) {
        return;
    }
//    OH_NativeXComponent *component = (OH_NativeXComponent *) vcomponent;
    ArkUI_UIInputEvent *event = (ArkUI_UIInputEvent *) vevent;
    const ArkUI_UIInputEvent_Type type = (const ArkUI_UIInputEvent_Type) vtype;

    if (type != ARKUI_UIINPUTEVENT_TYPE_AXIS) {
        return;  // this is all we handle here for now. Maybe more in the future!
    } else if (OH_ArkUI_UIInputEvent_GetSourceType(event) != UI_INPUT_EVENT_SOURCE_TYPE_MOUSE) {
        return;  // skip two-finger scrolling (...for now...?)
    }

    const SDL_MouseID mouseid = SDL_DEFAULT_MOUSE_ID;  // !!! FIXME: should this be SDL_GLOBAL_MOUSE_ID or SDL_DEFAULT_MOUSE_ID?
    const double vertical = OH_ArkUI_AxisEvent_GetVerticalAxisValue(event);
    if (vertical != 0.0) {
        // !!! FIXME: OpenHarmony has a system setting for "natural" scrolling we can use for SDL_MouseWheelDirection, but I
        // !!! FIXME: don't know how to access it right now.
        // a single "click" of the wheel on my mouse is 45 degrees (360 / 8 click positions), so let's assume that's normal (and what Windows would do with WHEEL_DELTA, which is a different value with the same concept).
        SDL_OpenHarmonyLockActivityMutex();
        if (OPENHARMONY_Window) {
            SDL_SendMouseWheel((Uint64) OH_ArkUI_UIInputEvent_GetEventTime(event), OPENHARMONY_Window, mouseid, 0.0f, -(vertical / 45.0f), SDL_MOUSEWHEEL_NORMAL);
        }
        SDL_OpenHarmonyUnlockActivityMutex();
    }]=]
[=[void SDL_OpenHarmonyDispatchUIInputEvent(void *vcomponent, void *vevent, int32_t vtype)
{
//    OH_NativeXComponent *component = (OH_NativeXComponent *) vcomponent;
    ArkUI_UIInputEvent *event = (ArkUI_UIInputEvent *) vevent;
    const ArkUI_UIInputEvent_Type type = (const ArkUI_UIInputEvent_Type) vtype;

    if (type != ARKUI_UIINPUTEVENT_TYPE_AXIS) {
        return;  // this is all we handle here for now. Maybe more in the future!
    } else if (OH_ArkUI_UIInputEvent_GetSourceType(event) != UI_INPUT_EVENT_SOURCE_TYPE_MOUSE) {
        return;  // skip two-finger scrolling (...for now...?)
    }

    const SDL_MouseID mouseid = SDL_DEFAULT_MOUSE_ID;  // !!! FIXME: should this be SDL_GLOBAL_MOUSE_ID or SDL_DEFAULT_MOUSE_ID?
    const double vertical = OH_ArkUI_AxisEvent_GetVerticalAxisValue(event);
    if (vertical != 0.0) {
        // !!! FIXME: OpenHarmony has a system setting for "natural" scrolling we can use for SDL_MouseWheelDirection, but I
        // !!! FIXME: don't know how to access it right now.
        // a single "click" of the wheel on my mouse is 45 degrees (360 / 8 click positions), so let's assume that's normal (and what Windows would do with WHEEL_DELTA, which is a different value with the same concept).
        SDL_OpenHarmonyLockActivityMutex();
        if (OPENHARMONY_Window) {
            SDL_SendMouseWheel((Uint64) OH_ArkUI_UIInputEvent_GetEventTime(event), OPENHARMONY_Window, mouseid, 0.0f, -(vertical / 45.0f), SDL_MOUSEWHEEL_NORMAL);
        }
        SDL_OpenHarmonyUnlockActivityMutex();
    }]=])

sdl3_patch_optional_replace("${ohos_events_c}"
[=[void SDL_OpenHarmonyDispatchKeyEvent(void *component, void *window)
{
    if (!OPENHARMONY_Window) {
        return;
    }
    OH_NativeXComponent *xcomponent = (OH_NativeXComponent *) component;]=]
[=[void SDL_OpenHarmonyDispatchKeyEvent(void *component, void *window)
{
    OH_NativeXComponent *xcomponent = (OH_NativeXComponent *) component;]=])

sdl3_patch_exact_or_upgrade("${ohos_events_c}" "Fix 4+5+6: Mutex-guarded DispatchKeyEvent and PumpEvents EGL/resize/theme sync"
[=[    SDL_SendKeyboardKey((Uint64) timestamp, SDL_DEFAULT_KEYBOARD_ID, keycode, scancode, down);
}

void OPENHARMONY_InitEvents(void)
{
}

void OPENHARMONY_PumpEvents(SDL_VideoDevice *_this)
{
}]=]
[=[    SDL_OpenHarmonyLockActivityMutex();
    if (OPENHARMONY_Window) {
        SDL_SendKeyboardKey((Uint64) timestamp, SDL_DEFAULT_KEYBOARD_ID, keycode, scancode, down);
    }
    SDL_OpenHarmonyUnlockActivityMutex();
}

void OPENHARMONY_InitEvents(void)
{
}

void OPENHARMONY_PumpEvents(SDL_VideoDevice *_this)
{
#ifdef SDL_VIDEO_OPENGL_EGL
    SDL_OpenHarmonyLockActivityMutex();
    if (OPENHARMONY_Window) {
        OPENHARMONY_GLES_SyncSurfaceLocked(_this, OPENHARMONY_Window);
    }
    SDL_OpenHarmonyUnlockActivityMutex();
#endif
}]=]
[=[    SDL_OpenHarmonyLockActivityMutex();
    if (OPENHARMONY_Window) {
        SDL_SendKeyboardKey((Uint64) timestamp, SDL_DEFAULT_KEYBOARD_ID, keycode, scancode, down);
    }
    SDL_OpenHarmonyUnlockActivityMutex();
}

void OPENHARMONY_InitEvents(void)
{
}

void OPENHARMONY_PumpEvents(SDL_VideoDevice *_this)
{
    SDL_Window *resize_window = NULL;
    int resize_w = 0;
    int resize_h = 0;
    bool has_theme = false;
    SDL_SystemTheme pending_theme = SDL_SYSTEM_THEME_UNKNOWN;

    SDL_OpenHarmonyLockActivityMutex();
#ifdef SDL_VIDEO_OPENGL_EGL
    if (OPENHARMONY_Window) {
        OPENHARMONY_GLES_SyncSurfaceLocked(_this, OPENHARMONY_Window);
    }
#endif
    if (OPENHARMONY_Window && SDL_OpenHarmonyConsumePendingResizeLocked(&resize_w, &resize_h)) {
        resize_window = OPENHARMONY_Window;
    }
    has_theme = SDL_OpenHarmonyConsumePendingThemeLocked(&pending_theme);
    SDL_OpenHarmonyUnlockActivityMutex();

    if (has_theme) {
        SDL_SetSystemTheme(pending_theme);
    }
    if (resize_window && resize_w > 0 && resize_h > 0) {
        SDL_SendWindowEvent(resize_window, SDL_EVENT_WINDOW_RESIZED, resize_w, resize_h);
    }
}]=])

# ---------------------------------------------------------------------------
# 7. src/audio/ohaudio/SDL_ohaudio.{h,c} & SDL_ohaudiofuncs.h
#    (Fix 5+6+8+9: background pause/resume, interrupt & route-change handling,
#     RecoverOHAudioDevice Start + retry/NORMAL fallback & stall watchdog)
# ---------------------------------------------------------------------------
set(ohos_audio_h "${SOURCE_DIR}/src/audio/ohaudio/SDL_ohaudio.h")
set(ohos_audio_funcs_h "${SOURCE_DIR}/src/audio/ohaudio/SDL_ohaudiofuncs.h")
set(ohos_audio_c "${SOURCE_DIR}/src/audio/ohaudio/SDL_ohaudio.c")

sdl3_patch_exact("${ohos_audio_h}" "Fix 9: Declare OHAUDIO_NotifyBackgroundState & OHAUDIO_NotifyForegroundCheck"
[=[extern void OHAUDIO_ResumeDevices(void);
extern void OHAUDIO_PauseDevices(void);

#else

#define OHAUDIO_ResumeDevices()
#define OHAUDIO_PauseDevices()]=]
[=[extern void OHAUDIO_ResumeDevices(void);
extern void OHAUDIO_PauseDevices(void);
extern void OHAUDIO_NotifyBackgroundState(bool in_background);
extern void OHAUDIO_NotifyForegroundCheck(void);

#else

#define OHAUDIO_ResumeDevices()
#define OHAUDIO_PauseDevices()
#define OHAUDIO_NotifyBackgroundState(in_bg) ((void)(in_bg))
#define OHAUDIO_NotifyForegroundCheck()]=])

sdl3_patch_exact("${ohos_audio_funcs_h}" "Fix 9: Load optional OHAudio state, flush, interrupt and output-device-change APIs"
[=[SDL_PROC(OH_AudioStream_Result, OH_AudioCapturer_GetFrameSizeInCallback, (OH_AudioCapturer* capturer, int32_t* frameSize))

#undef SDL_PROC]=]
[=[SDL_PROC(OH_AudioStream_Result, OH_AudioCapturer_GetFrameSizeInCallback, (OH_AudioCapturer* capturer, int32_t* frameSize))
SDL_PROC_OPTIONAL(OH_AudioStream_Result, OH_AudioRenderer_GetCurrentState, (OH_AudioRenderer* renderer, OH_AudioStream_State* state))
SDL_PROC_OPTIONAL(OH_AudioStream_Result, OH_AudioRenderer_Flush, (OH_AudioRenderer* renderer))
SDL_PROC_OPTIONAL(OH_AudioStream_Result, OH_AudioCapturer_GetCurrentState, (OH_AudioCapturer* capturer, OH_AudioStream_State* state))
SDL_PROC_OPTIONAL(OH_AudioStream_Result, OH_AudioCapturer_Flush, (OH_AudioCapturer* capturer))
SDL_PROC_OPTIONAL(OH_AudioStream_Result, OH_AudioStreamBuilder_SetRendererInterruptCallback, (OH_AudioStreamBuilder* builder, OH_AudioRenderer_OnInterruptCallback callback, void* userData))
SDL_PROC_OPTIONAL(OH_AudioStream_Result, OH_AudioStreamBuilder_SetCapturerInterruptCallback, (OH_AudioStreamBuilder* builder, OH_AudioCapturer_OnInterruptCallback callback, void* userData))
SDL_PROC_OPTIONAL(OH_AudioStream_Result, OH_AudioStreamBuilder_SetRendererOutputDeviceChangeCallback, (OH_AudioStreamBuilder* builder, OH_AudioRenderer_OutputDeviceChangeCallback callback, void* userData))

#undef SDL_PROC]=])

sdl3_patch_exact("${ohos_audio_c}" "Fix 9: Add pthread include, recovery state fields and lock-free wake list to SDL_ohaudio.c"
[=[#include <ohaudio/native_audiorenderer.h>
#include <ohaudio/native_audiostreambuilder.h>

struct SDL_PrivateAudioData
{
    union {
        OH_AudioRenderer *renderer;
        OH_AudioCapturer *capturer;
    } stream;

    int num_buffers;
    Uint8 *mixbuf;          // Raw mixing buffer
    size_t mixbuf_bytes;    // num_buffers * device->buffer_size
    size_t callback_offset;
    size_t callback_bytes;
    size_t processed_offset;
    size_t processed_bytes;
    SDL_Semaphore *semaphore;
    SDL_AtomicInt error_callback_triggered;
};]=]
[=[#include <pthread.h>
#include <ohaudio/native_audiorenderer.h>
#include <ohaudio/native_audiostreambuilder.h>

struct SDL_PrivateAudioData
{
    union {
        OH_AudioRenderer *renderer;
        OH_AudioCapturer *capturer;
    } stream;

    int num_buffers;
    Uint8 *mixbuf;          // Raw mixing buffer
    size_t mixbuf_bytes;    // num_buffers * device->buffer_size
    size_t callback_offset;
    size_t callback_bytes;
    size_t processed_offset;
    size_t processed_bytes;
    SDL_Semaphore *semaphore;
    SDL_AtomicInt error_callback_triggered;

    // Background / interrupt / stall recovery state (atomics shared with callbacks;
    // non-atomic fields owned exclusively by the audio device thread).
    SDL_AtomicInt callback_seq;
    SDL_AtomicInt interrupted_by_system;
    SDL_AtomicInt interrupt_resume_pending;
    SDL_AtomicInt output_device_changed;
    bool stream_paused_for_bg;
    bool awaiting_callback_after_resume;
    bool force_normal_latency;
    int seen_fg_epoch;
    int resume_callback_seq;
    int stall_callback_seq;
    int recovery_attempts;
    Uint64 resume_ticks;
    Uint64 stall_start_ticks;
    Uint64 next_recovery_ticks;

    // Wake list protected by ohaudio_wake_mutex (independent of current_audio locks).
    struct SDL_PrivateAudioData *wake_next;
    bool wake_registered;
};

static pthread_mutex_t ohaudio_wake_mutex = PTHREAD_MUTEX_INITIALIZER;
static struct SDL_PrivateAudioData *ohaudio_active_list = NULL;
static SDL_AtomicInt ohaudio_app_in_background;
static SDL_AtomicInt ohaudio_external_paused;
static SDL_AtomicInt ohaudio_foreground_epoch;

static void OHAUDIO_RegisterWakeDevice(struct SDL_PrivateAudioData *hidden)
{
    if (!hidden) {
        return;
    }
    pthread_mutex_lock(&ohaudio_wake_mutex);
    if (!hidden->wake_registered) {
        hidden->wake_next = ohaudio_active_list;
        ohaudio_active_list = hidden;
        hidden->wake_registered = true;
    }
    pthread_mutex_unlock(&ohaudio_wake_mutex);
}

static void OHAUDIO_UnregisterWakeDevice(struct SDL_PrivateAudioData *hidden)
{
    if (!hidden) {
        return;
    }
    pthread_mutex_lock(&ohaudio_wake_mutex);
    if (hidden->wake_registered) {
        struct SDL_PrivateAudioData **pp = &ohaudio_active_list;
        while (*pp) {
            if (*pp == hidden) {
                *pp = hidden->wake_next;
                break;
            }
            pp = &(*pp)->wake_next;
        }
        hidden->wake_next = NULL;
        hidden->wake_registered = false;
    }
    pthread_mutex_unlock(&ohaudio_wake_mutex);
}

static void OHAUDIO_WakeAllDevices(void)
{
    pthread_mutex_lock(&ohaudio_wake_mutex);
    for (struct SDL_PrivateAudioData *h = ohaudio_active_list; h != NULL; h = h->wake_next) {
        if (h->semaphore) {
            SDL_SignalSemaphore(h->semaphore);
        }
    }
    pthread_mutex_unlock(&ohaudio_wake_mutex);
}

static bool OHAUDIO_WantPaused(void)
{
    return (SDL_GetAtomicInt(&ohaudio_app_in_background) != 0) ||
           (SDL_GetAtomicInt(&ohaudio_external_paused) != 0);
}

static void OHAUDIO_ArmResumeWatchdog(struct SDL_PrivateAudioData *hidden)
{
    const int seq = SDL_GetAtomicInt(&hidden->callback_seq);
    hidden->resume_callback_seq = seq;
    hidden->resume_ticks = SDL_GetTicks();
    hidden->awaiting_callback_after_resume = true;
    hidden->stall_callback_seq = seq;
    hidden->stall_start_ticks = 0;
}]=])

sdl3_patch_exact("${ohos_audio_c}" "Fix 9: Add interrupt & output-device-change callbacks and atomic ring-buffer progress tracking"
[=[static void ErrorCallbackRenderer(OH_AudioRenderer *renderer, void *userData, OH_AudioStream_Result error)
{
    ErrorCallback(userData, error);
}

static void ReadDataCallback(OH_AudioCapturer *capturer, void *userData, void *audioData, int32_t numBytes)
{
    SDL_AudioDevice *device = (SDL_AudioDevice *) userData;
    struct SDL_PrivateAudioData *hidden = device->hidden;
    const size_t framesize = SDL_AUDIO_FRAMESIZE(device->spec);
    const size_t callback_bytes = (size_t) numBytes;
    const Uint8 *input = (const Uint8 *)audioData;
    const size_t available_bytes = hidden->mixbuf_bytes - (hidden->callback_bytes - hidden->processed_bytes);
    const size_t size = SDL_min(available_bytes, callback_bytes);
    const size_t offset = hidden->callback_offset;
    const size_t end = (offset + size) % hidden->mixbuf_bytes;
    const size_t old_buffer_offset = (offset % device->buffer_size);

    SDL_assert(size <= hidden->mixbuf_bytes);
    (void) framesize;  // only used in macros that bubble out of release code, etc.

    //LOGI("Recorded %zu frames, %zu available, %zu max (%zu written, %zu read)", callback_bytes / framesize, available_bytes / framesize, hidden->mixbuf_bytes / framesize, hidden->callback_bytes / framesize, hidden->processed_bytes / framesize);

    if (offset <= end) {
        SDL_memcpy(&hidden->mixbuf[offset], input, size);
    } else {
        size_t partial = (hidden->mixbuf_bytes - offset);
        SDL_memcpy(&hidden->mixbuf[offset], &input[0], partial);
        SDL_memcpy(&hidden->mixbuf[0], &input[partial], end);
    }

    SDL_MemoryBarrierRelease();  // the other half of this is in OHAUDIO_RecordDevice().
    hidden->callback_offset = end;
    hidden->callback_bytes += size;

    if (size < callback_bytes) {
        LOGI("Audio recording overflow, dropped %zu frames", (callback_bytes - size) / framesize);
    }

    // tell the audio thread to pull this data in.
    size_t completed_buffers = (old_buffer_offset + size) / device->buffer_size;
    while (completed_buffers > 0) {
        // Trigger audio processing
        SDL_SignalSemaphore(hidden->semaphore);
        --completed_buffers;
    }
}

static OH_AudioData_Callback_Result WriteDataCallback(OH_AudioRenderer *renderer, void *userData, void *audioData, int32_t numBytes)
{
    SDL_AudioDevice *device = (SDL_AudioDevice *) userData;
    struct SDL_PrivateAudioData *hidden = device->hidden;
    const size_t framesize = SDL_AUDIO_FRAMESIZE(device->spec);
    const size_t callback_bytes = (size_t) numBytes;
    Uint8 *output = (Uint8 *)audioData;
    const size_t available_bytes = (hidden->processed_bytes - hidden->callback_bytes);
    const size_t size = SDL_min(available_bytes, callback_bytes);
    const size_t offset = hidden->callback_offset;
    const size_t end = (offset + size) % hidden->mixbuf_bytes;
    const size_t old_buffer_offset = (offset % device->buffer_size);

    SDL_assert(size <= hidden->mixbuf_bytes);
    (void) framesize;  // only used in macros that bubble out of release code, etc.

    //LOGI("Playing %zu frames, %zu available, %zu max (%zu written, %zu read)", callback_bytes / framesize, available_bytes / framesize, hidden->mixbuf_bytes / framesize, hidden->processed_bytes / framesize, hidden->callback_bytes / framesize);

    SDL_MemoryBarrierAcquire();  // the other half of this is in OHAUDIO_PlayDevice().
    if (offset <= end) {
        SDL_memcpy(output, &hidden->mixbuf[offset], size);
    } else {
        size_t partial = (hidden->mixbuf_bytes - offset);
        SDL_memcpy(&output[0], &hidden->mixbuf[offset], partial);
        SDL_memcpy(&output[partial], &hidden->mixbuf[0], end);
    }
    hidden->callback_offset = end;
    hidden->callback_bytes += size;

    if (size < callback_bytes) {
        LOGI("Audio playback underflow, missed %zu frames", (callback_bytes - size) / framesize);
        SDL_memset(&output[size], device->silence_value, (callback_bytes - size));
    }

    // tell the audio thread to generate more data, so we're ready to memcpy it when this callback runs again.
    size_t completed_buffers = (old_buffer_offset + size) / device->buffer_size;
    while (completed_buffers > 0) {
        // Trigger audio processing
        SDL_SignalSemaphore(hidden->semaphore);
        --completed_buffers;
    }

    return AUDIO_DATA_CALLBACK_RESULT_VALID;
}]=]
[=[static void ErrorCallbackRenderer(OH_AudioRenderer *renderer, void *userData, OH_AudioStream_Result error)
{
    (void) renderer;
    ErrorCallback(userData, error);
}

static void HandleInterruptEvent(void *userData, OH_AudioInterrupt_ForceType type, OH_AudioInterrupt_Hint hint)
{
    SDL_AudioDevice *device = (SDL_AudioDevice *) userData;
    if (!device || !device->hidden) {
        return;
    }
    struct SDL_PrivateAudioData *hidden = device->hidden;
    if (type == AUDIOSTREAM_INTERRUPT_FORCE &&
        (hint == AUDIOSTREAM_INTERRUPT_HINT_PAUSE || hint == AUDIOSTREAM_INTERRUPT_HINT_STOP)) {
        SDL_SetAtomicInt(&hidden->interrupted_by_system, 1);
        SDL_SetAtomicInt(&hidden->interrupt_resume_pending, 0);
    } else if (hint == AUDIOSTREAM_INTERRUPT_HINT_RESUME) {
        SDL_SetAtomicInt(&hidden->interrupted_by_system, 0);
        SDL_SetAtomicInt(&hidden->interrupt_resume_pending, 1);
        if (hidden->semaphore) {
            SDL_SignalSemaphore(hidden->semaphore);
        }
    }
}

static void InterruptCallbackRenderer(OH_AudioRenderer *renderer, void *userData,
                                      OH_AudioInterrupt_ForceType type, OH_AudioInterrupt_Hint hint)
{
    (void) renderer;
    HandleInterruptEvent(userData, type, hint);
}

static void InterruptCallbackCapturer(OH_AudioCapturer *capturer, void *userData,
                                      OH_AudioInterrupt_ForceType type, OH_AudioInterrupt_Hint hint)
{
    (void) capturer;
    HandleInterruptEvent(userData, type, hint);
}

static void OutputDeviceChangeCallbackRenderer(OH_AudioRenderer *renderer, void *userData,
                                               OH_AudioStream_DeviceChangeReason reason)
{
    (void) renderer;
    (void) reason;
    SDL_AudioDevice *device = (SDL_AudioDevice *) userData;
    if (!device || !device->hidden) {
        return;
    }
    struct SDL_PrivateAudioData *hidden = device->hidden;
    SDL_SetAtomicInt(&hidden->output_device_changed, 1);
    if (hidden->semaphore) {
        SDL_SignalSemaphore(hidden->semaphore);
    }
}

static void ReadDataCallback(OH_AudioCapturer *capturer, void *userData, void *audioData, int32_t numBytes)
{
    (void) capturer;
    SDL_AudioDevice *device = (SDL_AudioDevice *) userData;
    struct SDL_PrivateAudioData *hidden = device->hidden;
    const size_t framesize = SDL_AUDIO_FRAMESIZE(device->spec);
    const size_t callback_bytes = (numBytes > 0) ? (size_t) numBytes : 0;
    const Uint8 *input = (const Uint8 *)audioData;
    const size_t proc_bytes = __atomic_load_n(&hidden->processed_bytes, __ATOMIC_ACQUIRE);
    const size_t cur_cb_bytes = hidden->callback_bytes;
    const size_t used_bytes = cur_cb_bytes - proc_bytes;
    const size_t available_bytes = (used_bytes < hidden->mixbuf_bytes) ? (hidden->mixbuf_bytes - used_bytes) : 0;
    const size_t size = SDL_min(available_bytes, callback_bytes);
    const size_t offset = hidden->callback_offset;
    const size_t end = (offset + size) % hidden->mixbuf_bytes;
    const size_t old_buffer_offset = (offset % device->buffer_size);

    SDL_assert(size <= hidden->mixbuf_bytes);
    (void) framesize;  // only used in macros that bubble out of release code, etc.

    SDL_AddAtomicInt(&hidden->callback_seq, 1);

    if (offset <= end) {
        SDL_memcpy(&hidden->mixbuf[offset], input, size);
    } else {
        size_t partial = (hidden->mixbuf_bytes - offset);
        SDL_memcpy(&hidden->mixbuf[offset], &input[0], partial);
        SDL_memcpy(&hidden->mixbuf[0], &input[partial], end);
    }

    hidden->callback_offset = end;
    __atomic_store_n(&hidden->callback_bytes, cur_cb_bytes + size, __ATOMIC_RELEASE);

    if (size < callback_bytes) {
        LOGI("Audio recording overflow, dropped %zu frames", (callback_bytes - size) / framesize);
    }

    // tell the audio thread to pull this data in.
    size_t completed_buffers = (old_buffer_offset + size) / device->buffer_size;
    while (completed_buffers > 0) {
        // Trigger audio processing
        SDL_SignalSemaphore(hidden->semaphore);
        --completed_buffers;
    }
}

static OH_AudioData_Callback_Result WriteDataCallback(OH_AudioRenderer *renderer, void *userData, void *audioData, int32_t numBytes)
{
    (void) renderer;
    SDL_AudioDevice *device = (SDL_AudioDevice *) userData;
    struct SDL_PrivateAudioData *hidden = device->hidden;
    const size_t framesize = SDL_AUDIO_FRAMESIZE(device->spec);
    const size_t callback_bytes = (numBytes > 0) ? (size_t) numBytes : 0;
    Uint8 *output = (Uint8 *)audioData;
    const size_t proc_bytes = __atomic_load_n(&hidden->processed_bytes, __ATOMIC_ACQUIRE);
    const size_t cur_cb_bytes = hidden->callback_bytes;
    const size_t available_bytes = (proc_bytes >= cur_cb_bytes) ? (proc_bytes - cur_cb_bytes) : 0;
    const size_t size = SDL_min(SDL_min(available_bytes, callback_bytes), hidden->mixbuf_bytes);
    const size_t offset = hidden->callback_offset;
    const size_t end = (offset + size) % hidden->mixbuf_bytes;
    const size_t old_buffer_offset = (offset % device->buffer_size);

    SDL_assert(size <= hidden->mixbuf_bytes);
    (void) framesize;  // only used in macros that bubble out of release code, etc.

    SDL_AddAtomicInt(&hidden->callback_seq, 1);

    if (offset <= end) {
        SDL_memcpy(output, &hidden->mixbuf[offset], size);
    } else {
        size_t partial = (hidden->mixbuf_bytes - offset);
        SDL_memcpy(&output[0], &hidden->mixbuf[offset], partial);
        SDL_memcpy(&output[partial], &hidden->mixbuf[0], end);
    }
    hidden->callback_offset = end;
    __atomic_store_n(&hidden->callback_bytes, cur_cb_bytes + size, __ATOMIC_RELEASE);

    if (size < callback_bytes) {
        LOGI("Audio playback underflow, missed %zu frames", (callback_bytes - size) / framesize);
        SDL_memset(&output[size], device->silence_value, (callback_bytes - size));
    }

    // tell the audio thread to generate more data, so we're ready to memcpy it when this callback runs again.
    size_t completed_buffers = (old_buffer_offset + size) / device->buffer_size;
    while (completed_buffers > 0) {
        // Trigger audio processing
        SDL_SignalSemaphore(hidden->semaphore);
        --completed_buffers;
    }

    return AUDIO_DATA_CALLBACK_RESULT_VALID;
}]=])

sdl3_patch_exact_or_upgrade("${ohos_audio_c}" "Fix 8+9: Audio-thread pause/resume, interrupt/stall watchdog & OHAUDIO_UnblockWaitDevice"
[=[static bool OHAUDIO_WaitDevice(SDL_AudioDevice *device)
{
    while (!SDL_GetAtomicInt(&device->shutdown)) {
        // this semaphore won't fire when the app is in the background (OHAUDIO_PauseDevices was called).
        if (SDL_WaitSemaphoreTimeout(device->hidden->semaphore, 100)) {
            return true;  // semaphore was signaled, let's go!
        }
        // Still waiting on the semaphore (or the system), check other things then wait again.
    }
    return true;
}]=]
[=[static bool OHAUDIO_WaitDevice(SDL_AudioDevice *device)
{
    while (!SDL_GetAtomicInt(&device->shutdown)) {
        // this semaphore won't fire when the app is in the background (OHAUDIO_PauseDevices was called).
        if (SDL_WaitSemaphoreTimeout(device->hidden->semaphore, 100)) {
            return true;  // semaphore was signaled, let's go!
        }
        // Still waiting on the semaphore (or the system), check other things then wait again.
    }
    return true;
}

static void OHAUDIO_UnblockWaitDevice(SDL_AudioDevice *device)
{
    if (device && device->hidden && device->hidden->semaphore) {
        SDL_SignalSemaphore(device->hidden->semaphore);
    }
}]=]
[=[static void OHAUDIO_EnsureStreamPaused(SDL_AudioDevice *device)
{
    struct SDL_PrivateAudioData *hidden = device->hidden;
    if (hidden->stream_paused_for_bg) {
        return;
    }
    hidden->stream_paused_for_bg = true;
    hidden->awaiting_callback_after_resume = false;
    hidden->stall_start_ticks = 0;

    if (device->recording) {
        if (hidden->stream.capturer) {
            OH_AudioStream_State st = AUDIOSTREAM_STATE_RUNNING;
            bool should_pause = true;
            if (ctx.OH_AudioCapturer_GetCurrentState &&
                ctx.OH_AudioCapturer_GetCurrentState(hidden->stream.capturer, &st) == AUDIOSTREAM_SUCCESS) {
                should_pause = (st == AUDIOSTREAM_STATE_RUNNING);
            }
            if (should_pause) {
                OH_AudioStream_Result res = ctx.OH_AudioCapturer_Pause(hidden->stream.capturer);
                if (res != AUDIOSTREAM_SUCCESS) {
                    LOGI("SDL Failed OH_AudioCapturer_Pause %d %s", (int) res, AudioStreamResultToString(res));
                }
            }
        }
    } else {
        if (hidden->stream.renderer) {
            OH_AudioStream_State st = AUDIOSTREAM_STATE_RUNNING;
            bool has_state = false;
            if (ctx.OH_AudioRenderer_GetCurrentState &&
                ctx.OH_AudioRenderer_GetCurrentState(hidden->stream.renderer, &st) == AUDIOSTREAM_SUCCESS) {
                has_state = true;
            }
            if (!has_state || st == AUDIOSTREAM_STATE_RUNNING) {
                OH_AudioStream_Result res = ctx.OH_AudioRenderer_Pause(hidden->stream.renderer);
                if (res != AUDIOSTREAM_SUCCESS) {
                    LOGI("SDL Failed OH_AudioRenderer_Pause %d %s", (int) res, AudioStreamResultToString(res));
                }
            }
            if (ctx.OH_AudioRenderer_Flush &&
                (!has_state || st == AUDIOSTREAM_STATE_RUNNING || st == AUDIOSTREAM_STATE_PAUSED || st == AUDIOSTREAM_STATE_STOPPED)) {
                (void) ctx.OH_AudioRenderer_Flush(hidden->stream.renderer);
            }
        }
    }
}

static void OHAUDIO_TryResumeStream(SDL_AudioDevice *device)
{
    struct SDL_PrivateAudioData *hidden = device->hidden;
    hidden->stream_paused_for_bg = false;
    SDL_SetAtomicInt(&hidden->interrupted_by_system, 0);
    SDL_SetAtomicInt(&hidden->interrupt_resume_pending, 0);
    SDL_SetAtomicInt(&hidden->output_device_changed, 0);

    if (SDL_GetAtomicInt(&hidden->error_callback_triggered) != 0) {
        hidden->next_recovery_ticks = 0;
        return;
    }

    if (device->recording) {
        if (!hidden->stream.capturer) {
            SDL_SetAtomicInt(&hidden->error_callback_triggered, (int) AUDIOSTREAM_ERROR_ILLEGAL_STATE);
            hidden->next_recovery_ticks = 0;
            return;
        }
        OH_AudioStream_State st = AUDIOSTREAM_STATE_PAUSED;
        if (ctx.OH_AudioCapturer_GetCurrentState) {
            if (ctx.OH_AudioCapturer_GetCurrentState(hidden->stream.capturer, &st) != AUDIOSTREAM_SUCCESS ||
                st == AUDIOSTREAM_STATE_RELEASED || st == AUDIOSTREAM_STATE_INVALID || st == AUDIOSTREAM_STATE_NEW) {
                SDL_SetAtomicInt(&hidden->error_callback_triggered, (int) AUDIOSTREAM_ERROR_ILLEGAL_STATE);
                hidden->next_recovery_ticks = 0;
                return;
            }
        }
        if (st != AUDIOSTREAM_STATE_RUNNING) {
            OH_AudioStream_Result res = ctx.OH_AudioCapturer_Start(hidden->stream.capturer);
            if (res != AUDIOSTREAM_SUCCESS) {
                LOGI("SDL Failed OH_AudioCapturer_Start on resume %d %s", (int) res, AudioStreamResultToString(res));
                SDL_SetAtomicInt(&hidden->error_callback_triggered, (int) res);
                hidden->next_recovery_ticks = 0;
                return;
            }
        }
        return;
    }

    if (!hidden->stream.renderer) {
        SDL_SetAtomicInt(&hidden->error_callback_triggered, (int) AUDIOSTREAM_ERROR_ILLEGAL_STATE);
        hidden->next_recovery_ticks = 0;
        return;
    }

    OH_AudioStream_State st = AUDIOSTREAM_STATE_PAUSED;
    if (ctx.OH_AudioRenderer_GetCurrentState) {
        if (ctx.OH_AudioRenderer_GetCurrentState(hidden->stream.renderer, &st) != AUDIOSTREAM_SUCCESS ||
            st == AUDIOSTREAM_STATE_RELEASED || st == AUDIOSTREAM_STATE_INVALID || st == AUDIOSTREAM_STATE_NEW) {
            SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "ohaudio: renderer state %d on resume, scheduling rebuild", (int) st);
            SDL_SetAtomicInt(&hidden->error_callback_triggered, (int) AUDIOSTREAM_ERROR_ILLEGAL_STATE);
            hidden->next_recovery_ticks = 0;
            return;
        }
    }

    if (st != AUDIOSTREAM_STATE_RUNNING) {
        OH_AudioStream_Result res = ctx.OH_AudioRenderer_Start(hidden->stream.renderer);
        if (res != AUDIOSTREAM_SUCCESS) {
            SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "ohaudio: OH_AudioRenderer_Start failed on resume (%d: %s), scheduling rebuild",
                        (int) res, AudioStreamResultToString(res));
            SDL_SetAtomicInt(&hidden->error_callback_triggered, (int) res);
            hidden->next_recovery_ticks = 0;
            return;
        }
        if (ctx.OH_AudioRenderer_GetCurrentState &&
            ctx.OH_AudioRenderer_GetCurrentState(hidden->stream.renderer, &st) == AUDIOSTREAM_SUCCESS &&
            st != AUDIOSTREAM_STATE_RUNNING) {
            SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "ohaudio: renderer stayed in state %d after Start, scheduling rebuild", (int) st);
            SDL_SetAtomicInt(&hidden->error_callback_triggered, (int) AUDIOSTREAM_ERROR_ILLEGAL_STATE);
            hidden->next_recovery_ticks = 0;
            return;
        }
    }
    OHAUDIO_ArmResumeWatchdog(hidden);
}

static bool OHAUDIO_HasBufferRoom(SDL_AudioDevice *device)
{
    struct SDL_PrivateAudioData *hidden = device->hidden;
    const size_t cb_bytes = __atomic_load_n(&hidden->callback_bytes, __ATOMIC_ACQUIRE);
    if (device->recording) {
        return (cb_bytes - hidden->processed_bytes) >= (size_t) device->buffer_size;
    }
    if (hidden->mixbuf_bytes < (size_t) device->buffer_size) {
        return false;
    }
    const size_t queued = hidden->processed_bytes - cb_bytes;
    return queued <= (hidden->mixbuf_bytes - (size_t) device->buffer_size);
}

static bool OHAUDIO_WaitDevice(SDL_AudioDevice *device)
{
    struct SDL_PrivateAudioData *hidden = device->hidden;
    while (!SDL_GetAtomicInt(&device->shutdown)) {
        if (OHAUDIO_WantPaused()) {
            OHAUDIO_EnsureStreamPaused(device);
            (void) SDL_WaitSemaphoreTimeout(hidden->semaphore, 100);
            continue;
        }

        const int cur_fg_epoch = SDL_GetAtomicInt(&ohaudio_foreground_epoch);
        if (hidden->stream_paused_for_bg || cur_fg_epoch != hidden->seen_fg_epoch) {
            hidden->seen_fg_epoch = cur_fg_epoch;
            hidden->recovery_attempts = 0;
            OHAUDIO_TryResumeStream(device);
        } else if (SDL_CompareAndSwapAtomicInt(&hidden->interrupt_resume_pending, 1, 0)) {
            hidden->recovery_attempts = 0;
            OHAUDIO_TryResumeStream(device);
        } else if (!device->recording && SDL_CompareAndSwapAtomicInt(&hidden->output_device_changed, 1, 0)) {
            if (!SDL_GetAtomicInt(&hidden->interrupted_by_system)) {
                OHAUDIO_TryResumeStream(device);
            }
        }

        if (!device->recording) {
            const int cur_seq = SDL_GetAtomicInt(&hidden->callback_seq);
            const Uint64 now = SDL_GetTicks();

            if (hidden->awaiting_callback_after_resume) {
                if (cur_seq != hidden->resume_callback_seq) {
                    hidden->awaiting_callback_after_resume = false;
                    hidden->recovery_attempts = 0;
                    hidden->stall_callback_seq = cur_seq;
                    hidden->stall_start_ticks = 0;
                } else if (SDL_GetAtomicInt(&hidden->interrupted_by_system)) {
                    hidden->awaiting_callback_after_resume = false;
                } else if (SDL_GetAtomicInt(&hidden->error_callback_triggered) == 0 &&
                           now >= hidden->resume_ticks && (now - hidden->resume_ticks) >= 600) {
                    hidden->awaiting_callback_after_resume = false;
                    hidden->force_normal_latency = true;
                    SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "ohaudio: no WriteDataCallback 600ms after resume, rebuilding stream");
                    SDL_SetAtomicInt(&hidden->error_callback_triggered, (int) AUDIOSTREAM_ERROR_SYSTEM);
                    hidden->next_recovery_ticks = 0;
                }
            } else if (SDL_GetAtomicInt(&hidden->error_callback_triggered) == 0) {
                if (cur_seq != hidden->stall_callback_seq) {
                    hidden->stall_callback_seq = cur_seq;
                    hidden->stall_start_ticks = 0;
                    hidden->recovery_attempts = 0;
                } else if (SDL_GetAtomicInt(&hidden->interrupted_by_system)) {
                    hidden->stall_start_ticks = 0;
                } else if (hidden->stall_start_ticks == 0) {
                    hidden->stall_start_ticks = now;
                } else if (now >= hidden->stall_start_ticks && (now - hidden->stall_start_ticks) >= 1500) {
                    hidden->stall_start_ticks = 0;
                    OH_AudioStream_State st = AUDIOSTREAM_STATE_RUNNING;
                    const bool state_ok = (hidden->stream.renderer != NULL) &&
                        (!ctx.OH_AudioRenderer_GetCurrentState ||
                         ctx.OH_AudioRenderer_GetCurrentState(hidden->stream.renderer, &st) == AUDIOSTREAM_SUCCESS);
                    if (!state_ok || st == AUDIOSTREAM_STATE_RELEASED || st == AUDIOSTREAM_STATE_INVALID ||
                        st == AUDIOSTREAM_STATE_NEW || st == AUDIOSTREAM_STATE_RUNNING) {
                        hidden->force_normal_latency = true;
                        SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "ohaudio: foreground stream stalled (state=%d), rebuilding stream", (int) st);
                        SDL_SetAtomicInt(&hidden->error_callback_triggered, (int) AUDIOSTREAM_ERROR_SYSTEM);
                        hidden->next_recovery_ticks = 0;
                    } else if (hidden->recovery_attempts < 5) {
                        OH_AudioStream_Result res = ctx.OH_AudioRenderer_Start(hidden->stream.renderer);
                        if (res == AUDIOSTREAM_SUCCESS) {
                            hidden->recovery_attempts++;
                            OHAUDIO_ArmResumeWatchdog(hidden);
                        } else {
                            hidden->force_normal_latency = true;
                            SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "ohaudio: stalled renderer Start failed (%d: %s), rebuilding stream",
                                        (int) res, AudioStreamResultToString(res));
                            SDL_SetAtomicInt(&hidden->error_callback_triggered, (int) res);
                            hidden->next_recovery_ticks = 0;
                        }
                    } else {
                        SDL_SetAtomicInt(&hidden->error_callback_triggered, (int) AUDIOSTREAM_ERROR_ILLEGAL_STATE);
                        hidden->next_recovery_ticks = 0;
                    }
                }
            }
        }

        if (SDL_GetAtomicInt(&hidden->error_callback_triggered) != 0) {
            if (device->recording) {
                return true;
            }
            const Uint64 now = SDL_GetTicks();
            if (hidden->next_recovery_ticks == 0 || now >= hidden->next_recovery_ticks) {
                return true;
            }
            (void) SDL_WaitSemaphoreTimeout(hidden->semaphore, 100);
            continue;
        }

        if (OHAUDIO_HasBufferRoom(device)) {
            (void) SDL_TryWaitSemaphore(hidden->semaphore);
            return true;
        }

        (void) SDL_WaitSemaphoreTimeout(hidden->semaphore, 100);
    }
    return true;
}

static void OHAUDIO_UnblockWaitDevice(SDL_AudioDevice *device)
{
    if (device && device->hidden && device->hidden->semaphore) {
        SDL_SignalSemaphore(device->hidden->semaphore);
    }
}]=])

sdl3_patch_exact("${ohos_audio_c}" "Fix 9: Start recreated renderer in RecoverOHAudioDevice, preserve mixbuf/semaphore & add retry backoff"
[=[static bool RecoverOHAudioDevice(SDL_AudioDevice *device)
{
    SDL_assert(!device->recording);  // !!! FIXME: we (currently) only do this for playback devices. This is true in AAudio, too.

    // attempt to build a new stream, in case there's a new default device.
    struct SDL_PrivateAudioData *hidden = device->hidden;
    ctx.OH_AudioRenderer_Stop(hidden->stream.renderer);
    ctx.OH_AudioRenderer_Release(hidden->stream.renderer);
    hidden->stream.renderer = NULL;

    SDL_aligned_free(hidden->mixbuf);
    hidden->mixbuf = NULL;

    SDL_DestroySemaphore(hidden->semaphore);
    hidden->semaphore = NULL;

    const int prev_sample_frames = device->sample_frames;
    SDL_AudioSpec prevspec;
    SDL_copyp(&prevspec, &device->spec);

    if (!BuildOHAudioStream(device)) {
        // Restore the buffer sizes that match the allocated buffers, so we don't crash
        device->sample_frames = prev_sample_frames;
        SDL_copyp(&device->spec, &prevspec);
        SDL_UpdatedAudioDeviceFormat(device);
        return false;  // oh well, we tried.
    }

    // we don't know the new device spec until we open the new device, so we saved off the old one and force it back
    // so SDL_AudioDeviceFormatChanged can set up all the important state if necessary and then set it back to the new spec.
    const int new_sample_frames = device->sample_frames;
    SDL_AudioSpec newspec;
    SDL_copyp(&newspec, &device->spec);

    device->sample_frames = prev_sample_frames;
    SDL_copyp(&device->spec, &prevspec);
    if (!SDL_AudioDeviceFormatChangedAlreadyLocked(device, &newspec, new_sample_frames)) {
        return false;  // ugh
    }
    return true;
}

static bool OHAUDIO_PlayDevice(SDL_AudioDevice *device, const Uint8 *buffer, int buflen)
{
    struct SDL_PrivateAudioData *hidden = device->hidden;

    // WriteDataCallback picks up our work and unblocks OHAUDIO_WaitDevice. But make sure we didn't fail here.
    const OH_AudioStream_Result err = (OH_AudioStream_Result) SDL_GetAtomicInt(&hidden->error_callback_triggered);
    if (err) {
        SDL_LogError(SDL_LOG_CATEGORY_AUDIO, "ohaudio: Audio device triggered error %d (%s)", (int) err, AudioStreamResultToString(err));
        if (!RecoverOHAudioDevice(device)) {
            return false;  // oh well, we went down hard.
        }
    } else {
        SDL_MemoryBarrierRelease();
        hidden->processed_offset = (hidden->processed_offset + buflen) % hidden->mixbuf_bytes;
        hidden->processed_bytes += buflen;
    }
    return true;
}

static int OHAUDIO_RecordDevice(SDL_AudioDevice *device, void *buffer, int buflen)
{
    struct SDL_PrivateAudioData *hidden = device->hidden;

    // ReadDataCallback picks up our work and unblocks OHAUDIO_WaitDevice. But make sure we didn't fail here.
    if (SDL_GetAtomicInt(&hidden->error_callback_triggered)) {
        SDL_SetAtomicInt(&hidden->error_callback_triggered, 0);
        return -1;
    }

    SDL_assert(buflen == device->buffer_size);  // If this isn't true, we need to change semaphore trigger logic and account for wrapping copies here
    SDL_MemoryBarrierAcquire();
    SDL_memcpy(buffer, &hidden->mixbuf[hidden->processed_offset], buflen);
    hidden->processed_offset = (hidden->processed_offset + buflen) % hidden->mixbuf_bytes;
    hidden->processed_bytes += buflen;
    return buflen;
}

static void OHAUDIO_CloseDevice(SDL_AudioDevice *device)
{
    struct SDL_PrivateAudioData *hidden = device->hidden;

    if (hidden) {
        if ((device->recording) && (hidden->stream.capturer)) {
            ctx.OH_AudioCapturer_Stop(hidden->stream.capturer);
            ctx.OH_AudioCapturer_Release(hidden->stream.capturer);
        } else if ((!device->recording) && (hidden->stream.renderer)) {
            ctx.OH_AudioRenderer_Stop(hidden->stream.renderer);
            // !!! FIXME: do we have to wait for the state to change to make sure all buffered audio has played, or will close do this (or will the system do this after the close)?
            // !!! FIXME: also, will this definitely wait for a running data callback to finish, and then stop the callback from firing again?
            ctx.OH_AudioRenderer_Release(hidden->stream.renderer);
        }

        if (hidden->semaphore) {
            SDL_DestroySemaphore(hidden->semaphore);
        }

        SDL_aligned_free(hidden->mixbuf);
        SDL_free(hidden);
        device->hidden = NULL;
    }
}]=]
[=[static bool RecoverOHAudioDevice(SDL_AudioDevice *device)
{
    SDL_assert(!device->recording);  // !!! FIXME: we (currently) only do this for playback devices. This is true in AAudio, too.

    // attempt to build a new stream, in case there's a new default device or the OS reclaimed our stream.
    struct SDL_PrivateAudioData *hidden = device->hidden;
    if (hidden->stream.renderer) {
        ctx.OH_AudioRenderer_Stop(hidden->stream.renderer);
        ctx.OH_AudioRenderer_Release(hidden->stream.renderer);
        hidden->stream.renderer = NULL;
    }

    // Keep old_mixbuf alive until BuildOHAudioStream succeeds so GetDeviceBuf never dereferences NULL on retry.
    Uint8 *old_mixbuf = hidden->mixbuf;
    const size_t old_mixbuf_bytes = hidden->mixbuf_bytes;
    hidden->mixbuf = NULL;
    hidden->mixbuf_bytes = 0;

    // Keep hidden->semaphore alive (drained/reset in BuildOHAudioStream) so concurrent wakeups never UAF it.
    const int prev_sample_frames = device->sample_frames;
    SDL_AudioSpec prevspec;
    SDL_copyp(&prevspec, &device->spec);

    if (!BuildOHAudioStream(device)) {
        // Restore the buffer sizes and previous mixbuf so we don't crash while retrying or tearing down.
        device->sample_frames = prev_sample_frames;
        SDL_copyp(&device->spec, &prevspec);
        SDL_UpdatedAudioDeviceFormat(device);
        hidden->mixbuf = old_mixbuf;
        hidden->mixbuf_bytes = old_mixbuf_bytes;
        hidden->callback_offset = 0;
        __atomic_store_n(&hidden->callback_bytes, 0, __ATOMIC_RELEASE);
        hidden->processed_offset = 0;
        __atomic_store_n(&hidden->processed_bytes, 0, __ATOMIC_RELEASE);
        return false;  // oh well, we tried.
    }

    SDL_aligned_free(old_mixbuf);

    // we don't know the new device spec until we open the new device, so we saved off the old one and force it back
    // so SDL_AudioDeviceFormatChanged can set up all the important state if necessary and then set it back to the new spec.
    const int new_sample_frames = device->sample_frames;
    SDL_AudioSpec newspec;
    SDL_copyp(&newspec, &device->spec);

    device->sample_frames = prev_sample_frames;
    SDL_copyp(&device->spec, &prevspec);
    if (!SDL_AudioDeviceFormatChangedAlreadyLocked(device, &newspec, new_sample_frames)) {
        if (hidden->stream.renderer) {
            ctx.OH_AudioRenderer_Stop(hidden->stream.renderer);
            ctx.OH_AudioRenderer_Release(hidden->stream.renderer);
            hidden->stream.renderer = NULL;
        }
        hidden->recovery_attempts = 5;  // fatal format/allocation error
        return false;  // ugh
    }

    // Upstream SDL_ohaudio.c forgot to start the newly rebuilt renderer (Start was only in OHAUDIO_ThreadInit)!
    OH_AudioStream_Result start_res = ctx.OH_AudioRenderer_Start(hidden->stream.renderer);
    if (start_res != AUDIOSTREAM_SUCCESS) {
        SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "ohaudio: OH_AudioRenderer_Start failed in RecoverOHAudioDevice (%d: %s)",
                    (int) start_res, AudioStreamResultToString(start_res));
        ctx.OH_AudioRenderer_Stop(hidden->stream.renderer);
        ctx.OH_AudioRenderer_Release(hidden->stream.renderer);
        hidden->stream.renderer = NULL;
        return false;
    }

    SDL_SetAtomicInt(&hidden->interrupted_by_system, 0);
    SDL_SetAtomicInt(&hidden->interrupt_resume_pending, 0);
    SDL_SetAtomicInt(&hidden->output_device_changed, 0);
    return true;
}

static bool OHAUDIO_PlayDevice(SDL_AudioDevice *device, const Uint8 *buffer, int buflen)
{
    (void) buffer;
    struct SDL_PrivateAudioData *hidden = device->hidden;

    // Defer recovery and audio commits while backgrounded; WaitDevice parks until foreground.
    if (OHAUDIO_WantPaused()) {
        return true;
    }

    // WriteDataCallback picks up our work and unblocks OHAUDIO_WaitDevice. But make sure we didn't fail here.
    const OH_AudioStream_Result err = (OH_AudioStream_Result) SDL_GetAtomicInt(&hidden->error_callback_triggered);
    if (err) {
        if (hidden->recovery_attempts >= 5) {
            SDL_LogError(SDL_LOG_CATEGORY_AUDIO, "ohaudio: Audio device failed after %d recovery attempts (last error %d: %s)",
                         hidden->recovery_attempts, (int) err, AudioStreamResultToString(err));
            if (hidden->stream.renderer) {
                ctx.OH_AudioRenderer_Stop(hidden->stream.renderer);
                ctx.OH_AudioRenderer_Release(hidden->stream.renderer);
                hidden->stream.renderer = NULL;
            }
            return false;  // oh well, we went down hard.
        }
        hidden->recovery_attempts++;
        SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "ohaudio: Audio device triggered error %d (%s), recovery attempt %d/5",
                    (int) err, AudioStreamResultToString(err), hidden->recovery_attempts);
        if (!RecoverOHAudioDevice(device)) {
            if (hidden->recovery_attempts < 5 && !SDL_GetAtomicInt(&device->shutdown)) {
                hidden->force_normal_latency = true;
                SDL_SetAtomicInt(&hidden->error_callback_triggered, (int) err);
                hidden->next_recovery_ticks = SDL_GetTicks() + 300;
                return true;
            }
            return false;  // oh well, we went down hard.
        }
        hidden->next_recovery_ticks = 0;
        OHAUDIO_ArmResumeWatchdog(hidden);
    } else if (hidden->mixbuf_bytes > 0) {
        hidden->processed_offset = (hidden->processed_offset + (size_t) buflen) % hidden->mixbuf_bytes;
        __atomic_store_n(&hidden->processed_bytes, hidden->processed_bytes + (size_t) buflen, __ATOMIC_RELEASE);
    }
    return true;
}

static int OHAUDIO_RecordDevice(SDL_AudioDevice *device, void *buffer, int buflen)
{
    struct SDL_PrivateAudioData *hidden = device->hidden;

    // ReadDataCallback picks up our work and unblocks OHAUDIO_WaitDevice. But make sure we didn't fail here.
    if (SDL_GetAtomicInt(&hidden->error_callback_triggered)) {
        SDL_SetAtomicInt(&hidden->error_callback_triggered, 0);
        return -1;
    }

    SDL_assert(buflen == device->buffer_size);  // If this isn't true, we need to change semaphore trigger logic and account for wrapping copies here
    SDL_MemoryBarrierAcquire();
    SDL_memcpy(buffer, &hidden->mixbuf[hidden->processed_offset], buflen);
    hidden->processed_offset = (hidden->processed_offset + (size_t) buflen) % hidden->mixbuf_bytes;
    __atomic_store_n(&hidden->processed_bytes, hidden->processed_bytes + (size_t) buflen, __ATOMIC_RELEASE);
    return buflen;
}

static void OHAUDIO_CloseDevice(SDL_AudioDevice *device)
{
    struct SDL_PrivateAudioData *hidden = device->hidden;

    if (hidden) {
        OHAUDIO_UnregisterWakeDevice(hidden);

        if ((device->recording) && (hidden->stream.capturer)) {
            ctx.OH_AudioCapturer_Stop(hidden->stream.capturer);
            ctx.OH_AudioCapturer_Release(hidden->stream.capturer);
            hidden->stream.capturer = NULL;
        } else if ((!device->recording) && (hidden->stream.renderer)) {
            ctx.OH_AudioRenderer_Stop(hidden->stream.renderer);
            // !!! FIXME: do we have to wait for the state to change to make sure all buffered audio has played, or will close do this (or will the system do this after the close)?
            // !!! FIXME: also, will this definitely wait for a running data callback to finish, and then stop the callback from firing again?
            ctx.OH_AudioRenderer_Release(hidden->stream.renderer);
            hidden->stream.renderer = NULL;
        }

        if (hidden->semaphore) {
            SDL_DestroySemaphore(hidden->semaphore);
            hidden->semaphore = NULL;
        }

        SDL_aligned_free(hidden->mixbuf);
        hidden->mixbuf = NULL;
        SDL_free(hidden);
        device->hidden = NULL;
    }
}]=])

sdl3_patch_exact("${ohos_audio_c}" "Fix 9: Honor force_normal_latency in BuildOHAudioStream"
[=[    ctx.OH_AudioStreamBuilder_SetFrameSizeInCallback(builder, device->sample_frames);
    ctx.OH_AudioStreamBuilder_SetLatencyMode(builder, AUDIOSTREAM_LATENCY_MODE_FAST);]=]
[=[    ctx.OH_AudioStreamBuilder_SetFrameSizeInCallback(builder, device->sample_frames);
    ctx.OH_AudioStreamBuilder_SetLatencyMode(builder, hidden->force_normal_latency ? AUDIOSTREAM_LATENCY_MODE_NORMAL : AUDIOSTREAM_LATENCY_MODE_FAST);]=])

sdl3_patch_exact_or_upgrade2("${ohos_audio_c}" "Fix 5+6+9: OHAudio fresh NORMAL-latency builder fallback, interrupt/device-change callbacks & zero-frame guard"
[=[    if (device->recording) {
        // try to use a microphone that is for recording external audio, otherwise you might end up with one used for telephone calls right when holding the device near your face.
        ctx.OH_AudioStreamBuilder_SetCapturerInfo(builder, AUDIOSTREAM_SOURCE_TYPE_CAMCORDER);
        ctx.OH_AudioStreamBuilder_SetCapturerReadDataCallback(builder, ReadDataCallback, device);
        // !!! FIXME: we can't seem to bind a stream to a specific device, so I don't see a lot of value in knowing when routing changes.
        //OH_AudioStream_Result OH_AudioStreamBuilder_SetCapturerDeviceChangeCallback(OH_AudioStreamBuilder* builder, OH_AudioCapturer_OnDeviceChangeCallback  callback, void* userData);
        ctx.OH_AudioStreamBuilder_SetCapturerErrorCallback(builder, ErrorCallbackCapturer, device);
        res = ctx.OH_AudioStreamBuilder_GenerateCapturer(builder, &hidden->stream.capturer);
    } else {
        SetOptionalStreamUsage(builder);
        ctx.OH_AudioStreamBuilder_SetRendererErrorCallback(builder, ErrorCallbackRenderer, device);
        ctx.OH_AudioStreamBuilder_SetRendererWriteDataCallback(builder, WriteDataCallback, device);
        // !!! FIXME: we can't seem to bind a stream to a specific device, so I don't see a lot of value in knowing when routing changes.
        //OH_AudioStream_Result OH_AudioStreamBuilder_SetRendererOutputDeviceChangeCallback(OH_AudioStreamBuilder* builder, OH_AudioRenderer_OutputDeviceChangeCallback callback, void* userData);
        res = ctx.OH_AudioStreamBuilder_GenerateRenderer(builder, &hidden->stream.renderer);
    }

    ctx.OH_AudioStreamBuilder_Destroy(builder);

    if (res != AUDIOSTREAM_SUCCESS) {
        LOGI("SDL Failed OH_AudioStreamBuilder_Generate%s %d %s", streamtypestr, res, AudioStreamResultToString(res));
        return SDL_SetError("%s : %s", SDL_FUNCTION, AudioStreamResultToString(res));
    }

    // !!! FIXME: it's not clear to me if OHAudio streams will promise you the format you requested, converting if necessary, if Generate(Renderer|Capturer) succeeded.
    // !!! FIXME:  AAudio goes and queries to see what it _actually_ got from the stream, so we'll do that too.

    // I assume all of these succeed...why would it fail to tell you the sampling rate of the stream, etc?
    int32_t sample_frames = 0, freq = 0, channels = 0;
    if (device->recording) {
        ctx.OH_AudioCapturer_GetFrameSizeInCallback(hidden->stream.capturer, &sample_frames);
        ctx.OH_AudioCapturer_GetSamplingRate(hidden->stream.capturer, &freq);
        ctx.OH_AudioCapturer_GetChannelCount(hidden->stream.capturer, &channels);
        ctx.OH_AudioCapturer_GetSampleFormat(hidden->stream.capturer, &format);
    } else {
        ctx.OH_AudioRenderer_GetFrameSizeInCallback(hidden->stream.renderer, &sample_frames);
        ctx.OH_AudioRenderer_GetSamplingRate(hidden->stream.renderer, &freq);
        ctx.OH_AudioRenderer_GetChannelCount(hidden->stream.renderer, &channels);
        ctx.OH_AudioRenderer_GetSampleFormat(hidden->stream.renderer, &format);
    }

    device->sample_frames = (int) sample_frames;  // OHAudio docs claim this is always consistent, never returns something like AAUDIO_UNSPECIFIED like AAudio.
    device->spec.freq = (int) freq;
    device->spec.channels = (int) channels;]=]
[=[    if (device->recording) {
        // try to use a microphone that is for recording external audio, otherwise you might end up with one used for telephone calls right when holding the device near your face.
        ctx.OH_AudioStreamBuilder_SetCapturerInfo(builder, AUDIOSTREAM_SOURCE_TYPE_CAMCORDER);
        ctx.OH_AudioStreamBuilder_SetCapturerReadDataCallback(builder, ReadDataCallback, device);
        // !!! FIXME: we can't seem to bind a stream to a specific device, so I don't see a lot of value in knowing when routing changes.
        //OH_AudioStream_Result OH_AudioStreamBuilder_SetCapturerDeviceChangeCallback(OH_AudioStreamBuilder* builder, OH_AudioCapturer_OnDeviceChangeCallback  callback, void* userData);
        ctx.OH_AudioStreamBuilder_SetCapturerErrorCallback(builder, ErrorCallbackCapturer, device);
        res = ctx.OH_AudioStreamBuilder_GenerateCapturer(builder, &hidden->stream.capturer);
        if (res != AUDIOSTREAM_SUCCESS) {
            ctx.OH_AudioStreamBuilder_SetLatencyMode(builder, AUDIOSTREAM_LATENCY_MODE_NORMAL);
            res = ctx.OH_AudioStreamBuilder_GenerateCapturer(builder, &hidden->stream.capturer);
        }
    } else {
        SetOptionalStreamUsage(builder);
        ctx.OH_AudioStreamBuilder_SetRendererErrorCallback(builder, ErrorCallbackRenderer, device);
        ctx.OH_AudioStreamBuilder_SetRendererWriteDataCallback(builder, WriteDataCallback, device);
        // !!! FIXME: we can't seem to bind a stream to a specific device, so I don't see a lot of value in knowing when routing changes.
        //OH_AudioStream_Result OH_AudioStreamBuilder_SetRendererOutputDeviceChangeCallback(OH_AudioStreamBuilder* builder, OH_AudioRenderer_OutputDeviceChangeCallback callback, void* userData);
        res = ctx.OH_AudioStreamBuilder_GenerateRenderer(builder, &hidden->stream.renderer);
        if (res != AUDIOSTREAM_SUCCESS) {
            ctx.OH_AudioStreamBuilder_SetLatencyMode(builder, AUDIOSTREAM_LATENCY_MODE_NORMAL);
            res = ctx.OH_AudioStreamBuilder_GenerateRenderer(builder, &hidden->stream.renderer);
        }
    }

    ctx.OH_AudioStreamBuilder_Destroy(builder);

    if (res != AUDIOSTREAM_SUCCESS) {
        LOGI("SDL Failed OH_AudioStreamBuilder_Generate%s %d %s", streamtypestr, res, AudioStreamResultToString(res));
        return SDL_SetError("%s : %s", SDL_FUNCTION, AudioStreamResultToString(res));
    }

    // !!! FIXME: it's not clear to me if OHAudio streams will promise you the format you requested, converting if necessary, if Generate(Renderer|Capturer) succeeded.
    // !!! FIXME:  AAudio goes and queries to see what it _actually_ got from the stream, so we'll do that too.

    // I assume all of these succeed...why would it fail to tell you the sampling rate of the stream, etc?
    int32_t sample_frames = 0, freq = 0, channels = 0;
    if (device->recording) {
        ctx.OH_AudioCapturer_GetFrameSizeInCallback(hidden->stream.capturer, &sample_frames);
        ctx.OH_AudioCapturer_GetSamplingRate(hidden->stream.capturer, &freq);
        ctx.OH_AudioCapturer_GetChannelCount(hidden->stream.capturer, &channels);
        ctx.OH_AudioCapturer_GetSampleFormat(hidden->stream.capturer, &format);
    } else {
        ctx.OH_AudioRenderer_GetFrameSizeInCallback(hidden->stream.renderer, &sample_frames);
        ctx.OH_AudioRenderer_GetSamplingRate(hidden->stream.renderer, &freq);
        ctx.OH_AudioRenderer_GetChannelCount(hidden->stream.renderer, &channels);
        ctx.OH_AudioRenderer_GetSampleFormat(hidden->stream.renderer, &format);
    }

    if (sample_frames <= 0) {
        sample_frames = (device->sample_frames > 0) ? device->sample_frames : 1024;
    }
    if (freq <= 0) {
        freq = (device->spec.freq > 0) ? device->spec.freq : 48000;
    }
    if (channels <= 0) {
        channels = (device->spec.channels > 0) ? device->spec.channels : 2;
    }

    device->sample_frames = (int) sample_frames;
    device->spec.freq = (int) freq;
    device->spec.channels = (int) channels;]=]
[=[    if (device->recording) {
        // try to use a microphone that is for recording external audio, otherwise you might end up with one used for telephone calls right when holding the device near your face.
        ctx.OH_AudioStreamBuilder_SetCapturerInfo(builder, AUDIOSTREAM_SOURCE_TYPE_CAMCORDER);
        ctx.OH_AudioStreamBuilder_SetCapturerReadDataCallback(builder, ReadDataCallback, device);
        // !!! FIXME: we can't seem to bind a stream to a specific device, so I don't see a lot of value in knowing when routing changes.
        //OH_AudioStream_Result OH_AudioStreamBuilder_SetCapturerDeviceChangeCallback(OH_AudioStreamBuilder* builder, OH_AudioCapturer_OnDeviceChangeCallback  callback, void* userData);
        ctx.OH_AudioStreamBuilder_SetCapturerErrorCallback(builder, ErrorCallbackCapturer, device);
        res = ctx.OH_AudioStreamBuilder_GenerateCapturer(builder, &hidden->stream.capturer);
    } else {
        SetOptionalStreamUsage(builder);
        ctx.OH_AudioStreamBuilder_SetRendererErrorCallback(builder, ErrorCallbackRenderer, device);
        ctx.OH_AudioStreamBuilder_SetRendererWriteDataCallback(builder, WriteDataCallback, device);
        // !!! FIXME: we can't seem to bind a stream to a specific device, so I don't see a lot of value in knowing when routing changes.
        //OH_AudioStream_Result OH_AudioStreamBuilder_SetRendererOutputDeviceChangeCallback(OH_AudioStreamBuilder* builder, OH_AudioRenderer_OutputDeviceChangeCallback callback, void* userData);
        res = ctx.OH_AudioStreamBuilder_GenerateRenderer(builder, &hidden->stream.renderer);
    }

    ctx.OH_AudioStreamBuilder_Destroy(builder);
    builder = NULL;

    if (res != AUDIOSTREAM_SUCCESS) {
        // Recreate a fresh builder with NORMAL latency and let OHAudio choose its native
        // callback frame size (some HarmonyOS devices reject FAST mode or custom frame sizes).
        OH_AudioStreamBuilder *fallback_builder = NULL;
        OH_AudioStream_Result create_res = ctx.OH_AudioStreamBuilder_Create(&fallback_builder, recording ? AUDIOSTREAM_TYPE_CAPTURER : AUDIOSTREAM_TYPE_RENDERER);
        if (create_res == AUDIOSTREAM_SUCCESS && fallback_builder) {
            ctx.OH_AudioStreamBuilder_SetSampleFormat(fallback_builder, format);
            ctx.OH_AudioStreamBuilder_SetSamplingRate(fallback_builder, device->spec.freq);
            ctx.OH_AudioStreamBuilder_SetChannelCount(fallback_builder, device->spec.channels);
            ctx.OH_AudioStreamBuilder_SetLatencyMode(fallback_builder, AUDIOSTREAM_LATENCY_MODE_NORMAL);
            ctx.OH_AudioStreamBuilder_SetChannelLayout(fallback_builder, sdl_layout_map[device->spec.channels-1]);
            if (device->recording) {
                ctx.OH_AudioStreamBuilder_SetCapturerInfo(fallback_builder, AUDIOSTREAM_SOURCE_TYPE_CAMCORDER);
                ctx.OH_AudioStreamBuilder_SetCapturerReadDataCallback(fallback_builder, ReadDataCallback, device);
                ctx.OH_AudioStreamBuilder_SetCapturerErrorCallback(fallback_builder, ErrorCallbackCapturer, device);
                res = ctx.OH_AudioStreamBuilder_GenerateCapturer(fallback_builder, &hidden->stream.capturer);
            } else {
                SetOptionalStreamUsage(fallback_builder);
                ctx.OH_AudioStreamBuilder_SetRendererErrorCallback(fallback_builder, ErrorCallbackRenderer, device);
                ctx.OH_AudioStreamBuilder_SetRendererWriteDataCallback(fallback_builder, WriteDataCallback, device);
                res = ctx.OH_AudioStreamBuilder_GenerateRenderer(fallback_builder, &hidden->stream.renderer);
            }
            ctx.OH_AudioStreamBuilder_Destroy(fallback_builder);
        }
    }

    if (res != AUDIOSTREAM_SUCCESS) {
        LOGI("SDL Failed OH_AudioStreamBuilder_Generate%s %d %s", streamtypestr, res, AudioStreamResultToString(res));
        return SDL_SetError("%s : %s", SDL_FUNCTION, AudioStreamResultToString(res));
    }

    // !!! FIXME: it's not clear to me if OHAudio streams will promise you the format you requested, converting if necessary, if Generate(Renderer|Capturer) succeeded.
    // !!! FIXME:  AAudio goes and queries to see what it _actually_ got from the stream, so we'll do that too.

    // I assume all of these succeed...why would it fail to tell you the sampling rate of the stream, etc?
    int32_t sample_frames = 0, freq = 0, channels = 0;
    if (device->recording) {
        ctx.OH_AudioCapturer_GetFrameSizeInCallback(hidden->stream.capturer, &sample_frames);
        ctx.OH_AudioCapturer_GetSamplingRate(hidden->stream.capturer, &freq);
        ctx.OH_AudioCapturer_GetChannelCount(hidden->stream.capturer, &channels);
        ctx.OH_AudioCapturer_GetSampleFormat(hidden->stream.capturer, &format);
    } else {
        ctx.OH_AudioRenderer_GetFrameSizeInCallback(hidden->stream.renderer, &sample_frames);
        ctx.OH_AudioRenderer_GetSamplingRate(hidden->stream.renderer, &freq);
        ctx.OH_AudioRenderer_GetChannelCount(hidden->stream.renderer, &channels);
        ctx.OH_AudioRenderer_GetSampleFormat(hidden->stream.renderer, &format);
    }

    if (sample_frames <= 0) {
        sample_frames = (device->sample_frames > 0) ? device->sample_frames : 1024;
    }
    if (freq <= 0) {
        freq = (device->spec.freq > 0) ? device->spec.freq : 48000;
    }
    if (channels <= 0) {
        channels = (device->spec.channels > 0) ? device->spec.channels : 2;
    }

    device->sample_frames = (int) sample_frames;
    device->spec.freq = (int) freq;
    device->spec.channels = (int) channels;]=]
[=[    if (device->recording) {
        // try to use a microphone that is for recording external audio, otherwise you might end up with one used for telephone calls right when holding the device near your face.
        ctx.OH_AudioStreamBuilder_SetCapturerInfo(builder, AUDIOSTREAM_SOURCE_TYPE_CAMCORDER);
        ctx.OH_AudioStreamBuilder_SetCapturerReadDataCallback(builder, ReadDataCallback, device);
        if (ctx.OH_AudioStreamBuilder_SetCapturerInterruptCallback) {
            ctx.OH_AudioStreamBuilder_SetCapturerInterruptCallback(builder, InterruptCallbackCapturer, device);
        }
        ctx.OH_AudioStreamBuilder_SetCapturerErrorCallback(builder, ErrorCallbackCapturer, device);
        res = ctx.OH_AudioStreamBuilder_GenerateCapturer(builder, &hidden->stream.capturer);
    } else {
        SetOptionalStreamUsage(builder);
        ctx.OH_AudioStreamBuilder_SetRendererErrorCallback(builder, ErrorCallbackRenderer, device);
        ctx.OH_AudioStreamBuilder_SetRendererWriteDataCallback(builder, WriteDataCallback, device);
        if (ctx.OH_AudioStreamBuilder_SetRendererInterruptCallback) {
            ctx.OH_AudioStreamBuilder_SetRendererInterruptCallback(builder, InterruptCallbackRenderer, device);
        }
        if (ctx.OH_AudioStreamBuilder_SetRendererOutputDeviceChangeCallback) {
            ctx.OH_AudioStreamBuilder_SetRendererOutputDeviceChangeCallback(builder, OutputDeviceChangeCallbackRenderer, device);
        }
        res = ctx.OH_AudioStreamBuilder_GenerateRenderer(builder, &hidden->stream.renderer);
    }

    ctx.OH_AudioStreamBuilder_Destroy(builder);
    builder = NULL;

    if (res != AUDIOSTREAM_SUCCESS) {
        // Recreate a fresh builder with NORMAL latency and let OHAudio choose its native
        // callback frame size (some HarmonyOS devices reject FAST mode or custom frame sizes).
        OH_AudioStreamBuilder *fallback_builder = NULL;
        OH_AudioStream_Result create_res = ctx.OH_AudioStreamBuilder_Create(&fallback_builder, recording ? AUDIOSTREAM_TYPE_CAPTURER : AUDIOSTREAM_TYPE_RENDERER);
        if (create_res == AUDIOSTREAM_SUCCESS && fallback_builder) {
            ctx.OH_AudioStreamBuilder_SetSampleFormat(fallback_builder, format);
            ctx.OH_AudioStreamBuilder_SetSamplingRate(fallback_builder, device->spec.freq);
            ctx.OH_AudioStreamBuilder_SetChannelCount(fallback_builder, device->spec.channels);
            ctx.OH_AudioStreamBuilder_SetLatencyMode(fallback_builder, AUDIOSTREAM_LATENCY_MODE_NORMAL);
            ctx.OH_AudioStreamBuilder_SetChannelLayout(fallback_builder, sdl_layout_map[device->spec.channels-1]);
            if (device->recording) {
                ctx.OH_AudioStreamBuilder_SetCapturerInfo(fallback_builder, AUDIOSTREAM_SOURCE_TYPE_CAMCORDER);
                ctx.OH_AudioStreamBuilder_SetCapturerReadDataCallback(fallback_builder, ReadDataCallback, device);
                if (ctx.OH_AudioStreamBuilder_SetCapturerInterruptCallback) {
                    ctx.OH_AudioStreamBuilder_SetCapturerInterruptCallback(fallback_builder, InterruptCallbackCapturer, device);
                }
                ctx.OH_AudioStreamBuilder_SetCapturerErrorCallback(fallback_builder, ErrorCallbackCapturer, device);
                res = ctx.OH_AudioStreamBuilder_GenerateCapturer(fallback_builder, &hidden->stream.capturer);
            } else {
                SetOptionalStreamUsage(fallback_builder);
                ctx.OH_AudioStreamBuilder_SetRendererErrorCallback(fallback_builder, ErrorCallbackRenderer, device);
                ctx.OH_AudioStreamBuilder_SetRendererWriteDataCallback(fallback_builder, WriteDataCallback, device);
                if (ctx.OH_AudioStreamBuilder_SetRendererInterruptCallback) {
                    ctx.OH_AudioStreamBuilder_SetRendererInterruptCallback(fallback_builder, InterruptCallbackRenderer, device);
                }
                if (ctx.OH_AudioStreamBuilder_SetRendererOutputDeviceChangeCallback) {
                    ctx.OH_AudioStreamBuilder_SetRendererOutputDeviceChangeCallback(fallback_builder, OutputDeviceChangeCallbackRenderer, device);
                }
                res = ctx.OH_AudioStreamBuilder_GenerateRenderer(fallback_builder, &hidden->stream.renderer);
            }
            ctx.OH_AudioStreamBuilder_Destroy(fallback_builder);
        }
    }

    if (res != AUDIOSTREAM_SUCCESS) {
        LOGI("SDL Failed OH_AudioStreamBuilder_Generate%s %d %s", streamtypestr, res, AudioStreamResultToString(res));
        return SDL_SetError("%s : %s", SDL_FUNCTION, AudioStreamResultToString(res));
    }

    // !!! FIXME: it's not clear to me if OHAudio streams will promise you the format you requested, converting if necessary, if Generate(Renderer|Capturer) succeeded.
    // !!! FIXME:  AAudio goes and queries to see what it _actually_ got from the stream, so we'll do that too.

    // I assume all of these succeed...why would it fail to tell you the sampling rate of the stream, etc?
    int32_t sample_frames = 0, freq = 0, channels = 0;
    if (device->recording) {
        ctx.OH_AudioCapturer_GetFrameSizeInCallback(hidden->stream.capturer, &sample_frames);
        ctx.OH_AudioCapturer_GetSamplingRate(hidden->stream.capturer, &freq);
        ctx.OH_AudioCapturer_GetChannelCount(hidden->stream.capturer, &channels);
        ctx.OH_AudioCapturer_GetSampleFormat(hidden->stream.capturer, &format);
    } else {
        ctx.OH_AudioRenderer_GetFrameSizeInCallback(hidden->stream.renderer, &sample_frames);
        ctx.OH_AudioRenderer_GetSamplingRate(hidden->stream.renderer, &freq);
        ctx.OH_AudioRenderer_GetChannelCount(hidden->stream.renderer, &channels);
        ctx.OH_AudioRenderer_GetSampleFormat(hidden->stream.renderer, &format);
    }

    if (sample_frames <= 0) {
        sample_frames = (device->sample_frames > 0) ? device->sample_frames : 1024;
    }
    if (freq <= 0) {
        freq = (device->spec.freq > 0) ? device->spec.freq : 48000;
    }
    if (channels <= 0) {
        channels = (device->spec.channels > 0) ? device->spec.channels : 2;
    }

    device->sample_frames = (int) sample_frames;
    device->spec.freq = (int) freq;
    device->spec.channels = (int) channels;]=])

sdl3_patch_exact("${ohos_audio_c}" "Fix 9: Reuse semaphore safely in BuildOHAudioStream and release stream on alloc/format error"
[=[    } else {
        return SDL_SetError("Got unexpected audio format %d from OH_Audio%s_GetSampleFormat", (int) format, streamtypestr);
    }

    SDL_UpdatedAudioDeviceFormat(device);

    // Allocate a triple buffered mixing buffer
    // Two buffers can be in the process of being filled while the third is being read
    hidden->num_buffers = 3;
    hidden->mixbuf_bytes = (hidden->num_buffers * device->buffer_size);
    hidden->mixbuf = (Uint8 *)SDL_aligned_alloc(SDL_GetSIMDAlignment(), hidden->mixbuf_bytes);
    if (!hidden->mixbuf) {
        return false;
    }
    hidden->callback_offset = 0;
    hidden->callback_bytes = 0;
    hidden->processed_offset = 0;
    hidden->processed_bytes = 0;

    hidden->semaphore = SDL_CreateSemaphore(recording ? 0 : hidden->num_buffers - 1);
    if (!hidden->semaphore) {
        LOGI("SDL Failed SDL_CreateSemaphore %s recording:%d", SDL_GetError(), recording);
        return false;
    }]=]
[=[    } else {
        if (device->recording && hidden->stream.capturer) {
            ctx.OH_AudioCapturer_Release(hidden->stream.capturer);
            hidden->stream.capturer = NULL;
        } else if (!device->recording && hidden->stream.renderer) {
            ctx.OH_AudioRenderer_Release(hidden->stream.renderer);
            hidden->stream.renderer = NULL;
        }
        return SDL_SetError("Got unexpected audio format %d from OH_Audio%s_GetSampleFormat", (int) format, streamtypestr);
    }

    SDL_UpdatedAudioDeviceFormat(device);

    // Allocate a triple buffered mixing buffer
    // Two buffers can be in the process of being filled while the third is being read
    hidden->num_buffers = 3;
    hidden->mixbuf_bytes = (hidden->num_buffers * device->buffer_size);
    hidden->mixbuf = (Uint8 *)SDL_aligned_alloc(SDL_GetSIMDAlignment(), hidden->mixbuf_bytes);
    if (!hidden->mixbuf) {
        if (device->recording && hidden->stream.capturer) {
            ctx.OH_AudioCapturer_Release(hidden->stream.capturer);
            hidden->stream.capturer = NULL;
        } else if (!device->recording && hidden->stream.renderer) {
            ctx.OH_AudioRenderer_Release(hidden->stream.renderer);
            hidden->stream.renderer = NULL;
        }
        return false;
    }
    SDL_memset(hidden->mixbuf, device->silence_value, hidden->mixbuf_bytes);
    hidden->callback_offset = 0;
    __atomic_store_n(&hidden->callback_bytes, 0, __ATOMIC_RELEASE);
    hidden->processed_offset = 0;
    __atomic_store_n(&hidden->processed_bytes, 0, __ATOMIC_RELEASE);

    const int initial_permits = recording ? 0 : (hidden->num_buffers - 1);
    if (!hidden->semaphore) {
        hidden->semaphore = SDL_CreateSemaphore(initial_permits);
        if (!hidden->semaphore) {
            LOGI("SDL Failed SDL_CreateSemaphore %s recording:%d", SDL_GetError(), recording);
            if (device->recording && hidden->stream.capturer) {
                ctx.OH_AudioCapturer_Release(hidden->stream.capturer);
                hidden->stream.capturer = NULL;
            } else if (!device->recording && hidden->stream.renderer) {
                ctx.OH_AudioRenderer_Release(hidden->stream.renderer);
                hidden->stream.renderer = NULL;
            }
            SDL_aligned_free(hidden->mixbuf);
            hidden->mixbuf = NULL;
            hidden->mixbuf_bytes = 0;
            return false;
        }
    } else {
        while (SDL_TryWaitSemaphore(hidden->semaphore)) {
            // drain stale permits from previous stream
        }
        for (int i = 0; i < initial_permits; i++) {
            SDL_SignalSemaphore(hidden->semaphore);
        }
    }]=])

sdl3_patch_exact("${ohos_audio_c}" "Fix 9: Register wake device in OHAUDIO_OpenDevice and make Pause/Resume/Notify lock-free"
[=[    return BuildOHAudioStream(device);
}

static bool PauseOneDevice(void *userdata, SDL_AudioDevice *device)
{
    struct SDL_PrivateAudioData *hidden = (struct SDL_PrivateAudioData *)device->hidden;
    if (hidden) {
        if (hidden->stream.renderer) {  // this is a union, so a valid capture stream will still have a non-NULL `renderer`.
            OH_AudioStream_Result res;
            if (device->recording) {
                res = ctx.OH_AudioCapturer_Pause(hidden->stream.capturer);
            } else {
                res = ctx.OH_AudioRenderer_Pause(hidden->stream.renderer);
            }

            if (res != AUDIOSTREAM_SUCCESS) {
                LOGI("SDL Failed OH_Audio%s_Pause %d", device->recording ? "Capturer" : "Renderer", res);
                SDL_SetError("%s : %s", SDL_FUNCTION, AudioStreamResultToString(res));
            }
        }
    }
    return false;  // keep enumerating.
}

// Pause (block) all non already paused audio devices by taking their mixer lock
void OHAUDIO_PauseDevices(void)
{
    if (ctx.handle) {  // OHAudio driver is used?
        (void) SDL_FindPhysicalAudioDeviceByCallback(PauseOneDevice, NULL);
    }
}

// Resume (unblock) all non already paused audio devices by releasing their mixer lock
static bool ResumeOneDevice(void *userdata, SDL_AudioDevice *device)
{
    struct SDL_PrivateAudioData *hidden = device->hidden;
    if (hidden) {
        OH_AudioStream_Result res = AUDIOSTREAM_SUCCESS;
        if (device->recording && hidden->stream.capturer) {
            res = ctx.OH_AudioCapturer_Start(hidden->stream.capturer);
        } else if (!device->recording && hidden->stream.renderer) {
            res = ctx.OH_AudioRenderer_Start(hidden->stream.renderer);
        }

        if (res != AUDIOSTREAM_SUCCESS) {
            LOGI("SDL Failed OH_Audio%s_Start %d", device->recording ? "Capturer" : "Renderer", res);
            SDL_SetError("%s : %s", SDL_FUNCTION, AudioStreamResultToString(res));
        }
    }
    return false;  // keep enumerating.
}

void OHAUDIO_ResumeDevices(void)
{
    if (ctx.handle) {  // AAUDIO driver is used?
        (void) SDL_FindPhysicalAudioDeviceByCallback(ResumeOneDevice, NULL);
    }
}]=]
[=[    if (!BuildOHAudioStream(device)) {
        return false;
    }

    device->hidden->seen_fg_epoch = SDL_GetAtomicInt(&ohaudio_foreground_epoch);
    OHAUDIO_RegisterWakeDevice(device->hidden);
    return true;
}

void OHAUDIO_NotifyBackgroundState(bool in_background)
{
    SDL_SetAtomicInt(&ohaudio_app_in_background, in_background ? 1 : 0);
    if (!in_background) {
        SDL_AddAtomicInt(&ohaudio_foreground_epoch, 1);
    }
    OHAUDIO_WakeAllDevices();
}

void OHAUDIO_NotifyForegroundCheck(void)
{
    if (!SDL_GetAtomicInt(&ohaudio_app_in_background)) {
        SDL_AddAtomicInt(&ohaudio_foreground_epoch, 1);
        OHAUDIO_WakeAllDevices();
    }
}

// Pause all OHAudio devices asynchronously on their own audio threads.
void OHAUDIO_PauseDevices(void)
{
    SDL_SetAtomicInt(&ohaudio_external_paused, 1);
    OHAUDIO_WakeAllDevices();
}

// Resume all OHAudio devices asynchronously on their own audio threads.
void OHAUDIO_ResumeDevices(void)
{
    SDL_SetAtomicInt(&ohaudio_external_paused, 0);
    SDL_AddAtomicInt(&ohaudio_foreground_epoch, 1);
    OHAUDIO_WakeAllDevices();
}]=])

sdl3_patch_exact_or_upgrade("${ohos_audio_c}" "Fix 6+9: Respect background state & check Start return code in OHAUDIO_ThreadInit"
[=[    if (device->recording) {
        ctx.OH_AudioCapturer_Start(device->hidden->stream.capturer);
    } else {
        ctx.OH_AudioRenderer_Start(device->hidden->stream.renderer);
    }]=]
[=[    OH_AudioStream_Result res;
    if (device->recording) {
        res = ctx.OH_AudioCapturer_Start(device->hidden->stream.capturer);
    } else {
        res = ctx.OH_AudioRenderer_Start(device->hidden->stream.renderer);
    }
    if (res != AUDIOSTREAM_SUCCESS) {
        LOGI("SDL Failed OH_Audio%s_Start %d %s", device->recording ? "Capturer" : "Renderer", res, AudioStreamResultToString(res));
        SDL_SetAtomicInt(&device->hidden->error_callback_triggered, (int) res);
    }]=]
[=[    if (OHAUDIO_WantPaused()) {
        device->hidden->stream_paused_for_bg = true;
        return;
    }
    OH_AudioStream_Result res;
    if (device->recording) {
        res = ctx.OH_AudioCapturer_Start(device->hidden->stream.capturer);
    } else {
        res = ctx.OH_AudioRenderer_Start(device->hidden->stream.renderer);
    }
    if (res != AUDIOSTREAM_SUCCESS) {
        LOGI("SDL Failed OH_Audio%s_Start %d %s", device->recording ? "Capturer" : "Renderer", res, AudioStreamResultToString(res));
        device->hidden->force_normal_latency = true;
        SDL_SetAtomicInt(&device->hidden->error_callback_triggered, (int) res);
    } else if (!device->recording) {
        OHAUDIO_ArmResumeWatchdog(device->hidden);
    }]=])

sdl3_patch_exact_or_upgrade("${ohos_audio_c}" "Fix 8+9: Reset external pause state and register OHAUDIO_UnblockWaitDevice in OHAUDIO_Init"
[=[    impl->WaitDevice = OHAUDIO_WaitDevice;
    impl->PlayDevice = OHAUDIO_PlayDevice;]=]
[=[    impl->WaitDevice = OHAUDIO_WaitDevice;
    impl->UnblockWaitDevice = OHAUDIO_UnblockWaitDevice;
    impl->PlayDevice = OHAUDIO_PlayDevice;]=]
[=[    SDL_SetAtomicInt(&ohaudio_external_paused, 0);
    impl->WaitDevice = OHAUDIO_WaitDevice;
    impl->UnblockWaitDevice = OHAUDIO_UnblockWaitDevice;
    impl->PlayDevice = OHAUDIO_PlayDevice;]=])

# ---------------------------------------------------------------------------
# 8. src/video/openharmony/SDL_openharmonyclipboard.c (Fix 5: teardown race guard)
# ---------------------------------------------------------------------------
set(ohos_clipboard_c "${SOURCE_DIR}/src/video/openharmony/SDL_openharmonyclipboard.c")

sdl3_patch_exact("${ohos_clipboard_c}" "Fix 5: Synchronize PasteboardNotifyCallback against OPENHARMONY_QuitClipboard"
[=[#include "SDL_openharmonyvideo.h"
#include "SDL_openharmonyclipboard.h"
#include "../../core/openharmony/SDL_openharmony.h"
#include "../../events/SDL_events_c.h"

static void PasteboardNotifyCallback(void *userdata, Pasteboard_NotifyType type)
{
    SDL_assert(userdata != NULL);
    SDL_VideoDevice *_this = (SDL_VideoDevice *) userdata;
    SDL_VideoData *data = _this->internal;

    if (data->clipboard_set) {
        data->clipboard_set = false;  // this was us, ignore it.
        return;
    }

    OH_Pasteboard *pasteboard = (OH_Pasteboard *) data->oh_pasteboard;
    SDL_assert(pasteboard != NULL);

    const char *mimetype = "text/plain";
    if (OH_Pasteboard_HasType(pasteboard, mimetype)) {
        const size_t slen = SDL_strlen(mimetype);
        const size_t allocationsize = (slen + 1) + (sizeof (char *) * 2);
        char **new_mime_types = SDL_AllocateTemporaryMemory(allocationsize);
        if (new_mime_types) {
            char *ptr = (char *)(new_mime_types + 2);
            SDL_strlcpy(ptr, mimetype, slen + 1);
            new_mime_types[0] = ptr;
            new_mime_types[1] = NULL;
            SDL_SendClipboardUpdate(false, new_mime_types, 1);
        }
    }
}

static void PasteboardFinalizeCallback(void *userdata)
{
    // do nothing.
}

void OPENHARMONY_InitClipboard(SDL_VideoDevice *_this)
{
    SDL_VideoData *data = _this->internal;

    data->clipboard_set = false;

    OH_Pasteboard *pasteboard = OH_Pasteboard_Create();
    data->oh_pasteboard = pasteboard;

    OH_PasteboardObserver *observer = OH_PasteboardObserver_Create();
    data->oh_pasteboard_observer = observer;
    if (observer) {
        OH_PasteboardObserver_SetData(observer, _this, PasteboardNotifyCallback, PasteboardFinalizeCallback);
    }

    if (pasteboard && observer) {
        OH_Pasteboard_Subscribe(pasteboard, NOTIFY_LOCAL_DATA_CHANGE, observer);
    }
}

void OPENHARMONY_QuitClipboard(SDL_VideoDevice *_this)
{
    SDL_VideoData *data = _this->internal;

    OH_PasteboardObserver *observer = (OH_PasteboardObserver *) data->oh_pasteboard_observer;
    OH_Pasteboard *pasteboard = (OH_Pasteboard *) data->oh_pasteboard;

    if (observer && pasteboard) {
        OH_Pasteboard_Unsubscribe(pasteboard, NOTIFY_LOCAL_DATA_CHANGE, observer);
    }

    if (observer) {
        OH_PasteboardObserver_Destroy(observer);
        data->oh_pasteboard_observer = NULL;
    }

    if (pasteboard) {
        OH_Pasteboard_Destroy(pasteboard);
        data->oh_pasteboard = NULL;
    }
}]=]
[=[#include <pthread.h>
#include "SDL_openharmonyvideo.h"
#include "SDL_openharmonyclipboard.h"
#include "../../core/openharmony/SDL_openharmony.h"
#include "../../events/SDL_events_c.h"

static pthread_mutex_t ohos_clipboard_mutex = PTHREAD_MUTEX_INITIALIZER;
static SDL_VideoDevice *ohos_clipboard_device = NULL;

static void PasteboardNotifyCallback(void *userdata, Pasteboard_NotifyType type)
{
    (void) type;
    pthread_mutex_lock(&ohos_clipboard_mutex);
    SDL_VideoDevice *_this = (SDL_VideoDevice *) userdata;
    if (!_this || _this != ohos_clipboard_device || !_this->internal) {
        pthread_mutex_unlock(&ohos_clipboard_mutex);
        return;
    }
    SDL_VideoData *data = _this->internal;

    if (data->clipboard_set) {
        data->clipboard_set = false;  // this was us, ignore it.
        pthread_mutex_unlock(&ohos_clipboard_mutex);
        return;
    }

    OH_Pasteboard *pasteboard = (OH_Pasteboard *) data->oh_pasteboard;
    if (!pasteboard) {
        pthread_mutex_unlock(&ohos_clipboard_mutex);
        return;
    }

    const char *mimetype = "text/plain";
    if (OH_Pasteboard_HasType(pasteboard, mimetype)) {
        const size_t slen = SDL_strlen(mimetype);
        const size_t allocationsize = (slen + 1) + (sizeof (char *) * 2);
        char **new_mime_types = SDL_AllocateTemporaryMemory(allocationsize);
        if (new_mime_types) {
            char *ptr = (char *)(new_mime_types + 2);
            SDL_strlcpy(ptr, mimetype, slen + 1);
            new_mime_types[0] = ptr;
            new_mime_types[1] = NULL;
            SDL_SendClipboardUpdate(false, new_mime_types, 1);
        }
    }
    pthread_mutex_unlock(&ohos_clipboard_mutex);
}

static void PasteboardFinalizeCallback(void *userdata)
{
    (void) userdata;
}

void OPENHARMONY_InitClipboard(SDL_VideoDevice *_this)
{
    pthread_mutex_lock(&ohos_clipboard_mutex);
    SDL_VideoData *data = _this->internal;
    ohos_clipboard_device = _this;
    data->clipboard_set = false;

    OH_Pasteboard *pasteboard = OH_Pasteboard_Create();
    data->oh_pasteboard = pasteboard;

    OH_PasteboardObserver *observer = OH_PasteboardObserver_Create();
    data->oh_pasteboard_observer = observer;
    if (observer) {
        OH_PasteboardObserver_SetData(observer, _this, PasteboardNotifyCallback, PasteboardFinalizeCallback);
    }
    pthread_mutex_unlock(&ohos_clipboard_mutex);

    if (pasteboard && observer) {
        OH_Pasteboard_Subscribe(pasteboard, NOTIFY_LOCAL_DATA_CHANGE, observer);
    }
}

void OPENHARMONY_QuitClipboard(SDL_VideoDevice *_this)
{
    pthread_mutex_lock(&ohos_clipboard_mutex);
    SDL_VideoData *data = _this->internal;
    if (ohos_clipboard_device == _this) {
        ohos_clipboard_device = NULL;
    }

    OH_PasteboardObserver *observer = (OH_PasteboardObserver *) data->oh_pasteboard_observer;
    OH_Pasteboard *pasteboard = (OH_Pasteboard *) data->oh_pasteboard;
    data->oh_pasteboard_observer = NULL;
    data->oh_pasteboard = NULL;
    pthread_mutex_unlock(&ohos_clipboard_mutex);

    if (observer && pasteboard) {
        OH_Pasteboard_Unsubscribe(pasteboard, NOTIFY_LOCAL_DATA_CHANGE, observer);
    }

    if (observer) {
        OH_PasteboardObserver_Destroy(observer);
    }

    if (pasteboard) {
        OH_Pasteboard_Destroy(pasteboard);
    }
}]=])
