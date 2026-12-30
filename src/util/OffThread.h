#pragma once

#include <QFutureWatcher>
#include <QObject>
#include <QtConcurrentRun>

// read() run off the screen's thread (a long reply read into rows), and then
// given what it returned on owner's; nothing once owner is gone.
template <typename Read, typename Then>
void offThread(QObject *owner, Read read, Then then) {
    using Result = decltype(read());
    auto *watcher = new QFutureWatcher<Result>(owner);
    QObject::connect(watcher, &QFutureWatcherBase::finished, owner, [watcher, then]() mutable {
        watcher->deleteLater();
        then(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(read));
}
