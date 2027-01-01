#pragma once

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QMutex>
#include <QThread>
#include <QThreadPool>
#include <QWaitCondition>
#include <algorithm>
#ifdef Q_OS_UNIX
#include <sys/resource.h>
#endif
#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <sys/syscall.h>
#include <unistd.h>
#endif

// Work of hundreds of megabytes behind the menus: an engine's archive
// downloaded, unpacked and packed. On a Raspberry Pi the system, the app and
// often the films share one memory card, which writes a few tens of megabytes
// a second in all. Written as fast as it comes, such work piles up in the
// system's memory until whoever writes next, the menus or a film's player,
// waits seconds for the card. So it runs on threads of its own, last in line
// (pool(), quiet()), its writes go to the card as they are made
// (SteadyWrites), and it stops for a breath between them, or for as long as a
// film or a game has the screen (Pace).
namespace background {

// The threads such work runs on, apart from Qt's global pool, whose threads
// other work needs at their usual priority. What they are at as the app ends
// is waited for, as Qt does for its own pool's: who started it tells it to
// stop (Pace::end()).
inline QThreadPool *pool() {
    static QThreadPool *threads = [] {
        auto *made = new QThreadPool;
        made->setMaxThreadCount(8);
        qAddPostRoutine([] { pool()->waitForDone(); });
        return made;
    }();
    return threads;
}

// Called by each task of pool() as it starts: its thread comes last for the
// processor and, on Linux, for the disk, which serves everyone else's reads
// first. For good, as a thread without rights can't take it back: never on a
// thread of another pool.
inline void quiet() {
#if defined(Q_OS_LINUX)
    ::setpriority(PRIO_PROCESS, 0, 19);              // on Linux, this thread alone
    constexpr int kWhoProcess = 1;                   // IOPRIO_WHO_PROCESS
    constexpr int kIdle = 3 << 13;                   // IOPRIO_CLASS_IDLE
    ::syscall(SYS_ioprio_set, kWhoProcess, 0, kIdle);
#else
    QThread::currentThread()->setPriority(QThread::LowestPriority);
#endif
}

// A big file as it is written: what was written since the last time goes to
// the disk, by the thread that writes it, before more is. Only on Linux,
// whose kernel would keep gigabytes of it otherwise; the file's last
// fsync (util/DurableFile.h) is still its writer's to do. `forget`: the
// file isn't read again soon, and needs no place in the system's memory.
class SteadyWrites {
public:
    explicit SteadyWrites(QFile &file, bool forget = false) : m_file(file), m_forget(forget), m_from(file.pos()) {}

    // After each write; cheap until kPiece more is in the file. False where
    // the file couldn't be written (QFile::errorString()).
    bool wrote() {
        if (m_file.pos() - m_from < kPiece)
            return true;
        if (!m_file.flush())
            return false;
#ifdef Q_OS_LINUX
        const qint64 to = m_file.pos();
        // (no file of a disk's refuses it: errors are fsync's to say)
        ::sync_file_range(m_file.handle(), m_from, to - m_from,
                          SYNC_FILE_RANGE_WAIT_BEFORE | SYNC_FILE_RANGE_WRITE | SYNC_FILE_RANGE_WAIT_AFTER);
        if (m_forget)
            ::posix_fadvise(m_file.handle(), m_from, to - m_from, POSIX_FADV_DONTNEED);
#else
        Q_UNUSED(m_forget)
#endif
        m_from = m_file.pos();
        return true;
    }

    static constexpr qint64 kPiece = 2 * 1024 * 1024;

private:
    QFile &m_file;
    const bool m_forget;
    qint64 m_from = 0;
};

// How a piece of such work goes on, as the app's thread says and the thread
// that works asks, between two pieces of it.
class Pace {
public:
    // Between two pieces it rests for as long as the piece took, leaving the
    // card and a processor free half of the time: nobody waits for it, or
    // something plays.
    void setResting(bool resting) { set(&Pace::m_resting, resting); }
    // It waits, until this is taken back.
    void setHalted(bool halted) { set(&Pace::m_halted, halted); }
    // No more of it is wanted (the app closes, a game starts).
    void end() { set(&Pace::m_ended, true); }

    // Asked between two pieces: rests or waits as the above say. False once
    // it has ended.
    bool go() {
        QMutexLocker lock(&m_mutex);
        const qint64 took = m_piece.isValid() ? m_piece.elapsed() : 0;
        if (m_resting && !m_halted && !m_ended && took >= kLeastMs)
            m_changed.wait(&m_mutex, static_cast<unsigned long>(std::min(took, kMostMs)));
        while (m_halted && !m_ended)
            m_changed.wait(&m_mutex);
        if (!m_piece.isValid() || took >= kLeastMs)
            m_piece.start();
        return !m_ended;
    }

private:
    static constexpr qint64 kLeastMs = 50;
    static constexpr qint64 kMostMs = 500;

    void set(bool Pace::*what, bool value) {
        QMutexLocker lock(&m_mutex);
        this->*what = value;
        m_changed.wakeAll();
    }

    QMutex m_mutex;
    QWaitCondition m_changed;
    QElapsedTimer m_piece;
    bool m_resting = false;
    bool m_halted = false;
    bool m_ended = false;
};

} // namespace background
