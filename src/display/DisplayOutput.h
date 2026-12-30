#pragma once
#include <QObject>
#include <QSize>
#include <QString>
#include <QVariantList>

class QJsonObject;

// Settings → Screen → Display Output on the OSD/OS image: where the picture goes, among
// the outputs the board has (util/Board): HDMI, composite (the Pi 4's AV jack,
// the Pi 5's TV pads, a Pi 5's GPIO pins), RGB on the GPIO pins for SCART, and
// a JAMMA cabinet through a Raspberry Pi to JAMMA board.
//
// The Pi's firmware reads it only at power-on, from osdos-display.txt on the
// boot partition, a copy of one of the presets beside it
// (os/stage-osdos/03-boot). Choosing one, the app exits with that preset's
// code, and osdos-stop (scripts/install.sh), as root, copies it over, keeping
// the one before, and reboots, or powers off. Or, at the next start, the app
// sends its name to osdos-display.socket, and osdos-stop writes it while the
// app goes on; a preset without a code (those from launcher API 14 on) is
// written that way too, and the app then exits to restart or power off the
// Pi (kReboot, kPowerOff). On the new output the app asks to keep it
// (Main.qml, DisplayKeep): without an answer, revert() brings the old one
// back the way the switch went.
//
// On the image for PCs (os/pc) an arcade monitor or a CRT TV is on one of the
// PC's own outputs, VGA first of all, and /usr/lib/osdos/display says which
// there are and puts the picture on: it lists them as the PC starts
// (/run/osdos-display/status), and takes the one chosen over
// osdos-display.socket, for the next start. The app then restarts the PC, or
// powers it off, itself (kReboot, kPowerOff): no preset's code.
class DisplayOutput : public QObject {
    Q_OBJECT
    // The setting is offered: the image's presets are there, the app is run by
    // its service, whose stop helper writes them (launcher API 3; JAMMA 240p
    // from 4, the JAMMA board's other modes from 6, square pixels at every
    // kind of RGB, 31 kHz SD and HDMI's 4:3 modes from 14, with
    // osdos-display.socket there), and the board has more than one output to
    // choose from. On a PC, where its image's helper has listed the outputs.
    Q_PROPERTY(bool available READ available CONSTANT)
    // Switch and Power Off, and At Next Start (launcher API 5; the latter with
    // osdos-display.socket there).
    Q_PROPERTY(bool powerOffAvailable READ powerOffAvailable CONSTANT)
    Q_PROPERTY(bool nextStartAvailable READ nextStartAvailable CONSTANT)
    // The board, "PC" on the image for PCs, and what the rows call it: "Pi"
    // or "PC".
    Q_PROPERTY(QString boardModel READ boardModel CONSTANT)
    Q_PROPERTY(QString boardWord READ boardWord CONSTANT)
    // [{ id, label, group, groupHelp, help, warning }]: the outputs this
    // board has, in the menu's order; group, the kind of output it is under
    // in the chooser's first step ("HDMI", "JAMMA 15 kHz"), and its line
    // there (a PC's have neither: one step); help, the chooser's line for
    // it; warning, said as one is chosen (a scan rate only some monitors
    // take), or "".
    Q_PROPERTY(QVariantList options READ options CONSTANT)
    // The preset in force, "" when osdos-display.txt is none of them.
    Q_PROPERTY(QString current READ current CONSTANT)
    Q_PROPERTY(QString currentLabel READ currentLabel CONSTANT)
    // The preset written for the next start, "" when none waits.
    Q_PROPERTY(QString next READ next NOTIFY changed)
    Q_PROPERTY(QString nextLabel READ nextLabel NOTIFY changed)
    // An At Next Start on its way.
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    // A change of output waiting to be kept, for how many seconds, and the
    // one it came from.
    Q_PROPERTY(bool confirmPending READ confirmPending NOTIFY changed)
    Q_PROPERTY(int keepSeconds READ keepSeconds CONSTANT)
    Q_PROPERTY(QString previousLabel READ previousLabel NOTIFY changed)
    // What became of the last change, when it didn't stay ("" otherwise), and
    // a line more on it.
    Q_PROPERTY(QString notice READ notice NOTIFY changed)
    Q_PROPERTY(QString noticeDetail READ noticeDetail NOTIFY changed)

public:
    explicit DisplayOutput(const QString &dataRoot, QObject *parent = nullptr);

    bool available() const { return m_available; }
    bool powerOffAvailable() const { return m_powerOffAvailable; }
    bool nextStartAvailable() const { return m_nextStartAvailable; }
    QString boardModel() const;
    QString boardWord() const { return m_pc ? QStringLiteral("PC") : QStringLiteral("Pi"); }
    QVariantList options() const { return m_options; }
    QString current() const { return m_current; }
    QString currentLabel() const;
    QString next() const { return m_next; }
    QString nextLabel() const;
    bool busy() const { return m_busy; }
    bool confirmPending() const { return m_confirmPending; }
    // Long enough for a CRT to warm up and show the picture first: the count
    // starts with the app, before a tube has. A PC's monitor is turned on by
    // hand then, once the PC's own start-up screens, whose scan rate it may
    // not take, are over.
    int keepSeconds() const { return m_pc ? 60 : 30; }
    QString previousLabel() const { return m_previousLabel; }
    QString notice() const { return m_notice; }
    QString noticeDetail() const { return m_noticeDetail; }

    // The output with this id: noted, then the app exits for the stop helper
    // to write it and reboot (apply) or power off (applyAndPowerOff). False
    // when it can't be chosen, and nextStartFinished() says why where that is
    // no fault of the choice (the note can't be written). On a PC, and for a
    // preset without a code, the helper writes it first, through its socket,
    // and the app exits on its answer; where that is no, nextStartFinished()
    // says so and the app goes on.
    Q_INVOKABLE bool apply(const QString &id);
    Q_INVOKABLE bool applyAndPowerOff(const QString &id);
    // The output with this id from the next start, the app going on: false
    // when it can't be asked, else nextStartFinished() says how it went. The
    // one in force takes back what was written for the next start.
    Q_INVOKABLE bool applyAtNextStart(const QString &id);
    // The new output stays.
    Q_INVOKABLE void keep();
    // The output before it, back: the app exits as for apply().
    Q_INVOKABLE void revert();
    Q_INVOKABLE void dismissNotice();

    // Whether the screen, this many pixels on this preset (current(): "" off
    // the image, or for a config.txt of the user's own), is a TV's tube,
    // which shows the picture 4:3 whatever its mode: then its pixels aren't
    // square. No tube has more than 576 lines: a screen with more is another
    // (the first display connected, which a Pi 5 takes when the preset's
    // output never comes up). Every preset but HDMI's is a CRT's, and on
    // HDMI an SD TV's mode, 480 or 576 lines of 720 pixels, which a set
    // shows 4:3 (an HD mode, 1280×720 or more, is 16:9 by HDMI's own
    // standard, and the 4:3 modes of HDMI's other presets have square
    // pixels). Without one, a mode of a TV's is: 288 lines or fewer, at
    // least twice as many pixels wide (720×240, 1920×240, 720×288), or 480
    // or 576 of 720 pixels (a Pi's composite out); not a small square-pixel
    // panel's, 480×272 or 800×480.
    // On the image for PCs the preset is its helper's id, and "auto" as HDMI's.
    static bool isTube(const QString &preset, const QSize &size);

    // The ranges of the monitor a preset is for, as display-presets.json
    // names them ("monitor": the line and refresh rates it holds, the
    // porches and syncs it wants and the lines of its picture, as Switchres
    // writes a range, modetest::parseMonitorRange()): its arcade_15 for the
    // JAMMA presets of a 15 kHz arcade monitor. "" for a preset that names
    // none (HDMI's, composite, SCART RGB, the 25 and 31 kHz JAMMA presets),
    // for none, and off the image. The Arcade's Game's Own Mode makes each
    // game's video mode within them, and never one outside.
    static QString monitorOf(const QString &preset);
    // The same of the output in force, a PC's as its helper says it.
    QString monitor() const { return m_pc ? m_monitor : monitorOf(m_current); }
    // Whether the outputs are a PC's: not a Pi's presets, which OSD/OS Setup
    // knows by name.
    bool isPc() const { return m_pc; }

signals:
    void changed();
    // ok, or why not: osdos-stop's answer, or what came between.
    void nextStartFinished(bool ok, const QString &reason);

private:
    void readPc(const QJsonObject &status);
    void readState();
    // Its helper asked for the output, by its id or "previous", from the
    // next start, then the app gone with that code: on its yes, or whatever
    // it says.
    void askThenExit(const QByteArray &line, int code, bool evenIfRefused);
    QString labelOf(const QString &id) const;
    bool switchTo(const QString &id, bool powerOff);
    // Not done, and said why, once the question that asked is closed: another
    // one still on its way, or a card that can't be written. Always false.
    bool refuse(const QString &id);
    // unanswered: asked, and no answer came, so osdos-stop may yet write it.
    void nextStartDone(const QString &id, bool ok, const QString &reason, bool unanswered);
    bool offered(const QString &id) const;
    QString presetMatching(const QByteArray &bytes) const;
    QString presetPath(const QString &id) const;
    QString atBootPath() const;
    QString statePath() const;
    bool writeState(const QVariantMap &state) const;

    bool m_pc = false;
    QString m_monitor;  // a PC's
    QString m_dataRoot;
    QString m_bootDir;
    QString m_runDir;
    bool m_available = false;
    bool m_powerOffAvailable = false;
    bool m_nextStartAvailable = false;
    QVariantList m_options;
    QString m_current;
    QString m_next;
    bool m_busy = false;
    bool m_confirmPending = false;
    QString m_previousLabel;
    QString m_notice;
    QString m_noticeDetail;
};
