#include "audioprobe.h"
#include <SDL.h>
#include <QMutex>

namespace AudioProbe {

QVariantMap probe(const QString &driver)
{
    static QMutex lock;          // SDL audio init is process global
    QMutexLocker guard(&lock);
    QVariantMap m;
    QStringList drivers;
    for (int i = 0; i < SDL_GetNumAudioDrivers(); ++i) drivers << QString::fromUtf8(SDL_GetAudioDriver(i));
    m["drivers"] = drivers;
    const QByteArray want = driver.toUtf8();
    // Select the driver through the hint instead of SDL_AudioInit(): with sdl2-compat (SDL 2.32 on top of
    // SDL3, as in the KDE 6.11 runtime) the default init fails on machines without a real audio backend
    // and SDL_AudioInit() is not a reliable way to switch drivers afterwards.
    const bool explicitDriver = !(want.isEmpty() || want == "auto");
    SDL_SetHint(SDL_HINT_AUDIODRIVER, explicitDriver ? want.constData() : nullptr);
    const bool ok = SDL_InitSubSystem(SDL_INIT_AUDIO) == 0;
    SDL_SetHint(SDL_HINT_AUDIODRIVER, nullptr);
    if (!ok) {
        m["error"] = QString::fromUtf8(SDL_GetError());
        m["canOpen"] = false;
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return m;
    }
    m["current"] = QString::fromUtf8(SDL_GetCurrentAudioDriver() ? SDL_GetCurrentAudioDriver() : "");
    QStringList devices;
    for (int i = 0; i < SDL_GetNumAudioDevices(0); ++i) devices << QString::fromUtf8(SDL_GetAudioDeviceName(i, 0));
    m["devices"] = devices;
    SDL_AudioSpec spec{};
    spec.freq = 44100; spec.format = AUDIO_S16SYS; spec.channels = 2; spec.samples = 1024;
    const SDL_AudioDeviceID dev = SDL_OpenAudioDevice(nullptr, 0, &spec, nullptr, 0);
    m["canOpen"] = dev != 0;
    if (dev) SDL_CloseAudioDevice(dev); else m["error"] = QString::fromUtf8(SDL_GetError());
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
    return m;
}

bool hasOutput(const QString &driver)
{
    const QVariantMap m = probe(driver);
    return m.value("canOpen").toBool() && m.value("current").toString() != QLatin1String("dummy");
}

}
