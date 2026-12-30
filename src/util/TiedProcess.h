#pragma once

#include <QProcess>

#if defined(Q_OS_LINUX)
#include <csignal>
#include <sys/prctl.h>
#include <unistd.h>
#elif defined(Q_OS_FREEBSD)
#include <csignal>
#include <sys/procctl.h>
#include <sys/wait.h>
#include <unistd.h>
#elif defined(Q_OS_WIN)
#include <QDebug>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

// A program that must not outlive OSD/OS: an mpv that plays sound alone (the
// menu music's, a module's), which has no window to close it by. The app ends
// its own as it quits, but an app that crashed, or was killed, ended nothing,
// and the tune looped on under the desktop. (Under the autostart service the
// system ends them with the service.)
//
// tieToApp() before the process is started, on the thread that starts it, the
// app's main one: the kernel's own notice of the parent's death on Linux and
// FreeBSD, a job object that ends with the app's last handle on Windows. macOS
// and OpenBSD have neither; there MenuMusic ends what an earlier run left.
namespace tied {

#ifdef Q_OS_WIN
// One for the app, its handle never closed: the system does as the app ends,
// however it ends, and ends what is in it (JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE).
inline HANDLE appJob() {
    static const HANDLE job = [] {
        HANDLE made = CreateJobObjectW(nullptr, nullptr);
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
        limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        if (made && !SetInformationJobObject(made, JobObjectExtendedLimitInformation, &limits, DWORD(sizeof(limits)))) {
            CloseHandle(made);
            made = nullptr;
        }
        if (!made)
            qWarning("[Process] No job object (error %lu): a crash leaves mpv playing",
                     static_cast<unsigned long>(GetLastError()));
        return made;
    }();
    return job;
}
#endif

inline void tieToApp(QProcess *process) {
#if defined(Q_OS_LINUX) || defined(Q_OS_FREEBSD)
    const pid_t app = ::getpid();
    process->setChildProcessModifier([app] {
#ifdef Q_OS_LINUX
        ::prctl(PR_SET_PDEATHSIG, SIGTERM);
#else
        int signal = SIGTERM;
        ::procctl(P_PID, 0, PROC_PDEATHSIG_CTL, &signal);
#endif
        // Gone in the moment between: no notice comes any more.
        if (::getppid() != app)
            ::_exit(1);
    });
#elif defined(Q_OS_WIN)
    QObject::connect(process, &QProcess::started, process, [process] {
        if (!appJob())
            return;
        const HANDLE handle = OpenProcess(PROCESS_SET_QUOTA | PROCESS_TERMINATE, FALSE, DWORD(process->processId()));
        if (!handle)
            return;
        if (!AssignProcessToJobObject(appJob(), handle))
            qWarning("[Process] %s couldn't be put in the app's job object (error %lu)",
                     qPrintable(process->program()), static_cast<unsigned long>(GetLastError()));
        CloseHandle(handle);
    });
#else
    Q_UNUSED(process)
#endif
}

} // namespace tied
