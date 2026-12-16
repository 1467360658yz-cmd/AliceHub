#pragma once
#include <QAbstractListModel>
#include <QFileSystemWatcher>
#include <QSortFilterProxyModel>
#include <QTimer>
#include "corebridge.h"

class AppSettings;

struct GameEntry : CoreGame {
    QString cover;      // cover URL (Covers::url)
};

// Source model backed by hub_library_scan() from the shared C core, so the desktop client, the
// Steam Deck hub and the Switch build all see one library layout (<root>/<engine>/games/<name>).
class GameLibrary : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
public:
    enum Roles { TitleRole = Qt::UserRole + 1, EngineRole, EngineNameRole, PathRole, SavePathRole,
                 LinkedRole, TitleKeyRole, FavoriteRole, CoverRole, GameIdRole, InstanceIdRole };
    explicit GameLibrary(AppSettings *settings, QObject *parent = nullptr, bool asyncInitialScan = false);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    Q_INVOKABLE void rescan();
    Q_INVOKABLE void rescanNow();
    Q_INVOKABLE QVariantMap get(int row) const;
    Q_INVOKABLE QVariantMap find(int engine, const QString &name) const;
    Q_INVOKABLE QVariantList all() const;
    Q_INVOKABLE int instanceCount(const QString &instanceId) const;
    const GameEntry &entry(int row) const { return m_games.at(row); }
    static QString engineName(int e);
    static QString titleKey(const CoreGame &g);

signals:
    void countChanged();

private:
    struct ScanResult {
        QList<GameEntry> games;
        QStringList watchDirs;
    };
    static ScanResult scanGames(const QString &root);
    void applyScanResult(const ScanResult &result);
    QVariantMap toMap(const GameEntry &g) const;
    AppSettings *m_settings;
    QList<GameEntry> m_games;
    QFileSystemWatcher m_watcher;
    QTimer m_debounceTimer;
    quint64 m_scanGen = 0;
    bool m_scanning = false;
    bool m_rescanPending = false;
    bool m_initialized = false;
};

// View model used by LibraryPage: search + category + sorting.
class LibraryProxy : public QSortFilterProxyModel
{
    Q_OBJECT
    Q_PROPERTY(QString filterText READ filterText WRITE setFilterText NOTIFY filterChanged)
    Q_PROPERTY(QString category READ category WRITE setCategory NOTIFY filterChanged)   // all|favorites|system4|system35|system3
    Q_PROPERTY(QString sortMode READ sortMode WRITE setSortMode NOTIFY filterChanged)   // name|engine
public:
    explicit LibraryProxy(GameLibrary *src, QObject *parent = nullptr);
    QString filterText() const { return m_text; }
    QString category() const { return m_category; }
    QString sortMode() const { return m_sort; }
    void setFilterText(const QString &t);
    void setCategory(const QString &c);
    void setSortMode(const QString &s);
    Q_INVOKABLE QVariantMap get(int row) const;
signals:
    void filterChanged();
protected:
    bool filterAcceptsRow(int row, const QModelIndex &parent) const override;
    bool lessThan(const QModelIndex &l, const QModelIndex &r) const override;
private:
    void refilter();
    QString m_text, m_category = "all", m_sort = "name";
};
