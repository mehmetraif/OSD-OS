#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QThreadPool>
#include <QtConcurrentRun>

// A pool for reads of a drive that may never answer (a share whose server is
// gone). Never destroyed: a read stuck for good holds neither the app's other
// work on Qt's global pool nor its quitting.
inline QThreadPool *driveReaders() {
    static QThreadPool *readers = new QThreadPool;
    return readers;
}

// read() run off the screen's thread (a long reply read into rows), and then
// given what it returned on owner's; nothing once owner is gone.
template <typename Read, typename Then>
void offThread(QObject *owner, Read read, Then then, QThreadPool *pool = QThreadPool::globalInstance()) {
    using Result = decltype(read());
    auto *watcher = new QFutureWatcher<Result>(owner);
    QObject::connect(watcher, &QFutureWatcherBase::finished, owner, [watcher, then]() mutable {
        watcher->deleteLater();
        then(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(pool, read));
}
