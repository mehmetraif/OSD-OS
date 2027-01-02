#pragma once
#include <QObject>
#include <QProcess>
#include <QString>
#include <QStringList>
#include <QStringDecoder>
#include "ScriptsBackend.h"     // ScriptEntry / ScriptMeta

class QTimer;
class DisplayHandoff;

// Runs one user script at a time, in one of two modes:
//
// * console  — OSD/OS keeps the screen and the script's merged stdout/stderr is
//              streamed into a QML view. Identical on every target.
// * takeover — the script owns the screen. On macOS / desktop Linux / SteamOS
//              that needs nothing: the child's window covers ours, exactly like
//              mpv. On a headless Pi it is bracketed by DisplayHandoff (VT switch
//              + drmDropMaster + CRTC save/restore).
//
// The child is always put in its own session/process group (setsid), so stopping
// a script takes its children with it rather than orphaning whatever it spawned —
// and in takeover mode that group is also how we know the screen is free again.
class ScriptLauncher : public QObject {
    Q_OBJECT
public:
    explicit ScriptLauncher(const QString &appRoot, const QString &dataRoot,
                            DisplayHandoff *handoff, QObject *parent = nullptr);
    ~ScriptLauncher() override;

    // Who takes the screen when a takeover runs, for DisplayHandoff's one-owner
    // check: "scripts" unless set. Another module that launches through its own
    // ScriptLauncher names itself here, before its first start().
    void setHandoffOwner(const QString &owner) { m_handoffOwner = owner; }

    bool    isRunning() const;
    // The script itself has exited but something it started is still alive, so the
    // display has not been handed back yet.
    bool    drainingGroup() const;
    // Any of these: this run is not finished with the screen. A takeover run
    // stays busy through the deferred hand-back after its drain, so a start()
    // in that window cannot be reported finished by the run before it.
    bool    isBusy() const { return isRunning() || drainingGroup() || m_takeoverRun; }
    // The program's own process, 0 while none runs.
    qint64  processId() const;
    QString runningName() const     { return m_runningName; }
    QString runningBasename() const { return m_runningBasename; }
    // True when the requested takeover was downgraded to console because the
    // display could not be handed over safely.
    bool    downgraded() const      { return m_downgraded; }
    // The run was started on the video mode its entry asked for
    // (ScriptEntry::mode), with modeArgv and modeEnvironment; false for a
    // run without one, and where the mode wasn't set.
    bool    modeSet() const         { return m_modeSet; }

    // Validates before spawning and returns false with *errorOut set if anything
    // is wrong, having started nothing. Callers must surface that error: a
    // failed start after the display was handed over would strand the user on
    // a black screen, so nothing may be handed over before this passes.
    bool start(const ScriptEntry &entry, QString *errorOut);

    // SIGTERM the process group, then SIGKILL if it hasn't gone after a grace period.
    void requestStop();

    // Bounded tail of the script's output: at most kMaxLines lines / kMaxBytes
    // bytes, trimmed from the front, so a chatty script can't grow without limit.
    QString outputText() const;
    // The last run's output forgotten, between runs: for a failure said of a
    // run that never began, which the last run's output would be shown for.
    void    clearOutput();
    int     lastExitCode() const { return m_lastExitCode; }
    // The last run ended by a signal (a crash, a kill), lastExitCode() being
    // then the signal's number rather than an exit code.
    bool    lastRunCrashed() const { return m_lastCrashed; }
    // How the last run ended, as a view says it: "EXIT 1", "KILLED BY SIGNAL
    // 11" for one a signal ended, "STOPPED", "FAILED TO START"; "" for none
    // yet.
    QString ending() const;

signals:
    void runningChanged();
    // Coalesced (kOutputMs) rather than emitted per readyRead, so a noisy
    // script doesn't force a QML relayout per chunk.
    void outputChanged();
    // Emitted exactly once per run. reason is one of:
    //   "ok"              — exited 0
    //   "failed"          — exited non-zero
    //   "stopped"         — the user stopped it
    //   "failed_to_start" — never ran (bad interpreter, permissions, fork failure)
    void finished(int exitCode, const QString &reason);

private slots:
    void onReadyRead();
    void onProcessFinished(int exitCode, QProcess::ExitStatus status);
    void onErrorOccurred(QProcess::ProcessError error);

private:
    // The name it holds the menu music off by while it runs (MenuMusic).
    QString musicHolder() const;
    void appendOutput(const QString &chunk);
    void pushLine();
    void trimOutput();
    void scheduleOutputChanged();
    // Something in the script's process group is still alive (the script
    // itself, or what it started).
    bool groupAlive() const;
    void killGroup(int sig);
    // Idempotent: QProcess::finished and errorOccurred can both arrive for one run.
    void finish(int exitCode, const QString &reason);
    // Takeover teardown: wait for the process group to empty, then give the
    // display back, then report. Split out because the report must not land
    // before the screen is ours again.
    void startGroupDrain();
    void releaseDisplayAndReport();
    void report();
    void resetForNewRun();

    static constexpr int kMaxLines      = 500;
    static constexpr int kMaxBytes      = 64 * 1024;
    // A line with no newline is force-broken at this length: trimming only ever
    // drops COMPLETED lines, so without a cap a script spewing one endless line
    // would grow m_partial without limit.
    static constexpr int kMaxLineChars  = 8 * 1024;
    // How long outputChanged() waits for more, and once there is this much of
    // it: some ms on a Pi to lay out, on the GUI thread.
    static constexpr int kOutputMs        = 100;
    static constexpr int kLongOutputMs    = 500;
    static constexpr int kLongOutputBytes = 8 * 1024;
    static constexpr int kKillGraceMs   = 3000;
    // How long what a program (meta.wait "program") left running has after
    // its SIGTERM, before a SIGKILL.
    static constexpr int kLeftoverGraceMs = 1000;
    static constexpr int kGroupPollMs   = 250;
    static constexpr int kGroupWarnMs   = 5000;
    // The drain's poll once it has lasted kGroupWarnMs: by then it is a
    // session (the game a launcher script started), maybe hours of it, and
    // each poll lists every process in /proc on the app's thread (Linux).
    static constexpr int kGroupSlowPollMs = 1000;
    static constexpr int kStartWatchdogMs = 5000;

    QString         m_handoffOwner = QStringLiteral("scripts");
    QString         m_appRoot;
    QString         m_dataRoot;
    DisplayHandoff *m_handoff = nullptr;
    QProcess       *m_process = nullptr;
    QTimer   *m_outputTimer = nullptr;   // coalesces outputChanged
    QTimer   *m_killTimer   = nullptr;   // SIGTERM -> SIGKILL grace
    QTimer   *m_groupTimer  = nullptr;   // polls the process group after exit
    QTimer   *m_startTimer  = nullptr;   // never-started watchdog
    QTimer   *m_leftoverTimer = nullptr; // SIGKILL for what a program left behind

    QString     m_runningName;
    QString     m_runningBasename;
    qint64      m_pgid = -1;
    bool        m_stopRequested = false;
    bool        m_finished      = true;   // latch; true when no run is in flight
    int         m_lastExitCode  = 0;
    bool        m_lastCrashed   = false;
    QString     m_pendingReason;          // held while the display is handed back
    // This run took the takeover path, so it gets the takeover teardown (drain the
    // process group, hand the display back, then report). Note this is true on
    // desktop too, where acquire() held nothing — draining the group before saying
    // "done" is correct on every platform.
    bool        m_takeoverRun   = false;
    bool        m_waitForGroup  = true;
    // meta.wait "program": what the program left in its group is ended
    // rather than waited for.
    bool        m_endLeftovers  = false;
    bool        m_downgraded    = false;
    bool        m_modeSet       = false;
    qint64      m_drainStartMs  = 0;
    bool        m_warnedDrain   = false;

    QStringList m_lines;
    QString     m_partial;
    bool        m_pendingCr = false;      // saw \r, waiting to see if \n follows
    int         m_bytes     = 0;
    // Stateful UTF-8 decoding: a multibyte character split across two reads must
    // not come out as replacement characters. Reset per run.
    QStringDecoder m_decoder{QStringDecoder::Utf8};
};
