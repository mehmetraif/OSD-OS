#include "NvidiaDriver.h"
#include "util/FileText.h"
#include "util/LegacyNames.h"
#include "util/RootRequest.h"

#include <QJsonObject>

namespace {

const QString kStem = QStringLiteral("gpu");
// Signing unpacks and packs the driver's modules, some 90 MB, on the PC.
constexpr int kTimeoutMs = 180 * 1000;

} // namespace

NvidiaDriver::NvidiaDriver(QObject *parent) : QObject(parent) {
    if (!rootrequest::available(kStem, 0))
        return;
    QJsonObject status;
    filetext::readJsonObject(legacy::env("RUN_DIR", QStringLiteral("/run")) + QStringLiteral("/osdos-gpu/status"),
                             &status);
    m_available = !status.value(QLatin1String("card")).toString().isEmpty();
    m_state = status.value(QLatin1String("state")).toString();
}

bool NvidiaDriver::setOn(bool on) {
    return ask(on ? QStringLiteral("on") : QStringLiteral("off"));
}

bool NvidiaDriver::approve() {
    return ask(QStringLiteral("approve"));
}

bool NvidiaDriver::ask(const QString &what) {
    if (!m_available || m_busy)
        return false;
    m_busy = true;
    m_message.clear();
    emit changed();
    rootrequest::ask(this, kStem, what.toLatin1(), kTimeoutMs, [this, what](const rootrequest::Answer &answer) {
        m_busy = false;
        if (answer.ok) {
            m_next = what;
            m_password = what == QLatin1String("approve") ? answer.note : QString();
        } else {
            m_message = answer.why;
            qWarning("[NvidiaDriver] %s: %s", qPrintable(what), qPrintable(answer.why));
        }
        emit changed();
    });
    return true;
}
