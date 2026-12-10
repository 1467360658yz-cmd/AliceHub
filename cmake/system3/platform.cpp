#include <SDL.h>
#include <string>
#if defined(__ANDROID__) || defined(ALICEHUB_LINUX)
#include <cstdlib>
#endif
#if defined(__ANDROID__)
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <deque>
#include <jni.h>
#include <mutex>
#endif
#if defined(__SWITCH__)
#include <cstdint>
#include <cstring>
#include <switch.h>
#include <vector>
#endif

#ifdef ALICEHUB_IOS
int system3_entry(int argc, char **argv);

extern "C" __attribute__((visibility("default"))) int system3_main(int argc, char **argv)
{
    SDL_SetHint(SDL_HINT_ORIENTATIONS, "LandscapeLeft LandscapeRight");
    return system3_entry(argc, argv);
}
#endif

#ifdef __SWITCH__
int system3_switch_entry(int argc, char **argv);

extern "C" int alicehub_switch_engine_main(int argc, char **argv)
{
    return system3_switch_entry(argc, argv);
}

static SDL_RWops *open_switch_shared_font()
{
    static std::vector<uint8_t> cached_shared_font;
    if (cached_shared_font.empty() && R_SUCCEEDED(plInitialize(PlServiceType_User))) {
        static const PlSharedFontType order[] = {
            PlSharedFontType_Standard,
            PlSharedFontType_ChineseSimplified,
            PlSharedFontType_ExtChineseSimplified,
            PlSharedFontType_ChineseTraditional,
            PlSharedFontType_KO,
        };
        for (PlSharedFontType font_type : order) {
            PlFontData font;
            if (R_SUCCEEDED(plGetSharedFontByType(&font, font_type)) && font.address && font.size > 0) {
                cached_shared_font.resize(font.size);
                std::memcpy(cached_shared_font.data(), font.address, font.size);
                break;
            }
        }
        plExit();
    }
    if (cached_shared_font.empty())
        return nullptr;
    return SDL_RWFromConstMem(cached_shared_font.data(), static_cast<int>(cached_shared_font.size()));
}
#endif

SDL_RWops *open_resource(const char *name, const char *type)
{
#if defined(__SWITCH__)
    if (SDL_RWops *rw = SDL_RWFromFile((std::string("romfs:/") + type + "/" + name).c_str(), "rb"))
        return rw;
    if (std::string(type) == "fonts") {
        if (SDL_RWops *rw = SDL_RWFromFile((std::string("sdmc:/switch/alicehub/assets/fonts/") + name).c_str(), "rb"))
            return rw;
        if (SDL_RWops *rw = SDL_RWFromFile("sdmc:/switch/alicehub/assets/fonts/MTLc3m.ttf", "rb"))
            return rw;
        if (SDL_RWops *rw = SDL_RWFromFile("sdmc:/switch/alicehub/assets/fonts/VL-Gothic-Regular.ttf", "rb"))
            return rw;
        return open_switch_shared_font();
    }
    return nullptr;
#else
    std::string path;
#if !defined(__ANDROID__)
#ifdef ALICEHUB_LINUX
    const char *env_dir = std::getenv("ALICEHUB_SYSTEM3_DATA_DIR");
    if (env_dir && *env_dir) {
        std::string env_path = env_dir;
        if (env_path.back() != '/')
            env_path += '/';
        if (SDL_RWops *rw = SDL_RWFromFile((env_path + type + "/" + name).c_str(), "rb"))
            return rw;
        if (SDL_RWops *rw = SDL_RWFromFile((env_path + "system3/" + type + "/" + name).c_str(), "rb"))
            return rw;
    }
#endif
    char *base = SDL_GetBasePath();
    if (!base)
        return nullptr;
    path = base;
    SDL_free(base);
#ifdef ALICEHUB_LINUX
    if (SDL_RWops *rw = SDL_RWFromFile((path + type + "/" + name).c_str(), "rb"))
        return rw;
    if (SDL_RWops *rw = SDL_RWFromFile((path + "../share/alicehub/system3/" + type + "/" + name).c_str(), "rb"))
        return rw;
    if (SDL_RWops *rw = SDL_RWFromFile((path + "../share/alicehub/" + type + "/" + name).c_str(), "rb"))
        return rw;
    if (SDL_RWops *rw = SDL_RWFromFile((path + "../share/system3/" + type + "/" + name).c_str(), "rb"))
        return rw;
#endif
#endif
#ifdef ALICEHUB_IOS
    if (std::string(type) == "fonts")
        return SDL_RWFromFile((path + name).c_str(), "rb");
    path += "system3/";
#endif
    return SDL_RWFromFile((path + type + "/" + name).c_str(), "rb");
#endif
}

SDL_RWops *open_file(const char *name)
{
#ifdef __ANDROID__
    // SDL loads relative paths from APK assets; game data is on disk.
    char *path = realpath(name, nullptr);
    if (!path)
        return nullptr;
    SDL_RWops *file = SDL_RWFromFile(path, "rb");
    free(path);
    return file;
#else
    return SDL_RWFromFile(name, "rb");
#endif
}

#ifdef __ANDROID__
namespace {

constexpr size_t kSys3CapRingCap = 64;
constexpr size_t kSys3CapEntryMax = 4096;
constexpr int64_t kSys3CapIdleFlushMs = 450;

struct Sys3CapEntry {
    int64_t seq;
    char kind;
    std::string text;
};

std::atomic<bool> g_sys3_cap_enabled{false};
std::atomic<bool> g_sys3_inject_enabled{false};
JavaVM *g_sys3_inject_jvm = nullptr;
jclass g_sys3_inject_bridge_cls = nullptr;
jmethodID g_sys3_inject_mid = nullptr;
jmethodID g_sys3_begin_mid = nullptr;
jmethodID g_sys3_poll_mid = nullptr;
jmethodID g_sys3_prefetch_mid = nullptr;
std::mutex g_sys3_inject_jni_mutex;
std::mutex g_sys3_cap_mutex;
std::deque<Sys3CapEntry> g_sys3_cap_ring;
int64_t g_sys3_cap_seq = 0;
std::string g_sys3_cap_pending;
int64_t g_sys3_cap_last_append_ms = 0;

int64_t sys3_cap_now_ms()
{
    using namespace std::chrono;
    return duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}

void sys3_cap_flush_locked()
{
    if (g_sys3_cap_pending.empty())
        return;
    size_t start = 0;
    size_t end = g_sys3_cap_pending.size();
    while (start < end && static_cast<unsigned char>(g_sys3_cap_pending[start]) <= 0x20)
        start++;
    while (end > start && static_cast<unsigned char>(g_sys3_cap_pending[end - 1]) <= 0x20)
        end--;
    std::string trimmed;
    if (end > start) {
        trimmed.assign(g_sys3_cap_pending, start, end - start);
        for (char &ch : trimmed) {
            unsigned char u = static_cast<unsigned char>(ch);
            if (u == 0x1e || u == 0x00)
                ch = ' ';
        }
    }
    g_sys3_cap_pending.clear();
    if (trimmed.empty())
        return;

    if (g_sys3_cap_ring.size() >= kSys3CapRingCap)
        g_sys3_cap_ring.pop_front();
    g_sys3_cap_seq++;
    g_sys3_cap_ring.push_back(Sys3CapEntry{g_sys3_cap_seq, 'F', std::move(trimmed)});
}

}  // namespace

extern "C" {

void alicehub_sys3_texthook_char(int /*page*/, int c)
{
    if (!g_sys3_cap_enabled.load(std::memory_order_relaxed) || c <= 0)
        return;
    char encoded[4];
    size_t n = 0;
    if (c <= 0x7f) {
        encoded[0] = static_cast<char>(c);
        n = 1;
    } else if (c <= 0x7ff) {
        encoded[0] = static_cast<char>(0xc0 | (c >> 6));
        encoded[1] = static_cast<char>(0x80 | (c & 0x3f));
        n = 2;
    } else if (c <= 0xffff) {
        encoded[0] = static_cast<char>(0xe0 | (c >> 12));
        encoded[1] = static_cast<char>(0x80 | ((c >> 6) & 0x3f));
        encoded[2] = static_cast<char>(0x80 | (c & 0x3f));
        n = 3;
    } else if (c <= 0x10ffff) {
        encoded[0] = static_cast<char>(0xf0 | (c >> 18));
        encoded[1] = static_cast<char>(0x80 | ((c >> 12) & 0x3f));
        encoded[2] = static_cast<char>(0x80 | ((c >> 6) & 0x3f));
        encoded[3] = static_cast<char>(0x80 | (c & 0x3f));
        n = 4;
    }
    if (n == 0)
        return;
    std::lock_guard<std::mutex> lock(g_sys3_cap_mutex);
    if (g_sys3_cap_pending.size() + n <= kSys3CapEntryMax) {
        g_sys3_cap_pending.append(encoded, n);
        g_sys3_cap_last_append_ms = sys3_cap_now_ms();
    }
}

void alicehub_sys3_texthook_newline(void)
{
    if (!g_sys3_cap_enabled.load(std::memory_order_relaxed))
        return;
    std::lock_guard<std::mutex> lock(g_sys3_cap_mutex);
    if (!g_sys3_cap_pending.empty() && g_sys3_cap_pending.back() != '\n' &&
            g_sys3_cap_pending.size() < kSys3CapEntryMax) {
        g_sys3_cap_pending.push_back('\n');
        g_sys3_cap_last_append_ms = sys3_cap_now_ms();
    }
}

void alicehub_sys3_texthook_nextpage(void)
{
    if (!g_sys3_cap_enabled.load(std::memory_order_relaxed))
        return;
    std::lock_guard<std::mutex> lock(g_sys3_cap_mutex);
    sys3_cap_flush_locked();
}

void alicehub_sys3_texthook_keywait(void)
{
    if (!g_sys3_cap_enabled.load(std::memory_order_relaxed))
        return;
    std::lock_guard<std::mutex> lock(g_sys3_cap_mutex);
    sys3_cap_flush_locked();
}

bool alicehub_sys3_is_inject_enabled(void)
{
    return g_sys3_inject_enabled.load(std::memory_order_relaxed);
}

char *alicehub_sys3_translate_for_inject(const char *utf8, bool cache_only)
{
    if (!utf8 || !*utf8 || !alicehub_sys3_is_inject_enabled())
        return nullptr;
    size_t utf_len = std::strlen(utf8);
    if (utf_len == 0)
        return nullptr;

    JavaVM *jvm = nullptr;
    jclass cls = nullptr;
    jmethodID begin_mid = nullptr;
    jmethodID poll_mid = nullptr;
    jmethodID sync_mid = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_sys3_inject_jni_mutex);
        jvm = g_sys3_inject_jvm;
        cls = g_sys3_inject_bridge_cls;
        begin_mid = g_sys3_begin_mid;
        poll_mid = g_sys3_poll_mid;
        sync_mid = g_sys3_inject_mid;
    }
    if (!jvm || !cls || (!begin_mid && !sync_mid))
        return nullptr;

    JNIEnv *env = nullptr;
    bool attached = false;
    jint rc = jvm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (rc == JNI_EDETACHED) {
        if (jvm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env)
            return nullptr;
        attached = true;
    } else if (rc != JNI_OK || !env) {
        return nullptr;
    }

    auto extract_bytes = [&](jbyteArray arr) -> char * {
        jsize out_len = env->GetArrayLength(arr);
        if (out_len <= 0)
            return nullptr;
        char *buf = static_cast<char *>(std::malloc(static_cast<size_t>(out_len) + 1));
        if (buf) {
            env->GetByteArrayRegion(arr, 0, out_len, reinterpret_cast<jbyte *>(buf));
            buf[out_len] = '\0';
        }
        return buf;
    };

    char *result = nullptr;
    jbyteArray in_arr = env->NewByteArray(static_cast<jsize>(utf_len));
    if (in_arr) {
        env->SetByteArrayRegion(
                in_arr, 0, static_cast<jsize>(utf_len),
                reinterpret_cast<const jbyte *>(utf8));
        if (begin_mid && poll_mid) {
            jbyteArray out_arr = static_cast<jbyteArray>(
                    env->CallStaticObjectMethod(cls, begin_mid, in_arr, cache_only ? JNI_TRUE : JNI_FALSE));
            bool pending = false;
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            } else if (out_arr) {
                if (env->GetArrayLength(out_arr) > 0) {
                    result = extract_bytes(out_arr);
                } else {
                    pending = true;
                }
            }
            if (out_arr)
                env->DeleteLocalRef(out_arr);

            // Non-freezing wait: pump SDL events every 16ms while background worker finishes.
            if (pending && !cache_only) {
                const int64_t deadline_ms = sys3_cap_now_ms() + 15000;
                while (alicehub_sys3_is_inject_enabled() && sys3_cap_now_ms() < deadline_ms) {
                    SDL_PumpEvents();
                    SDL_Delay(16);
                    jbyteArray poll_arr = static_cast<jbyteArray>(
                            env->CallStaticObjectMethod(cls, poll_mid, in_arr));
                    bool still_running = false;
                    if (env->ExceptionCheck()) {
                        env->ExceptionClear();
                    } else if (poll_arr) {
                        if (env->GetArrayLength(poll_arr) > 0) {
                            result = extract_bytes(poll_arr);
                        } else {
                            still_running = true;
                        }
                    }
                    if (poll_arr)
                        env->DeleteLocalRef(poll_arr);
                    if (result || !still_running)
                        break;
                }
            }
        } else if (sync_mid) {
            jbyteArray out_arr = static_cast<jbyteArray>(
                    env->CallStaticObjectMethod(cls, sync_mid, in_arr, cache_only ? JNI_TRUE : JNI_FALSE));
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
            } else if (out_arr) {
                result = extract_bytes(out_arr);
            }
            if (out_arr)
                env->DeleteLocalRef(out_arr);
        }
        env->DeleteLocalRef(in_arr);
    }

    if (attached)
        jvm->DetachCurrentThread();
    return result;
}

void alicehub_sys3_prefetch_batch(const char *payload_utf8, size_t len, bool blocking)
{
    if (!payload_utf8 || len == 0 || !alicehub_sys3_is_inject_enabled())
        return;

    JavaVM *jvm = nullptr;
    jclass cls = nullptr;
    jmethodID mid = nullptr;
    {
        std::lock_guard<std::mutex> lock(g_sys3_inject_jni_mutex);
        jvm = g_sys3_inject_jvm;
        cls = g_sys3_inject_bridge_cls;
        mid = g_sys3_prefetch_mid;
    }
    if (!jvm || !cls || !mid)
        return;

    JNIEnv *env = nullptr;
    bool attached = false;
    jint rc = jvm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6);
    if (rc == JNI_EDETACHED) {
        if (jvm->AttachCurrentThread(&env, nullptr) != JNI_OK || !env)
            return;
        attached = true;
    } else if (rc != JNI_OK || !env) {
        return;
    }

    jbyteArray in_arr = env->NewByteArray(static_cast<jsize>(len));
    if (in_arr) {
        env->SetByteArrayRegion(
                in_arr, 0, static_cast<jsize>(len),
                reinterpret_cast<const jbyte *>(payload_utf8));
        env->CallStaticVoidMethod(cls, mid, in_arr, blocking ? JNI_TRUE : JNI_FALSE);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
        }
        env->DeleteLocalRef(in_arr);
    }

    if (attached)
        jvm->DetachCurrentThread();
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_AiTranslateBridge_nativeSetInjectEnabled(
        JNIEnv *env, jclass clazz, jboolean enabled)
{
    {
        std::lock_guard<std::mutex> lock(g_sys3_inject_jni_mutex);
        if (!g_sys3_inject_jvm) {
            env->GetJavaVM(&g_sys3_inject_jvm);
        }
        if (!g_sys3_inject_bridge_cls && clazz) {
            g_sys3_inject_bridge_cls = static_cast<jclass>(env->NewGlobalRef(clazz));
        }
        if (!g_sys3_inject_mid && g_sys3_inject_bridge_cls) {
            g_sys3_inject_mid = env->GetStaticMethodID(
                    g_sys3_inject_bridge_cls, "translateForInject", "([BZ)[B");
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                g_sys3_inject_mid = nullptr;
            }
        }
        if (!g_sys3_begin_mid && g_sys3_inject_bridge_cls) {
            g_sys3_begin_mid = env->GetStaticMethodID(
                    g_sys3_inject_bridge_cls, "beginTranslateForInject", "([BZ)[B");
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                g_sys3_begin_mid = nullptr;
            }
        }
        if (!g_sys3_poll_mid && g_sys3_inject_bridge_cls) {
            g_sys3_poll_mid = env->GetStaticMethodID(
                    g_sys3_inject_bridge_cls, "pollTranslateForInject", "([B)[B");
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                g_sys3_poll_mid = nullptr;
            }
        }
        if (!g_sys3_prefetch_mid && g_sys3_inject_bridge_cls) {
            g_sys3_prefetch_mid = env->GetStaticMethodID(
                    g_sys3_inject_bridge_cls, "prefetchBatchForInject", "([BZ)V");
            if (env->ExceptionCheck()) {
                env->ExceptionClear();
                g_sys3_prefetch_mid = nullptr;
            }
        }
    }
    g_sys3_inject_enabled.store(enabled == JNI_TRUE, std::memory_order_release);
}

JNIEXPORT void JNICALL
Java_io_github_kichikuou_xsystem4_AiTranslateBridge_nativeSetTextCaptureEnabled(
        JNIEnv *env, jclass clazz, jboolean enabled)
{
    (void)env;
    (void)clazz;
    const bool enable = (enabled == JNI_TRUE);
    g_sys3_cap_enabled.store(enable, std::memory_order_release);
    if (!enable) {
        std::lock_guard<std::mutex> lock(g_sys3_cap_mutex);
        g_sys3_cap_pending.clear();
    }
}

JNIEXPORT jbyteArray JNICALL
Java_io_github_kichikuou_xsystem4_AiTranslateBridge_nativePollCapturedText(
        JNIEnv *env, jclass clazz, jlong afterSeq)
{
    (void)clazz;
    std::string payload;
    {
        std::lock_guard<std::mutex> lock(g_sys3_cap_mutex);
        if (g_sys3_cap_enabled.load(std::memory_order_relaxed) &&
                !g_sys3_cap_pending.empty() &&
                (sys3_cap_now_ms() - g_sys3_cap_last_append_ms) >= kSys3CapIdleFlushMs) {
            sys3_cap_flush_locked();
        }
        if (g_sys3_cap_ring.empty() || g_sys3_cap_seq <= static_cast<int64_t>(afterSeq))
            return nullptr;

        char header[32];
        int hlen = std::snprintf(header, sizeof(header), "%lld\n", static_cast<long long>(g_sys3_cap_seq));
        if (hlen > 0)
            payload.append(header, static_cast<size_t>(hlen));
        bool emitted = false;
        for (const Sys3CapEntry &entry : g_sys3_cap_ring) {
            if (entry.seq > static_cast<int64_t>(afterSeq)) {
                if (emitted)
                    payload.push_back(static_cast<char>(0x1e));
                payload.push_back(entry.kind);
                payload.push_back('\t');
                payload.append(entry.text);
                emitted = true;
            }
        }
        if (!emitted)
            return nullptr;
    }

    jbyteArray arr = env->NewByteArray(static_cast<jsize>(payload.size()));
    if (arr) {
        env->SetByteArrayRegion(
                arr, 0, static_cast<jsize>(payload.size()),
                reinterpret_cast<const jbyte *>(payload.data()));
    }
    return arr;
}

}  // extern "C"
#endif
