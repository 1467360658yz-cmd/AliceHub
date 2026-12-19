#include "tray.h"
#include <QWindow>
#include <QMenu>
#include <QAction>
#include <QCoreApplication>
#include <QPoint>
#ifdef HAVE_KSNI
#include <KStatusNotifierItem>
#endif
#ifdef HAVE_KNOTIFICATIONS
#include <KNotification>
#endif

Tray::Tray(QObject *parent) : QObject(parent) {}
Tray::~Tray() = default;

bool Tray::available() const
{
#ifdef HAVE_KSNI
    return m_item != nullptr;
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
