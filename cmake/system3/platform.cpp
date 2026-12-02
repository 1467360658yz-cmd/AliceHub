#include <SDL.h>
#include <string>
#if defined(__ANDROID__) || defined(ALICEHUB_LINUX)
#include <cstdlib>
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
