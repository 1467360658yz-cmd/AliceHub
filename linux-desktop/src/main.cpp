#include <QApplication>
#include <algorithm>
#include <QCommandLineParser>
#include <QDir>
#include <QFile>
#include <QIcon>
#include <QLibraryInfo>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QtGlobal>
#ifdef ALICEHUB_HAVE_I18NQML
#include <KLocalizedQmlContext>   // KF6 >= 6.8 (KF6::I18nQml)
#else
#include <KLocalizedContext>
#endif

#include "appsettings.h"
#include "async.h"
#include "controllers.h"
#include "corebridge.h"
#include "covers.h"
#include "enginelauncher.h"
#include "runtimecontrol.h"
#include "translation.h"
#include "gamefeatures.h"
#include "gamelibrary.h"
#include "paths.h"
#include "secretstore.h"
#include "tray.h"

int main(int argc, char **argv)
{
    // Must run before anything touches the C core: it resolves the data root exactly once.
    Paths::bootstrap();

    QApplication app(argc, argv);
    Async::installShutdownHook();
    QApplication::setOrganizationName("AliceHub");
    QApplication::setApplicationName("alicehub-linux");
    QApplication::setApplicationDisplayName("AliceHub");
    QApplication::setApplicationVersion(APP_VERSION_STR);
    QApplication::setDesktopFileName("org.alicehub.AliceHub");        // Wayland app-id <-> .desktop matching
    // GNOME's Adwaita lacks many KDE icon names used by Kirigami: fall back to Breeze when present.
    QIcon::setFallbackThemeName(QStringLiteral("breeze"));
    if (QIcon::themeName().isEmpty() || QIcon::themeName() == QLatin1String("hicolor")) QIcon::setThemeName(QStringLiteral("breeze"));
    QApplication::setWindowIcon(QIcon::fromTheme("org.alicehub.AliceHub"));

    // Prefer the Plasma style (qqc2-desktop-style) when installed, else Fusion — never a mobile look.
    if (qEnvironmentVariableIsEmpty("QT_QUICK_CONTROLS_STYLE")) {
        const bool haveDesktop = QDir(QLibraryInfo::path(QLibraryInfo::QmlImportsPath) + "/org/kde/desktop").exists();
        QQuickStyle::setStyle(haveDesktop ? "org.kde.desktop" : "Fusion");
    }

    QCommandLineParser cli;
    cli.addHelpOption();
    cli.addVersionOption();
    QCommandLineOption pageOpt("page", "Open page: library|store|downloads|saves|import|settings|developer|help", "page", "library");
    QCommandLineOption gameOpt("game", "Open the detail page of <engine-id>/<folder> (e.g. xsystem4/Rance)", "game");
    QCommandLineOption shotOpt("screenshot", "Render the window to PNG and exit (CI / docs)", "file");
    QCommandLineOption sizeOpt("size", "Window size WxH (with --screenshot)", "size", "1280x800");
    QCommandLineOption viewOpt("view", "Open a sub-page or dialog after start: runtime|mods|saveeditor|input|translation|onboarding|<page dialog>", "view");
    QCommandLineOption delayOpt("screenshot-delay", "Milliseconds to wait before --screenshot", "ms", "2000");
    cli.addOptions({pageOpt, gameOpt, shotOpt, sizeOpt, viewOpt, delayOpt});
    cli.process(app);
    Maintenance::installMessageHandler();     // logs/alicehub.log (redacted), included in diagnostic bundles

    AppSettings settings;
    const bool syncInitialScan = cli.isSet(gameOpt) || cli.isSet(shotOpt);
    GameLibrary library(&settings, nullptr, !syncInitialScan);
    LibraryProxy view(&library);
    DownloadQueue downloads(&settings);
    EngineLauncher launcher(&settings);
    ImportController importer;
    SaveController saves(&settings, &launcher);
    GameTools tools(&settings, &launcher);
    SecretStore secrets;
    WebDavController webdav(&secrets, &launcher);
    TranslationManager translation(&secrets, &settings);
    launcher.setTranslation(&translation);
    launcher.setWebDav(&webdav);
    UpdateChecker updater(&settings);
    Tray tray;
    ModsController mods(&launcher);
    SaveEditor saveEditor(&launcher);
    InputProfiles input;
    Maintenance maintenance(&settings, &launcher, &downloads, &translation);
    Shortcuts shortcuts(&settings, &launcher);

    QObject::connect(&importer, &ImportController::imported, &library, [&](int, const QString &name) {
        library.rescan();
        tray.notify(QObject::tr("Imported"), name);
    });
    QObject::connect(&tools, &GameTools::libraryChanged, &library, &GameLibrary::rescan);
    QObject::connect(&downloads, &DownloadQueue::installed, &library, [&](int, const QString &name) {
        library.rescan();
        tray.notify(QObject::tr("Installed"), name);
    });

    QVariantMap appInfo{{"version", APP_VERSION_STR}, {"commit", ALICEHUB_GIT_COMMIT_STR},
                        {"dataRoot", Paths::dataRoot()}, {"assetDir", Paths::assetDir()},
                        {"covers", Covers::builtinCount()}, {"catalog", downloads.catalog().size()},
                        {"keyring", secrets.available()}};
    {
        QFile terms(QStringLiteral(":/docs/online-download-terms.md"));
        if (terms.open(QIODevice::ReadOnly)) appInfo["terms"] = QString::fromUtf8(terms.readAll());
    }
    QStringList startGame = cli.value(gameOpt).split('/');

    QQmlApplicationEngine engine;
#ifdef ALICEHUB_HAVE_I18NQML
    auto *l10n = new KLocalizedQmlContext(&engine);
    l10n->setTranslationDomain(QStringLiteral("alicehub-linux"));
#else
    auto *l10n = new KLocalizedContext(&engine);
#endif
    engine.rootContext()->setContextObject(l10n);
    QQmlContext *ctx = engine.rootContext();
    ctx->setContextProperty("Prefs", &settings);
    ctx->setContextProperty("Library", &library);
    ctx->setContextProperty("LibraryView", &view);
    ctx->setContextProperty("Downloads", &downloads);
    ctx->setContextProperty("Launcher", &launcher);
    ctx->setContextProperty("Importer", &importer);
    ctx->setContextProperty("Saves", &saves);
    ctx->setContextProperty("Tools", &tools);
    ctx->setContextProperty("WebDav", &webdav);
    ctx->setContextProperty("Translation", &translation);
    ctx->setContextProperty("Mods", &mods);
    ctx->setContextProperty("SaveEditor", &saveEditor);
    ctx->setContextProperty("Input", &input);
    ctx->setContextProperty("Maintenance", &maintenance);
    ctx->setContextProperty("Shortcuts", &shortcuts);
    ctx->setContextProperty("ModifierCatalog", ModifierCatalog::instance());
    ctx->setContextProperty("Updater", &updater);
    ctx->setContextProperty("Tray", &tray);
    ctx->setContextProperty("AppInfo", appInfo);
    ctx->setContextProperty("StartPage", cli.value(pageOpt));
    ctx->setContextProperty("StartView", cli.value(viewOpt));
    ctx->setContextProperty("ScreenshotMode", cli.isSet(shotOpt));
    QVariantMap startDetail;
    if (startGame.size() == 2) {
        for (int e = 0; e < 3; ++e)
            if (Core::engineId(e) == startGame[0]) startDetail = library.find(e, startGame[1]);
    }
    ctx->setContextProperty("StartGame", startDetail);

    QObject::connect(&engine, &QQmlApplicationEngine::objectCreationFailed, &app, [] { QCoreApplication::exit(1); }, Qt::QueuedConnection);
    engine.loadFromModule("org.alicehub.app", "Main");
    if (engine.rootObjects().isEmpty()) return 1;

    auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    tray.setWindow(win);
    auto syncQuitOnLastWindowClosed = [&tray, &settings]() {
        QApplication::setQuitOnLastWindowClosed(!(tray.available() && settings.closeToTray()));
    };
    syncQuitOnLastWindowClosed();
    QObject::connect(&settings, &AppSettings::changed, &app, syncQuitOnLastWindowClosed);
    QObject::connect(&tray, &Tray::availableChanged, &app, syncQuitOnLastWindowClosed);
    QObject::connect(&engine, &QQmlApplicationEngine::quit, &app, &QApplication::quit);
    QObject::connect(&tray, &Tray::quitRequested, &app, &QApplication::quit);
    QObject::connect(&launcher, &EngineLauncher::gameFinished, &tray, [&](const QString &t, int code, bool crashed, const QString &err) {
        tray.notify(t, !err.isEmpty() ? err : (crashed || code ? QObject::tr("Exited abnormally (%1)").arg(code) : QObject::tr("Game closed")));
    });

    if (cli.isSet(shotOpt)) {
        const QStringList wh = cli.value(sizeOpt).split('x');
        if (wh.size() == 2) win->resize(wh[0].toInt(), wh[1].toInt());
        QTimer::singleShot(std::max(200, cli.value(delayOpt).toInt()), &app, [&] {
            const QString file = cli.value(shotOpt);
            const QImage img = win->grabWindow();
            bool ok = !img.isNull() && img.save(file);
            // Extra visible top-level windows (subtitles, FPS overlay) go next to it: <file>-<objectName>.png
            for (QWindow *w : QGuiApplication::topLevelWindows()) {
                auto *qw = qobject_cast<QQuickWindow *>(w);
                if (!qw || qw == win || !qw->isVisible() || qw->objectName().isEmpty()) continue;
                const QString extra = file.left(file.lastIndexOf('.')) + '-' + qw->objectName() + ".png";
                const QImage i2 = qw->grabWindow();
                ok = ok && !i2.isNull() && i2.save(extra);
            }
            QCoreApplication::exit(ok ? 0 : 2);
        });
    } else if (settings.onlineFeaturesEnabled() && settings.autoCheckUpdates()) {
        QTimer::singleShot(3000, &updater, &UpdateChecker::check);
    }
    const int rc = app.exec();
    Async::shutdownAndDrain();
    return rc;
}
