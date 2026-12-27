#pragma once
#include <QCache>
#include <QFutureWatcher>
#include <QObject>
#include <QQueue>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QVariant>
#include <QtConcurrent/QtConcurrentRun>
#include <functional>
#include <memory>

// Directory readers capture values, never a backend: a slow read may finish
// after its view or backend is destroyed. At most two reads run at a time; a
// read still going after giveUpMs (a share gone dead, a disk that never
// answers) gives its place to the next, and its result is taken if it comes
// in before clear(). The reads run on a pool of their own, never destroyed,
// so reads stuck for good hold neither the app's other work on Qt's global
// pool nor its quitting.
class AsyncDirectoryCache : public QObject {
public:
    explicit AsyncDirectoryCache(QObject *parent) : QObject(parent) {}
    std::function<void(const QString &)> ready;
    int giveUpMs = 15000;
    QVariant fetch(const QString &key, std::function<QVariantList()> read) {
        if (auto *items = m_cache.object(key)) return *items;
        if (!m_pending.contains(key)) {
            m_pending.insert(key);
            m_queue.enqueue({key, std::move(read)});
            pump();
        }
        return {};
    }
    // Has what was read under the key read anew the next time it is asked for.
    void forget(const QString &key) { m_cache.remove(key); }
    void clear() {
        ++m_generation;
        m_cache.clear();
        m_pending.clear();
        m_queue.clear();
    }
private:
    struct Request { QString key; std::function<QVariantList()> read; };
    static QThreadPool *pool() {
        static QThreadPool *readers = [] {
            auto *made = new QThreadPool;
            made->setMaxThreadCount(8);
            return made;
        }();
        return readers;
    }
    void pump() {
        while (m_running < 2 && !m_queue.isEmpty()) {
            auto request = m_queue.dequeue();
            const auto generation = m_generation;
            ++m_running;
            // Whether the read still holds one of the two places.
            auto holding = std::make_shared<bool>(true);
            auto *watcher = new QFutureWatcher<QVariantList>(this);
            auto *slow = new QTimer(watcher);
            slow->setSingleShot(true);
            connect(slow, &QTimer::timeout, this, [this, holding]() {
                if (!*holding)
                    return;
                *holding = false;
                --m_running;
                pump();
            });
            connect(watcher, &QFutureWatcher<QVariantList>::finished, this,
                    [this, watcher, holding, key = request.key, generation]() {
                if (*holding)
                    --m_running;
                *holding = false;
                if (generation == m_generation) {
                    m_pending.remove(key);
                    m_cache.insert(key, new QVariantList(watcher->result()));
                    if (ready) ready(key);
                }
                watcher->deleteLater();
                pump();
            });
            watcher->setFuture(QtConcurrent::run(pool(), std::move(request.read)));
            slow->start(giveUpMs);
        }
    }
    QCache<QString, QVariantList> m_cache {64};
    QSet<QString> m_pending;
    QQueue<Request> m_queue;
    int m_running = 0;
    quint64 m_generation = 0;
};
