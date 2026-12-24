#pragma once
// Desktop-client feature controllers that sit on top of the shared C core:
//   ModsController   — overlays / translation patches / uncensored packs (mods_catalog + mods_install)
//   SaveEditor       — Rance 10 offline save editing (xsystem4 modifier.c offline API), as SavesPage.Editor.cs
//   InputProfiles    — controller bindings + touch layout (controller_profile.c)
//   Maintenance      — cache cleaner, storage migration, diagnostic bundle, audio diagnostics, custom fonts
//   Shortcuts        — global privacy shortcut (KGlobalAccel when available)
#include <QObject>
#include <QPointer>
#include <QVariantMap>
#include <atomic>
#include <functional>
#include <memory>

class AppSettings;
class EngineLauncher;
class DownloadQueue;
class TranslationManager;

class ModsController : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    Q_PROPERTY(QVariantList releases READ releases NOTIFY changed)   // [{index,version,group,name,size,patch}]
    Q_PROPERTY(int kind READ kind NOTIFY changed)
public:
    enum Kind { All = -2, Archive = 0, Translation = 1, Uncensored = 2 };
    Q_ENUM(Kind)
    explicit ModsController(EngineLauncher *launcher, QObject *parent = nullptr);
    ~ModsController() override;
    bool busy() const { return m_busy; }
    QString status() const { return m_status; }
    double progress() const { return m_progress; }
    QVariantList releases() const;
    int kind() const { return m_kind; }
    Q_INVOKABLE QVariantMap state(int engine, const QString &name) const;     // supported/id/installed flags
    Q_INVOKABLE void clear();
    Q_INVOKABLE void browse(int engine, const QString &name, int kind);
    Q_INVOKABLE void install(int engine, const QString &name, int index);
    Q_INVOKABLE void installLocal(int engine, const QString &name, int kind, const QString &archive);
    Q_INVOKABLE void uninstall(int engine, const QString &name, int kind);
    Q_INVOKABLE void cancel() { if (m_stop) m_stop->store(true); }
    Q_INVOKABLE QVariantMap rance10UidState(int engine, const QString &name) const;
    Q_INVOKABLE QVariantMap saveRance10Uid(int engine, const QString &name, const QString &rawInput);
    Q_INVOKABLE QVariantMap generateRance10Uid(int engine, const QString &name);
    Q_INVOKABLE QVariantMap resetRance10UidBind(int engine, const QString &name);
    Q_INVOKABLE QVariantMap clearRance10Uid(int engine, const QString &name);
    Q_INVOKABLE bool copyTextToClipboard(const QString &text) const;
signals:
    void changed();
    void finished(bool ok, const QString &message);
    void uidChanged();
private:
    void apply(int engine, const QString &name, int kind, int index, const QString &local);
    void releaseGameLock();
    QPointer<EngineLauncher> m_launcher;
    QString m_lockedGamePath;
    bool m_busy = false;
    QString m_status;
    double m_progress = 0;
    int m_kind = Translation;
    struct Row;
    std::shared_ptr<QList<Row>> m_rows;
    std::shared_ptr<std::atomic_bool> m_stop;
};

class SaveEditor : public QObject
{
    Q_OBJECT
public:
    explicit SaveEditor(EngineLauncher *launcher, QObject *parent = nullptr);
    // {error, rance10, saveDir, options:[{kind: global|restore|slot|resume, path, collection, name}]}
    Q_INVOKABLE QVariantMap targets(int engine, const QString &name) const;
    // {error, format, fields:[{key,zh,en,ja,value,flag}], presets:[{zh,en,ja,json}], comments:[...]}
    Q_INVOKABLE QVariantMap inspect(int engine, const QString &name, const QVariantMap &option) const;
    // edits: key -> text (as typed); returns {error, changes(json), written:[files]}
    Q_INVOKABLE QVariantMap apply(int engine, const QString &name, const QVariantMap &option, const QVariantMap &edits,
                                  const QString &presetJson);
    Q_INVOKABLE QString restoreBackup(int engine, const QString &name);
    // Pure validation used by apply(); public for tests. Returns error text or empty.
    static QString buildChanges(const QString &format, const QVariantMap &summary, const QVariantList &fieldKeys,
                                const QVariantMap &edits, const QString &presetJson, QByteArray *json);
private:
    QString guard(int engine, const QString &name, QString *saveDir, QString *gameDir) const;
    EngineLauncher *m_launcher;
};

class InputProfiles : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QStringList buttonNames READ buttonNames CONSTANT)
    Q_PROPERTY(int columns READ columns CONSTANT)
    Q_PROPERTY(int rows READ rows CONSTANT)
public:
    using QObject::QObject;
    QStringList buttonNames() const;
    int columns() const;
    int rows() const;
    // engine < 0: global profile. {scope: defaults|global|game|unreadable, touchEnabled, abxyXboxLayout, deadzone, sensitivity, binding[16], touch[[b,c,r]x8]}
    Q_INVOKABLE QVariantMap load(int engine, const QString &name) const;
    Q_INVOKABLE bool save(int engine, const QString &name, const QVariantMap &profile);
    Q_INVOKABLE bool reset(int engine, const QString &name);
};

class Maintenance : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString dataRoot READ dataRoot CONSTANT)
    Q_PROPERTY(QString pendingRoot READ pendingRoot NOTIFY changed)   // storage-location.json target (after restart)
    Q_PROPERTY(QStringList fonts READ fonts NOTIFY changed)
    Q_PROPERTY(QVariantMap cacheStats READ cacheStats NOTIFY cacheChanged)
    Q_PROPERTY(bool scanningCache READ scanningCache NOTIFY cacheChanged)
    Q_PROPERTY(QString targetValidationError READ targetValidationError NOTIFY targetValidationChanged)
    Q_PROPERTY(bool validatingTarget READ validatingTarget NOTIFY targetValidationChanged)
    Q_PROPERTY(QString validatedTarget READ validatedTarget NOTIFY targetValidationChanged)
public:
    Maintenance(AppSettings *settings, EngineLauncher *launcher, DownloadQueue *downloads,
                TranslationManager *translation = nullptr, QObject *parent = nullptr);
    ~Maintenance() override;
    bool busy() const { return m_busy; }
    QString status() const { return m_status; }
    QString dataRoot() const;
    QString pendingRoot() const;
    QStringList fonts() const;
    QVariantMap cacheStats() const { return m_cacheStats; }
    bool scanningCache() const { return m_scanningCache; }
    QString targetValidationError() const { return m_targetValidationError; }
    bool validatingTarget() const { return m_validatingTarget; }
    QString validatedTarget() const { return m_validatedTarget; }

    // cache cleaner: {onlineBytes, translationBytes, tempBytes, files, totalBytes}
    Q_INVOKABLE QVariantMap scanCache() const;
    Q_INVOKABLE void scanCacheAsync();
    Q_INVOKABLE QVariantMap clearCache();
    Q_INVOKABLE void clearCacheAsync();
    // System 4 shader binary cache (<root>/.cache/shader_cache): {dir, fileCount, totalBytes}
    Q_INVOKABLE QVariantMap shaderCacheStats() const;
    Q_INVOKABLE int clearShaderCache();
    // storage migration: copy the data root to target, then point storage-location.json at it
    Q_INVOKABLE QString validateTarget(const QString &target) const;
    Q_INVOKABLE void validateTargetAsync(const QString &target);
    Q_INVOKABLE void migrate(const QString &target);
    Q_INVOKABLE QString resetStorageLocation();
    // diagnostics bundle (.zip): environment, settings (sanitised), logs (redacted), audio probe
    Q_INVOKABLE QString exportDiagnostics(const QString &zipPath);
    Q_INVOKABLE QString environmentReport() const;
    Q_INVOKABLE QVariantMap audioProbe(const QString &driver) const;
    // custom fonts (<root>/fonts), as GameFontSettings.cs
    Q_INVOKABLE QString importFont(const QString &path);       // returns stored file name or "" on error
    Q_INVOKABLE bool deleteFont(const QString &fileName);
    QString fontPath(const QString &fileName) const;
    static QString sanitizeFontFileName(const QString &raw);
    static QString redact(const QString &text);
    static void installMessageHandler();                        // logs/alicehub.log (+ .prev)
signals:
    void changed();
    void cacheChanged();
    void targetValidationChanged();
    void finished(const QString &op, bool ok, const QString &message);
private:
    QString validateTargetBasics(const QString &target, bool createIfMissing, QString *cleanTarget = nullptr, QString *cleanSource = nullptr, QString *storageProbePath = nullptr) const;
    AppSettings *m_settings;
    EngineLauncher *m_launcher;
    DownloadQueue *m_downloads;
    QPointer<TranslationManager> m_translation;
    bool m_busy = false;
    QString m_status;
    QVariantMap m_cacheStats;
    bool m_scanningCache = false;
    quint64 m_cacheScanGen = 0;
    QString m_targetValidationError;
    QString m_validatedTarget;
    bool m_validatingTarget = false;
    quint64 m_validateGen = 0;
};

class Shortcuts : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool globalAvailable READ globalAvailable CONSTANT)
    Q_PROPERTY(QString sequence READ sequence NOTIFY changed)
public:
    Shortcuts(AppSettings *settings, EngineLauncher *launcher, QObject *parent = nullptr);
    bool globalAvailable() const;
    QString sequence() const;
    Q_INVOKABLE bool setSequence(const QString &portableText);
    Q_INVOKABLE void trigger();
signals:
    void changed();
    void triggered();
private:
    void registerGlobal();
    AppSettings *m_settings;
    EngineLauncher *m_launcher;
    QObject *m_action = nullptr;
};
