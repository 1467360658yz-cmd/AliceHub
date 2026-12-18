#pragma once
#include <QAbstractEventDispatcher>
#include <QCoreApplication>
#include <QMetaObject>
#include <QMutex>
#include <QObject>
#include <QPointer>
#include <QRunnable>
#include <QThread>
#include <QThreadPool>
#include <algorithm>
#include <atomic>
#include <memory>
#include <utility>
#include <vector>

namespace Async {

struct PoolState {
    QThreadPool pool;
    QMutex cancelMutex;
    std::vector<std::weak_ptr<std::atomic_bool>> cancelFlags;
    QMutex postMutex;
    bool canPost = true;
    std::atomic_bool shuttingDown{false};
    std::atomic_bool hookInstalled{false};

    PoolState()
    {
        pool.setMaxThreadCount(std::max(4, QThread::idealThreadCount()));
    }
};

inline PoolState &state()
{
    static PoolState *s = new PoolState();
    return *s;
}

inline QThreadPool *pool()
{
    return &state().pool;
}

inline bool isShuttingDown()
{
    return state().shuttingDown.load(std::memory_order_acquire);
}

inline QObject *dispatcherFor(QObject *ctx)
{
    if (QCoreApplication *app = QCoreApplication::instance();
        app && (!ctx || ctx->thread() == app->thread())) {
        return app;
    }
    return ctx ? QAbstractEventDispatcher::instance(ctx->thread()) : nullptr;
}

inline void registerCancelFlag(const std::shared_ptr<std::atomic_bool> &flag)
{
    if (!flag) return;
    PoolState &s = state();
    if (s.shuttingDown.load(std::memory_order_acquire)) {
        flag->store(true, std::memory_order_release);
        return;
    }
    QMutexLocker locker(&s.cancelMutex);
    if (s.shuttingDown.load(std::memory_order_acquire)) {
        flag->store(true, std::memory_order_release);
        return;
    }
    s.cancelFlags.erase(
        std::remove_if(s.cancelFlags.begin(), s.cancelFlags.end(),
                       [](const std::weak_ptr<std::atomic_bool> &w) { return w.expired(); }),
        s.cancelFlags.end());
    s.cancelFlags.push_back(flag);
}

inline void cancelAll()
{
    PoolState &s = state();
    std::vector<std::shared_ptr<std::atomic_bool>> active;
    {
        QMutexLocker locker(&s.cancelMutex);
        for (const auto &w : s.cancelFlags) {
            if (auto sp = w.lock())
                active.push_back(std::move(sp));
        }
        s.cancelFlags.clear();
    }
    for (const auto &flag : active)
        flag->store(true, std::memory_order_release);
}

inline void shutdownAndDrain(int timeoutMs = 5000)
{
    PoolState &s = state();
    s.shuttingDown.store(true, std::memory_order_release);
    cancelAll();
    {
        QMutexLocker locker(&s.postMutex);
        s.canPost = false;
    }
    s.pool.clear();
    s.pool.waitForDone(timeoutMs);
}

inline void installShutdownHook()
{
    PoolState &s = state();
    QCoreApplication *app = QCoreApplication::instance();
    if (!app) return;
    bool expected = false;
    if (!s.hookInstalled.compare_exchange_strong(expected, true, std::memory_order_acq_rel))
        return;
    {
        QMutexLocker locker(&s.postMutex);
        s.canPost = true;
    }
    s.shuttingDown.store(false, std::memory_order_release);
    QObject::connect(app, &QCoreApplication::aboutToQuit, app, [] {
        shutdownAndDrain();
    });
    QObject::connect(app, &QObject::destroyed, [] {
        shutdownAndDrain();
        PoolState &st = state();
        QMutexLocker locker(&st.postMutex);
        st.hookInstalled.store(false, std::memory_order_release);
        st.shuttingDown.store(false, std::memory_order_release);
        st.canPost = true;
    });
}

// Safely post a functor onto the GUI/target thread; never touches QPointer on the worker thread.
template<typename Fn>
inline void invokeOnGui(QObject *dispatcher, Fn &&fn)
{
    PoolState &s = state();
    QMutexLocker locker(&s.postMutex);
    if (!s.canPost || s.shuttingDown.load(std::memory_order_acquire) || !dispatcher)
        return;
    QMetaObject::invokeMethod(dispatcher, std::forward<Fn>(fn), Qt::QueuedConnection);
}

} // namespace Async

inline QThreadPool *asyncPool()
{
    return Async::pool();
}

// Run blocking C-core work off the GUI thread on a tracked QThreadPool and deliver the result back
// on ctx's thread. QPointer<QObject> is never read from the worker thread — it is checked solely
// on the target thread inside the queued callback.
template<typename Work, typename Done>
void runAsync(QObject *ctx, Work work, Done done, std::shared_ptr<std::atomic_bool> cancelFlag = {})
{
    Async::installShutdownHook();
    if (Async::isShuttingDown())
        return;
    if (cancelFlag)
        Async::registerCancelFlag(cancelFlag);

    QPointer<QObject> guard(ctx);
    QObject *dispatcher = Async::dispatcherFor(ctx);
    Async::pool()->start(QRunnable::create(
        [guard, dispatcher, work = std::move(work), done = std::move(done)]() mutable {
            if (Async::isShuttingDown())
                return;
            auto result = work();
            Async::invokeOnGui(dispatcher, [guard, done = std::move(done), result = std::move(result)]() mutable {
                if (!guard) return;
                done(result);
            });
        }));
}
