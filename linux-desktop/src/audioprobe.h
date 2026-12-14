#pragma once
#include <QVariantMap>

// SDL2 audio probing for the audio diagnostics page and the AutoFallbackToDummyAudio launch rule
// (Windows AudioDiagnostics.cs): lists drivers / output devices and whether a device can be opened.
namespace AudioProbe {
QVariantMap probe(const QString &driver = QString());  // {drivers[], current, devices[], canOpen, error}
bool hasOutput(const QString &driver = QString());
}
