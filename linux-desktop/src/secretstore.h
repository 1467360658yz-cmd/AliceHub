#pragma once
#include <QHash>
#include <QObject>
#include <QString>

// Secrets (WebDAV password) live in the desktop keyring via the freedesktop Secret Service
// (KWallet on Plasma, GNOME Keyring on GNOME) through QtKeychain. They are never written to
// settings.json / webdav.json. Without a keyring the value is kept for the session only.
class SecretStore : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY changed)
public:
    explicit SecretStore(QString service = QStringLiteral("org.alicehub.AliceHub"), QObject *parent = nullptr);
    bool available() const;
    QString read(const QString &key);
    bool write(const QString &key, const QString &value);
    bool remove(const QString &key);
    bool hasSessionEntry(const QString &key) const { return m_session.contains(key); }
    QString lastError() const { return m_error; }
signals:
    void changed();
private:
    QString m_service, m_error;
    QHash<QString, QString> m_session;
};
