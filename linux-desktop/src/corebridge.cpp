#include "corebridge.h"
#include "desktop_core.h"
#include <QDir>
#include <QFileInfo>
#include <QUrl>
#include <algorithm>
#include <cerrno>
#include <cstring>
#include <vector>

static QByteArray b(const QString &s) { return s.toUtf8(); }
static QString s(const char *c) { return QString::fromUtf8(c ? c : ""); }
template<size_t N> static void copyz(char (&dst)[N], const QString &v)
{
    const QByteArray u = v.toUtf8();
    const size_t n = std::min<size_t>(N - 1, size_t(u.size()));
    std::memcpy(dst, u.constData(), n);
    dst[n] = '\0';
}
static const atomic_bool *flag(const std::atomic_bool *f)
{
    static std::atomic_bool never{false};
    return reinterpret_cast<const atomic_bool *>(f ? f : &never);
}

static bool makeHub(int engine, const QString &name, HubGame *g)
{
    if (engine < 0 || engine >= HUB_ENGINE_COUNT) return false;
    return hub_game_init(g, HubEngine(engine), b(name).constData());
}

static CoreGame fromHub(const QString &root, const HubGame &g)
{
    CoreGame c;
    c.engine = int(g.engine);
    c.name = s(g.name);
    c.gameId = s(g.game_id);
    c.instanceId = s(g.instance_id);
    char path[HUB_PATH_SIZE] = {0};
    if (hub_game_path(b(root).constData(), &g, path)) c.path = s(path);
    char save[HUB_PATH_SIZE] = {0};
    if (hub_game_save_path(b(root).constData(), &g, save)) c.savePath = s(save);
    c.linked = QFileInfo(c.path).isSymLink();
    return c;
}

QString Core::root() { return s(hub_root()); }
QString Core::engineId(int e) { return (e >= 0 && e < HUB_ENGINE_COUNT) ? s(hub_engines[e].id) : QString(); }

CoreGame Core::describe(const QString &root, int engine, const QString &name)
{
    HubGame g{};
    if (!makeHub(engine, name, &g)) return {};
    return fromHub(root, g);
}

QList<CoreGame> Core::scanLibrary(const QString &root)
{
    QList<CoreGame> out;
    HubLibrary lib{};
    if (!hub_library_scan(&lib, b(root).constData())) return out;
    hub_library_sort(&lib, HUB_SORT_NAME);
    for (size_t i = 0; i < lib.count; ++i) out << fromHub(root, lib.games[i]);
    hub_library_free(&lib);
    return out;
}

namespace {
struct ImportCtx { const Core::Progress *progress; };
bool importUpdate(void *data, const char *label, uint64_t done, uint64_t total)
{
    auto *ctx = static_cast<ImportCtx *>(data);
    return !ctx->progress || !*ctx->progress || (*ctx->progress)(s(label), done, total);
}
}

bool Core::importSource(const QString &root, const QString &source, const Progress &progress,
                        CoreGame *out, QString *error)
{
    ImportCtx ctx{&progress};
    ImportCallbacks cb{&ctx, importUpdate};
    HubGame g{};
    char err[160] = {0};
    const bool ok = hub_local_import(b(root).constData(), b(source).constData(), &cb, &g, err);
    if (ok && out) *out = fromHub(root, g);
    if (!ok && error) *error = err[0] ? s(err) : QStringLiteral("Import failed");
    return ok;
}

Core::SaveResult Core::runSave(const QString &root, int engine, const QString &name, SaveOp op,
                               const std::atomic_bool *cancelled)
{
    static const HubSaveOp ops[] = {HUB_SAVE_PREPARE, HUB_SAVE_IMPORT, HUB_SAVE_EXPORT, HUB_SAVE_EXPORT_PC,
                                    HUB_SAVE_BACKUP, HUB_SAVE_RESTORE, HUB_SAVE_SYNC};
    SaveResult r;
    HubGame g{};
    if (!makeHub(engine, name, &g)) { r.error = QStringLiteral("Invalid game"); return r; }
    HubSaveResult hr{};
    r.ok = hub_save_run(b(root).constData(), &g, ops[op], flag(cancelled), &hr);
    r.copied = hr.copied; r.converted = hr.converted; r.conflicts = hr.conflicts;
    r.error = s(hr.error);
    return r;
}

QString Core::saveManagerDir(const QString &root, int engine, const QString &name)
{
    HubGame g{};
    char path[HUB_PATH_SIZE] = {0};
    if (!makeHub(engine, name, &g) || !hub_game_save_manager_path(b(root).constData(), &g, path)) return {};
    return s(path);
}

QStringList Core::listBackups(const QString &root, int engine, const QString &name)
{
    QStringList out;
    HubGame g{};
    if (!makeHub(engine, name, &g)) return out;
    char **names = nullptr;
    size_t count = 0;
    if (!hub_save_list_backups(b(root).constData(), &g, &names, &count)) return out;
    for (size_t i = 0; i < count; ++i) out << s(names[i]);
    hub_save_free_backups(names, count);
    return out;
}

bool Core::deleteBackup(const QString &root, int engine, const QString &name,
                        const QString &backupName, QString *error)
{
    HubGame g{};
    if (!makeHub(engine, name, &g)) {
        if (error) *error = QStringLiteral("Invalid game");
        return false;
    }
    errno = 0;
    if (!hub_save_delete_backup(b(root).constData(), &g, b(backupName).constData())) {
        if (error) *error = errno ? s(std::strerror(errno)) : QStringLiteral("Could not delete backup");
        return false;
    }
    return true;
}

Core::SaveResult Core::restoreBackup(const QString &root, int engine, const QString &name,
                                     const QString &backupName, const std::atomic_bool *cancelled)
{
    SaveResult r;
    HubGame g{};
    if (!makeHub(engine, name, &g)) { r.error = QStringLiteral("Invalid game"); return r; }
    HubSaveResult hr{};
    r.ok = hub_save_restore_backup(b(root).constData(), &g, b(backupName).constData(), flag(cancelled), &hr);
    r.copied = hr.copied; r.converted = hr.converted; r.conflicts = hr.conflicts;
    r.error = s(hr.error);
    return r;
}

Core::AllCgInfo Core::allCgLookup(const QString &root, int engine, const QString &name)
{
    AllCgInfo out;
    if (engine < 0 || engine >= HUB_ENGINE_COUNT) {
        out.error = QStringLiteral("Invalid game");
        return out;
    }
    DesktopAllCgInfo raw{};
    alicehub_desktop_allcg_lookup(b(root).constData(), HubEngine(engine), b(name).constData(), &raw);
    out.available = raw.available;
    out.fileCount = raw.file_count;
    out.sizeBytes = raw.size_bytes;
    out.gameId = s(raw.game_id);
    out.source = s(raw.source);
    out.error = s(raw.error);
    return out;
}

Core::AllCgInstallResult Core::allCgInstall(const QString &root, int engine, const QString &name,
                                            const std::atomic_bool *cancelled)
{
    AllCgInstallResult out;
    if (engine < 0 || engine >= HUB_ENGINE_COUNT) {
        out.message = QStringLiteral("Invalid game");
        return out;
    }
    DesktopAllCgInstallResult raw{};
    out.ok = alicehub_desktop_allcg_install(b(root).constData(), HubEngine(engine), b(name).constData(),
                                            flag(cancelled), &raw);
    out.fileCount = raw.file_count;
    out.message = s(raw.message);
    return out;
}

QStringList Core::bootEntries(const QString &dir)
{
    QStringList out;
    HubBootEntries e{};
    if (!hub_system4_boot_entries(b(dir).constData(), &e)) return out;
    for (size_t i = 0; i < e.count; ++i) out << s(e.names[i]);
    hub_boot_entries_free(&e);
    return out;
}
QString Core::bootEntry(const QString &dir)
{
    char entry[HUB_NAME_SIZE] = {0};
    return hub_game_boot_get(b(dir).constData(), entry) ? s(entry) : QString();
}
bool Core::setBootEntry(const QString &dir, const QString &entry)
{
    return hub_game_boot_set(b(dir).constData(), b(entry).constData());
}
int Core::encoding(const QString &dir) { return int(hub_game_encoding_get(b(dir).constData())); }
bool Core::setEncoding(const QString &dir, int e)
{
    if (e < 0 || e >= HUB_ENCODING_COUNT) return false;
    return hub_game_encoding_set(b(dir).constData(), HubTextEncoding(e));
}
QString Core::encodingCli(int e)
{
    if (e < 0 || e >= HUB_ENCODING_COUNT) return {};
    return s(hub_text_encoding_cli(HubTextEncoding(e)));
}

static QVariantMap upscalerToMap(const HubUpscalingConfig &c)
{
    return {
        {"mode", int(c.mode)},
        {"strength", c.strength},
        {"deblur", c.deblur},
        {"edgeThreshold", c.edge_threshold},
        {"softness", c.softness},
        {"antiRing", c.anti_ring},
        {"vibrance", c.vibrance},
        {"gamma", c.gamma_pct},
        {"minScale", c.min_scale_pct},
        {"supportsStrength", hub_upscaler_supports_strength(c.mode)},
        {"supportsDeblur", hub_upscaler_supports_deblur(c.mode)},
        {"supportsEdgeThreshold", hub_upscaler_supports_edge_threshold(c.mode)},
        {"supportsSoftness", hub_upscaler_supports_softness(c.mode)},
        {"supportsAntiRing", hub_upscaler_supports_anti_ring(c.mode)},
    };
}

QVariantMap Core::upscalerConfig(const QString &dir)
{
    return upscalerToMap(hub_game_upscaler_config_get(b(dir).constData()));
}

QVariantMap Core::upscalerDefaults(int mode)
{
    const HubUpscaler m = (mode >= 0 && mode < HUB_UPSCALER_COUNT) ? HubUpscaler(mode) : HUB_UPSCALER_DEFAULT;
    return upscalerToMap(hub_upscaler_defaults(m));
}

bool Core::setUpscalerConfig(const QString &dir, const QVariantMap &m)
{
    const int modeInt = m.value("mode", 0).toInt();
    if (modeInt < 0 || modeInt >= HUB_UPSCALER_COUNT) return false;
    HubUpscalingConfig c = hub_upscaler_defaults(HubUpscaler(modeInt));
    if (m.contains("strength")) c.strength = m.value("strength").toInt();
    if (m.contains("deblur")) c.deblur = m.value("deblur").toInt();
    if (m.contains("edgeThreshold")) c.edge_threshold = m.value("edgeThreshold").toInt();
    if (m.contains("softness")) c.softness = m.value("softness").toInt();
    if (m.contains("antiRing")) c.anti_ring = m.value("antiRing").toBool();
    if (m.contains("vibrance")) c.vibrance = m.value("vibrance").toInt();
    if (m.contains("gamma")) c.gamma_pct = m.value("gamma").toInt();
    if (m.contains("minScale")) c.min_scale_pct = m.value("minScale").toInt();
    return hub_game_upscaler_config_set(b(dir).constData(), &c);
}

QString Core::upscalerModeName(int mode)
{
    const HubUpscaler m = (mode >= 0 && mode < HUB_UPSCALER_COUNT) ? HubUpscaler(mode) : HUB_UPSCALER_DEFAULT;
    const char *v = hub_upscaler_value(m);
    return v ? s(v) : QStringLiteral("default");
}

int Core::upscalerModeFromName(const QString &name)
{
    const QString token = name.trimmed().toLower();
    if (token.isEmpty()) return int(HUB_UPSCALER_DEFAULT);
    for (int i = 0; i < HUB_UPSCALER_COUNT; ++i) {
        const char *v = hub_upscaler_value(HubUpscaler(i));
        if (v && token == QLatin1String(v)) return i;
    }
    return int(HUB_UPSCALER_DEFAULT);
}

QString Core::suggestInstance(const QString &root, int engine, const QString &name)
{
    HubGame g{};
    char out[HUB_NAME_SIZE] = {0};
    if (!makeHub(engine, name, &g) || !hub_instance_suggest(b(root).constData(), &g, out)) return {};
    return s(out);
}

static thread_local const std::atomic_bool *g_copyCancel = nullptr;
static bool copyCancelled() { return g_copyCancel && g_copyCancel->load(); }

int Core::copyInstance(const QString &root, int engine, const QString &name, const QString &newName,
                       const std::atomic_bool *cancelled)
{
    HubGame g{};
    if (!makeHub(engine, name, &g)) return HUB_INSTANCE_INVALID_NAME;
    g_copyCancel = cancelled;
    const int r = hub_instance_copy(b(root).constData(), &g, b(newName).constData(), copyCancelled);
    g_copyCancel = nullptr;
    return r;
}

int Core::deleteInstance(const QString &root, int engine, const QString &name, bool deleteSaves)
{
    HubGame g{};
    if (!makeHub(engine, name, &g)) return HUB_INSTANCE_INVALID_NAME;
    return hub_instance_delete(b(root).constData(), &g, deleteSaves);
}

QVariantMap Core::modsStatus(const QString &dir, int engine)
{
    QVariantMap m;
    m["supported"] = false;
    if (engine < 0 || engine >= HUB_ENGINE_COUNT || dir.isEmpty() || !QFileInfo(dir).isDir())
        return m;
    const QByteArray dirUtf8 = b(dir);
    const ModsGame *mg = mods_game(dirUtf8.constData(), HubEngine(engine));
    const ModsKind primary = (mg && mg->kind == MODS_TRANSLATION) ? MODS_TRANSLATION : MODS_ARCHIVE;
    const bool hasOnlineMods = mods_game_has_catalog(mg, primary);
    const bool hasUnc = mods_game_has_uncensored(mg);
    m["supported"] = true;
    m["id"] = mg ? s(mg->id) : QString();
    m["kind"] = int(primary);
    m["hasOnlineMods"] = hasOnlineMods;
    m["hasUncensored"] = hasUnc;
    m["hasOnline"] = hasOnlineMods || hasUnc;
    m["archive"] = false;
    m["archiveVersion"] = QString();
    m["translation"] = false;
    m["translationVersion"] = QString();
    m["uncensored"] = false;
    m["uncensoredVersion"] = QString();

    ModsInstalled prim{};
    const bool primOk = mods_installed(dirUtf8.constData(), primary, &prim);
    m["stateOk"] = primOk;
    const QString primKey = primary == MODS_TRANSLATION
        ? QStringLiteral("translation") : QStringLiteral("archive");
    m[primKey] = primOk && prim.installed;
    m[primKey + QStringLiteral("Version")] = primOk && prim.installed ? s(prim.version) : QString();

    if (hasUnc) {
        ModsInstalled unc{};
        const bool uncOk = mods_installed(dirUtf8.constData(), MODS_UNCENSORED, &unc);
        m["uncensored"] = uncOk && unc.installed;
        m["uncensoredVersion"] = uncOk && unc.installed ? s(unc.version) : QString();
    }
    return m;
}

static QVariantMap uidStateToMap(const ModsRance10Uid &st)
{
    return QVariantMap{
        {"uid", st.has_uid ? s(st.uid) : QString()},
        {"boundUid", st.has_bound ? s(st.bound_uid) : QString()},
        {"hasUid", st.has_uid},
        {"hasBound", st.has_bound},
        {"hasUidFile", st.has_uid_file},
        {"hasBoundFile", st.has_bound_file},
        {"isBoundLocally", st.is_bound_locally},
        {"isLaunchConfigConflict", st.is_launch_config_conflict},
        {"isMalformed", st.is_malformed},
    };
}

static QVariantMap uidResultToMap(ModsUidResult r, const ModsRance10Uid &st)
{
    QString code = QStringLiteral("ok");
    if (r == MODS_UID_INVALID) code = QStringLiteral("invalid");
    else if (r == MODS_UID_CONFLICT) code = QStringLiteral("conflict");
    else if (r != MODS_UID_OK) code = QStringLiteral("io_error");
    return QVariantMap{
        {"ok", r == MODS_UID_OK},
        {"code", code},
        {"uid", st.has_uid ? s(st.uid) : QString()},
        {"state", uidStateToMap(st)},
    };
}

QVariantMap Core::rance10UidState(const QString &dir)
{
    ModsRance10Uid st{};
    if (!dir.isEmpty() && QFileInfo(dir).isDir())
        mods_rance10_uid_read(b(dir).constData(), &st);
    return uidStateToMap(st);
}

QVariantMap Core::rance10UidWrite(const QString &dir, const QString &rawInput)
{
    ModsRance10Uid st{};
    const ModsUidResult r = mods_rance10_uid_write(b(dir).constData(), b(rawInput).constData(), &st);
    return uidResultToMap(r, st);
}

QVariantMap Core::rance10UidGenerate(const QString &dir)
{
    ModsRance10Uid st{};
    const ModsUidResult r = mods_rance10_uid_generate_and_write(b(dir).constData(), &st);
    return uidResultToMap(r, st);
}

QVariantMap Core::rance10UidClearBound(const QString &dir)
{
    ModsRance10Uid st{};
    const ModsUidResult r = mods_rance10_uid_clear_bound(b(dir).constData(), &st);
    return uidResultToMap(r, st);
}

QVariantMap Core::rance10UidClear(const QString &dir)
{
    ModsRance10Uid st{};
    const ModsUidResult r = mods_rance10_uid_clear(b(dir).constData(), &st);
    return uidResultToMap(r, st);
}

QList<Core::CatalogItem> Core::onlineCatalog()
{
    QList<CatalogItem> out;
    const size_t n = alicehub_desktop_online_count();
    for (size_t i = 0; i < n; ++i) {
        const DesktopOnlineGame *g = alicehub_desktop_online_at(i);
        if (g) out << CatalogItem{s(g->id), s(g->title)};
    }
    return out;
}

static QString officialStoreHost(const QString &urlStr)
{
    QString host = QUrl(urlStr).host();
    if (host.startsWith(QLatin1String("www."), Qt::CaseInsensitive))
        host.remove(0, 4);
    return host;
}

QString Core::formatOfficialStoreLabel(const QString &store, const QString &lang, const QString &uiLang)
{
    const bool isZh = uiLang.startsWith(QLatin1String("zh"), Qt::CaseInsensitive);
    const bool isJa = uiLang.startsWith(QLatin1String("ja"), Qt::CaseInsensitive);
    QString langTag;
    if (lang == QLatin1String("zh-Hans"))
        langTag = isZh ? QStringLiteral("官方简体中文") : (isJa ? QStringLiteral("公式簡体字中国語") : QStringLiteral("Simplified Chinese"));
    else if (lang == QLatin1String("zh-Hant"))
        langTag = isZh ? QStringLiteral("官方繁体中文") : (isJa ? QStringLiteral("公式繁体字中国語") : QStringLiteral("Traditional Chinese"));
    else if (lang == QLatin1String("en"))
        langTag = isZh ? QStringLiteral("英文版") : (isJa ? QStringLiteral("英語版") : QStringLiteral("English"));
    else
        langTag = isZh ? QStringLiteral("日文原版") : (isJa ? QStringLiteral("日本語版") : QStringLiteral("Japanese"));

    if (store == QLatin1String("dlsite")) return QStringLiteral("DLsite · ") + langTag;
    if (store == QLatin1String("steam")) return QStringLiteral("Steam · ") + langTag;
    if (store == QLatin1String("fanza"))
        return isZh ? QStringLiteral("FANZA / DMM · 数字版") : (isJa ? QStringLiteral("FANZA / DMM・DL版") : QStringLiteral("FANZA / DMM · Digital"));
    if (store == QLatin1String("mangagamer")) return QStringLiteral("MangaGamer · ") + langTag;
    if (store == QLatin1String("gog")) return QStringLiteral("GOG · ") + langTag;
    if (store == QLatin1String("johren")) return QStringLiteral("Johren · ") + langTag;
    if (store == QLatin1String("jast")) return QStringLiteral("JAST USA · ") + langTag;
    if (store == QLatin1String("kagura")) return QStringLiteral("Kagura Games · ") + langTag;
    if (store == QLatin1String("dmm_pkg"))
        return isZh ? QStringLiteral("DMM / FANZA · 合集/实体版") : (isJa ? QStringLiteral("DMM / FANZA・パッケージ") : QStringLiteral("DMM / FANZA · Package"));
    if (store == QLatin1String("dlsite_maker"))
        return isZh ? QStringLiteral("DLsite · AliceSoft 官方社团页") : (isJa ? QStringLiteral("DLsite・アリスソフト公式ページ") : QStringLiteral("DLsite · AliceSoft Catalog"));
    if (store == QLatin1String("alicesoft"))
        return isZh ? QStringLiteral("AliceSoft 官网") : (isJa ? QStringLiteral("アリスソフト公式サイト") : QStringLiteral("AliceSoft Official Site"));
    return store;
}

QList<Core::OfficialStoreLink> Core::officialStoreLinks(const QString &gameId,
                                                        const QString &installDir,
                                                        int engine,
                                                        const QString &uiLang,
                                                        QString *resolvedSlug)
{
    const QByteArray gidUtf8 = b(gameId);
    const QByteArray dirUtf8 = b(installDir);
    char slugBuf[64] = {0};
    const size_t total = alicehub_desktop_official_stores_lookup(
        gameId.isEmpty() ? nullptr : gidUtf8.constData(),
        installDir.isEmpty() ? nullptr : dirUtf8.constData(),
        engine,
        nullptr,
        0,
        slugBuf,
        sizeof(slugBuf));
    if (resolvedSlug)
        *resolvedSlug = s(slugBuf);
    QList<OfficialStoreLink> out;
    if (total == 0)
        return out;
    std::vector<DesktopOfficialStoreLink> raw(total);
    const size_t got = alicehub_desktop_official_stores_lookup(
        gameId.isEmpty() ? nullptr : gidUtf8.constData(),
        installDir.isEmpty() ? nullptr : dirUtf8.constData(),
        engine,
        raw.data(),
        raw.size(),
        nullptr,
        0);
    const size_t count = std::min(got, raw.size());
    out.reserve(qsizetype(count));
    for (size_t i = 0; i < count; ++i) {
        const QString store = s(raw[i].store);
        const QString lang = s(raw[i].lang);
        const QString url = s(raw[i].url);
        out << OfficialStoreLink{
            store,
            lang,
            formatOfficialStoreLabel(store, lang, uiLang),
            officialStoreHost(url),
            url,
        };
    }
    return out;
}
void Core::setOnlineConsent(bool enabled) { alicehub_desktop_set_online_consent(enabled); }
bool Core::onlineAccessEnabled() { return hub_online_access_enabled(); }

namespace {
struct OnlineCtx { const Core::StopFn *stop; const Core::StepFn *step; };
bool onlineStopping(void *c) { auto *x = static_cast<OnlineCtx *>(c); return x->stop && *x->stop && (*x->stop)(); }
void onlineReport(void *c, uint64_t present, uint64_t received)
{
    auto *x = static_cast<OnlineCtx *>(c);
    if (x->step && *x->step) (*x->step)(QStringLiteral("download"), received, present);
}
void onlineStage(void *c, const char *step, uint64_t done, uint64_t total)
{
    auto *x = static_cast<OnlineCtx *>(c);
    if (x->step && *x->step) (*x->step)(s(step), done, total);
}
Core::OnlinePlanInfo planInfo(const OnlinePlan &p)
{
    Core::OnlinePlanInfo i;
    i.downloadBytes = p.download_bytes; i.stageBytes = p.stage_bytes; i.availableBytes = p.available_bytes;
    i.installed = p.installed; i.conflict = p.conflict;
    i.game = fromHub(Core::root(), p.game);
    return i;
}
}

static bool consentMissing(Core::OnlinePlanInfo *i)
{
    // The hub only gates online work in its UI; the desktop client enforces consent here so no
    // code path can reach the network before the user has accepted the download terms.
    if (hub_online_access_enabled()) return false;
    i->error = QStringLiteral("Online features are disabled");
    return true;
}

Core::OnlinePlanInfo Core::onlineInspect(const QString &id, const StopFn &stop)
{
    { OnlinePlanInfo i; if (consentMissing(&i)) return i; }
    OnlineCtx ctx{&stop, nullptr};
    OnlineTransfer t{};
    t.stopping = onlineStopping; t.context = &ctx;
    OnlinePlan plan{};
    const bool ok = online_inspect(b(id).constData(), &plan, &t);
    OnlinePlanInfo i = planInfo(plan);
    i.ok = ok;
    if (!ok) i.error = t.error[0] ? s(t.error) : QStringLiteral("Inspect failed");
    return i;
}

Core::OnlinePlanInfo Core::onlineInstall(const QString &id, const StopFn &stop, const StepFn &step)
{
    { OnlinePlanInfo i; if (consentMissing(&i)) return i; }
    OnlineCtx ctx{&stop, &step};
    OnlineTransfer t{};
    t.stopping = onlineStopping; t.report = onlineReport; t.context = &ctx;
    OnlinePlan plan{};
    if (!online_inspect(b(id).constData(), &plan, &t)) {
        OnlinePlanInfo i; i.error = t.error[0] ? s(t.error) : QStringLiteral("Inspect failed"); return i;
    }
    alicehub_desktop_set_online_busy(true);
    const bool ok = online_install(b(id).constData(), &plan, &t, onlineStage);
    alicehub_desktop_set_online_busy(false);
    OnlinePlanInfo i = planInfo(plan);
    i.ok = ok;
    if (!ok) i.error = t.error[0] ? s(t.error) : QStringLiteral("Install failed");
    return i;
}

// ---- Cloud Save Sync (WebDAV / SMB / SFTP / FTP / NFS) ----
static HubWebDavConfig toCfg(const QVariantMap &m, const QString &password, const QString &sshPrivateKey = QString())
{
    HubWebDavConfig c{};
    hub_webdav_config_defaults(&c);
    const QString protoStr = m.value("protocol").toString().trimmed();
    if (!protoStr.isEmpty())
        c.protocol = hub_sync_protocol_from_id(b(protoStr).constData());
    else if (!m.value("serverUrl").toString().isEmpty())
        c.protocol = hub_sync_protocol_from_url(b(m.value("serverUrl").toString()).constData());
    c.enabled = m.value("enabled").toBool();
    c.auto_sync = m.value("autoSync").toBool();
    c.sync_all_games = m.value("syncAllGames", true).toBool();
    c.tls_insecure = m.value("tlsInsecure").toBool();
    copyz(c.server_url, m.value("serverUrl").toString());
    copyz(c.username, m.value("username").toString());
    copyz(c.password, password);
    copyz(c.smb_domain, m.value("smbDomain").toString());
    copyz(c.ssh_private_key, sshPrivateKey);
    const QString rp = m.value("remotePath").toString();
    if (!rp.isEmpty()) copyz(c.remote_path, rp);
    c.last_sync_time = m.value("lastSyncTime").toLongLong();
    const QStringList sel = m.value("selectedGames").toStringList();
    for (const QString &k : sel) {
        if (c.selected_count >= HUB_WEBDAV_MAX_SELECTED) break;
        copyz(c.selected_games[c.selected_count++], k);
    }
    return c;
}

static void wipeCfgSecrets(HubWebDavConfig &c)
{
    std::memset(c.password, 0, sizeof(c.password));
    std::memset(c.ssh_private_key, 0, sizeof(c.ssh_private_key));
}

QVariantMap Core::webdavLoad(const QString &root)
{
    HubWebDavConfig c{};
    hub_webdav_config_defaults(&c);
    hub_webdav_config_load(b(root).constData(), &c);
    QVariantMap m;
    m["protocol"] = s(hub_sync_protocol_id(c.protocol));
    m["enabled"] = c.enabled; m["autoSync"] = c.auto_sync; m["syncAllGames"] = c.sync_all_games;
    m["tlsInsecure"] = c.tls_insecure;
    m["serverUrl"] = s(c.server_url); m["username"] = s(c.username); m["remotePath"] = s(c.remote_path);
    m["smbDomain"] = s(c.smb_domain);
    m["lastSyncTime"] = qint64(c.last_sync_time);
    m["legacyPassword"] = s(c.password);   // migrated into the keyring by the caller, then wiped
    QStringList sel;
    for (size_t i = 0; i < c.selected_count; ++i) sel << s(c.selected_games[i]);
    m["selectedGames"] = sel;
    wipeCfgSecrets(c);
    return m;
}

bool Core::webdavSave(const QString &root, const QVariantMap &m)
{
    HubWebDavConfig c = toCfg(m, QString(), QString());
    return hub_webdav_config_save(b(root).constData(), &c);
}

QString Core::webdavNormalizeUrl(const QString &url)
{
    char out[HUB_WEBDAV_URL_SIZE] = {0};
    return hub_webdav_normalize_url(b(url).constData(), out) ? s(out) : QString();
}

QString Core::syncNormalizeUrl(const QString &protocol, const QString &url)
{
    char out[HUB_WEBDAV_URL_SIZE] = {0};
    const HubSyncProtocol proto = hub_sync_protocol_from_id(b(protocol).constData());
    return hub_sync_normalize_url(proto, b(url).constData(), out) ? s(out) : QString();
}

QStringList Core::supportedSyncProtocols()
{
    QStringList out;
    const HubSyncProtocol all[] = {HUB_SYNC_SMB, HUB_SYNC_SFTP, HUB_SYNC_WEBDAV, HUB_SYNC_FTP, HUB_SYNC_NFS};
    for (HubSyncProtocol p : all) {
        if (hub_sync_protocol_supported(p))
            out << s(hub_sync_protocol_id(p));
    }
    return out;
}

bool Core::webdavTest(const QVariantMap &m, const QString &password, QString *error, const QString &sshPrivateKey)
{
    HubWebDavConfig c = toCfg(m, password, sshPrivateKey);
    std::atomic_bool stop{false};
    char err[160] = {0};
    const bool ok = hub_webdav_test_connection(&c, flag(&stop), err);
    wipeCfgSecrets(c);
    if (!ok && error) *error = s(err);
    return ok;
}

Core::WebDavResult Core::webdavSyncAll(const QString &root, const QVariantMap &m, const QString &password,
                                       bool uploadOnly, const std::atomic_bool *stop, const QString &sshPrivateKey)
{
    WebDavResult r;
    HubWebDavConfig c = toCfg(m, password, sshPrivateKey);
    HubLibrary lib{};
    hub_library_scan(&lib, b(root).constData());
    HubWebDavSummary sum{};
    r.ok = hub_webdav_sync_all(b(root).constData(), &lib, &c, uploadOnly ? HUB_WEBDAV_UPLOAD_ONLY : HUB_WEBDAV_TWO_WAY,
                               flag(stop), &sum);
    hub_library_free(&lib);
    wipeCfgSecrets(c);
    r.pulled = sum.pulled; r.pushed = sum.pushed; r.conflicts = sum.conflicts; r.skipped = sum.skipped;
    r.error = s(sum.error);
    return r;
}

// ---- update ----
static Core::Release fromRelease(bool ok, const HubUpdateRelease &u)
{
    Core::Release r;
    r.ok = ok;
    if (!ok) return r;
    r.tag = s(u.tag); r.url = s(u.primary_url); r.fallbackUrl = s(u.fallback_url);
    r.sha256 = s(u.sha256); r.size = u.size; r.published = u.published_epoch;
    return r;
}
Core::Release Core::parseGithubRelease(const QByteArray &json, const QString &suffix)
{
    HubUpdateRelease u{};
    const QByteArray z = json + '\0';
    return fromRelease(hub_update_parse_github_release(z.constData(), b(suffix).constData(), &u), u);
}
QString Core::linuxAssetSuffix() { return QStringLiteral("linux-x86_64.flatpak"); }
Core::Release Core::parseSteamDeckRelease(const QByteArray &json)
{
    HubUpdateRelease u{};
    const QByteArray z = json + '\0';
    return fromRelease(hub_update_parse_steamdeck_release(z.constData(), &u), u);
}
Core::Release Core::parseLinuxMirror(const QByteArray &json)
{
    HubUpdateRelease u{};
    const QByteArray z = json + '\0';
    return fromRelease(hub_update_parse_linux_mirror(z.constData(), &u), u);
}
bool Core::mirrorIsNewer(const Release &r, const QString &commit, qint64 buildEpoch)
{
    HubUpdateRelease u{};
    copyz(u.tag, r.tag); copyz(u.primary_url, r.url); copyz(u.fallback_url, r.fallbackUrl);
    copyz(u.sha256, r.sha256); u.size = r.size; u.published_epoch = r.published;
    return hub_update_mirror_is_newer(&u, b(commit).constData(), buildEpoch);
}
bool Core::validCommit(const QString &c) { return hub_update_valid_commit(b(c).constData()); }
QString Core::compareUrl(const QString &commit, const QString &tag)
{
    char url[HUB_UPDATE_COMPARE_URL_SIZE] = {0};
    return hub_update_compare_url(b(commit).constData(), b(tag).constData(), url) ? s(url) : QString();
}
bool Core::isBehind(const QByteArray &json) { const QByteArray z = json + '\0'; return hub_update_is_behind(z.constData()); }
QString Core::updateApi() { return QStringLiteral(HUB_UPDATE_API); }

// ---- per-game WebDAV ----
QString Core::webdavGameKey(const QString &root, int engine, const QString &name)
{
    HubGame g{};
    if (!makeHub(engine, name, &g)) return {};
    char save[HUB_PATH_SIZE] = {0}, key[HUB_WEBDAV_KEY_SIZE] = {0};
    if (!hub_game_save_path(b(root).constData(), &g, save)) return {};
    return hub_webdav_derive_game_key(save, g.name, key) ? s(key) : QString();
}

Core::WebDavResult Core::webdavSyncGame(const QString &root, const QVariantMap &m, const QString &password, int engine,
                                        const QString &name, bool uploadOnly, bool *skipped, const std::atomic_bool *stop,
                                        const QString &sshPrivateKey)
{
    WebDavResult r;
    if (skipped) *skipped = true;
    HubWebDavConfig c = toCfg(m, password, sshPrivateKey);
    HubGame g{};
    char save[HUB_PATH_SIZE] = {0}, key[HUB_WEBDAV_KEY_SIZE] = {0};
    if (!hub_webdav_config_is_auto_active(&c) || !makeHub(engine, name, &g) ||
        !hub_game_save_path(b(root).constData(), &g, save) || !hub_webdav_derive_game_key(save, g.name, key) ||
        !hub_webdav_should_sync_game(&c, key)) {
        wipeCfgSecrets(c);
        r.ok = true;
        return r;
    }
    if (skipped) *skipped = false;
    QDir().mkpath(s(save));
    HubWebDavSummary sum{};
    r.ok = hub_webdav_sync_dir(b(root).constData(), &c, key, save, &g,
                               uploadOnly ? HUB_WEBDAV_UPLOAD_ONLY : HUB_WEBDAV_TWO_WAY, flag(stop), &sum);
    wipeCfgSecrets(c);
    r.pulled = sum.pulled; r.pushed = sum.pushed; r.conflicts = sum.conflicts; r.skipped = sum.skipped;
    r.error = s(sum.error);
    return r;
}

QList<Core::WebDavConflict> Core::webdavListConflicts(const QString &root, const QVariantMap &m,
                                                      int engine, const QString &name)
{
    QList<WebDavConflict> out;
    HubGame g{};
    char save[HUB_PATH_SIZE] = {0}, key[HUB_WEBDAV_KEY_SIZE] = {0};
    if (!makeHub(engine, name, &g) ||
        !hub_game_save_path(b(root).constData(), &g, save) ||
        !hub_webdav_derive_game_key(save, g.name, key))
        return out;
    HubWebDavConfig c = toCfg(m, QString());
    HubWebDavConflictList list{};
    if (hub_webdav_list_conflicts(b(root).constData(), &c, key, save, &list)) {
        for (size_t i = 0; i < list.count; ++i) {
            const HubWebDavConflict &item = list.items[i];
            out << WebDavConflict{
                s(item.rel_path), s(item.conflict_copy),
                s(item.local_hash), s(item.remote_hash),
                qint64(item.local_size), qint64(item.cloud_size)
            };
        }
        hub_webdav_conflict_list_free(&list);
    }
    return out;
}

bool Core::webdavResolveConflict(const QString &root, const QVariantMap &m, const QString &password,
                                 int engine, const QString &name, const QString &relPath,
                                 bool keepCloud, QString *error, const std::atomic_bool *stop,
                                 const QString &sshPrivateKey)
{
    HubGame g{};
    char save[HUB_PATH_SIZE] = {0}, key[HUB_WEBDAV_KEY_SIZE] = {0};
    if (!makeHub(engine, name, &g) ||
        !hub_game_save_path(b(root).constData(), &g, save) ||
        !hub_webdav_derive_game_key(save, g.name, key)) {
        if (error) *error = QStringLiteral("Invalid game");
        return false;
    }
    HubWebDavConfig c = toCfg(m, password, sshPrivateKey);
    char err[160] = {0};
    const bool ok = hub_webdav_resolve_conflict(
        b(root).constData(), &c, key, save, &g, b(relPath).constData(),
        keepCloud ? HUB_WEBDAV_KEEP_CLOUD : HUB_WEBDAV_KEEP_LOCAL, flag(stop), err);
    wipeCfgSecrets(c);
    if (!ok && error) *error = err[0] ? s(err) : QStringLiteral("Could not resolve conflict");
    return ok;
}

// ---- mods ----
namespace {
struct ModsCtx { const Core::StepFn *step; const Core::StopFn *stop; OnlineTransfer transfer; uint64_t size = 0; };
bool modsStopping(void *c) { auto *x = static_cast<ModsCtx *>(c); return x->stop && *x->stop && (*x->stop)(); }
bool modsProgress(void *c, const char *detail, uint64_t done, uint64_t total)
{
    auto *x = static_cast<ModsCtx *>(c);
    if (modsStopping(c)) return false;
    if (x->step && *x->step) (*x->step)(s(detail), done, total);
    return true;
}
void modsReport(void *c, uint64_t present, uint64_t)
{
    auto *x = static_cast<ModsCtx *>(c);
    if (x->step && *x->step) (*x->step)(QStringLiteral("Downloading overlay"), present, x->size);
}
bool modsFetch(void *c, const ModsRelease *release, const char *path)
{
    auto *x = static_cast<ModsCtx *>(c);
    x->size = release->size;
    OnlineEntry entry{};
    entry.path = const_cast<char *>(release->name);
    entry.key = const_cast<char *>(release->key);
    entry.size = release->size;
    std::memcpy(entry.sha256, release->sha256, sizeof(entry.sha256));
    modsProgress(c, "Downloading overlay", 0, entry.size);
    return online_fetch_verified_to(release->id, &entry, path, &x->transfer);
}
ModsRelease toRelease(const Core::ModRelease &r)
{
    ModsRelease m{};
    m.kind = ModsKind(r.kind);
    copyz(m.id, r.id); copyz(m.version, r.version); copyz(m.group, r.group); copyz(m.name, r.name);
    copyz(m.key, r.key); copyz(m.sha256, r.sha256);
    m.size = r.size; m.patch = r.patch; m.file_id = r.fileId; m.base_id = r.baseId;
    return m;
}
}

QList<Core::ModRelease> Core::modsBrowse(const QString &gameDir, int engine, int kind, QString *error, const StopFn &stop)
{
    QList<ModRelease> out;
    if (!hub_online_access_enabled()) { if (error) *error = QStringLiteral("Online features are disabled"); return out; }
    if (engine < 0 || engine >= HUB_ENGINE_COUNT) return out;
    const ModsGame *mg = mods_game(b(gameDir).constData(), HubEngine(engine));
    if (!mg) { if (error) *error = QStringLiteral("No overlays are available for this game."); return out; }
    if (kind < 0) kind = int(mg->kind);
    if (kind < int(MODS_ARCHIVE) || kind > int(MODS_UNCENSORED) || !mods_game_has_catalog(mg, ModsKind(kind))) {
        if (error) *error = QStringLiteral("No online catalog is available for this patch type.");
        return out;
    }
    ModsCtx ctx{nullptr, &stop, {}};
    ctx.transfer.stopping = modsStopping; ctx.transfer.context = &ctx;
    char *json = nullptr;
    ModsCatalog cat{};
    const ModsGame want{mg->id, ModsKind(kind), {}};
    const bool ok = online_fetch_json(mg->id, mods_catalog_path(ModsKind(kind)), MODS_MAX_MANIFEST, &json, &ctx.transfer) &&
                    mods_catalog_parse(&cat, &want, json);
    free(json);
    if (!ok) {
        if (error) *error = ctx.transfer.error[0] ? s(ctx.transfer.error) : QStringLiteral("No valid overlay releases were found.");
        free(cat.rows);
        return out;
    }
    for (size_t i = 0; i < cat.count; ++i) {
        const ModsRelease &r = cat.rows[i];
        out << ModRelease{int(r.kind), s(r.id), s(r.version), s(r.group), s(r.name), s(r.key), s(r.sha256),
                          r.size, r.patch, r.file_id, r.base_id};
    }
    free(cat.rows);
    return out;
}

bool Core::modsApply(const QString &root, int engine, const QString &name, int kind, const ModRelease *release,
                     const ModRelease *base, const QString &localArchive, const StepFn &step, const StopFn &stop, QString *error)
{
    if (release && !hub_online_access_enabled()) { if (error) *error = QStringLiteral("Online features are disabled"); return false; }
    HubGame g{};
    if (!makeHub(engine, name, &g)) { if (error) *error = QStringLiteral("Unknown game"); return false; }
    ModsCtx ctx{&step, &stop, {}};
    ctx.transfer.stopping = modsStopping; ctx.transfer.report = modsReport; ctx.transfer.context = &ctx;
    const ModsCallbacks cb{&ctx, modsProgress, modsFetch};
    ModsRelease rel{}, bas{};
    if (release) rel = toRelease(*release);
    if (base) bas = toRelease(*base);
    char err[160] = {0};
    const QByteArray local = b(localArchive);
    const bool ok = mods_apply(b(root).constData(), &g, ModsKind(kind), release ? &rel : nullptr,
                               base && base->fileId ? &bas : nullptr, localArchive.isEmpty() ? nullptr : local.constData(), &cb, err);
    if (!ok && error) *error = ctx.transfer.error[0] ? s(err) + QStringLiteral(" (") + s(ctx.transfer.error) + ')' : s(err);
    return ok;
}

// ---- controller profile ----
QStringList Core::controllerButtonNames()
{
    QStringList l;
    for (int i = 0; i < CP_BUTTONS && controller_button_names[i]; ++i) l << s(controller_button_names[i]);
    return l;
}

Core::InputProfile Core::loadInputProfile(const QString &root, int engine, const QString &name)
{
    InputProfile out;
    ControllerProfile p{};
    HubGame g{};
    const bool game = engine >= 0 && makeHub(engine, name, &g);
    out.scope = int(controller_profile_load(b(root).constData(), game ? &g : nullptr, &p));
    out.touchEnabled = p.touch_enabled;
    out.abxyXboxLayout = p.abxy_xbox_layout;
    out.deadzone = int(p.deadzone_pct);
    out.sensitivity = int(p.sensitivity_pct);
    for (int i = 0; i < CP_BUTTONS; ++i) out.binding << int(p.binding[i]);
    for (int i = 0; i < CP_TOUCH_BUTTONS; ++i) out.touch << QList<int>{p.touch[i].button, p.touch[i].column, p.touch[i].row};
    return out;
}

bool Core::saveInputProfile(const QString &root, int engine, const QString &name, const InputProfile &in)
{
    ControllerProfile p{};
    controller_profile_defaults(&p);
    p.touch_enabled = in.touchEnabled;
    p.abxy_xbox_layout = in.abxyXboxLayout;
    if (in.deadzone < 0 || in.deadzone > CP_DEADZONE_MAX) return false;
    if (in.sensitivity < CP_SENSITIVITY_MIN || in.sensitivity > CP_SENSITIVITY_MAX) return false;
    p.deadzone_pct = uint8_t(in.deadzone);
    p.sensitivity_pct = uint16_t(in.sensitivity);
    for (int i = 0; i < CP_BUTTONS && i < in.binding.size(); ++i) {
        if (in.binding[i] < 0 || in.binding[i] >= CP_BUTTONS) return false;
        p.binding[i] = uint8_t(in.binding[i]);
    }
    for (int i = 0; i < CP_TOUCH_BUTTONS && i < in.touch.size(); ++i) {
        const QList<int> &t = in.touch[i];
        if (t.size() != 3 || t[0] < 0 || t[0] >= CP_BUTTONS || t[1] < 0 || t[1] >= CP_COLUMNS || t[2] < 0 || t[2] >= CP_ROWS) return false;
        p.touch[i] = ControllerTouchButton{uint8_t(t[0]), uint8_t(t[1]), uint8_t(t[2])};
    }
    HubGame g{};
    const bool game = engine >= 0 && makeHub(engine, name, &g);
    return controller_profile_save(b(root).constData(), game ? &g : nullptr, &p);
}

bool Core::resetInputProfile(const QString &root, int engine, const QString &name)
{
    HubGame g{};
    const bool game = engine >= 0 && makeHub(engine, name, &g);
    return controller_profile_reset(b(root).constData(), game ? &g : nullptr);
}

// ---- offline save editing ----
static QByteArray takeJson(char *json) { QByteArray r = json ? QByteArray(json) : QByteArray(); free(json); return r; }
QByteArray Core::readLocalSaveSummary(const QString &p) { return takeJson(modifier_api_read_local_save_summary(b(p).constData())); }
bool Core::writeLocalSave(const QString &p, const QByteArray &j) { return modifier_api_write_local_save_mod(b(p).constData(), j.constData()); }
QByteArray Core::readGlobalSaveSummary(const QString &g, const QString &c)
{
    return takeJson(modifier_api_read_global_save_summary(b(g).constData(), c.isEmpty() ? "" : b(c).constData()));
}
bool Core::writeGlobalSave(const QString &g, const QString &c, const QByteArray &j)
{
    return modifier_api_write_global_save_mod(b(g).constData(), c.isEmpty() ? "" : b(c).constData(), j.constData());
}
QByteArray Core::readRsmComments(const QString &p, const QString &e) { return takeJson(modifier_api_read_rsm_comments(b(p).constData(), b(e).constData())); }
bool Core::writeRsmComments(const QString &p, const QString &e, const QByteArray &j) { return modifier_api_write_rsm_comments(b(p).constData(), b(e).constData(), j.constData()); }

bool Core::onlineClearCache(const QString &id) { return online_clear_cache(b(id).constData()); }

bool Core::looksLikeHtml(const QByteArray &h)
{
    const QByteArray t = h.trimmed().left(15).toLower();
    return t.startsWith('<') || t.startsWith("<!doctype");
}
bool Core::validElfHeader(const QByteArray &h) { return hub_update_valid_elf_header(reinterpret_cast<const uint8_t *>(h.constData()), size_t(h.size())); }
