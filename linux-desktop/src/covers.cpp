#include "covers.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QUrl>

static const QHash<QString, QString> &index()
{
    static const QHash<QString, QString> idx = [] {
        QHash<QString, QString> h;
        QFile f(QStringLiteral(":/artwork/index.json"));
        if (f.open(QIODevice::ReadOnly)) {
            const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
            for (auto it = o.begin(); it != o.end(); ++it) h.insert(it.key(), it.value().toString());
        }
        return h;
    }();
    return idx;
}

QString Covers::normalizeKey(const QString &name)
{
    // generate_artwork.py: ASCII-lowercase, then drop everything except [a-z0-9] and non-ASCII.
    QString out;
    for (const QChar c : name) {
        const char16_t u = c.unicode();
        if (u >= 'A' && u <= 'Z') out += QChar(u + 32);
        else if ((u >= 'a' && u <= 'z') || (u >= '0' && u <= '9') || u >= 0x80) out += c;
    }
    return out;
}

QString Covers::builtinIcon(const QString &name)
{
    const QString k = normalizeKey(name);
    return k.isEmpty() ? QString() : index().value(k);
}

int Covers::builtinCount() { return index().size(); }

QString Covers::url(const QString &gameDir, const QStringList &names)
{
    if (!gameDir.isEmpty()) {
        for (const char *leaf : {".alicehub-cover.png", ".alicehub-cover.jpg", ".alicehub-cover.webp", "cover.png", "cover.jpg"}) {
            const QFileInfo fi(gameDir + '/' + QLatin1String(leaf));
            if (fi.isFile()) return QUrl::fromLocalFile(fi.absoluteFilePath()).toString();
        }
    }
    for (const QString &n : names) {
        const QString icon = builtinIcon(n);
        if (icon.isEmpty()) continue;
        for (const char *ext : {".webp", ".png"})
            if (QFile::exists(QStringLiteral(":/artwork/") + icon + QLatin1String(ext)))
                return QStringLiteral("qrc:/artwork/") + icon + QLatin1String(ext);
    }
    return {};
}
