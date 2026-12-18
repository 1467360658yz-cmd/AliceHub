#pragma once
#include "async.h"
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

// The C core resolves its data root once per process (pthread_once), so every test binary points
// ALICEHUB_DATA_DIR at a fresh temporary directory before anything touches the core.
#define ALICEHUB_TEST_MAIN(Class)                                                   \
    int main(int argc, char **argv)                                                 \
    {                                                                               \
        QTemporaryDir root;                                                         \
        qputenv("ALICEHUB_DATA_DIR", root.path().toLocal8Bit());                    \
        qputenv("ALICEHUB_NO_KEYRING", "1");                                        \
        QCoreApplication app(argc, argv);                                           \
        Class t;                                                                    \
        const int rc = QTest::qExec(&t, argc, argv);                                \
        Async::shutdownAndDrain();                                                  \
        return rc;                                                                  \
    }

namespace TestUtil {
inline QString root() { return QString::fromLocal8Bit(qgetenv("ALICEHUB_DATA_DIR")); }

inline bool put(const QString &path, const QByteArray &data)
{
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    return f.write(data) == data.size();
}

inline QByteArray slurp(const QString &path)
{
    QFile f(path);
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

// Minimal launchable fixtures that satisfy the same checks as validate_engine_target().
inline bool makeSystem3(const QString &dir)
{
    QByteArray disk(4096, '\0');
    disk[0] = 2; disk[1] = 0;   // link sector 2
    disk[2] = 5; disk[3] = 0;   // data sector 5  ->  (5-1)*256 = 1024 < 4096
    return put(dir + "/ADISK.DAT", disk) && put(dir + "/ACG.DAT", QByteArray(1024, 'g'));
}
inline bool makeSystem35(const QString &dir, bool withGr = true)
{
    bool ok = put(dir + "/GameSA.ALD", QByteArray(512, 'x'));
    if (withGr) ok = ok && put(dir + "/xsystem35.gr", "SAGameSA.ALD\n");
    return ok;
}
inline bool makeSystem4(const QString &dir, const QStringList &ains = {"Game.ain"})
{
    bool ok = true;
    for (const QString &a : ains) ok = ok && put(dir + '/' + a, QByteArray("AI2\0\0\0\0\0", 8) + QByteArray(256, 'a'));
    return ok;
}
inline QString gameDir(int engine, const QString &name)
{
    static const char *ids[] = {"system3", "xsystem35", "xsystem4"};
    return root() + '/' + ids[engine] + "/games/" + name;
}
}
