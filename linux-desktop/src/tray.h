#pragma once
#include <QObject>
class QWindow;

// System tray via StatusNotifierItem (KF6::StatusNotifierItem; works on KDE and, with the AppIndicator
// extension, on GNOME) plus desktop notifications via KNotification (org.freedesktop.Notifications).
class Tray : public QObject
{
    Q_OBJECT
public:
    explicit Tray(QObject *parent = nullptr);
    void setWindow(QWindow *w);
    Q_INVOKABLE void notify(const QString &title, const QString &text);
    bool available() const;
signals:
    void quitRequested();
private:
    QWindow *m_window = nullptr;
    QObject *m_item = nullptr;
};
