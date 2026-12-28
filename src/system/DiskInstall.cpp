#include "DiskInstall.h"
#include "util/FileText.h"
#include "util/LegacyNames.h"
#include "util/RootRequest.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVariantMap>

#include <algorithm>

namespace {

// The helper answers a list once lsblk has read every disk: one asleep takes
// its time to spin up.
constexpr int kTimeoutMs = 30 * 1000;
constexpr int kPollMs = 500;

QString inRun(const QString &path) {
    return legacy::env("RUN_DIR", QStringLiteral("/run")) + path;
}

QString statusFile() {
    return inRun(QStringLiteral("/osdos-disk/status"));
}

} // namespace

DiskInstall::DiskInstall(QObject *parent)
    : QObject(parent), m_available(rootrequest::available(QStringLiteral("disk"), 0)),
      // Where the ISO is mounted, and the system on it.
      m_live(m_available && QFileInfo::exists(inRun(QStringLiteral("/osdos-iso/osdos/system.squashfs")))) {
    m_poll.setInterval(kPollMs);
    connect(&m_poll, &QTimer::timeout, this, &DiskInstall::readStatus);
    // One that runs, or has ended, since this PC was started: the app was
    // started again meanwhile.
    if (m_available)
        readStatus();
}

void DiskInstall::refresh() {
    if (!m_available || m_asking || m_state == QLatin1String("running"))
        return;
    m_asking = true;
    setState(QStringLiteral("listing"));
    rootrequest::ask(this, QStringLiteral("disk"), "list", kTimeoutMs, [this](const rootrequest::Answer &answer) {
        m_asking = false;
        m_disks.clear();
        if (!answer.ok) {
            qWarning("[DiskInstall] the disks weren't listed: %s", qPrintable(answer.why));
            setState(QStringLiteral("ready"), QStringLiteral("The disks couldn't be listed: ") + answer.why);
            return;
        }
        m_disks = QJsonDocument::fromJson(answer.note.toUtf8()).object().value(QLatin1String("disks")).toArray()
                      .toVariantList();
        setState(QStringLiteral("ready"));
    });
}

bool DiskInstall::install(const QString &name, const QString &id) {
    const bool listed = std::any_of(m_disks.cbegin(), m_disks.cend(), [&name, &id](const QVariant &v) {
        const QVariantMap disk = v.toMap();
        return disk.value(QStringLiteral("name")).toString() == name
               && disk.value(QStringLiteral("id")).toString() == id
               && disk.value(QStringLiteral("why")).toString().isEmpty();
    });
    if (!m_available || m_asking || m_state != QLatin1String("ready") || !listed)
        return false;
    m_asking = true;
    m_step = QStringLiteral("Getting the disk ready");
    m_percent = 0;
    m_films = QStringLiteral("none");
    setState(QStringLiteral("running"));
    rootrequest::ask(this, QStringLiteral("disk"),
                     QStringLiteral("install %1 %2").arg(name, id).toLatin1(), kTimeoutMs,
                     [this](const rootrequest::Answer &answer) {
        m_asking = false;
        // Sent and left unanswered, it may be running all the same: its
        // status says.
        if (answer.ok || (answer.sent && !answer.answered)) {
            readStatus();
            m_poll.start();
            return;
        }
        qWarning("[DiskInstall] not installed: %s", qPrintable(answer.why));
        setState(QStringLiteral("failed"), answer.why);
    });
    return true;
}

void DiskInstall::readStatus() {
    QJsonObject status;
    QString why;
    if (!filetext::readJsonObject(statusFile(), &status, &why) || status.isEmpty())
        return;
    m_step = status.value(QLatin1String("step")).toString();
    m_percent = std::clamp(status.value(QLatin1String("percent")).toInt(), 0, 100);
    m_films = status.value(QLatin1String("films")).toString();
    const QString state = status.value(QLatin1String("state")).toString();
    if (state == QLatin1String("running"))
        m_poll.start();
    else
        m_poll.stop();
    setState(state, status.value(QLatin1String("why")).toString());
}

void DiskInstall::setState(const QString &state, const QString &message) {
    m_state = state;
    m_message = message;
    emit changed();
}
