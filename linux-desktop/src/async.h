#pragma once
#include <QMetaObject>
#include <QObject>
#include <QPointer>
#include <QThread>
#include <utility>

// Run blocking C-core work off the GUI thread and deliver the result back on ctx's thread.
template<typename Work, typename Done>
void runAsync(QObject *ctx, Work work, Done done)
{
    QPointer<QObject> guard(ctx);
    QThread *t = QThread::create([guard, work = std::move(work), done = std::move(done)]() mutable {
        auto result = work();
        if (!guard) return;
        QMetaObject::invokeMethod(guard.data(), [done = std::move(done), result = std::move(result)]() mutable {
            done(result);
        }, Qt::QueuedConnection);
    });
    QObject::connect(t, &QThread::finished, t, &QObject::deleteLater);
    t->start();
}
