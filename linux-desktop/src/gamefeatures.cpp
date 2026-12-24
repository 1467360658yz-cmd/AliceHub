#include "gamefeatures.h"
#include "appsettings.h"
#include "async.h"
#include "audioprobe.h"
#include "controllers.h"
#include "corebridge.h"
#include "enginelauncher.h"
#include "paths.h"
#include "translation.h"
#include "desktop_core.h"
#include <QAction>
#include <QClipboard>
#include <QCoreApplication>
#include <QGuiApplication>
#include <QLocale>
#include <QPointer>
#include <QUrl>
#include <cmath>
#include <functional>
#include <optional>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeySequence>
#include <QMutex>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStorageInfo>
#include <QSysInfo>
#include <QTemporaryDir>
#include <QUuid>
#include <archive.h>
#include <archive_entry.h>
#include <cstdio>
#ifdef HAVE_KGLOBALACCEL
#include <KGlobalAccel>
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QGuiApplication>
#endif

// ======================================================================= mods
struct ModsController::Row { Core::ModRelease r; };

ModsController::ModsController(EngineLauncher *launcher, QObject *parent)
    : QObject(parent), m_launcher(launcher), m_rows(std::make_shared<QList<Row>>()), m_stop(std::make_shared<std::atomic_bool>(false)) {}

ModsController::~ModsController()
{
    cancel();
    releaseGameLock();
}

void ModsController::releaseGameLock()
{
    if (m_launcher && !m_lockedGamePath.isEmpty())
        m_launcher->releaseMutationLock(m_lockedGamePath);
    m_lockedGamePath.clear();
}

QVariantList ModsController::releases() const
{
    QVariantList out;
    for (int i = 0; i < m_rows->size(); ++i) {
        const Core::ModRelease &r = m_rows->at(i).r;
        out << QVariantMap{{"index", i}, {"kind", r.kind}, {"version", r.version}, {"group", r.group},
                           {"name", r.name}, {"size", double(r.size)}, {"patch", r.patch}};
    }
    return out;
}

QVariantMap ModsController::state(int engine, const QString &name) const
{
    const CoreGame g = Core::describe(Paths::dataRoot(), engine, name);
    return Core::modsStatus(g.path, engine);
}

void ModsController::clear()
{
    if (m_busy) return;
    m_rows->clear();
    m_status.clear();
    m_progress = 0;
    emit changed();
}

void ModsController::browse(int engine, const QString &name, int kind)
{
    if (m_busy) return;
    const QVariantMap st = state(engine, name);
    const int primaryKind = st.value("kind", int(Archive)).toInt();
    const bool hasOnlineMods = st.value("hasOnlineMods").toBool();
    const bool hasUncensored = st.value("hasUncensored").toBool();
    QList<int> kinds;
    if (kind == All) {
        if (hasOnlineMods) kinds << primaryKind;
        if (hasUncensored && primaryKind != Uncensored) kinds << int(Uncensored);
    } else {
        if (kind < 0) kind = primaryKind;
        if (kind == primaryKind && hasOnlineMods) kinds << primaryKind;
        else if (kind == int(Uncensored) && hasUncensored) kinds << int(Uncensored);
    }
    m_kind = kind;
    m_rows->clear();
    m_progress = 0;
    if (kinds.isEmpty()) {
        m_status.clear();
        emit changed();
        return;
    }
    auto stop = std::make_shared<std::atomic_bool>(false);
    m_stop = stop;
    m_busy = true;
    m_status = tr("Loading releases…");
    emit changed();
    const QString dir = Core::describe(Paths::dataRoot(), engine, name).path;
    struct R { QList<Core::ModRelease> rows; QString error; };
    runAsync(this, [dir, engine, kinds, stop] {
        R r;
        QString firstErr;
        for (int k : kinds) {
            if (stop->load()) break;
            QString err;
            const QList<Core::ModRelease> part = Core::modsBrowse(dir, engine, k, &err, [stop] { return stop->load(); });
            if (!err.isEmpty() && firstErr.isEmpty()) firstErr = err;
            r.rows << part;
        }
        if (r.rows.isEmpty()) r.error = firstErr;
        return r;
    }, [this](const R &r) {
        m_busy = false;
        for (const auto &x : r.rows) m_rows->append(Row{x});
        m_status = r.error.isEmpty() ? (r.rows.isEmpty() ? tr("No releases") : QString()) : r.error;
        emit changed();
        emit finished(r.error.isEmpty(), m_status);
    }, stop);
}

void ModsController::install(int engine, const QString &name, int index)
{
    if (index < 0 || index >= m_rows->size()) return;
    apply(engine, name, m_rows->at(index).r.kind, index, {});
}
void ModsController::installLocal(int engine, const QString &name, int kind, const QString &archive)
{
    const QString p = archive.startsWith("file:") ? QUrl(archive).toLocalFile() : archive;
    if (!QFileInfo(p).isFile()) { emit finished(false, tr("Archive not found")); return; }
    apply(engine, name, kind, -1, p);
}
void ModsController::uninstall(int engine, const QString &name, int kind) { apply(engine, name, kind, -1, {}); }

void ModsController::apply(int engine, const QString &name, int kind, int index, const QString &local)
{
    if (m_busy) return;
    const CoreGame g = Core::describe(Paths::dataRoot(), engine, name);
    std::optional<Core::ModRelease> rel, base;
    if (index >= 0) {
        if (index >= m_rows->size()) return;
        rel = m_rows->at(index).r;
        if (rel->patch)
            for (const Row &row : *m_rows) if (row.r.kind == rel->kind && row.r.fileId == rel->baseId) { base = row.r; break; }
        if (rel->patch && !base) { emit finished(false, tr("The base release for this patch is missing.")); return; }
    }
    if (m_launcher && !g.path.isEmpty()) {
        if (!m_launcher->acquireMutationLock(g.path)) {
            m_status = tr("Close the running game first.");
            emit changed();
            emit finished(false, m_status);
            return;
        }
        m_lockedGamePath = g.path;
    }
    auto stop = std::make_shared<std::atomic_bool>(false);
    m_stop = stop;
    m_busy = true; m_progress = 0;
    m_status = index >= 0 || !local.isEmpty() ? tr("Installing…") : tr("Restoring original files…");
    emit changed();
    const QString root = Paths::dataRoot();
    QPointer<ModsController> self(this);
    QObject *dispatcher = Async::dispatcherFor(this);
    auto step = [self, dispatcher](const QString &detail, quint64 done, quint64 total) {
        Async::invokeOnGui(dispatcher, [self, detail, done, total] {
            if (!self) return;
            self->m_status = detail;
            self->m_progress = total ? double(done) / double(total) : 0;
            emit self->changed();
        });
    };
    struct R { bool ok; QString error; };
    runAsync(this, [root, engine, name, kind, rel, base, local, step, stop] {
        R r{};
        r.ok = Core::modsApply(root, engine, name, kind, rel ? &*rel : nullptr, base ? &*base : nullptr, local, step,
                               [stop] { return stop->load(); }, &r.error);
        return r;
    }, [this](const R &r) {
        releaseGameLock();
        m_busy = false;
        m_progress = r.ok ? 1 : 0;
        m_status = r.ok ? tr("Done") : (r.error.isEmpty() ? tr("Failed") : r.error);
        emit changed();
        emit finished(r.ok, m_status);
    }, stop);
}

QVariantMap ModsController::rance10UidState(int engine, const QString &name) const
{
    const CoreGame g = Core::describe(Paths::dataRoot(), engine, name);
    return Core::rance10UidState(g.path);
}

static QVariantMap runLockedUidMutation(EngineLauncher *launcher, const QString &gamePath,
                                        const std::function<QVariantMap()> &fn)
{
    if (gamePath.isEmpty() || !QFileInfo(gamePath).isDir())
        return QVariantMap{{"ok", false}, {"code", QStringLiteral("io_error")}};
    if (launcher && !launcher->acquireMutationLock(gamePath))
        return QVariantMap{{"ok", false}, {"code", QStringLiteral("busy")}};
    const QVariantMap res = fn();
    if (launcher)
        launcher->releaseMutationLock(gamePath);
    return res;
}

QVariantMap ModsController::saveRance10Uid(int engine, const QString &name, const QString &rawInput)
{
    if (m_busy) return QVariantMap{{"ok", false}, {"code", QStringLiteral("busy")}};
    const CoreGame g = Core::describe(Paths::dataRoot(), engine, name);
    const QVariantMap res = runLockedUidMutation(m_launcher, g.path, [&] { return Core::rance10UidWrite(g.path, rawInput); });
    if (res.value(QStringLiteral("ok")).toBool()) emit uidChanged();
    return res;
}

QVariantMap ModsController::generateRance10Uid(int engine, const QString &name)
{
    if (m_busy) return QVariantMap{{"ok", false}, {"code", QStringLiteral("busy")}};
    const CoreGame g = Core::describe(Paths::dataRoot(), engine, name);
    const QVariantMap res = runLockedUidMutation(m_launcher, g.path, [&] { return Core::rance10UidGenerate(g.path); });
    if (res.value(QStringLiteral("ok")).toBool()) emit uidChanged();
    return res;
}

QVariantMap ModsController::resetRance10UidBind(int engine, const QString &name)
{
    if (m_busy) return QVariantMap{{"ok", false}, {"code", QStringLiteral("busy")}};
    const CoreGame g = Core::describe(Paths::dataRoot(), engine, name);
    const QVariantMap res = runLockedUidMutation(m_launcher, g.path, [&] { return Core::rance10UidClearBound(g.path); });
    if (res.value(QStringLiteral("ok")).toBool()) emit uidChanged();
    return res;
}

QVariantMap ModsController::clearRance10Uid(int engine, const QString &name)
{
    if (m_busy) return QVariantMap{{"ok", false}, {"code", QStringLiteral("busy")}};
    const CoreGame g = Core::describe(Paths::dataRoot(), engine, name);
    const QVariantMap res = runLockedUidMutation(m_launcher, g.path, [&] { return Core::rance10UidClear(g.path); });
    if (res.value(QStringLiteral("ok")).toBool()) emit uidChanged();
    return res;
}

bool ModsController::copyTextToClipboard(const QString &text) const
{
    QClipboard *cb = QGuiApplication::clipboard();
    if (!cb || text.isEmpty()) return false;
    cb->setText(text);
    return true;
}

// ======================================================================= save editor
namespace {
struct Field { const char *key, *zh, *en, *ja; };
const Field kGlobalHasGlobal[] = {
    {"gamePlayCount", "周回次数", "Playthroughs", "周回数"}, {"itemStarRank", "装备星级上限", "Item Star Rank", "装備★ランク"},
    {"setAllCharRank", "所有角色阶级", "All Character Ranks", "全キャラランク"}, {"setTakeOverCardCount", "继承卡数量", "Takeover Cards", "引継カード枚数"}};
const Field kGlobalHasCollection[] = {
    {"leaderAtkRatio", "首领攻击倍率", "Leader ATK Ratio", "リーダー攻撃倍率"}, {"trophyExpBonus", "实绩经验加成%", "Trophy EXP Bonus %", "実績経験値ボーナス%"},
    {"trophyStatusMaxPer", "属性上限加成%", "Trophy Stat Cap %", "実績ステータス上限%"}};
const Field kGlobalCommon[] = {
    {"totalClearPoint", "总 CP", "Total CP", "総CP"}, {"clearBPointMax", "二部 CP 上限", "Part 2 CP Cap", "第2部CP上限"},
    {"TotalClearCount", "总通关次数", "Total Clears", "総クリア回数"}, {"Clear_A_Count", "A 路线通关次数", "Route A Clears", "Aルートクリア回数"},
    {"Clear_B_Count", "B 路线通关次数", "Route B Clears", "Bルートクリア回数"}, {"Clear_C_Count", "C 路线通关次数", "Route C Clears", "Cルートクリア回数"},
    {"AutoBattleMedal", "自动战斗勋章", "Auto Battle Medals", "自動戦闘メダル"}, {"AchievementPoint", "实绩点数", "Achievement Points", "実績ポイント"},
    {"BestScore", "最高得分", "Best Score", "最高スコア"}, {"LeaderSmallestTurn", "魔王最少回合", "Demon Lord Min Turns", "魔王最小ターン"},
    {"RealSmallestTurn", "第二部最少回合", "Part 2 Min Turns", "第2部最小ターン"}, {"CollectionClearB", "第二部通关 0/1", "Part 2 Cleared 0/1", "第2部クリア 0/1"},
    {"OpenMonsterpedia", "解锁魔物图鉴 0/1", "Monsterpedia Unlocked 0/1", "魔物図鑑解放 0/1"}, {"TrophyComplete", "全实绩达成 0/1", "All Trophies 0/1", "全実績達成 0/1"},
    {"CardComplete", "全卡牌收集 0/1", "All Cards 0/1", "全カード収集 0/1"}};
const Field kSlot[] = {
    {"turn", "回合", "Turn", "ターン"}, {"chapter", "章节", "Chapter", "章"}, {"difficulty", "难度", "Difficulty", "難易度"},
    {"foodTicket", "食券", "Food Tickets", "食券"}, {"honor", "勋章", "Medals", "勲章"}, {"friendPoint", "友情点数", "Friend Points", "友好ポイント"},
    {"totalExp", "累计经验", "Total EXP", "累計経験値"}, {"partyRank", "部队等级", "Party Rank", "部隊ランク"},
    {"itemStar", "装备星级加成", "Item Star Bonus", "装備★加算"}, {"treasureNotGetCount", "稀有保底", "Rare Treasure Pity", "レア宝箱カウント"},
    {"hannyZippo", "悔棋打火机", "Zippo Count", "ジッポ回数"}, {"partyHp", "部队生命", "Party HP", "部隊HP"},
    {"partyMaxHp", "部队最大生命", "Max Party HP", "部隊最大HP"}, {"partyAvailCount", "出击人数", "Deployment Slots", "出撃枠数"},
    {"partyIsFixStatus", "锁定属性 0/1", "Lock Stats 0/1", "ステータス固定 0/1"}, {"partyAtk", "部队攻击", "Party ATK", "部隊攻撃力"},
    {"atkPerPhys", "物理攻击%", "Physical ATK %", "物理攻撃%"}, {"atkPerMag", "魔法攻击%", "Magic ATK %", "魔法攻撃%"},
    {"defPerPhys", "物理防御%", "Physical DEF %", "物理防御%"}, {"defPerMag", "魔法防御%", "Magic DEF %", "魔法防御%"},
    {"perCrit", "暴击%", "Critical %", "クリティカル%"}, {"perMulti", "连击%", "Multi-Hit %", "連撃%"},
    {"perExpUp", "经验加成%", "EXP Bonus %", "経験値加算%"}, {"perFindTreasure", "宝箱掉落%", "Treasure Drop %", "宝箱発見率%"},
    {"humanCount", "人类存活", "Human Survivors", "人類生存人口"}, {"humanDead", "人类死亡", "Human Casualties", "人類死亡人口"},
    {"curseTurn", "诅咒回合", "Curse Turns", "大呪いターン"}, {"rareLuck", "稀有运", "Rare Luck", "レア運"},
    {"seaPlayerArmy", "兰斯船团兵力", "Sea Fleet Army", "ランス船団兵力"}, {"leazasPArmy", "利萨斯我军", "Leazas Allies", "リーザス味方兵力"},
    {"helmanPArmy", "赫尔曼我军", "Helman Allies", "ヘルマン味方兵力"}, {"zethPArmy", "赛斯我军", "Zeth Allies", "ゼス味方兵力"},
    {"freeCitiesPArmy", "自由都市我军", "Free Cities Allies", "自由都市味方兵力"}, {"leazasEArmy", "利萨斯魔军", "Leazas Enemies", "リーザス魔軍兵力"},
    {"helmanEArmy", "赫尔曼魔军", "Helman Enemies", "ヘルマン魔軍兵力"}, {"zethEArmy", "赛斯魔军", "Zeth Enemies", "ゼス魔軍兵力"},
    {"freeCitiesEArmy", "自由都市魔军", "Free Cities Enemies", "自由都市魔軍兵力"}, {"setCardCount", "全卡牌叠卡数", "Set All Card Counts", "全カード枚数指定"},
    {"addCardCount", "增加叠卡数", "Add to Card Counts", "カード枚数加算"}, {"cardAtkBonus", "全卡牌攻击加成", "All Cards ATK Bonus", "全カード攻撃加算"},
    {"cardHpBonus", "全卡牌生命加成", "All Cards HP Bonus", "全カードHP加算"}, {"setCharStar", "全角色星级", "All Character Stars", "全キャラ★"},
    {"setCharExp", "全角色经验", "All Character EXP", "全キャラ経験値"}};
const QStringList kFlags{"CollectionClearB", "OpenMonsterpedia", "TrophyComplete", "CardComplete", "partyIsFixStatus", "isUsedHannyZippo"};
const char *kMaxGlobal = R"({"totalClearPoint":999,"clearBPointMax":999,"TotalClearCount":99,"Clear_A_Count":99,"Clear_B_Count":99,"Clear_C_Count":99,"AutoBattleMedal":999,"AchievementPoint":999,"BestScore":999999,"LeaderSmallestTurn":1,"RealSmallestTurn":1,"CollectionClearB":1,"OpenMonsterpedia":1,"TrophyComplete":1,"CardComplete":1,"gamePlayCount":50,"itemStarRank":20,"setAllCharRank":10,"setTakeOverCardCount":99,"leaderAtkRatio":10.0,"trophyExpBonus":9999,"trophyStatusMaxPer":999})";
struct Preset { const char *zh, *en, *ja, *json; };
const Preset kSlotPresets[] = {
    {"满资源与属性", "Max Resources & Stats", "リソース・部隊ステータス最大",
     R"({"difficulty":0,"foodTicket":999,"honor":999,"friendPoint":999,"totalExp":99999999,"partyRank":999,"treasureNotGetCount":99,"itemStar":99,"isUsedHannyZippo":0,"hannyZippo":99,"partyBonusMaxPoint":99,"partyHp":999999,"partyMaxHp":999999,"partyAvailCount":9,"partyIsFixStatus":1,"partyAtk":99999,"allStatusPer":999})"},
    {"宝箱 100% 掉落", "100% Treasure Drop", "宝箱100%ドロップ", R"({"perFindTreasure":999,"rareLuck":999,"treasureNotGetCount":99})"},
    {"全卡 99 叠与 5 星", "All Cards ×99 & 5★", "全カード99枚＋全キャラ★5", R"({"setCardCount":99,"cardAtkBonus":999,"cardHpBonus":999,"setCharStar":5,"setCharExp":999999})"},
    {"满兵力与零伤亡", "Max Armies & Zero Casualties", "四国兵力最大＋人類被害ゼロ",
     R"({"humanCount":350000,"humanDead":0,"humanAlivePer":100,"humanDeadPer":0,"curseTurn":0,"rareLuck":999,"seaPlayerArmy":99999,"seaEnemyArmy":0,"leazasState":0,"helmanState":0,"zethState":0,"freeCitiesState":0,"leazasPArmy":99999,"helmanPArmy":99999,"zethPArmy":99999,"freeCitiesPArmy":99999,"leazasEArmy":100,"helmanEArmy":100,"zethEArmy":100,"freeCitiesEArmy":100,"subRemnant":99999,"subDwarf":99999,"subGeneral":99999,"subHanny":99999})"}};

QString findNamed(const QStringList &files, const QString &name)
{
    for (const QString &f : files) if (f.compare(name, Qt::CaseInsensitive) == 0) return f;
    for (const QString &f : files) if (f.compare("SaveData/" + name, Qt::CaseInsensitive) == 0) return f;
    return {};
}
QStringList listFiles(const QString &dir)
{
    QStringList out;
    QDirIterator it(dir, QDir::Files | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) out << QDir(dir).relativeFilePath(it.next());
    out.sort(Qt::CaseInsensitive);
    return out;
}
bool isRance10(const QString &gameDir)
{
    QDirIterator it(gameDir, QDir::Files);
    while (it.hasNext()) if (it.next().section('/', -1).compare("rance10.ain", Qt::CaseInsensitive) == 0) return true;
    return false;
}
QVariantMap fieldMap(const Field &f, const QJsonObject &summary)
{
    const QJsonValue v = summary.value(f.key);
    QString text;
    if (v.isDouble()) text = QString::number(v.toDouble(), 'g', 15);
    else if (v.isBool()) text = v.toBool() ? "1" : "0";
    return {{"key", f.key}, {"zh", QString::fromUtf8(f.zh)}, {"en", f.en}, {"ja", QString::fromUtf8(f.ja)},
            {"value", text}, {"flag", kFlags.contains(f.key)}};
}
// Copies the given relative files into a staging directory (writes never touch the originals in place).
bool stage(const QString &saveDir, const QStringList &rel, const QString &stageDir)
{
    for (const QString &r : rel) {
        if (r.isEmpty() || !QFileInfo::exists(saveDir + '/' + r)) continue;
        QDir().mkpath(QFileInfo(stageDir + '/' + r).absolutePath());
        if (!QFile::copy(saveDir + '/' + r, stageDir + '/' + r)) return false;
    }
    return true;
}
bool commitFile(const QString &src, const QString &dst)
{
    QFile in(src);
    if (!in.open(QIODevice::ReadOnly)) return false;
    QDir().mkpath(QFileInfo(dst).absolutePath());
    QSaveFile out(dst);
    return out.open(QIODevice::WriteOnly) && out.write(in.readAll()) >= 0 && out.commit();
}
QByteArray slurp(const QString &p) { QFile f(p); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); }
QString stagingRoot() { const QString d = Paths::dataRoot() + "/.staging"; QDir().mkpath(d); return d; }

struct ScopedMutationLock {
    EngineLauncher *launcher = nullptr;
    QString path;
    bool acquired = false;
    ScopedMutationLock(EngineLauncher *l, const QString &p) : launcher(l), path(p)
    {
        if (launcher && !path.isEmpty())
            acquired = launcher->acquireMutationLock(path);
        else
            acquired = true;
    }
    ~ScopedMutationLock()
    {
        if (launcher && acquired && !path.isEmpty())
            launcher->releaseMutationLock(path);
    }
    ScopedMutationLock(const ScopedMutationLock &) = delete;
    ScopedMutationLock &operator=(const ScopedMutationLock &) = delete;
};
}

SaveEditor::SaveEditor(EngineLauncher *launcher, QObject *parent) : QObject(parent), m_launcher(launcher) {}

QString SaveEditor::guard(int engine, const QString &name, QString *saveDir, QString *gameDir) const
{
    const CoreGame g = Core::describe(Paths::dataRoot(), engine, name);
    if (engine != 2) return tr("This save format or version is unsupported, or the file is damaged.");
    if (m_launcher && (m_launcher->isRunning(g.path) || m_launcher->isSyncing(g.path) || m_launcher->isLocked(g.path)))
        return tr("Close the running game before editing its saves.");
    if (saveDir) *saveDir = g.savePath;
    if (gameDir) *gameDir = g.path;
    return {};
}

QVariantMap SaveEditor::targets(int engine, const QString &name) const
{
    QString save, game;
    QVariantMap out;
    const QString err = guard(engine, name, &save, &game);
    if (!err.isEmpty()) { out["error"] = err; return out; }
    out["saveDir"] = save;
    out["rance10"] = isRance10(game);
    if (!out["rance10"].toBool()) { out["error"] = tr("Offline editing is only supported for Rance 10."); return out; }
    const QStringList files = listFiles(save);
    QVariantList opts;
    const QString global = findNamed(files, "GlobalSave.asd"), collection = findNamed(files, "Collection.asd"),
                  csd = findNamed(files, "CommonSystemData.sav");
    if (!global.isEmpty() || !collection.isEmpty() || !csd.isEmpty()) {
        const QString anchor = !collection.isEmpty() ? collection : csd;
        const QString fallback = anchor.contains('/') ? anchor.left(anchor.lastIndexOf('/') + 1) + "GlobalSave.asd" : "GlobalSave.asd";
        opts << QVariantMap{{"kind", "global"}, {"path", global.isEmpty() ? fallback : global}, {"collection", collection}, {"name", "global"}};
    }
    if (QDir(Core::saveManagerDir(Paths::dataRoot(), engine, name) + "/backups").exists() ||
        !QDir(Core::saveManagerDir(Paths::dataRoot(), engine, name)).entryList(QDir::Dirs | QDir::NoDotAndDotDot).isEmpty())
        opts << QVariantMap{{"kind", "restore"}, {"name", "restore"}};
    static const QRegularExpression slot("^LocalSave[0-9]+\\.asd$", QRegularExpression::CaseInsensitiveOption);
    for (const QString &f : files) {
        if (f.endsWith(".rsm", Qt::CaseInsensitive)) opts << QVariantMap{{"kind", "resume"}, {"path", f}, {"name", f}};
        else if (slot.match(f.section('/', -1)).hasMatch()) opts << QVariantMap{{"kind", "slot"}, {"path", f}, {"name", f}};
    }
    out["options"] = opts;
    return out;
}

QVariantMap SaveEditor::inspect(int engine, const QString &name, const QVariantMap &option) const
{
    QString save, game;
    QVariantMap out;
    QString err = guard(engine, name, &save, &game);
    if (!err.isEmpty()) { out["error"] = err; return out; }
    QString kind = option.value("kind").toString();
    const QString path = option.value("path").toString(), collection = option.value("collection").toString();
    if (path.contains("..") || collection.contains("..")) { out["error"] = tr("Invalid path"); return out; }
    QByteArray json;
    if (kind == "global") json = Core::readGlobalSaveSummary(save + '/' + path, collection.isEmpty() ? QString() : save + '/' + collection);
    else if (kind == "slot") {
        json = Core::readLocalSaveSummary(save + '/' + path);
        if (json.isEmpty()) kind = "resume";               // Windows falls back to the resume reader
    }
    QString enc = Core::encodingCli(Core::encoding(game));
    if (enc.isEmpty()) enc = "sjis";
    if (kind == "resume") json = Core::readRsmComments(save + '/' + path, enc);
    const QJsonObject summary = QJsonDocument::fromJson(json).object();
    if (summary.isEmpty()) { out["error"] = tr("This save format or version is unsupported, or the file is damaged."); return out; }
    out["format"] = kind;
    out["summary"] = summary.toVariantMap();
    QVariantList fields, presets;
    if (kind == "resume") {
        if (summary.value("version").toInt() < 7 || summary.value("comments").toArray().isEmpty()) {
            out["error"] = tr("This save format or version is unsupported, or the file is damaged.");
            return out;
        }
        out["comments"] = summary.value("comments").toArray().toVariantList();
    } else if (kind == "global") {
        if (summary.value("hasGlobal").toBool()) for (const Field &f : kGlobalHasGlobal) fields << fieldMap(f, summary);
        if (summary.value("hasCollection").toBool()) for (const Field &f : kGlobalHasCollection) fields << fieldMap(f, summary);
        for (const Field &f : kGlobalCommon) fields << fieldMap(f, summary);
        presets << QVariantMap{{"zh", QStringLiteral("满 CP / 勋章 / 实绩")}, {"en", "Max CP / Medals / Achievements"}, {"ja", QStringLiteral("CP・メダル・実績最大")}, {"json", kMaxGlobal}};
    } else {
        for (const Field &f : kSlot) fields << fieldMap(f, summary);
        for (const Preset &p : kSlotPresets)
            presets << QVariantMap{{"zh", QString::fromUtf8(p.zh)}, {"en", QString::fromUtf8(p.en)}, {"ja", QString::fromUtf8(p.ja)}, {"json", p.json}};
    }
    out["fields"] = fields;
    out["presets"] = presets;
    return out;
}

QString SaveEditor::buildChanges(const QString &format, const QVariantMap &summary, const QVariantList &fieldKeys,
                                 const QVariantMap &edits, const QString &presetJson, QByteArray *json)
{
    json->clear();
    if (format == "resume") {
        const QVariantList before = summary.value("comments").toList();
        QJsonArray changed;
        bool any = false;
        for (int i = 0; i < before.size(); ++i) {
            const QString key = QString::number(i);
            if (edits.contains(key) && edits.value(key).toString() != before[i].toString()) { changed << edits.value(key).toString(); any = true; }
            else changed << QJsonValue::Null;
        }
        if (any) *json = QJsonDocument(QJsonObject{{"comments", changed}}).toJson(QJsonDocument::Compact);
        return {};
    }
    QStringList keys;
    for (const QVariant &k : fieldKeys) keys << k.toString();
    QJsonObject values;
    if (!presetJson.isEmpty()) {
        const QJsonObject p = QJsonDocument::fromJson(presetJson.toUtf8()).object();
        for (auto it = p.begin(); it != p.end(); ++it)
            if (keys.contains(it.key()) || format == "slot") values[it.key()] = it.value();
    }
    const QJsonObject sum = QJsonObject::fromVariantMap(summary);
    for (const QString &key : keys) {
        if (!edits.contains(key)) continue;
        const QString raw = edits.value(key).toString().trimmed();
        const QJsonValue b = sum.value(key);
        const QString beforeText = b.isDouble() ? QString::number(b.toDouble(), 'g', 15) : b.isBool() ? (b.toBool() ? "1" : "0") : QString();
        if (raw.isEmpty() || (sum.contains(key) && raw == beforeText)) { values.remove(key); continue; }
        bool ok = false;
        if (key == "leaderAtkRatio") {
            const double d = raw.toDouble(&ok);
            if (ok && std::isfinite(d)) { values[key] = d; continue; }
        } else {
            const int n = raw.toInt(&ok);
            if (ok && (!kFlags.contains(key) || n == 0 || n == 1)) { values[key] = n; continue; }
        }
        return key;   // invalid number for this field
    }
    if (!values.isEmpty()) *json = QJsonDocument(values).toJson(QJsonDocument::Compact);
    return {};
}

QVariantMap SaveEditor::apply(int engine, const QString &name, const QVariantMap &option, const QVariantMap &edits, const QString &presetJson)
{
    QVariantMap out;
    const QVariantMap info = inspect(engine, name, option);
    if (info.contains("error")) { out["error"] = info.value("error"); return out; }
    QString save, game;
    const QString guardErr = guard(engine, name, &save, &game);
    if (!guardErr.isEmpty()) { out["error"] = guardErr; return out; }
    ScopedMutationLock lock(m_launcher, game);
    if (!lock.acquired) { out["error"] = tr("Close the running game before editing its saves."); return out; }
    const QString format = info.value("format").toString();
    QVariantList keys;
    for (const QVariant &f : info.value("fields").toList()) keys << f.toMap().value("key");
    QByteArray changes;
    const QString bad = buildChanges(format, info.value("summary").toMap(), keys, edits, presetJson, &changes);
    if (!bad.isEmpty()) { out["error"] = tr("Enter a valid number: %1").arg(bad); out["field"] = bad; return out; }
    if (changes.isEmpty()) { out["error"] = tr("No save changes to write."); out["noop"] = true; return out; }
    out["changes"] = QString::fromUtf8(changes);

    const QString path = option.value("path").toString(), collection = option.value("collection").toString();
    QStringList rel{path};
    if (format == "global") {
        // The global writer also maintains CommonSystemData.sav beside the global save (Windows stages it too).
        if (!collection.isEmpty()) rel << collection;
        const QString dir = path.contains('/') ? path.left(path.lastIndexOf('/') + 1) : QString();
        const QString csd = findNamed(listFiles(save), dir + "CommonSystemData.sav");
        rel << (csd.isEmpty() ? dir + "CommonSystemData.sav" : csd);
    }
    QTemporaryDir st(stagingRoot() + "/save-edit-XXXXXX");
    if (!st.isValid() || !stage(save, rel, st.path())) { out["error"] = tr("Cannot stage the save files"); return out; }
    QString enc = Core::encodingCli(Core::encoding(game));
    if (enc.isEmpty()) enc = "sjis";
    bool ok = false;
    if (format == "global") ok = Core::writeGlobalSave(st.path() + '/' + path, collection.isEmpty() ? QString() : st.path() + '/' + collection, changes);
    else if (format == "slot") ok = Core::writeLocalSave(st.path() + '/' + path, changes);
    else ok = Core::writeRsmComments(st.path() + '/' + path, enc, changes);
    if (!ok) { out["error"] = tr("This save format or version is unsupported, or the file is damaged."); return out; }
    // Original saves are backed up before writing (Windows: ApplyWithBackupAsync).
    const Core::SaveResult b = Core::runSave(Paths::dataRoot(), engine, name, Core::SaveBackup);
    if (!b.ok) { out["error"] = tr("Backup failed: %1").arg(b.error); return out; }
    QStringList written;
    for (const QString &r : listFiles(st.path())) {
        if (r.contains(".hub-edit.")) continue;                    // codec bookkeeping, never copied back
        if (slurp(st.path() + '/' + r) == slurp(save + '/' + r)) continue;
        if (!commitFile(st.path() + '/' + r, save + '/' + r)) { out["error"] = tr("Cannot write %1").arg(r); return out; }
        written << r;
    }
    out["written"] = written;
    return out;
}

QString SaveEditor::restoreBackup(int engine, const QString &name)
{
    QString game;
    const QString err = guard(engine, name, nullptr, &game);
    if (!err.isEmpty()) return err;
    ScopedMutationLock lock(m_launcher, game);
    if (!lock.acquired) return tr("Close the running game before editing its saves.");
    const Core::SaveResult r = Core::runSave(Paths::dataRoot(), engine, name, Core::SaveRestore);
    return r.ok ? QString() : (r.error.isEmpty() ? tr("Restore failed") : r.error);
}

// ======================================================================= input profiles
QStringList InputProfiles::buttonNames() const { return Core::controllerButtonNames(); }
int InputProfiles::columns() const { return CP_COLUMNS; }
int InputProfiles::rows() const { return CP_ROWS; }

QVariantMap InputProfiles::load(int engine, const QString &name) const
{
    const Core::InputProfile p = Core::loadInputProfile(Paths::dataRoot(), engine, name);
    static const char *scopes[] = {"defaults", "global", "game", "unreadable"};
    QVariantList binding, touch;
    for (int b : p.binding) binding << b;
    for (const QList<int> &t : p.touch) touch << QVariant(QVariantList{t[0], t[1], t[2]});
    return {{"scope", QString::fromLatin1(scopes[qBound(0, p.scope, 3)])}, {"touchEnabled", p.touchEnabled},
            {"abxyXboxLayout", p.abxyXboxLayout},
            {"deadzone", p.deadzone}, {"sensitivity", p.sensitivity},
            {"binding", binding}, {"touch", touch}};
}

bool InputProfiles::save(int engine, const QString &name, const QVariantMap &m)
{
    Core::InputProfile p;
    p.touchEnabled = m.value("touchEnabled").toBool();
    p.abxyXboxLayout = m.value("abxyXboxLayout").toBool();
    p.deadzone = m.contains("deadzone") ? m.value("deadzone").toInt() : int(CP_DEADZONE_DEFAULT);
    p.sensitivity = m.contains("sensitivity") ? m.value("sensitivity").toInt() : int(CP_SENSITIVITY_DEFAULT);
    for (const QVariant &b : m.value("binding").toList()) p.binding << b.toInt();
    for (const QVariant &t : m.value("touch").toList()) {
        const QVariantList l = t.toList();
        if (l.size() != 3) return false;
        p.touch << QList<int>{l[0].toInt(), l[1].toInt(), l[2].toInt()};
    }
    if (p.binding.size() != CP_BUTTONS || p.touch.size() != CP_TOUCH_BUTTONS) return false;
    return Core::saveInputProfile(Paths::dataRoot(), engine, name, p);
}

bool InputProfiles::reset(int engine, const QString &name) { return Core::resetInputProfile(Paths::dataRoot(), engine, name); }

// ======================================================================= maintenance
namespace {
qint64 dirBytes(const QString &dir, qint64 *files = nullptr)
{
    qint64 total = 0;
    QDirIterator it(dir, QDir::Files | QDir::Hidden | QDir::NoSymLinks, QDirIterator::Subdirectories);
    while (it.hasNext()) { it.next(); total += it.fileInfo().size(); if (files) ++*files; }
    return total;
}
QVariantMap computeCacheStats(const QString &root)
{
    qint64 files = 0;
    const qint64 online = dirBytes(root + "/.online-v1", &files);
    const qint64 tr = dirBytes(root + "/translation-cache", &files);
    const qint64 tmp = dirBytes(root + "/.staging", &files) + dirBytes(root + "/.cache", &files);
    return {{"onlineBytes", double(online)}, {"translationBytes", double(tr)}, {"tempBytes", double(tmp)},
            {"files", double(files)}, {"totalBytes", double(online + tr + tmp)}};
}
struct CacheClearResult {
    qint64 freedBytes = 0;
    int skipped = 0;
    QVariantMap afterStats;
};
CacheClearResult performCacheClear(const QString &root, const QSet<QString> &queuedOnlineIds,
                                   const std::function<qint64()> &waitTranslationClear = {})
{
    CacheClearResult res;
    const bool managedTranslation = static_cast<bool>(waitTranslationClear);
    const qint64 trCleared = managedTranslation ? waitTranslationClear() : 0;
    const qint64 before = computeCacheStats(root).value("totalBytes").toLongLong() + trCleared;
    // Download caches of games that are queued/installing are kept (they hold resumable parts).
    for (const QString &id : QDir(root + "/.online-v1").entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (queuedOnlineIds.contains(id)) { ++res.skipped; continue; }
        Core::onlineClearCache(id);
        QDir(root + "/.online-v1/" + id).removeRecursively();
    }
    if (!managedTranslation)
        QDir(root + "/translation-cache").removeRecursively();
    QDir(root + "/.cache").removeRecursively();
    for (const QString &e : QDir(root + "/.staging").entryList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Hidden)) {
        const QFileInfo fi(root + "/.staging/" + e);
        if (fi.lastModified().secsTo(QDateTime::currentDateTime()) < 60) { ++res.skipped; continue; }   // possibly in use
        if (fi.isDir()) QDir(fi.absoluteFilePath()).removeRecursively(); else QFile::remove(fi.absoluteFilePath());
    }
    res.afterStats = computeCacheStats(root);
    const qint64 after = res.afterStats.value("totalBytes").toLongLong();
    res.freedBytes = qMax<qint64>(0, before - after);
    return res;
}
QFile *g_log = nullptr;
QMutex g_logLock;
void logHandler(QtMsgType type, const QMessageLogContext &, const QString &msg)
{
    static const char *names[] = {"debug", "warning", "critical", "fatal", "info"};
    const QByteArray line = QDateTime::currentDateTime().toString(Qt::ISODateWithMs).toUtf8() + ' ' + names[qBound(0, int(type), 4)] + ": " +
                            Maintenance::redact(msg).toUtf8() + '\n';
    fputs(line.constData(), stderr);
    QMutexLocker l(&g_logLock);
    if (g_log) { g_log->write(line); g_log->flush(); }
}
}

Maintenance::Maintenance(AppSettings *settings, EngineLauncher *launcher, DownloadQueue *downloads,
                         TranslationManager *translation, QObject *parent)
    : QObject(parent), m_settings(settings), m_launcher(launcher), m_downloads(downloads),
      m_translation(translation),
      m_cacheStats({{"onlineBytes", 0.0}, {"translationBytes", 0.0}, {"tempBytes", 0.0}, {"files", 0.0}, {"totalBytes", 0.0}}) {}

Maintenance::~Maintenance() = default;

QString Maintenance::dataRoot() const { return Paths::dataRoot(); }

QString Maintenance::pendingRoot() const
{
    QFile f(Paths::configDir() + "/storage-location.json");
    if (!f.open(QIODevice::ReadOnly)) return {};
    const QString p = QJsonDocument::fromJson(f.readAll()).object().value("DataRoot").toString();
    return QDir::cleanPath(p) == QDir::cleanPath(Paths::dataRoot()) ? QString() : p;
}

void Maintenance::installMessageHandler()
{
    const QString dir = Paths::logsDir();
    QDir().mkpath(dir);
    QFile::remove(dir + "/alicehub.prev.log");
    QFile::rename(dir + "/alicehub.log", dir + "/alicehub.prev.log");
    g_log = new QFile(dir + "/alicehub.log");
    if (!g_log->open(QIODevice::WriteOnly | QIODevice::Append)) { delete g_log; g_log = nullptr; }
    qInstallMessageHandler(logHandler);
}

QString Maintenance::redact(const QString &text)
{
    // Same intent as DiagnosticBundle.RedactText: credentials and auth headers never leave the machine.
    static const QRegularExpression header(R"((?i)(authorization|cookie|x-api-key|api[-_]?key|password|passwd|secret|token)(["']?\s*[:=]\s*["']?)([^\s"',;]+))");
    static const QRegularExpression bearer(R"((?i)\b(bearer|basic)\s+[A-Za-z0-9._~+/=-]{6,})");
    static const QRegularExpression url(R"(([a-z][a-z0-9+.-]*://)[^/\s:@]+:[^/\s@]+@)");
    QString s = text;
    s.replace(bearer, "\\1 <redacted>");
    s.replace(header, "\\1\\2<redacted>");
    s.replace(url, "\\1<redacted>@");
    const QString home = QDir::homePath();
    if (home.size() > 1) s.replace(home, "~");
    return s;
}

QVariantMap Maintenance::scanCache() const
{
    return computeCacheStats(Paths::dataRoot());
}

void Maintenance::scanCacheAsync()
{
    const quint64 gen = ++m_cacheScanGen;
    const QString root = Paths::dataRoot();
    if (!m_scanningCache) {
        m_scanningCache = true;
        emit cacheChanged();
    }
    runAsync(this, [root] {
        return computeCacheStats(root);
    }, [this, gen](const QVariantMap &stats) {
        if (gen != m_cacheScanGen) return;
        m_scanningCache = false;
        m_cacheStats = stats;
        emit cacheChanged();
    });
}

QVariantMap Maintenance::clearCache()
{
    const QString root = Paths::dataRoot();
    QSet<QString> queued;
    if (m_downloads) {
        for (const QString &id : QDir(root + "/.online-v1").entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (m_downloads->isQueued(id)) queued.insert(id);
        }
    }
    std::function<qint64()> waitTranslationClear;
    if (m_translation)
        waitTranslationClear = m_translation->beginClearCache();
    const CacheClearResult res = performCacheClear(root, queued, waitTranslationClear);
    m_cacheStats = res.afterStats;
    m_status = tr("Freed %1").arg(QLocale().formattedDataSize(res.freedBytes));
    emit cacheChanged();
    emit changed();
    return {{"freedBytes", double(res.freedBytes)}, {"skipped", res.skipped}};
}

void Maintenance::clearCacheAsync()
{
    if (m_busy) return;
    const QString root = Paths::dataRoot();
    QSet<QString> queued;
    if (m_downloads) {
        for (const QString &id : QDir(root + "/.online-v1").entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
            if (m_downloads->isQueued(id)) queued.insert(id);
        }
    }
    std::function<qint64()> waitTranslationClear;
    if (m_translation)
        waitTranslationClear = m_translation->beginClearCache();
    m_busy = true;
    m_status = tr("Cleaning cache…");
    emit changed();
    const quint64 gen = ++m_cacheScanGen;
    runAsync(this, [root, queued, waitTranslationClear = std::move(waitTranslationClear)] {
        return performCacheClear(root, queued, waitTranslationClear);
    }, [this, gen](const CacheClearResult &res) {
        m_busy = false;
        if (gen == m_cacheScanGen) {
            m_scanningCache = false;
            m_cacheStats = res.afterStats;
            emit cacheChanged();
        }
        m_status = tr("Freed %1").arg(QLocale().formattedDataSize(res.freedBytes));
        emit changed();
        emit finished(QStringLiteral("clearCache"), true, m_status);
    });
}

QVariantMap Maintenance::shaderCacheStats() const
{
    const QString dirPath = Paths::dataRoot() + QStringLiteral("/.cache/shader_cache");
    const QDir dir(dirPath);
    int count = 0;
    qint64 bytes = 0;
    if (dir.exists()) {
        for (const QFileInfo &fi : dir.entryInfoList(QStringList{QStringLiteral("*.bin")}, QDir::Files)) {
            ++count;
            bytes += fi.size();
        }
    }
    return {{"dir", dirPath}, {"fileCount", count}, {"totalBytes", double(bytes)}};
}

int Maintenance::clearShaderCache()
{
    const QString dirPath = Paths::dataRoot() + QStringLiteral("/.cache/shader_cache");
    const QDir dir(dirPath);
    int removed = 0;
    if (dir.exists()) {
        for (const QFileInfo &fi : dir.entryInfoList(QDir::Files | QDir::Hidden)) {
            const QString name = fi.fileName();
            const bool isBin = name.endsWith(QStringLiteral(".bin"));
            if (!isBin && name != QStringLiteral("driver.sig") && !name.contains(QStringLiteral(".tmp.")))
                continue;
            if (QFile::remove(fi.absoluteFilePath()) && isBin)
                ++removed;
        }
    }
    emit changed();
    return removed;
}

QString Maintenance::validateTargetBasics(const QString &target, bool createIfMissing, QString *cleanTarget, QString *cleanSource, QString *storageProbePath) const
{
    const QString t = QDir::cleanPath(target.startsWith("file:") ? QUrl(target).toLocalFile() : target);
    const QString s = QDir::cleanPath(Paths::dataRoot());
    if (cleanTarget) *cleanTarget = t;
    if (cleanSource) *cleanSource = s;
    if (storageProbePath) *storageProbePath = t;
    if (!QDir::isAbsolutePath(t)) return tr("Choose an absolute folder path.");
    if (t == s || t.startsWith(s + '/') || s.startsWith(t + '/'))
        return tr("The source and destination must be different folders and must not contain one another.");
    if (QFileInfo(t).isSymLink()) return tr("The destination must not be a symbolic link.");
    if (QFileInfo(t).exists() && !QDir(t).isEmpty(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden))
        return tr("The destination folder must be empty.");
    if (createIfMissing || QFileInfo(t).exists()) {
        if (!QDir().mkpath(t)) return tr("The destination folder is not writable.");
        QFile probe(t + "/.alicehub-write-test");
        if (!probe.open(QIODevice::WriteOnly)) return tr("The destination folder is not writable.");
        probe.close(); probe.remove();
    } else {
        QString ancestor = QFileInfo(t).absolutePath();
        while (!ancestor.isEmpty() && !QFileInfo::exists(ancestor)) {
            const QString parent = QFileInfo(ancestor).absolutePath();
            if (parent == ancestor) break;
            ancestor = parent;
        }
        if (ancestor.isEmpty() || !QFileInfo(ancestor).isDir() || !QFileInfo(ancestor).isWritable())
            return tr("The destination folder is not writable.");
        if (storageProbePath) *storageProbePath = ancestor;
    }
    return {};
}

QString Maintenance::validateTarget(const QString &target) const
{
    QString t, s, probePath;
    const QString basicErr = validateTargetBasics(target, /*createIfMissing=*/true, &t, &s, &probePath);
    if (!basicErr.isEmpty()) return basicErr;
    const qint64 need = dirBytes(s);
    if (QStorageInfo(probePath).bytesAvailable() < need) return tr("Not enough free space (%1 needed).").arg(QLocale().formattedDataSize(need));
    return {};
}

void Maintenance::validateTargetAsync(const QString &target)
{
    const quint64 gen = ++m_validateGen;
    if (target.isEmpty()) {
        m_validatingTarget = false;
        m_validatedTarget.clear();
        m_targetValidationError.clear();
        emit targetValidationChanged();
        return;
    }
    QString t, s, probePath;
    const QString basicErr = validateTargetBasics(target, /*createIfMissing=*/false, &t, &s, &probePath);
    if (!basicErr.isEmpty()) {
        m_validatingTarget = false;
        m_validatedTarget = target;
        m_targetValidationError = basicErr;
        emit targetValidationChanged();
        return;
    }
    m_validatingTarget = true;
    m_validatedTarget.clear();
    m_targetValidationError.clear();
    emit targetValidationChanged();
    runAsync(this, [s, probePath] {
        const qint64 need = dirBytes(s);
        const qint64 avail = QStorageInfo(probePath).bytesAvailable();
        return avail < need ? tr("Not enough free space (%1 needed).").arg(QLocale().formattedDataSize(need)) : QString();
    }, [this, gen, target](const QString &err) {
        if (gen != m_validateGen) return;
        m_validatingTarget = false;
        m_validatedTarget = target;
        m_targetValidationError = err;
        emit targetValidationChanged();
    });
}

void Maintenance::migrate(const QString &target)
{
    if (m_busy) return;
    if (m_launcher && (!m_launcher->running().isEmpty() || !m_launcher->syncing().isEmpty() || !m_launcher->locked().isEmpty())) {
        emit finished("migrate", false, tr("Close running games and wait for save operations to finish first."));
        return;
    }
    if (m_downloads && m_downloads->activeCount() > 0) {
        emit finished("migrate", false, tr("Pause or finish active downloads before moving the data folder."));
        return;
    }
    const QString rawTarget = QDir::cleanPath(target.startsWith("file:") ? QUrl(target).toLocalFile() : target);
    const bool existedBefore = QFileInfo::exists(rawTarget);
    QString t, src;
    const QString err = validateTargetBasics(target, /*createIfMissing=*/true, &t, &src);
    if (!err.isEmpty()) { emit finished("migrate", false, err); return; }
    m_busy = true; m_status = tr("Copying data…"); emit changed();
    const QString cfg = Paths::configDir();
    struct R { bool ok = true; QString error; qint64 files = 0; };
    runAsync(this, [src, t, cfg, existedBefore] {
        R r;
        const qint64 need = dirBytes(src);
        if (QStorageInfo(t).bytesAvailable() < need) {
            r.ok = false;
            r.error = tr("Not enough free space (%1 needed).").arg(QLocale().formattedDataSize(need));
            if (!existedBefore) QDir(t).removeRecursively();
            return r;
        }
        QDirIterator it(src, QDir::AllEntries | QDir::Hidden | QDir::NoDotAndDotDot | QDir::System, QDirIterator::Subdirectories);
        while (it.hasNext() && r.ok) {
            const QString p = it.next();
            const QFileInfo fi = it.fileInfo();
            const QString rel = QDir(src).relativeFilePath(p);
            if (rel.startsWith(".staging") || rel.startsWith("logs/")) continue;
            const QString dst = t + '/' + rel;
            if (fi.isSymLink()) { r.ok = QFile::link(fi.symLinkTarget(), dst); }   // linked game folders stay links
            else if (fi.isDir()) r.ok = QDir().mkpath(dst);
            else { QDir().mkpath(QFileInfo(dst).absolutePath()); r.ok = QFile::copy(p, dst) && QFileInfo(dst).size() == fi.size(); ++r.files; }
            if (!r.ok) r.error = QStringLiteral("Copy failed: %1").arg(rel);
        }
        if (r.ok) {
            QDir().mkpath(cfg);
            QSaveFile f(cfg + "/storage-location.json");
            r.ok = f.open(QIODevice::WriteOnly) &&
                   f.write(QJsonDocument(QJsonObject{{"DataRoot", t}, {"PreviousDataRoot", src}}).toJson()) > 0 && f.commit();
            if (!r.ok) r.error = QStringLiteral("Cannot write storage-location.json");
        }
        if (!r.ok) {
            // Never leave a half copy behind, and never delete a pre-existing empty target directory.
            if (existedBefore) {
                QDir targetDir(t);
                const QFileInfoList children = targetDir.entryInfoList(
                    QDir::AllEntries | QDir::Hidden | QDir::System | QDir::NoDotAndDotDot);
                for (const QFileInfo &child : children) {
                    if (child.isSymLink() || !child.isDir())
                        QFile::remove(child.filePath());
                    else
                        QDir(child.filePath()).removeRecursively();
                }
            } else {
                QDir(t).removeRecursively();
            }
        }
        return r;
    }, [this](const R &r) {
        m_busy = false;
        m_status = r.ok ? tr("Copied %1 files. Restart AliceHub to use the new location; the old folder is kept.").arg(r.files) : r.error;
        emit changed();
        emit finished("migrate", r.ok, m_status);
    });
}

QString Maintenance::resetStorageLocation()
{
    const QString p = Paths::configDir() + "/storage-location.json";
    if (QFileInfo::exists(p) && !QFile::remove(p)) return tr("Cannot remove storage-location.json");
    emit changed();
    return {};
}

QString Maintenance::environmentReport() const
{
    QStringList l;
    l << QStringLiteral("AliceHub Linux desktop %1 (%2)").arg(QCoreApplication::applicationVersion(), QStringLiteral(ALICEHUB_GIT_COMMIT_STR));
    l << "OS: " + QSysInfo::prettyProductName() + " / kernel " + QSysInfo::kernelVersion() + " / " + QSysInfo::currentCpuArchitecture();
    l << "Qt: " + QString::fromLatin1(qVersion());
    l << "Session: " + qEnvironmentVariable("XDG_SESSION_TYPE") + " / desktop " + qEnvironmentVariable("XDG_CURRENT_DESKTOP");
    l << "Flatpak: " + QString(QFileInfo::exists("/.flatpak-info") ? "yes" : "no") + "  AppImage: " + (qEnvironmentVariableIsSet("APPIMAGE") ? "yes" : "no");
    l << "Data root: " + Paths::dataRoot();
    const QStorageInfo st(Paths::dataRoot());
    l << QStringLiteral("Free space: %1 of %2 (%3)").arg(QLocale::c().formattedDataSize(st.bytesAvailable()), QLocale::c().formattedDataSize(st.bytesTotal()), QString::fromUtf8(st.fileSystemType()));
    for (int e = 0; e < 3; ++e) {
        const QString p = m_launcher ? m_launcher->enginePath(e) : Paths::findEngineBinary(e);
        l << QStringLiteral("Engine %1: %2").arg(Paths::engineId(e), p.isEmpty() ? QStringLiteral("(missing)") : p);
    }
    if (m_settings) {
        l << QStringLiteral("Display: fullscreen=%1 fps=%2 vsync=%3 renderer2D=%4 shaderCache=%5").arg(m_settings->fullscreen()).arg(m_settings->targetFps()).arg(m_settings->vsyncMode(), m_settings->renderer2D()).arg(m_settings->shaderCacheEnabled());
        l << QStringLiteral("Audio: driver=%1 dummyFallback=%2 midi=%3").arg(m_settings->audioDriver()).arg(m_settings->autoFallbackToDummyAudio()).arg(m_settings->midiMode());
        l << "Language: " + m_settings->effectiveLanguage();
    }
    const QVariantMap a = AudioProbe::probe(m_settings ? m_settings->audioDriver() : QString());
    l << "SDL audio: " + a.value("current").toString() + " devices=" + a.value("devices").toStringList().join(", ") +
         " canOpen=" + (a.value("canOpen").toBool() ? "yes" : "no") + (a.contains("error") ? " error=" + a.value("error").toString() : QString());
    return l.join('\n');
}

QVariantMap Maintenance::audioProbe(const QString &driver) const { return AudioProbe::probe(driver); }

namespace {
void zipText(struct archive *a, const QString &name, const QByteArray &data)
{
    struct archive_entry *e = archive_entry_new();
    archive_entry_set_pathname(e, name.toUtf8().constData());
    archive_entry_set_size(e, data.size());
    archive_entry_set_filetype(e, AE_IFREG);
    archive_entry_set_perm(e, 0644);
    archive_entry_set_mtime(e, QDateTime::currentSecsSinceEpoch(), 0);
    archive_write_header(a, e);
    archive_write_data(a, data.constData(), size_t(data.size()));
    archive_entry_free(e);
}
QJsonValue sanitize(const QJsonValue &v, const QString &key = {})
{
    static const QStringList secret{"password", "passwd", "secret", "token", "apikey", "api_key", "credential", "authorization"};
    for (const QString &s : secret) if (key.contains(s, Qt::CaseInsensitive)) return QStringLiteral("<redacted>");
    if (v.isObject()) { QJsonObject o = v.toObject(); for (auto it = o.begin(); it != o.end(); ++it) it.value() = sanitize(it.value(), it.key()); return o; }
    if (v.isArray()) { QJsonArray a = v.toArray(); for (auto &&x : a) x = sanitize(x); return a; }
    if (v.isString()) return Maintenance::redact(v.toString());
    return v;
}
}

QString Maintenance::exportDiagnostics(const QString &zipPath)
{
    const QString out = zipPath.startsWith("file:") ? QUrl(zipPath).toLocalFile() : zipPath;
    if (out.isEmpty()) return tr("Choose a file");
    const QString tmp = out + "." + QUuid::createUuid().toString(QUuid::Id128) + ".tmp";
    struct archive *a = archive_write_new();
    archive_write_set_format_zip(a);
    if (archive_write_open_filename(a, QFile::encodeName(tmp).constData()) != ARCHIVE_OK) {
        const QString e = QString::fromUtf8(archive_error_string(a));
        archive_write_free(a);
        return e.isEmpty() ? tr("Cannot write the bundle") : e;
    }
    zipText(a, "environment.txt", redact(environmentReport()).toUtf8());
    for (const auto &[file, name] : {std::pair{Paths::settingsFile(), QStringLiteral("settings.json")},
                                     std::pair{Paths::dataRoot() + "/translation.json", QStringLiteral("translation.json")},
                                     std::pair{Paths::dataRoot() + "/webdav.json", QStringLiteral("webdav.json")}}) {
        const QByteArray raw = slurp(file);
        if (raw.isEmpty()) continue;
        const QJsonDocument d = QJsonDocument::fromJson(raw);
        if (d.isObject()) zipText(a, name, QJsonDocument(sanitize(d.object()).toObject()).toJson());
    }
    QDir logs(Paths::logsDir());
    const QString logsCanonical = QFileInfo(logs.absolutePath()).canonicalFilePath();
    const QString logsPrefix = logsCanonical.endsWith(QLatin1Char('/')) ? logsCanonical : logsCanonical + QLatin1Char('/');
    static const QRegularExpression crash("^crash-\\d{8}-\\d{6}\\.log$");
    for (const QString &n : logs.entryList(QDir::Files)) {
        const bool isEngineAlias = (n == QLatin1String("engine-latest.log") || n == QLatin1String("engine-prev.log"));
        if (!(n == QLatin1String("alicehub.log") || n == QLatin1String("alicehub.prev.log") ||
              isEngineAlias || n == QLatin1String("full_debug.log") || crash.match(n).hasMatch())) continue;
        const QFileInfo fi(logs.filePath(n));
        QString readPath;
        if (fi.isSymLink()) {
            if (!isEngineAlias || logsCanonical.isEmpty()) continue;
            const QString target = fi.canonicalFilePath();
            if (target.isEmpty() || !target.startsWith(logsPrefix)) continue;
            const QFileInfo targetInfo(target);
            if (!targetInfo.isFile() || targetInfo.isSymLink()) continue;
            readPath = target;
        } else {
            readPath = fi.absoluteFilePath();
        }
        QByteArray data = slurp(readPath);
        if (data.contains('\0')) continue;
        if (data.size() > 4 * 1024 * 1024) data = data.right(4 * 1024 * 1024);
        zipText(a, "logs/" + n, redact(QString::fromUtf8(data)).toUtf8());
    }
    const bool ok = archive_write_close(a) == ARCHIVE_OK;
    archive_write_free(a);
    if (!ok) { QFile::remove(tmp); return tr("Cannot write the bundle"); }
    QFile::remove(out);
    if (!QFile::rename(tmp, out)) { QFile::remove(tmp); return tr("Cannot write the bundle"); }
    return {};
}

QString Maintenance::sanitizeFontFileName(const QString &raw)
{
    QString name = raw.trimmed();
    name.replace('\\', '/');
    name = name.section('/', -1);
    QString clean;
    for (QChar c : name) if (c >= ' ' && !QStringLiteral("\\/:*?\"<>|").contains(c)) clean += c;
    clean = clean.trimmed();
    static const QStringList exts{".ttf", ".otf", ".ttc", ".otc"};
    const QString ext = clean.contains('.') ? clean.mid(clean.lastIndexOf('.')).toLower() : QString();
    if (clean.isEmpty() || clean.size() > 120 || clean.startsWith('.') || !exts.contains(ext)) return {};
    return clean;
}

QStringList Maintenance::fonts() const
{
    QStringList out;
    for (const QFileInfo &fi : QDir(Paths::dataRoot() + "/fonts").entryInfoList(QDir::Files, QDir::Name | QDir::IgnoreCase))
        if (!fi.isSymLink() && sanitizeFontFileName(fi.fileName()) == fi.fileName()) out << fi.fileName();
    return out;
}

QString Maintenance::fontPath(const QString &name) const
{
    if (name.isEmpty() || sanitizeFontFileName(name) != name) return {};
    const QString p = Paths::dataRoot() + "/fonts/" + name;
    const QFileInfo fi(p);
    return fi.isFile() && !fi.isSymLink() ? p : QString();
}

QString Maintenance::importFont(const QString &path)
{
    const QString src = path.startsWith("file:") ? QUrl(path).toLocalFile() : path;
    const QString name = sanitizeFontFileName(QFileInfo(src).fileName());
    const QByteArray data = slurp(src);
    if (name.isEmpty() || data.isEmpty()) { m_status = tr("Unsupported font file"); emit changed(); return {}; }
    const QString dir = Paths::dataRoot() + "/fonts";
    QDir().mkpath(dir);
    const QByteArray hash = QCryptographicHash::hash(data, QCryptographicHash::Sha256);
    for (const QString &f : fonts())
        if (QFileInfo(dir + '/' + f).size() == data.size() && QCryptographicHash::hash(slurp(dir + '/' + f), QCryptographicHash::Sha256) == hash) return f;
    const QString stem = name.left(name.lastIndexOf('.')), ext = name.mid(name.lastIndexOf('.'));
    for (int i = 0; i <= 999; ++i) {
        const QString suffix = i ? QStringLiteral(" (%1)").arg(i) : QString();
        const QString cand = stem.left(120 - ext.size() - suffix.size()) + suffix + ext;
        if (QFileInfo::exists(dir + '/' + cand)) continue;
        QSaveFile f(dir + '/' + cand);
        if (f.open(QIODevice::WriteOnly) && f.write(data) == data.size() && f.commit()) { emit changed(); return cand; }
        break;
    }
    m_status = tr("Cannot import the font"); emit changed();
    return {};
}

bool Maintenance::deleteFont(const QString &name)
{
    const QString p = fontPath(name);
    const bool ok = !p.isEmpty() && QFile::remove(p);
    if (ok) emit changed();
    return ok;
}

// ======================================================================= shortcuts
Shortcuts::Shortcuts(AppSettings *settings, EngineLauncher *launcher, QObject *parent)
    : QObject(parent), m_settings(settings), m_launcher(launcher)
{
    registerGlobal();
}

bool Shortcuts::globalAvailable() const
{
#ifdef HAVE_KGLOBALACCEL
    // Only when a kglobalaccel daemon is actually on the bus (Plasma); asking KGlobalAccel otherwise
    // tries to D-Bus-activate a service that does not exist on GNOME and similar desktops.
    const QDBusConnection bus = QDBusConnection::sessionBus();
    return bus.isConnected() && bus.interface() && bus.interface()->isServiceRegistered(QStringLiteral("org.kde.kglobalaccel"));
#else
    return false;
#endif
}

QString Shortcuts::sequence() const { return m_settings ? m_settings->privacyShortcut() : QString(); }

bool Shortcuts::setSequence(const QString &text)
{
    const QKeySequence seq = QKeySequence::fromString(text, QKeySequence::PortableText);
    if (!text.isEmpty() && (seq.isEmpty() || seq.count() != 1)) return false;
    if (m_settings) m_settings->setPrivacyShortcut(seq.toString(QKeySequence::PortableText));
    registerGlobal();
    emit changed();
    return true;
}

void Shortcuts::trigger()
{
    if (m_launcher) m_launcher->togglePrivacy();
    emit triggered();
}

void Shortcuts::registerGlobal()
{
#ifdef HAVE_KGLOBALACCEL
    // KGlobalAccel needs a GUI application and a session bus (absent in CI / unit tests): in-window shortcut only.
    if (!qobject_cast<QGuiApplication *>(QCoreApplication::instance()) || !globalAvailable()) return;
    if (!m_action) {
        auto *act = new QAction(tr("Hide and pause games"), this);
        act->setObjectName(QStringLiteral("privacy-toggle"));
        act->setProperty("componentName", QStringLiteral("org.alicehub.AliceHub"));
        act->setProperty("componentDisplayName", QStringLiteral("AliceHub"));
        connect(act, &QAction::triggered, this, &Shortcuts::trigger);
        m_action = act;
    }
    auto *act = static_cast<QAction *>(m_action);
    const QKeySequence seq = QKeySequence::fromString(sequence(), QKeySequence::PortableText);
    KGlobalAccel::self()->setDefaultShortcut(act, {seq}, KGlobalAccel::NoAutoloading);
    KGlobalAccel::self()->setShortcut(act, {seq}, KGlobalAccel::NoAutoloading);
#endif
}
