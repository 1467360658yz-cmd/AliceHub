#include "tray.h"
#include <QWindow>
#include <QMenu>
#include <QAction>
#include <QCoreApplication>
#include <QPoint>
#include <QSystemTrayIcon>
#ifdef HAVE_KSNI
#include <KStatusNotifierItem>
#if __has_include(<QDBusConnection>) && __has_include(<QDBusConnectionInterface>) && __has_include(<QDBusServiceWatcher>)
#define ALICEHUB_HAVE_TRAY_DBUS 1
#include <QDBusConnection>
#include <QDBusConnectionInterface>
#include <QDBusServiceWatcher>
#endif
#endif
#ifdef HAVE_KNOTIFICATIONS
#include <KNotification>
#endif

Tray::Tray(QObject *parent) : QObject(parent)
{
#ifdef ALICEHUB_HAVE_TRAY_DBUS
    const QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        auto *watcher = new QDBusServiceWatcher(
            QStringLiteral("org.kde.StatusNotifierWatcher"),
            bus,
            QDBusServiceWatcher::WatchForOwnerChange,
            this);
        QObject::connect(watcher, &QDBusServiceWatcher::serviceOwnerChanged,
                         this, [this](const QString &, const QString &, const QString &) {
            emit availableChanged();
        });
        m_watcher = watcher;
    }
#endif
}
Tray::~Tray() = default;

bool Tray::available() const
{
#ifdef HAVE_KSNI
    if (!m_item)
        return false;
    bool sniWatcher = false;
#ifdef ALICEHUB_HAVE_TRAY_DBUS
    const QDBusConnection bus = QDBusConnection::sessionBus();
    if (bus.isConnected()) {
        if (QDBusConnectionInterface *iface = bus.interface())
            sniWatcher = iface->isServiceRegistered(QStringLiteral("org.kde.StatusNotifierWatcher"));
    }
#endif
    return sniWatcher || QSystemTrayIcon::isSystemTrayAvailable();
#else
    return false;
#endif
}

void Tray::setWindow(QWindow *w)
{
    m_window = w;
#ifdef HAVE_KSNI
    if (m_item)
        return;
    auto *sni = new KStatusNotifierItem(QStringLiteral("org.alicehub.AliceHub"), this);
    sni->setStandardActionsEnabled(false);
    sni->setIconByName(QStringLiteral("org.alicehub.AliceHub"));
    sni->setTitle(QStringLiteral("AliceHub"));
    sni->setCategory(KStatusNotifierItem::ApplicationStatus);
    sni->setStatus(KStatusNotifierItem::Active);
    auto showWindow = [this] {
        if (m_window) {
            m_window->show();
            m_window->raise();
            m_window->requestActivate();
        }
    };
    auto *menu = new QMenu();                       // owned by the SNI
    menu->addAction(tr("Show AliceHub"), this, showWindow);
    menu->addSeparator();
    menu->addAction(tr("Quit"), this, &Tray::quitRequested);
    sni->setContextMenu(menu);
    QObject::connect(sni, &KStatusNotifierItem::activateRequested, this, [showWindow](bool, const QPoint &) {
        showWindow();
    });
    m_item = sni;
    emit availableChanged();
#endif
}

void Tray::notify(const QString &title, const QString &text)
{
#ifdef HAVE_KNOTIFICATIONS
    auto *n = new KNotification(QStringLiteral("gameFinished"));   // event declared in alicehub.notifyrc
    n->setComponentName(QStringLiteral("alicehub"));
    n->setTitle(title);
    n->setText(text);
    n->sendEvent();
#else
    Q_UNUSED(title) Q_UNUSED(text)
#endif
}
