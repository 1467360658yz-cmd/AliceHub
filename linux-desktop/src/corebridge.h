#pragma once
// Thin C++ facade over the shared AliceHub C core (cmake/switch/hub). Everything here calls the
// same functions the Switch / Steam Deck hub uses, so the on-disk layout, save formats, online
// installer, WebDAV protocol and update rules stay identical across clients.
#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <QVariantMap>
#include <atomic>
#include <functional>

struct CoreGame {
    int engine = 2;          // HubEngine: 0 system3, 1 xsystem35, 2 xsystem4
    QString name;            // folder name under <root>/<engine>/games
    QString gameId;          // hub_game_init game_id
    QString instanceId;      // hub_game_init instance_id (shared by copies of one title)
    QString path;            // hub_game_path
    QString savePath;        // hub_game_save_path
    bool linked = false;     // folder is a symlink ("link folder" import)
};

namespace Core {
QString root();                                   // hub_root()
QString engineId(int engine);                     // hub_engines[e].id
CoreGame describe(const QString &root, int engine, const QString &name);
QList<CoreGame> scanLibrary(const QString &root); // hub_library_scan (+ sort by name)

// ---- import (hub_local_import: folders, zip/7z/rar, iso/mdf, PC-98 images) ----
using Progress = std::function<bool(const QString &label, quint64 done, quint64 total)>;
bool importSource(const QString &root, const QString &source, const Progress &progress,
                  CoreGame *out, QString *error);

// ---- saves (hub_save_run) ----
enum SaveOp { SavePrepare, SaveImport, SaveExport, SaveExportPc, SaveBackup, SaveRestore, SaveSync };
struct SaveResult { bool ok = false; unsigned copied = 0, converted = 0, conflicts = 0; QString error; };
SaveResult runSave(const QString &root, int engine, const QString &name, SaveOp op,
                   const std::atomic_bool *cancelled = nullptr);
QString saveManagerDir(const QString &root, int engine, const QString &name);
QStringList listBackups(const QString &root, int engine, const QString &name);
bool deleteBackup(const QString &root, int engine, const QString &name, const QString &backupName,
                  QString *error = nullptr);
SaveResult restoreBackup(const QString &root, int engine, const QString &name, const QString &backupName,
                         const std::atomic_bool *cancelled = nullptr);

// ---- online All-CG saves (allcg_saves.c via desktop_shim.c) ----
struct AllCgInfo {
    bool available = false;
    int fileCount = 0;
    quint64 sizeBytes = 0;
    QString gameId;
    QString source;
    QString error;
};
struct AllCgInstallResult {
    bool ok = false;
    int fileCount = 0;
    QString message;
};
AllCgInfo allCgLookup(const QString &root, int engine, const QString &name);
AllCgInstallResult allCgInstall(const QString &root, int engine, const QString &name,
                                const std::atomic_bool *cancelled = nullptr);

// ---- per-game settings ----
QStringList bootEntries(const QString &gameDir);  // System 4 multi-entry games
QString bootEntry(const QString &gameDir);
bool setBootEntry(const QString &gameDir, const QString &entry);
int encoding(const QString &gameDir);              // HubTextEncoding
bool setEncoding(const QString &gameDir, int encoding);
QString encodingCli(int encoding);                 // hub_text_encoding_cli (null -> empty)
QVariantMap upscalerConfig(const QString &gameDir);
QVariantMap upscalerDefaults(int mode);
bool setUpscalerConfig(const QString &gameDir, const QVariantMap &cfg);
QString upscalerModeName(int mode);
int upscalerModeFromName(const QString &name);

// ---- instances ----
QString suggestInstance(const QString &root, int engine, const QString &name);
int copyInstance(const QString &root, int engine, const QString &name, const QString &newName,
                 const std::atomic_bool *cancelled = nullptr); // HubInstanceResult
int deleteInstance(const QString &root, int engine, const QString &name, bool deleteSaves);

// ---- mods (read-only status) ----
QVariantMap modsStatus(const QString &gameDir, int engine);
QVariantMap rance10UidState(const QString &gameDir);
QVariantMap rance10UidWrite(const QString &gameDir, const QString &rawInput);
QVariantMap rance10UidGenerate(const QString &gameDir);
QVariantMap rance10UidClearBound(const QString &gameDir);
QVariantMap rance10UidClear(const QString &gameDir);

// ---- online catalog / installer ----
struct CatalogItem { QString id, title; };
QList<CatalogItem> onlineCatalog();

// ---- official purchase / store links (cmake/switch/hub/official_stores.inc via desktop_shim.c) ----
struct OfficialStoreLink {
    QString store;
    QString lang;
    QString label;
    QString host;
    QString url;
};
QString formatOfficialStoreLabel(const QString &store, const QString &lang, const QString &uiLang);
QList<OfficialStoreLink> officialStoreLinks(const QString &gameId,
                                            const QString &installDir = QString(),
                                            int engine = -1,
                                            const QString &uiLang = QStringLiteral("en"),
                                            QString *resolvedSlug = nullptr);
void setOnlineConsent(bool enabled);
bool onlineAccessEnabled();
struct OnlinePlanInfo { bool ok = false; QString error; quint64 downloadBytes = 0, stageBytes = 0, availableBytes = 0;
                        bool installed = false, conflict = false; CoreGame game; };
using StopFn = std::function<bool()>;
using StepFn = std::function<void(const QString &step, quint64 done, quint64 total)>;
OnlinePlanInfo onlineInspect(const QString &id, const StopFn &stop);
OnlinePlanInfo onlineInstall(const QString &id, const StopFn &stop, const StepFn &step);

// ---- Cloud Save Sync (WebDAV / SMB / SFTP / FTP / NFS; secrets injected by caller) ----
QVariantMap webdavLoad(const QString &root);       // password/sshKey fields are never returned
bool webdavSave(const QString &root, const QVariantMap &cfg);  // never writes secrets to disk
QString webdavNormalizeUrl(const QString &url);     // WebDAV-only; empty if invalid
QString syncNormalizeUrl(const QString &protocol, const QString &url); // protocol-aware; empty if invalid
QStringList supportedSyncProtocols();
bool webdavTest(const QVariantMap &cfg, const QString &password, QString *error,
                const QString &sshPrivateKey = QString());
struct WebDavResult { bool ok = false; unsigned pulled = 0, pushed = 0, conflicts = 0, skipped = 0; QString error; };
WebDavResult webdavSyncAll(const QString &root, const QVariantMap &cfg, const QString &password,
                           bool uploadOnly, const std::atomic_bool *stop,
                           const QString &sshPrivateKey = QString());

// Per-game automatic sync (mirrors hub_webdav_sync_before_launch / hub_webdav_start_exit_upload):
// only runs when the config is enabled + auto, and the game is selected (or "sync all").
// skipped=true when auto sync does not apply to this game.
WebDavResult webdavSyncGame(const QString &root, const QVariantMap &cfg, const QString &password, int engine,
                            const QString &name, bool uploadOnly, bool *skipped, const std::atomic_bool *stop,
                            const QString &sshPrivateKey = QString());
QString webdavGameKey(const QString &root, int engine, const QString &name);

struct WebDavConflict {
    QString relPath;
    QString conflictCopy;
    QString localHash;
    QString remoteHash;
    qint64 localSize = -1;
    qint64 cloudSize = -1;
};
QList<WebDavConflict> webdavListConflicts(const QString &root, const QVariantMap &cfg,
                                          int engine, const QString &name);
bool webdavResolveConflict(const QString &root, const QVariantMap &cfg, const QString &password,
                           int engine, const QString &name, const QString &relPath,
                           bool keepCloud, QString *error, const std::atomic_bool *stop = nullptr,
                           const QString &sshPrivateKey = QString());

// ---- mods / translation patches / uncensored overlays (mods_catalog.c + mods_install.c) ----
struct ModRelease { int kind = 0; QString id, version, group, name, key, sha256; quint64 size = 0; bool patch = false; int fileId = 0, baseId = 0; };
QList<ModRelease> modsBrowse(const QString &gameDir, int engine, int kind, QString *error, const StopFn &stop);
// release == nullptr && local.isEmpty() -> uninstall (restore the original files)
bool modsApply(const QString &root, int engine, const QString &name, int kind, const ModRelease *release,
               const ModRelease *base, const QString &localArchive, const StepFn &step, const StopFn &stop, QString *error);

// ---- controller profile (controller_profile.c; read by the engines' controller_runtime) ----
struct InputProfile { int scope = 0; bool touchEnabled = false; bool abxyXboxLayout = false; int deadzone = 20; int sensitivity = 100; QList<int> binding; QList<QList<int>> touch; };  // touch: [button,column,row]
QStringList controllerButtonNames();
InputProfile loadInputProfile(const QString &root, int engine, const QString &name);   // engine < 0 -> global profile
bool saveInputProfile(const QString &root, int engine, const QString &name, const InputProfile &p);
bool resetInputProfile(const QString &root, int engine, const QString &name);

// ---- offline System 4 save editing (xsystem4 modifier.c, MODIFIER_OFFLINE_ONLY) ----
QByteArray readLocalSaveSummary(const QString &path);
bool writeLocalSave(const QString &path, const QByteArray &modJson);
QByteArray readGlobalSaveSummary(const QString &global, const QString &collection);
bool writeGlobalSave(const QString &global, const QString &collection, const QByteArray &modJson);
QByteArray readRsmComments(const QString &path, const QString &encoding);
bool writeRsmComments(const QString &path, const QString &encoding, const QByteArray &modJson);

bool onlineClearCache(const QString &id);

// ---- update ----
struct Release { bool ok = false; QString tag, url, fallbackUrl, sha256; quint64 size = 0; qint64 published = 0; };
Release parseGithubRelease(const QByteArray &json, const QString &assetSuffix);
Release parseLinuxMirror(const QByteArray &json);
// Release assets after the Linux / Steam Deck split: the KDE desktop client ("Linux") ships as
// AliceHub-<sha>-linux-x86_64.flatpak, the SDL gamepad hub ("Steam Deck") as
// AliceHub-<sha>-steamdeck-x86_64.AppImage (older releases: AliceHub-<sha>-x86_64.AppImage).
QString linuxAssetSuffix();
Release parseSteamDeckRelease(const QByteArray &json);
bool mirrorIsNewer(const Release &r, const QString &commit, qint64 buildEpoch);
bool validCommit(const QString &commit);
QString compareUrl(const QString &commit, const QString &tag);
bool isBehind(const QByteArray &compareJson);
QString updateApi();
bool validElfHeader(const QByteArray &head);
bool looksLikeHtml(const QByteArray &head);   // error page instead of a binary
}
