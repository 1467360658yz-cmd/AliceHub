#include "gamelibrary.h"
#include "appsettings.h"
#include "async.h"
#include "paths.h"
#include "covers.h"
#include <QDir>
#include <QFileInfo>

static bool gameEntriesEqual(const QList<GameEntry> &a, const QList<GameEntry> &b)
{
    if (a.size() != b.size()) return false;
    for (qsizetype i = 0; i < a.size(); ++i) {
        const GameEntry &x = a.at(i);
        const GameEntry &y = b.at(i);
        if (x.engine != y.engine || x.linked != y.linked || x.name != y.name ||
            x.path != y.path || x.savePath != y.savePath || x.gameId != y.gameId ||
            x.instanceId != y.instanceId || x.cover != y.cover)
            return false;
    }
    return true;
}

GameLibrary::GameLibrary(AppSettings *settings, QObject *parent, bool asyncInitialScan)
    : QAbstractListModel(parent), m_settings(settings)
{
    m_debounceTimer.setSingleShot(true);
    m_debounceTimer.setInterval(250);
    connect(&m_debounceTimer, &QTimer::timeout, this, &GameLibrary::rescan);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] {
        m_debounceTimer.start();
    });
    if (settings) connect(settings, &AppSettings::favoritesChanged, this, [this] {
        if (!m_games.isEmpty()) emit dataChanged(index(0), index(m_games.size() - 1), {FavoriteRole});
    });
    if (asyncInitialScan)
        rescan();
    else
        rescanNow();
}

QString GameLibrary::engineName(int e)
{
    static const char *n[] = {"System 1–3", "System 3.5–3.9", "System 4"};
    return QString::fromUtf8(n[qBound(0, e, 2)]);
}

QString GameLibrary::titleKey(const CoreGame &g)
{
    return QStringLiteral("custom:") + Core::engineId(g.engine) + '/' + g.name;
}

GameLibrary::ScanResult GameLibrary::scanGames(const QString &root)
{
    ScanResult result;
    for (const CoreGame &c : Core::scanLibrary(root)) {
        GameEntry g;
        static_cast<CoreGame &>(g) = c;
        g.cover = Covers::url(g.path, {g.name, g.gameId});
        result.games << g;
    }
    for (int e = 0; e < 3; ++e) {
        const QString dir = root + '/' + Core::engineId(e) + QStringLiteral("/games");
        QDir().mkpath(dir);
        result.watchDirs << dir;
    }
    return result;
}

void GameLibrary::applyScanResult(const ScanResult &result)
{
    QStringList currentWatched = m_watcher.directories();
    currentWatched.sort();
    QStringList desiredWatched = result.watchDirs;
    desiredWatched.sort();
    if (currentWatched != desiredWatched) {
        if (!currentWatched.isEmpty()) m_watcher.removePaths(currentWatched);
        if (!desiredWatched.isEmpty()) m_watcher.addPaths(desiredWatched);
    }
    if (m_initialized && gameEntriesEqual(m_games, result.games))
        return;
    m_initialized = true;
    beginResetModel();
    m_games = result.games;
    endResetModel();
    emit countChanged();
}

void GameLibrary::rescanNow()
{
    m_debounceTimer.stop();
    m_rescanPending = false;
    ++m_scanGen;
    applyScanResult(scanGames(Paths::dataRoot()));
}

void GameLibrary::rescan()
{
    m_debounceTimer.stop();
    if (m_scanning) {
        m_rescanPending = true;
        return;
    }
    m_scanning = true;
    const quint64 gen = ++m_scanGen;
    const QString root = Paths::dataRoot();
    runAsync(this, [root] {
        return scanGames(root);
    }, [this, gen](const ScanResult &result) {
        m_scanning = false;
        if (gen == m_scanGen)
            applyScanResult(result);
        if (m_rescanPending) {
            m_rescanPending = false;
            rescan();
        }
    });
}

int GameLibrary::rowCount(const QModelIndex &p) const { return p.isValid() ? 0 : m_games.size(); }

QVariant GameLibrary::data(const QModelIndex &idx, int role) const
{
    if (!idx.isValid() || idx.row() >= m_games.size()) return {};
    const GameEntry &g = m_games.at(idx.row());
    switch (role) {
    case TitleRole: case Qt::DisplayRole: return g.name;
    case EngineRole: return g.engine;
    case EngineNameRole: return engineName(g.engine);
    case PathRole: return g.path;
    case SavePathRole: return g.savePath;
    case LinkedRole: return g.linked;
    case TitleKeyRole: return titleKey(g);
    case FavoriteRole: return m_settings && m_settings->isFavorite(titleKey(g));
    case CoverRole: return g.cover;
    case GameIdRole: return g.gameId;
    case InstanceIdRole: return g.instanceId;
    }
    return {};
}

QHash<int, QByteArray> GameLibrary::roleNames() const
{
    return {{TitleRole, "title"}, {EngineRole, "engine"}, {EngineNameRole, "engineName"}, {PathRole, "path"},
            {SavePathRole, "savePath"}, {LinkedRole, "linked"}, {TitleKeyRole, "titleKey"}, {FavoriteRole, "favorite"},
            {CoverRole, "cover"}, {GameIdRole, "gameId"}, {InstanceIdRole, "instanceId"}};
}

QVariantMap GameLibrary::toMap(const GameEntry &g) const
{
    return {{"title", g.name}, {"name", g.name}, {"engine", g.engine}, {"engineName", engineName(g.engine)},
            {"path", g.path}, {"savePath", g.savePath}, {"linked", g.linked}, {"titleKey", titleKey(g)},
            {"favorite", m_settings && m_settings->isFavorite(titleKey(g))}, {"cover", g.cover},
            {"gameId", g.gameId}, {"instanceId", g.instanceId}};
}

QVariantMap GameLibrary::get(int row) const
{
    if (row < 0 || row >= m_games.size()) return {};
    return toMap(m_games.at(row));
}

QVariantMap GameLibrary::find(int engine, const QString &name) const
{
    for (const GameEntry &g : m_games)
        if (g.engine == engine && g.name == name) return toMap(g);
    return {};
}

QVariantList GameLibrary::all() const
{
    QVariantList l;
    for (const GameEntry &g : m_games) l << toMap(g);
    return l;
}

int GameLibrary::instanceCount(const QString &instanceId) const
{
    int n = 0;
    for (const GameEntry &g : m_games) n += g.instanceId == instanceId;
    return n;
}

LibraryProxy::LibraryProxy(GameLibrary *src, QObject *parent) : QSortFilterProxyModel(parent)
{
    setSourceModel(src);
    setDynamicSortFilter(true);
    setSortCaseSensitivity(Qt::CaseInsensitive);
    sort(0);
}
// Qt 6.9 deprecates invalidateFilter() in favour of begin/endFilterChange().
void LibraryProxy::refilter()
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    endFilterChange(QSortFilterProxyModel::Direction::Rows);
#else
    invalidateFilter();
#endif
}
void LibraryProxy::setFilterText(const QString &t)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    beginFilterChange();
#endif
    m_text = t; refilter(); emit filterChanged();
}
void LibraryProxy::setCategory(const QString &c)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 9, 0)
    beginFilterChange();
#endif
    m_category = c; refilter(); emit filterChanged();
}
void LibraryProxy::setSortMode(const QString &s) { m_sort = s; invalidate(); emit filterChanged(); }

bool LibraryProxy::filterAcceptsRow(int row, const QModelIndex &parent) const
{
    const QModelIndex i = sourceModel()->index(row, 0, parent);
    if (!m_text.isEmpty() && !i.data(GameLibrary::TitleRole).toString().contains(m_text, Qt::CaseInsensitive)) return false;
    if (m_category == "favorites") return i.data(GameLibrary::FavoriteRole).toBool();
    if (m_category == "system4") return i.data(GameLibrary::EngineRole).toInt() == 2;
    if (m_category == "system35") return i.data(GameLibrary::EngineRole).toInt() == 1;
    if (m_category == "system3") return i.data(GameLibrary::EngineRole).toInt() == 0;
    return true;
}
bool LibraryProxy::lessThan(const QModelIndex &l, const QModelIndex &r) const
{
    if (m_sort == "engine") {
        const int a = l.data(GameLibrary::EngineRole).toInt(), b = r.data(GameLibrary::EngineRole).toInt();
        if (a != b) return a > b;   // System 4 first
    }
    return QString::localeAwareCompare(l.data(GameLibrary::TitleRole).toString(), r.data(GameLibrary::TitleRole).toString()) < 0;
}
QVariantMap LibraryProxy::get(int row) const
{
    return static_cast<GameLibrary *>(sourceModel())->get(mapToSource(index(row, 0)).row());
}
