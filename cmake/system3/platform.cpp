#include <SDL.h>
#include <string>
#if defined(__ANDROID__) || defined(ALICEHUB_LINUX)
#include <cstdlib>
#endif
#ifdef __ANDROID__
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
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

constexpr off_t kSys3FullLogMaxBytes = 6 * 1024 * 1024;
pthread_mutex_t g_sys3_log_mutex = PTHREAD_MUTEX_INITIALIZER;
SDL_LogOutputFunction g_sys3_prev_log_fn = nullptr;
void *g_sys3_prev_log_ud = nullptr;
bool g_sys3_log_hooked = false;

const char *sys3_sdl_prio_str(SDL_LogPriority prio)
{
    switch (prio) {
    case SDL_LOG_PRIORITY_VERBOSE:  return "VERBOSE";
    case SDL_LOG_PRIORITY_DEBUG:    return "DEBUG";
    case SDL_LOG_PRIORITY_INFO:     return "INFO";
    case SDL_LOG_PRIORITY_WARN:     return "WARN";
    case SDL_LOG_PRIORITY_ERROR:    return "ERROR";
    case SDL_LOG_PRIORITY_CRITICAL: return "FATAL";
    default:                        return "INFO";
    }
}

void sys3_full_log_write(const char *tag, const char *level, const char *msg)
{
    const char *path = std::getenv("ALICEHUB_FULL_LOG_PATH");
    if (!path || !*path || !msg)
        return;
    size_t msg_len = std::strlen(msg);
    while (msg_len > 0 && (msg[msg_len - 1] == '\n' || msg[msg_len - 1] == '\r'))
        msg_len--;
    if (msg_len == 0)
        return;

    struct timeval tv;
    gettimeofday(&tv, nullptr);
    struct tm tm_buf;
    localtime_r(&tv.tv_sec, &tm_buf);

    char line[2048];
    int n = std::snprintf(
        line, sizeof(line),
        "%04d-%02d-%02d %02d:%02d:%02d.%03d [%s/%s] %.*s\n",
        tm_buf.tm_year + 1900, tm_buf.tm_mon + 1, tm_buf.tm_mday,
        tm_buf.tm_hour, tm_buf.tm_min, tm_buf.tm_sec, static_cast<int>(tv.tv_usec / 1000),
        level ? level : "INFO", tag ? tag : "system3",
        static_cast<int>(msg_len > 1900 ? 1900 : msg_len), msg);
    if (n <= 0)
        return;
    size_t write_len = static_cast<size_t>(n) < sizeof(line) ? static_cast<size_t>(n) : sizeof(line) - 1;
    if (line[write_len - 1] != '\n')
        line[write_len - 1] = '\n';

    bool is_fatal = (level && level[0] == 'F');
    if (is_fatal) {
        if (pthread_mutex_trylock(&g_sys3_log_mutex) != 0)
            return;
    } else {
        pthread_mutex_lock(&g_sys3_log_mutex);
    }

    int fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd >= 0) {
        struct stat st;
        if (fstat(fd, &st) == 0 && st.st_size >= kSys3FullLogMaxBytes) {
            close(fd);
            char backup[PATH_MAX + 4];
            std::snprintf(backup, sizeof(backup), "%s.1", path);
            rename(path, backup);
            fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
        }
        if (fd >= 0) {
            ssize_t unused_r = write(fd, line, write_len);
            (void)unused_r;
            close(fd);
        }
    }

    pthread_mutex_unlock(&g_sys3_log_mutex);
}

void sys3_sdl_log_cb(void *userdata, int category, SDL_LogPriority priority, const char *message)
{
    (void)userdata;
    if (g_sys3_prev_log_fn)
        g_sys3_prev_log_fn(g_sys3_prev_log_ud, category, priority, message);
    if (message && *message)
        sys3_full_log_write(category == SDL_LOG_CATEGORY_APPLICATION ? "system3" : "SDL2",
                            sys3_sdl_prio_str(priority), message);
}

} // namespace

void alicehub_sys3_init_android_logging(int argc, char **argv)
{
    const char *full_log = std::getenv("ALICEHUB_FULL_LOG_PATH");
    const char *sdl_verbose = std::getenv("ALICEHUB_SDL_VERBOSE");
    const char *verbose = std::getenv("ALICEHUB_VERBOSE_LOG");
    const char *level_env = std::getenv("ALICEHUB_ENGINE_LOG_LEVEL");
    int engine_lv = (level_env && *level_env) ? std::atoi(level_env) : 0;

    if ((sdl_verbose && std::strcmp(sdl_verbose, "1") == 0) || engine_lv >= 5) {
        SDL_LogSetAllPriority(SDL_LOG_PRIORITY_VERBOSE);
    } else if (engine_lv == 4) {
        SDL_LogSetAllPriority(SDL_LOG_PRIORITY_DEBUG);
    } else if (engine_lv == 3 || (verbose && std::strcmp(verbose, "1") == 0)) {
        SDL_LogSetAllPriority(SDL_LOG_PRIORITY_INFO);
    } else if (engine_lv == 2) {
        SDL_LogSetAllPriority(SDL_LOG_PRIORITY_WARN);
    } else if (engine_lv == 1) {
        SDL_LogSetAllPriority(SDL_LOG_PRIORITY_ERROR);
    }

    if (full_log && *full_log) {
        if (!g_sys3_log_hooked) {
            SDL_LogGetOutputFunction(&g_sys3_prev_log_fn, &g_sys3_prev_log_ud);
            SDL_LogSetOutputFunction(sys3_sdl_log_cb, nullptr);
            g_sys3_log_hooked = true;
        }
        char banner[512];
        std::snprintf(
            banner, sizeof(banner),
            "=== system3 session start (pid=%d argc=%d arg_last=%s) ===",
            static_cast<int>(getpid()), argc,
            (argc > 0 && argv && argv[argc - 1]) ? argv[argc - 1] : "");
        sys3_full_log_write("system3", "INFO", banner);
    }
}

SDL_Renderer *alicehub_sys3_create_android_renderer(SDL_Window *window)
{
    const char *vsync_env = std::getenv("ALICEHUB_FORCE_VSYNC");
    bool use_vsync = true;
    if (vsync_env && (std::strcmp(vsync_env, "off") == 0 || std::strcmp(vsync_env, "0") == 0)) {
        use_vsync = false;
    }
    SDL_SetHint(SDL_HINT_RENDER_VSYNC, use_vsync ? "1" : "0");
    Uint32 vsync_flag = use_vsync ? SDL_RENDERER_PRESENTVSYNC : 0;

    const char *driver = std::getenv("ALICEHUB_2D_RENDERER");
    SDL_Renderer *renderer = nullptr;
    if (driver && std::strcmp(driver, "software") == 0) {
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "software");
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
    } else if (driver && std::strcmp(driver, "opengles2") == 0) {
        SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2");
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | vsync_flag);
    }
    if (!renderer) {
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | vsync_flag);
    }
    if (!renderer) {
        renderer = SDL_CreateRenderer(window, -1, 0);
    }
    if (renderer) {
        SDL_RendererInfo info;
        if (SDL_GetRendererInfo(renderer, &info) == 0 && info.name) {
            SDL_LogInfo(SDL_LOG_CATEGORY_APPLICATION, "system3 renderer: %s (vsync=%d)", info.name, use_vsync ? 1 : 0);
        }
    }
    return renderer;
}
#endif
