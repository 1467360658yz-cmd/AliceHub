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
#include <QList>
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
#include <iterator>
#include <list>
#include <memory>
#include <utility>

class SecretStore;
class AppSettings;

struct TranslationGameConfig { int mode = 0; QString source = "auto", target, glossary, instructions; };   // mode: 0 off, 1 subtitles, 2 in-game

struct PrefetchPlan {
    QList<int> chunkSizes;
    bool hasOverflow = false;
    int totalPlanned() const
    {
        int sum = 0;
        for (int n : chunkSizes) sum += n;
        return sum;
    }
};

struct PrefetchWindowPlanner {
    static constexpr int kFirstWaveSize = 4;
    static constexpr int kMinRefillStep = 4;
    static constexpr int kMaxRefillStep = 8;

    static int computeRefillStep(int targetCount);
    static PrefetchPlan plan(int targetCount, const QList<bool> &readyFlags, int availableSlots);
};

class TranslationLruCache
{
public:
    explicit TranslationLruCache(int capacity = 4096) : m_capacity(std::max(1, capacity)) {}
    TranslationLruCache(const TranslationLruCache &) = delete;
    TranslationLruCache &operator=(const TranslationLruCache &) = delete;
    TranslationLruCache(TranslationLruCache &&) = delete;
    TranslationLruCache &operator=(TranslationLruCache &&) = delete;

    int capacity() const { return m_capacity; }
    int size() const { return int(m_index.size()); }
    bool isEmpty() const { return m_index.isEmpty(); }
    bool contains(const QString &key) const { return m_index.contains(key); }

    void setCapacity(int capacity)
    {
        m_capacity = std::max(1, capacity);
        evictOverflow();
    }

    QString get(const QString &key)
    {
        auto it = m_index.find(key);
        if (it == m_index.end()) return {};
        m_order.splice(m_order.begin(), m_order, it.value());
        return it.value()->second;
    }

    QString peek(const QString &key) const
    {
        auto it = m_index.constFind(key);
        return it == m_index.constEnd() ? QString() : it.value()->second;
    }

    void put(const QString &key, const QString &value)
    {
        auto it = m_index.find(key);
        if (it != m_index.end()) {
            it.value()->second = value;
            m_order.splice(m_order.begin(), m_order, it.value());
            return;
        }
        m_order.emplace_front(key, value);
        m_index.insert(key, m_order.begin());
        evictOverflow();
    }

    bool remove(const QString &key)
    {
        auto it = m_index.find(key);
        if (it == m_index.end()) return false;
        m_order.erase(it.value());
        m_index.erase(it);
        return true;
    }

    void clear()
    {
        m_index.clear();
        m_order.clear();
    }

    QList<QPair<QString, QString>> entriesOldestFirst() const
    {
        QList<QPair<QString, QString>> out;
        out.reserve(int(m_order.size()));
        for (auto it = m_order.rbegin(); it != m_order.rend(); ++it)
            out.append(qMakePair(it->first, it->second));
        return out;
    }

private:
    void evictOverflow()
    {
        while (int(m_index.size()) > m_capacity) {
            const auto last = std::prev(m_order.end());
            m_index.remove(last->first);
            m_order.erase(last);
        }
    }

    using EntryList = std::list<std::pair<QString, QString>>;
    int m_capacity;
    EntryList m_order;
    QHash<QString, EntryList::iterator> m_index;
};

class TranslationSession;

class TranslationManager : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString endpoint READ endpoint WRITE setEndpoint NOTIFY changed)
    Q_PROPERTY(QString model READ model WRITE setModel NOTIFY changed)
    Q_PROPERTY(QString target READ target WRITE setTarget NOTIFY changed)
    Q_PROPERTY(QString effectiveTarget READ effectiveTarget NOTIFY changed)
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
    explicit TranslationManager(SecretStore *secrets, AppSettings *appSettings = nullptr, QObject *parent = nullptr);
    ~TranslationManager() override;
    QString endpoint() const { return m_endpoint; }
    QString model() const { return m_model; }
    QString target() const { return m_target; }
    QString effectiveTarget() const;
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
    void setEndpoint(const QString &v);
    void setModel(const QString &v);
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
    static QString normalizeSourceText(const QString &source);
    static QString buildSystemPrompt(const TranslationGameConfig &game, const QString &defaultTarget, bool batch = false);
    static int computeSingleMaxTokens(const QString &source);
    static int computeBatchMaxTokens(const QStringList &items);
    static QString stripStreamingThink(const QString &raw);
    static qint64 parseRetryAfterMs(const QByteArray &headerValue, qint64 currentUtcEpochMs = -1);
    static QString cleanModelOutput(const QString &raw);
    static QHash<int, QString> parseBatchTranslatedText(const QString &rawText, int expectedCount,
                                                        bool allowPlainLineFallback = true);
    void setThinkingHintEndpointOverride(const QString &endpoint) { m_hintEndpointOverride = endpoint.trimmed(); }
    const QSet<QString> &unsupportedThinkingHints() const { return m_thinkingHintUnsupported; }
    bool isAuthBlocked() const;
    qint64 backoffRemainingMs() const;
    void resetCircuitBreaker();
    void flushCache();
    std::function<qint64()> beginClearCache();
    bool isCacheReady() const { return m_cacheReady; }
    int memoryCacheSize() const { return m_memCache.size(); }
    void setClockForTesting(std::function<qint64()> clock) { m_clock = std::move(clock); }
    void setMemoryCacheCapacityForTesting(int capacity) { m_memCache.setCapacity(capacity); }
    void setJournalCompactionCapForTesting(int maxEntries);
    QString cacheRoot() const;
    QString settingsPath() const;
    void load();
    void save() const;

    using Done = std::function<void(const QString &text, const QString &error)>;
    using Delta = std::function<void(const QString &partialText)>;
    using BatchDone = std::function<void(const QHash<int, QString> &translated, const QString &error)>;
    void request(const QString &instanceId, const TranslationGameConfig &game, const QString &source,
                 const QList<QPair<QString, QString>> &history, const Done &done,
                 const Delta &onDelta = {});
    void requestBatch(const QString &instanceId, const TranslationGameConfig &game,
                      const QStringList &items, const BatchDone &done);
signals:
    void changed();
    void testChanged();
    void subtitlesChanged();
private:
    struct ChatAttempt;
    struct CacheWorker;
    template<typename T> void setField(T &f, const T &v) { if (f != v) { f = v; save(); emit changed(); } }
    qint64 nowMs() const;
    void postChat(const QJsonObject &baseBody, int maxContentBytes, const Done &done,
                  const Delta &onDelta = {}, bool allowStream = false);
    void sendChatAttempt(const std::shared_ptr<ChatAttempt> &attempt);
    void recordApiSuccess();
    void recordAuthFailure(int status, const QString &error);
    void recordRateLimitFailure(const QByteArray &retryAfterHeader);
    QString lookupMemoryCache(const QString &key);
    QString lookupJournalCache(const QString &key, bool promoteToMemory = true);
    void storeCacheEntry(const QString &key, const QString &text, const QString &legacyFileToRemove = {});
    void onCacheScanCompleted(quint64 gen, const QList<QPair<QString, QString>> &loaded);
    friend class TranslationSession;
    AppSettings *m_appSettings = nullptr;
    SecretStore *m_secrets;
    QNetworkAccessManager m_net;
    QString m_endpoint = "https://api.deepseek.com/v1", m_model = "deepseek-flash", m_target, m_testResult;
    QString m_hintEndpointOverride;
    QSet<QString> m_thinkingHintUnsupported;
    QSet<QString> m_maxTokensUnsupported;
    QSet<QString> m_streamUnsupported;
    int m_timeout = 20, m_context = 4, m_prefetchCount = 16, m_opacity = 78, m_fontSize = 15;
    double m_temperature = 0.2;
    bool m_showOriginal = true, m_transparentSubtitle = false, m_locked = false, m_testing = false;
    bool m_authBlocked = false;
    qint64 m_authBlockedUntilMs = 0;
    QString m_authErrorMessage;
    qint64 m_rateLimitUntilMs = 0;
    int m_rateLimitStreak = 0;
    std::function<qint64()> m_clock;
    TranslationLruCache m_memCache;
    quint64 m_cacheGen = 0;
    bool m_cacheReady = false;
    std::shared_ptr<CacheWorker> m_cacheWorker;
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
    void clearFailureCooldowns();
    // cache-aware translation used for socket kinds; public for tests
    QString cacheKey(const QString &source) const;
    void translate(const QString &source, bool cacheOnly, bool forceRefresh,
                   const TranslationManager::Done &done,
                   const TranslationManager::Delta &onDelta = {});
    void prefetchBatch(const QString &payload);
    QStringList queuedPrefetchSources() const;
signals:
    void subtitle(const QString &source, const QString &text);
private:
    void onConnection();
    void showSubtitle(const QString &source, bool force);
    void pumpPrefetch();
    void dispatchPrefetchBatch(const QList<QPair<QString, QString>> &batch);
    QString lookupCache(const QString &source, const QString &key);
    void storeCache(const QString &key, const QString &text);
    void appendHistory(const QString &source, const QString &text);
    QString legacyCacheKey(const QString &source) const;
    bool isKeyInFailureCooldown(const QString &key);
    void markKeyFailed(const QString &key);
    TranslationManager *m_mgr;
    QString m_instance, m_title, m_path, m_source, m_text;
    TranslationGameConfig m_cfg;
    QLocalServer m_server;
    QList<QPair<QString, QString>> m_history;
    QHash<QString, QList<TranslationManager::Done>> m_inFlight;
    QHash<QString, qint64> m_failedKeyUntilMs;
    QQueue<QPair<QString, QString>> m_prefetchQueue;
    QSet<QString> m_prefetchQueuedKeys;
    QString m_pendingPrefetchPayload;
    int m_prefetchActive = 0;
    bool m_paused = false;
    int m_generation = 0;
};
