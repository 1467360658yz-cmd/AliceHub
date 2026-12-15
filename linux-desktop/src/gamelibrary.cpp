#include "gamelibrary.h"
#include "appsettings.h"
#include "paths.h"
#include "covers.h"
#include <QDir>
#include <QFileInfo>

GameLibrary::GameLibrary(AppSettings *settings, QObject *parent) : QAbstractListModel(parent), m_settings(settings)
{
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { rescan(); });
    if (settings) connect(settings, &AppSettings::favoritesChanged, this, [this] {
        if (!m_games.isEmpty()) emit dataChanged(index(0), index(m_games.size() - 1), {FavoriteRole});
    });
    rescan();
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

void GameLibrary::rescan()
{
    const QString root = Paths::dataRoot();
    QList<GameEntry> next;
    for (const CoreGame &c : Core::scanLibrary(root)) {
        GameEntry g;
        static_cast<CoreGame &>(g) = c;
        g.cover = Covers::url(g.path, {g.name, g.gameId});
        next << g;
    }
    QStringList watch;
    for (int e = 0; e < 3; ++e) {
        const QString dir = root + '/' + Core::engineId(e) + QStringLiteral("/games");
        QDir().mkpath(dir);
        watch << dir;
    }
    beginResetModel();
    m_games = next;
    endResetModel();
    if (!m_watcher.directories().isEmpty()) m_watcher.removePaths(m_watcher.directories());
    m_watcher.addPaths(watch);
    emit countChanged();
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
