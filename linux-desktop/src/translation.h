#pragma once
// Live translation for running games — the Linux side of windows/AliceHub.Core/GameTranslation.cs.
// Engines built with ALICEHUB_DESKTOP_POSIX send captured text over an AF_UNIX socket
// (cmake/windows/game_translation.h, POSIX branch): frame = u32le length + kind + UTF-8 text,
// kind 'S' = subtitle (no reply), 'I' = translate for injection, 'C' = cache-only lookup,
// 'P' = prefetch batch (0x1e-delimited UTF-8 lines, no reply).
// The reply is u32le length + translated text (length 0 = no translation).
// Translations come from an OpenAI-compatible chat/completions endpoint; settings use the
// Windows translation.json schema; the API key lives in the Secret Service.
#include <QHash>
#include <QJsonObject>
#include <QLocalServer>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPair>
#include <QPointer>
#include <QQueue>
#include <QSet>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>
#include <algorithm>
#include <cmath>
#include <functional>

class SecretStore;

struct TranslationGameConfig { int mode = 0; QString source = "auto", target, glossary, instructions; };   // mode: 0 off, 1 subtitles, 2 in-game

class TranslationSession;

class TranslationManager : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString endpoint READ endpoint WRITE setEndpoint NOTIFY changed)
    Q_PROPERTY(QString model READ model WRITE setModel NOTIFY changed)
    Q_PROPERTY(QString target READ target WRITE setTarget NOTIFY changed)
    Q_PROPERTY(int timeoutSeconds READ timeoutSeconds WRITE setTimeoutSeconds NOTIFY changed)
    Q_PROPERTY(int contextTurns READ contextTurns WRITE setContextTurns NOTIFY changed)
    Q_PROPERTY(double temperature READ temperature WRITE setTemperature NOTIFY changed)
    Q_PROPERTY(int prefetchCount READ prefetchCount WRITE setPrefetchCount NOTIFY changed)
    Q_PROPERTY(bool showOriginal READ showOriginal WRITE setShowOriginal NOTIFY changed)
    Q_PROPERTY(bool transparentSubtitle READ transparentSubtitle WRITE setTransparentSubtitle NOTIFY changed)
    Q_PROPERTY(int opacity READ opacity WRITE setOpacity NOTIFY changed)
    Q_PROPERTY(bool locked READ locked WRITE setLocked NOTIFY changed)
    Q_PROPERTY(int fontSize READ fontSize WRITE setFontSize NOTIFY changed)
    Q_PROPERTY(bool hasApiKey READ hasApiKey NOTIFY changed)
    Q_PROPERTY(bool testing READ testing NOTIFY testChanged)
    Q_PROPERTY(QString testResult READ testResult NOTIFY testChanged)
    Q_PROPERTY(QString endpointError READ endpointError NOTIFY changed)
    Q_PROPERTY(QVariantList providerPresets READ providerPresets CONSTANT)
    Q_PROPERTY(QVariantList subtitles READ subtitles NOTIFY subtitlesChanged)   // [{instanceId,title,source,text,paused}]
public:
    explicit TranslationManager(SecretStore *secrets, QObject *parent = nullptr);
    ~TranslationManager() override;
    QString endpoint() const { return m_endpoint; }
    QString model() const { return m_model; }
    QString target() const { return m_target; }
    int timeoutSeconds() const { return m_timeout; }
    int contextTurns() const { return m_context; }
    double temperature() const { return m_temperature; }
    int prefetchCount() const { return m_prefetchCount; }
    bool showOriginal() const { return m_showOriginal; }
    bool transparentSubtitle() const { return m_transparentSubtitle; }
    int opacity() const { return m_opacity; }
    bool locked() const { return m_locked; }
    int fontSize() const { return m_fontSize; }
    bool hasApiKey() const;
    bool testing() const { return m_testing; }
    QString testResult() const { return m_testResult; }
    QString endpointError() const;
    QVariantList providerPresets() const;
    QVariantList subtitles() const;
    void setEndpoint(const QString &v) { setField(m_endpoint, v.trimmed()); }
    void setModel(const QString &v) { setField(m_model, v.trimmed()); }
    void setTarget(const QString &v) { setField(m_target, v.trimmed()); }
    void setTimeoutSeconds(int v) { setField(m_timeout, std::clamp(v, 5, 60)); }
    void setContextTurns(int v) { setField(m_context, std::clamp(v, 0, 10)); }
    void setTemperature(double v) { setField(m_temperature, std::round(std::clamp(v, 0.0, 1.0) * 100.0) / 100.0); }
    void setPrefetchCount(int v) { setField(m_prefetchCount, std::clamp(v, 0, 32)); }
    void setShowOriginal(bool v) { setField(m_showOriginal, v); }
    void setTransparentSubtitle(bool v) { setField(m_transparentSubtitle, v); }
    void setOpacity(int v) { setField(m_opacity, std::clamp(v, 20, 100)); }
    void setLocked(bool v) { setField(m_locked, v); }
    void setFontSize(int v) { setField(m_fontSize, std::clamp(v, 10, 40)); }

    Q_INVOKABLE void applyPreset(const QString &presetId);

    Q_INVOKABLE QVariantMap gameConfig(const QString &instanceId) const;
    Q_INVOKABLE void setGameConfig(const QString &instanceId, const QVariantMap &cfg);
    Q_INVOKABLE void setApiKey(const QString &key);
    Q_INVOKABLE void test();
    Q_INVOKABLE void clearCache();
    Q_INVOKABLE qint64 cacheBytes() const;
    Q_INVOKABLE void setSubtitlePaused(const QString &instanceId, bool paused);
    Q_INVOKABLE void retranslate(const QString &instanceId);

    TranslationGameConfig config(const QString &instanceId) const;
    // Starts a socket for one launch; nullptr when translation is off for this game.
    TranslationSession *startSession(const QString &instanceId, const QString &title);
    void endSession(TranslationSession *s);
    static QString endpointUrl(const QString &endpoint, QString *error);   // ...../chat/completions
    static QString thinkingHintKey(const QString &endpoint, const QString &model);
    static bool applyFastThinkingHint(QJsonObject &body, const QString &endpoint, const QString &model,
                                      const QSet<QString> &unsupported = {});
    static QString cleanModelOutput(const QString &raw);
    static QHash<int, QString> parseBatchTranslatedText(const QString &rawText, int expectedCount,
                                                        bool allowPlainLineFallback = true);
    void setThinkingHintEndpointOverride(const QString &endpoint) { m_hintEndpointOverride = endpoint.trimmed(); }
    const QSet<QString> &unsupportedThinkingHints() const { return m_thinkingHintUnsupported; }
    QString cacheRoot() const;
    QString settingsPath() const;
    void load();
    void save() const;

    using Done = std::function<void(const QString &text, const QString &error)>;
    using BatchDone = std::function<void(const QHash<int, QString> &translated, const QString &error)>;
    void request(const QString &instanceId, const TranslationGameConfig &game, const QString &source,
                 const QList<QPair<QString, QString>> &history, const Done &done);
    void requestBatch(const QString &instanceId, const TranslationGameConfig &game,
                      const QStringList &items, const BatchDone &done);
signals:
    void changed();
    void testChanged();
    void subtitlesChanged();
private:
    template<typename T> void setField(T &f, const T &v) { if (f != v) { f = v; save(); emit changed(); } }
    void postChat(const QJsonObject &baseBody, int maxContentBytes, const Done &done);
    friend class TranslationSession;
    SecretStore *m_secrets;
    QNetworkAccessManager m_net;
    QString m_endpoint = "https://api.deepseek.com/v1", m_model = "deepseek-flash", m_target = QStringLiteral("简体中文"), m_testResult;
    QString m_hintEndpointOverride;
    QSet<QString> m_thinkingHintUnsupported;
    int m_timeout = 20, m_context = 4, m_prefetchCount = 16, m_opacity = 78, m_fontSize = 15;
    double m_temperature = 0.2;
    bool m_showOriginal = true, m_transparentSubtitle = false, m_locked = false, m_testing = false;
    QJsonObject *m_games;
    QList<QPointer<TranslationSession>> m_sessions;
};

class TranslationSession : public QObject
{
    Q_OBJECT
public:
    TranslationSession(TranslationManager *mgr, const QString &instanceId, const QString &title,
                       const TranslationGameConfig &cfg, QObject *parent = nullptr);
    ~TranslationSession() override;
    bool listen();
    QString socketPath() const { return m_path; }
    QString modeName() const { return m_cfg.mode == 2 ? QStringLiteral("inject") : QStringLiteral("subtitles"); }
    QString instanceId() const { return m_instance; }
    QString title() const { return m_title; }
    QString lastSource() const { return m_source; }
    QString lastText() const { return m_text; }
    bool paused() const { return m_paused; }
    void setPaused(bool p);
    void retranslate();
    void clearMemoryCache();
    // cache-aware translation used for socket kinds; public for tests
    void translate(const QString &source, bool cacheOnly, bool forceRefresh, const TranslationManager::Done &done);
    void prefetchBatch(const QString &payload);
    QStringList queuedPrefetchSources() const;
signals:
    void subtitle(const QString &source, const QString &text);
private:
    void onConnection();
    void showSubtitle(const QString &source, bool force);
    void pumpPrefetch();
    void storeCache(const QString &key, const QString &text);
    void appendHistory(const QString &source, const QString &text);
    QString cacheKey(const QString &source) const;
    TranslationManager *m_mgr;
    QString m_instance, m_title, m_path, m_source, m_text;
    TranslationGameConfig m_cfg;
    QLocalServer m_server;
    QList<QPair<QString, QString>> m_history;
    QHash<QString, QString> m_memCache;
    QHash<QString, QList<TranslationManager::Done>> m_inFlight;
    QQueue<QPair<QString, QString>> m_prefetchQueue;
    QSet<QString> m_prefetchQueuedKeys;
    int m_prefetchActive = 0;
    bool m_paused = false;
    int m_generation = 0;
};
