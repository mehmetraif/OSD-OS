#include "SystemSettings.h"
#include "SystemLocale.h"
#include "util/Disc.h"
#include "util/FileText.h"
#include "util/LegacyNames.h"
#include "util/RootRequest.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QVariantMap>

#include <algorithm>

namespace {

// Launcher API 10: osdos-stop sets the time zone and the keyboard, through
// osdos-system.socket.
constexpr int kSystemApi = 10;
// Launcher API 11: its osdos-stop turns SSH on and off too. One before
// answers "nothing this sets": it is the image's, and stays as it was when
// the app is updated in place.
constexpr int kSshApi = 11;
// Launcher API 12: its osdos-stop turns the firewall on and off too.
constexpr int kFirewallApi = 12;
// Launcher API 15: and takes the network connected to, or every home network.
constexpr int kFirewallNetworksApi = 15;
// Launcher API 16: its osdos-stop turns the image's security updates on and
// off too.
constexpr int kSecurityUpdatesApi = 16;
// timedatectl, or raspi-config writing the console's keyboard.
constexpr int kTimeoutMs = 30 * 1000;

// The system's files, under OSDOS_SYSTEM_ROOT for tests.
QString systemRoot() {
    return legacy::env("SYSTEM_ROOT");
}

} // namespace

SystemSettings::SystemSettings(QObject *parent)
    : QObject(parent), m_available(rootrequest::available(QStringLiteral("system"), kSystemApi)),
      m_keyboardsFile(QStringLiteral(":/setup/schema-extra.json")) {
    // The keyboard: raspi-config's on a Pi, and on a PC, which has none, the
    // helper's own from launcher API 13 (rootrequest::kNoRaspiConfigApi).
    if (m_available && !rootrequest::raspiConfigSettings())
        m_keyboardOff = QStringLiteral("The system is older than the app: the keyboard layout can be set here once"
                                       " install.sh is run again");
    if (m_available && legacy::envInt("LAUNCHER_API") < kSshApi)
        m_sshOff = QStringLiteral("The card's system is older than the app: SSH can be set here once it has"
                                  " a new image (or install.sh is run again); OSD/OS Setup's file sets it meanwhile");
    else if (m_available && systemlocale::ssh(systemRoot()) < 0)
        m_sshOff = QStringLiteral("SSH isn't installed on this system");
    if (m_available && legacy::envInt("LAUNCHER_API") < kFirewallApi)
        m_firewallOff = QStringLiteral("The card's system is older than the app: the firewall can be set here once it"
                                       " has a new image (or install.sh is run again)");
    else if (m_available && !QFileInfo::exists(systemRoot() + QStringLiteral("/usr/sbin/nft")))
        m_firewallOff = QStringLiteral("nftables isn't installed on this system");
    else if (m_available && systemlocale::firewall(systemRoot()) < 0)
        m_firewallOff = QStringLiteral("The firewall isn't installed on this system: install.sh installs it");
    m_firewallChoice = m_available && legacy::envInt("LAUNCHER_API") >= kFirewallNetworksApi;
    if (m_available && disc::running())
        m_securityUpdatesOff = QStringLiteral("OSD/OS runs from the disc, which keeps no update: Install to Disk first");
    else if (m_available && legacy::envInt("LAUNCHER_API") < kSecurityUpdatesApi)
        m_securityUpdatesOff = QStringLiteral("The card's system is older than the app: security updates come with a"
                                              " new image");
    else if (m_available && systemlocale::securityUpdates(systemRoot()) < 0)
        m_securityUpdatesOff = QStringLiteral("Only with a newer OSD/OS image: this system has its own way of updating");
    refresh();
}

void SystemSettings::refresh() {
    const QString zone = systemlocale::timeZone(systemRoot());
    const QString layout = systemlocale::keyboard(systemRoot());
    // Off the image SSH is nothing of the app's.
    const bool ssh = m_available && systemlocale::ssh(systemRoot()) == 1;
    // Nobody to sign in: no password logs in, as the helper said (the app's
    // user has none, or sshd takes none), and no key, as the app's user's
    // own files have none.
    const QString note = ssh && m_sshNoPassword && !systemlocale::hasSshKey(QDir::homePath())
                             ? QStringLiteral("No way in yet: give a key, or a password with Password Login,"
                                              " on OSD/OS Setup")
                             : QString();
    // The firewall, as SSH; on but its rules not in force, said so.
    const bool firewall = m_available && systemlocale::firewall(systemRoot()) == 1;
    const bool firewallHome = firewall && (!m_firewallChoice || systemlocale::firewallHome(systemRoot()));
    const QString firewallNote = firewall && !systemlocale::firewallLoaded(systemRoot())
                                     ? QStringLiteral("Its rules aren't loaded: anything can connect for now"
                                                      " (journalctl -u osdos-firewall)")
                                     : QString();
    const bool securityUpdates = m_available && systemlocale::securityUpdates(systemRoot()) == 1;
    if (zone == m_timeZone && layout == m_keyboard && ssh == m_ssh && note == m_sshNote && firewall == m_firewall
        && firewallHome == m_firewallHome && firewallNote == m_firewallNote && securityUpdates == m_securityUpdates)
        return;
    m_timeZone = zone;
    m_keyboard = layout;
    m_ssh = ssh;
    m_sshNote = note;
    m_firewall = firewall;
    m_firewallHome = firewallHome;
    m_firewallNote = firewallNote;
    m_securityUpdates = securityUpdates;
    emit changed();
}

QString SystemSettings::keyboardName() const {
    const QVariantList all = keyboards();
    for (const QVariant &v : all) {
        const QVariantMap layout = v.toMap();
        if (layout.value(QStringLiteral("code")).toString() == m_keyboard)
            return layout.value(QStringLiteral("name")).toString();
    }
    return m_keyboard;
}

// Each country's zones from the time zone database's zone.tab (its third
// column), and UTC where the system has it, by name.
QVariantList SystemSettings::timeZones() const {
    if (m_timeZones)
        return *m_timeZones;
    const QString folder = systemRoot() + QStringLiteral("/usr/share/zoneinfo");
    QStringList names;
    QFile table(folder + QStringLiteral("/zone.tab"));
    if (table.open(QIODevice::ReadOnly | QIODevice::Text)) {
        static const QRegularExpression kZone(QStringLiteral("^[A-Za-z0-9_+-]+(/[A-Za-z0-9_+-]+){0,2}$"));
        while (!table.atEnd()) {
            const QString line = QString::fromUtf8(table.readLine());
            if (line.startsWith(QLatin1Char('#')))
                continue;
            const QString name = line.section(QLatin1Char('\t'), 2, 2).trimmed();
            if (kZone.match(name).hasMatch() && !names.contains(name))
                names << name;
        }
    }
    if (QFileInfo(folder + QStringLiteral("/UTC")).isFile())
        names << QStringLiteral("UTC");
    names.sort(Qt::CaseInsensitive);
    QVariantList zones;
    for (const QString &name : std::as_const(names))
        zones << QVariantMap{ { QStringLiteral("name"), name },
                              { QStringLiteral("region"), name.section(QLatin1Char('/'), 0, 0) } };
    m_timeZones = zones;
    return zones;
}

// OSD/OS Setup's layouts, those with Latin letters ([[name, code], …]), that
// the system has a layout's file for.
QVariantList SystemSettings::keyboards() const {
    if (m_keyboards)
        return *m_keyboards;
    QVariantList layouts;
    QJsonObject extra;
    QString why;
    if (filetext::readJsonObject(m_keyboardsFile, &extra, &why)) {
        const QString folder = systemRoot() + QStringLiteral("/usr/share/X11/xkb/symbols/");
        static const QRegularExpression kCode(QStringLiteral("^[a-z]{2,5}$"));
        const QJsonArray all = extra.value(QLatin1String("keyboards")).toArray();
        for (const QJsonValue &v : all) {
            const QJsonArray pair = v.toArray();
            const QString code = pair.at(1).toString();
            if (kCode.match(code).hasMatch() && QFileInfo(folder + code).isFile())
                layouts << QVariantMap{ { QStringLiteral("name"), pair.at(0).toString() },
                                        { QStringLiteral("code"), code } };
        }
    } else if (!why.isEmpty()) {
        qWarning("[SystemSettings] %s: %s", qPrintable(m_keyboardsFile), qPrintable(why));
    }
    m_keyboards = layouts;
    return layouts;
}

bool SystemSettings::setTimeZone(const QString &zone) {
    const QVariantList all = timeZones();
    const bool listed = std::any_of(all.cbegin(), all.cend(), [&zone](const QVariant &v) {
        return v.toMap().value(QStringLiteral("name")).toString() == zone;
    });
    if (!listed || zone == m_timeZone)
        return false;
    return send(QStringLiteral("time-zone"), zone, QStringLiteral("Time zone set"),
                QStringLiteral("Time zone not set"));
}

bool SystemSettings::setKeyboard(const QString &code) {
    const QVariantList all = keyboards();
    const bool listed = std::any_of(all.cbegin(), all.cend(), [&code](const QVariant &v) {
        return v.toMap().value(QStringLiteral("code")).toString() == code;
    });
    if (!listed || code == m_keyboard || !m_keyboardOff.isEmpty())
        return false;
    return send(QStringLiteral("keyboard"), code, QStringLiteral("Keyboard set"), QStringLiteral("Keyboard not set"));
}

bool SystemSettings::setSsh(bool on) {
    if (!m_sshOff.isEmpty() || on == m_ssh)
        return false;
    return on ? send(QStringLiteral("ssh"), QStringLiteral("on"), QStringLiteral("SSH on"),
                     QStringLiteral("SSH not turned on"))
              : send(QStringLiteral("ssh"), QStringLiteral("off"), QStringLiteral("SSH off"),
                     QStringLiteral("SSH not turned off"));
}

bool SystemSettings::setFirewall(const QString &which) {
    const QString now = !m_firewall ? QStringLiteral("off")
                        : m_firewallChoice && m_firewallHome ? QStringLiteral("home")
                                                             : QStringLiteral("on");
    if (!m_firewallOff.isEmpty() || which == now)
        return false;
    if (which == QLatin1String("off"))
        return send(QStringLiteral("firewall"), which, QStringLiteral("Firewall off"),
                    QStringLiteral("Firewall not turned off"));
    if (which == QLatin1String("on") || (which == QLatin1String("home") && m_firewallChoice))
        return send(QStringLiteral("firewall"), which, QStringLiteral("Firewall on"),
                    m_firewall ? QStringLiteral("Firewall not changed") : QStringLiteral("Firewall not turned on"));
    return false;
}

bool SystemSettings::setSecurityUpdates(bool on) {
    if (!m_securityUpdatesOff.isEmpty() || on == m_securityUpdates)
        return false;
    return on ? send(QStringLiteral("security-updates"), QStringLiteral("on"), QStringLiteral("Security updates on"),
                     QStringLiteral("Security updates not turned on"))
              : send(QStringLiteral("security-updates"), QStringLiteral("off"), QStringLiteral("Security updates off"),
                     QStringLiteral("Security updates not turned off"));
}

// osdos-stop system-setting, as root, behind the socket: which and its value
// on a line, "ok" or why not back.
bool SystemSettings::send(const QString &what, const QString &value, const QString &done, const QString &notDone) {
    if (!m_available || m_busy)
        return false;
    clearMessage();
    m_busy = true;
    emit busyChanged();
    rootrequest::ask(this, QStringLiteral("system"), (what + QLatin1Char(' ') + value).toLatin1(), kTimeoutMs,
                     [this, what, value, done, notDone](const rootrequest::Answer &answer) {
        m_busy = false;
        emit busyChanged();
        // SSH turned on: whether a password can log in, as the helper says
        // ("ok no-password": the app's user has none, or, from launcher API
        // 12, sshd takes none), for sshNote.
        if (answer.ok && what == QLatin1String("ssh") && value == QLatin1String("on"))
            m_sshNoPassword = answer.note == QLatin1String("no-password");
        // As the system has it now, whatever the answer.
        refresh();
        if (answer.ok) {
            setMessage(done);
        } else {
            qWarning("[SystemSettings] %s (%s %s): %s", qPrintable(notDone), qPrintable(what), qPrintable(value),
                     qPrintable(answer.why));
            setMessage(notDone + QStringLiteral(": ") + answer.why);
        }
    });
    return true;
}

void SystemSettings::clearMessage() {
    setMessage(QString());
}

void SystemSettings::setMessage(const QString &text) {
    if (m_message == text)
        return;
    m_message = text;
    emit messageChanged();
}
