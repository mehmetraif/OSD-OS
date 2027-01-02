#pragma once
#include <QObject>
#include <QString>
#include <QVariantList>

#include <optional>

// Settings → System's Time Zone, Keyboard, SSH, Firewall and Security Updates.
// - What the system has is read from its files (system/SystemLocale.h):
//   /etc/localtime's zone, /etc/default/keyboard's layout, the console's,
//   in which a name and a password are typed at Exit to Terminal, and
//   whether systemd starts ssh.service, osdos-firewall.service and
//   osdos-security-updates.timer.
// - On the OSD/OS image a new one goes to osdos-system.socket, where
//   osdos-stop (scripts/install.sh) sets it as root (launcher API 10):
//   "time-zone <zone>", "keyboard <layout>", "ssh on" or "ssh off" on a
//   line, "ok" or why not back. SSH only from launcher API 11: the helper
//   is the image's (or install.sh's), not the app's, so an app updated in
//   place over an older image has one that doesn't know it; there the row
//   shows what systemd has and says why it can't be changed (sshOff).
//   The firewall, "firewall on" or "firewall off", from launcher API 12
//   alone, likewise (firewallOff), and the image's security updates,
//   "security-updates on" or "security-updates off", from launcher API 16
//   alone (securityUpdatesOff). The keyboard where the system has no
//   raspi-config (a PC) from launcher API 13 alone, whose helper sets it
//   without; there one before leaves the row dimmed (keyboardOff).
//   Elsewhere the rows only show what the system has, and SSH, the firewall
//   and the security updates are off.
// - timeZones is every zone the system's time zone database lists by country
//   (zone.tab) and UTC, by name: [{ name, region }], the region what stands
//   before the first slash. keyboards is OSD/OS Setup's list of layouts
//   (schema-extra.json, built into the app), those the system has:
//   [{ name, code }].
// - SSH only runs or doesn't from here: the password, the keys and whether a
//   password logs in are OSD/OS Setup's alone.
class SystemSettings : public QObject {
    Q_OBJECT
    // They can be changed from here: osdos-system.socket is there.
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QString timeZone READ timeZone NOTIFY changed)
    Q_PROPERTY(QString keyboard READ keyboard NOTIFY changed)
    // The layout by its name in the list, else its code.
    Q_PROPERTY(QString keyboardName READ keyboardName NOTIFY changed)
    // Why the keyboard can't be set from here although the time zone can,
    // in a line, or empty: the system has no raspi-config (a PC) and its
    // helper is older than launcher API 13, which sets it without. Empty off
    // the image, as sshOff.
    Q_PROPERTY(QString keyboardOff READ keyboardOff CONSTANT)
    Q_PROPERTY(QVariantList timeZones READ timeZones CONSTANT)
    Q_PROPERTY(QVariantList keyboards READ keyboards CONSTANT)
    // The SSH service enabled (on the image only).
    Q_PROPERTY(bool ssh READ ssh NOTIFY changed)
    // Why SSH can't be turned on or off from here although the rest can, in
    // a line, or empty: the helper is older than SSH (launcher API under
    // 11), or the system has no ssh.service. Empty off the image too, where
    // nothing here can be set (available).
    Q_PROPERTY(QString sshOff READ sshOff CONSTANT)
    // Why nobody could sign in yet although SSH is on, in a line, or empty:
    // the app's user has no key in ~/.ssh/authorized_keys and, as the helper
    // said when SSH was turned on here, no password logs in: the user has
    // none, or (a helper of launcher API 12) sshd's effective
    // PasswordAuthentication is no and no keyboard-interactive through PAM
    // takes one.
    Q_PROPERTY(QString sshNote READ sshNote NOTIFY changed)
    // The firewall enabled (osdos-firewall.service: only the network the
    // device is connected to may connect to it), as systemd has it; on the image, and on a Pi
    // set up with install.sh, which installs it off.
    Q_PROPERTY(bool firewall READ firewall NOTIFY changed)
    // On, for every home network's addresses (Home Networks) rather than only
    // the network connected to (This Network); and whether the two can be told
    // apart here at all: a helper of launcher API 15, whose rules know which
    // network that is. An earlier one's are every home network's.
    Q_PROPERTY(bool firewallHome READ firewallHome NOTIFY changed)
    Q_PROPERTY(bool firewallChoice READ firewallChoice CONSTANT)
    // Why the firewall can't be turned on or off from here although the rest
    // can, in a line, or empty: the helper is older than it (launcher API
    // under 12), or the system has no osdos-firewall.service or no nft.
    // Empty off the image, as sshOff.
    Q_PROPERTY(QString firewallOff READ firewallOff CONSTANT)
    // On, but its rules aren't in force (the unit failed to load them), in a
    // line, or empty.
    Q_PROPERTY(QString firewallNote READ firewallNote NOTIFY changed)
    // The image's security updates on (osdos-security-updates.timer, which
    // takes them daily while the device is idle), as systemd has it.
    Q_PROPERTY(bool securityUpdates READ securityUpdates NOTIFY changed)
    // Why they can't be turned on or off from here although the rest can, in
    // a line, or empty: the helper is older than them (launcher API under
    // 16), the system hasn't them (one set up with install.sh), or it runs
    // from the PC's ISO, which keeps nothing. Empty off the image, as sshOff.
    Q_PROPERTY(QString securityUpdatesOff READ securityUpdatesOff CONSTANT)
    // A change on its way.
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    // How the last change went, in a line, for the help line.
    Q_PROPERTY(QString message READ message NOTIFY messageChanged)
public:
    explicit SystemSettings(QObject *parent = nullptr);

    bool available() const { return m_available; }
    QString timeZone() const { return m_timeZone; }
    QString keyboard() const { return m_keyboard; }
    QString keyboardName() const;
    QString keyboardOff() const { return m_keyboardOff; }
    QVariantList timeZones() const;
    QVariantList keyboards() const;
    bool ssh() const { return m_ssh; }
    QString sshOff() const { return m_sshOff; }
    QString sshNote() const { return m_sshNote; }
    bool firewall() const { return m_firewall; }
    bool firewallHome() const { return m_firewallHome; }
    bool firewallChoice() const { return m_firewallChoice; }
    QString firewallOff() const { return m_firewallOff; }
    QString firewallNote() const { return m_firewallNote; }
    bool securityUpdates() const { return m_securityUpdates; }
    QString securityUpdatesOff() const { return m_securityUpdatesOff; }
    bool busy() const { return m_busy; }
    QString message() const { return m_message; }

    // What the system has now, read again.
    Q_INVOKABLE void refresh();
    // A zone or a layout of the lists, sent to the helper. False when it
    // isn't sent: not available (or, for a layout, keyboardOff), another on
    // its way, not of the list, or the one the system has already.
    Q_INVOKABLE bool setTimeZone(const QString &zone);
    Q_INVOKABLE bool setKeyboard(const QString &code);
    // SSH on (enabled and started) or off (disabled and stopped), sent to
    // the helper. False when it isn't sent: not available (or sshOff),
    // another on its way, or as the system has it already.
    Q_INVOKABLE bool setSsh(bool on);
    // The firewall "on" (enabled and started: the network connected to),
    // "home" (for every home network, where firewallChoice) or "off"
    // (disabled and stopped), sent to the helper, as setSsh().
    Q_INVOKABLE bool setFirewall(const QString &which);
    // The security updates on (their timer enabled and started) or off
    // (disabled and stopped, a run under way told to end after the package
    // it is at), sent to the helper, as setSsh().
    Q_INVOKABLE bool setSecurityUpdates(bool on);
    Q_INVOKABLE void clearMessage();

signals:
    void changed();
    void busyChanged();
    void messageChanged();

private:
    friend class SystemSettingsTest;
    // done and notDone head the message: "Time zone set", "Time zone not
    // set: <why>".
    bool send(const QString &what, const QString &value, const QString &done, const QString &notDone);
    void setMessage(const QString &text);

    bool m_available;
    // OSD/OS Setup's layouts: the app's own copy, or a test's.
    QString m_keyboardsFile;
    QString m_timeZone;
    QString m_keyboard;
    QString m_keyboardOff;
    bool m_ssh = false;
    QString m_sshOff;
    QString m_sshNote;
    // The helper said, as SSH was last turned on here, that no password
    // logs in.
    bool m_sshNoPassword = false;
    bool m_firewall = false;
    bool m_firewallHome = false;
    bool m_firewallChoice = false;
    QString m_firewallOff;
    QString m_firewallNote;
    bool m_securityUpdates = false;
    QString m_securityUpdatesOff;
    bool m_busy = false;
    QString m_message;
    mutable std::optional<QVariantList> m_timeZones;
    mutable std::optional<QVariantList> m_keyboards;
};
