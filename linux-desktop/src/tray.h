#pragma once
#include <QObject>
#include <QPointer>
class QWindow;

// System tray via StatusNotifierItem (KF6::StatusNotifierItem; works on KDE and, with the AppIndicator
// extension, on GNOME) plus desktop notifications via KNotification (org.freedesktop.Notifications).
class Tray : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
public:
    explicit Tray(QObject *parent = nullptr);
    ~Tray() override;
    void setWindow(QWindow *w);
    Q_INVOKABLE void notify(const QString &title, const QString &text);
    bool available() const;
signals:
    void availableChanged();
    void quitRequested();
private:
    QPointer<QWindow> m_window;
    QObject *m_item = nullptr;
    QObject *m_watcher = nullptr;
};
