#pragma once
#include <QHash>
#include <QList>
#include <QObject>
#include <QSet>
#include <QString>

// Secrets (WebDAV password, translation API key) live in the desktop keyring via the
// freedesktop Secret Service (KWallet on Plasma, GNOME Keyring on GNOME) through QtKeychain.
// They are never written to settings.json / webdav.json. Without a keyring the value is kept
// for the session only.
class SecretStore : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QString lastError READ lastError NOTIFY changed)
public:
    explicit SecretStore(QString service = QStringLiteral("org.alicehub.AliceHub"), QObject *parent = nullptr);
    bool available() const;
    QString read(const QString &key);
    void prefetch(const QString &key);
    bool write(const QString &key, const QString &value);
    bool remove(const QString &key);
    bool hasSessionEntry(const QString &key) const { return m_session.contains(key); }
    QString lastError() const { return m_error; }
signals:
    void changed();
private:
    // Keep class layout invariant regardless of PRIVATE HAVE_QTKEYCHAIN so all targets
    // linking alicehub_desktop_app agree on sizeof(SecretStore) and member offsets.
    struct PendingOp {
        enum class Kind { Write, Remove } kind;
        QString key;
        QString value;
    };
#ifdef HAVE_QTKEYCHAIN
    void enqueueMutation(PendingOp op);
    void pumpMutations();
#endif
    [[maybe_unused]] QList<PendingOp> m_pendingOps;
    [[maybe_unused]] bool m_mutationRunning = false;
    QString m_service, m_error;
    QHash<QString, QString> m_session;
    QSet<QString> m_loadedKeys;
    QSet<QString> m_inFlightReads;
};
