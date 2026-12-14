#include "tray.h"
#include <QWindow>
#include <QMenu>
#include <QAction>
#include <QCoreApplication>
#ifdef HAVE_KSNI
#include <KStatusNotifierItem>
#endif
#ifdef HAVE_KNOTIFICATIONS
#include <KNotification>
#endif

Tray::Tray(QObject *parent) : QObject(parent) {}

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
    auto *sni = new KStatusNotifierItem(QStringLiteral("org.alicehub.AliceHub"), this);
    sni->setIconByName(QStringLiteral("org.alicehub.AliceHub"));
    sni->setTitle(QStringLiteral("AliceHub"));
    sni->setCategory(KStatusNotifierItem::ApplicationStatus);
    sni->setStatus(KStatusNotifierItem::Active);
    auto *menu = new QMenu();                       // owned by the SNI
    menu->addAction(tr("Show AliceHub"), this, [this] { if (m_window) { m_window->show(); m_window->raise(); m_window->requestActivate(); } });
    menu->addSeparator();
    menu->addAction(tr("Quit"), this, &Tray::quitRequested);
    sni->setContextMenu(menu);
    m_item = sni;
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
