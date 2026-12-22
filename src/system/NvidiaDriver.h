#pragma once
#include <QObject>
#include <QString>

// Settings → System → NVIDIA Driver (views/NvidiaDriver.qml): which driver a
// PC's NVIDIA card runs on, and the approval NVIDIA's own needs where Secure
// Boot is on.
//
// The PC image alone has it (os/pc/files/gpu), which picks the driver before
// the app starts and says so in /run/osdos-gpu/status. On a PC without an
// NVIDIA card, and everywhere else, there is nothing to pick and no row.
// Changes go through osdos-gpu.socket (RootRequest.h) and take effect as the
// PC next starts.
class NvidiaDriver : public QObject {
    Q_OBJECT
    // Whether this PC's screen is on an NVIDIA card.
    Q_PROPERTY(bool available READ available CONSTANT)
    // "nvidia" (NVIDIA's driver runs the card); else nouveau does, and why:
    // "approval" (Secure Boot is on and the PC doesn't know this system's
    // key), "off" (turned off), "failed" (the app never drew with it at the
    // last start), "unsupported" (it doesn't take this card).
    Q_PROPERTY(QString state READ state CONSTANT)
    // What was asked for since, for the next start: "" (nothing), "on",
    // "off" or "approve" (password then is what MokManager asks for).
    Q_PROPERTY(QString next READ next NOTIFY changed)
    Q_PROPERTY(QString password READ password NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    // Why the last request wasn't done.
    Q_PROPERTY(QString message READ message NOTIFY changed)

public:
    explicit NvidiaDriver(QObject *parent = nullptr);

    bool available() const { return m_available; }
    QString state() const { return m_state; }
    QString next() const { return m_next; }
    QString password() const { return m_password; }
    bool busy() const { return m_busy; }
    QString message() const { return m_message; }

    // NVIDIA's driver, or nouveau, from the next start on.
    Q_INVOKABLE bool setOn(bool on);
    // This system's key made, the driver signed with it, and the PC asked to
    // take it at the next start.
    Q_INVOKABLE bool approve();

signals:
    void changed();

private:
    bool ask(const QString &what);

    bool m_available = false;
    QString m_state;
    QString m_next;
    QString m_password;
    bool m_busy = false;
    QString m_message;
};
