#include "paths.h"
#include "corebridge.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

static QString envPath(const char *name)
{
    const QByteArray v = qgetenv(name);
    return v.isEmpty() ? QString() : QDir::cleanPath(QString::fromLocal8Bit(v));
}

QString Paths::configDir()
{
    QString base = envPath("XDG_CONFIG_HOME");
    if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/.config");
    return base + QStringLiteral("/AliceHub");
}

void Paths::bootstrap()
{
    // The shared C core resolves the root once (hub_root, pthread_once):
    //   $ALICEHUB_DATA_DIR | $ALICEHUB_ROOT > <exe>/AliceHub-data > $XDG_DATA_HOME/AliceHub.
    // The desktop client adds one optional step in front: storage-location.json written by the
    // "move data root" setting (same file name as the Windows client), exported as ALICEHUB_DATA_DIR.
    if (!envPath("ALICEHUB_DATA_DIR").isEmpty() || !envPath("ALICEHUB_ROOT").isEmpty()) return;
    QFile f(configDir() + QStringLiteral("/storage-location.json"));
    if (!f.open(QIODevice::ReadOnly)) return;
    const QString p = QJsonDocument::fromJson(f.readAll()).object().value("DataRoot").toString();
    if (QDir::isAbsolutePath(p)) qputenv("ALICEHUB_DATA_DIR", QDir::cleanPath(p).toLocal8Bit());
}

QString Paths::dataRoot()
{
    static const QString cached = [] {
        bootstrap();
        const QString r = Core::root();
        QDir().mkpath(r);
        return r;
    }();
    return cached;
}

QString Paths::settingsFile() { return dataRoot() + QStringLiteral("/settings.json"); }

QString Paths::engineId(int engine)
{
    static const char *ids[] = {"system3", "xsystem35", "xsystem4"};
    return QString::fromLatin1(ids[qBound(0, engine, 2)]);
}
QString Paths::gamesDir(int e) { return dataRoot() + '/' + engineId(e) + QStringLiteral("/games"); }
QString Paths::savesDir(int e) { return dataRoot() + '/' + engineId(e) + QStringLiteral("/saves"); }
QString Paths::logsDir() { return dataRoot() + QStringLiteral("/logs"); }

QString Paths::assetDir()
{
    const QString env = envPath("ALICEHUB_ASSET_DIR");
    if (!env.isEmpty()) return env;
    const QString appdir = envPath("APPDIR");
    const QStringList cands = {
        appdir.isEmpty() ? QString() : appdir + QStringLiteral("/usr/share/alicehub"),
        QCoreApplication::applicationDirPath() + QStringLiteral("/share/alicehub"),
        QStringLiteral("/usr/share/alicehub"),
        QStringLiteral("/app/share/alicehub"),   // Flatpak
    };
    for (const QString &c : cands) {
        if (c.isEmpty()) continue;
        if (QFileInfo(c).isDir()) return c;
    }
    return {};
}

QString Paths::findEngineBinary(int engine)
{
    const QString id = engineId(engine);
    const QString appdir = envPath("APPDIR");
    const QStringList dirs = {
        envPath("ALICEHUB_ENGINE_DIR"),
        appdir.isEmpty() ? QString() : appdir + QStringLiteral("/usr/lib/alicehub"),
        QCoreApplication::applicationDirPath() + QStringLiteral("/engines"),
        QCoreApplication::applicationDirPath(),
        QStringLiteral("/app/lib/alicehub"),       // Flatpak
        QStringLiteral("/usr/lib/alicehub"),
        QStringLiteral("/usr/libexec/alicehub"),
    };
    for (const QString &d : dirs) {
        if (d.isEmpty()) continue;
        const QFileInfo fi(d + '/' + id);
        if (fi.isFile() && fi.isExecutable()) return fi.absoluteFilePath();
    }
    return {};
}
