#include "Board.h"
#include "LegacyNames.h"

#include <QFile>

namespace board {

QString model() {
    static const QString cached = [] {
        QString m = legacy::env("BOARD_MODEL");
        if (m.isEmpty()) {
            // NUL-terminated, as device tree strings are.
            QFile f(QStringLiteral("/proc/device-tree/model"));
            if (f.open(QIODevice::ReadOnly))
                m = QString::fromLatin1(f.readAll()).remove(QChar('\0')).trimmed();
        }
        return m;
    }();
    return cached;
}

Family familyOf(const QString &model) {
    // A Compute Module by the Pi it is the chip of ("Raspberry Pi Compute
    // Module 4 Rev 1.0").
    QString m = model;
    if (isComputeModuleModel(m))
        m.replace(QLatin1String("Raspberry Pi Compute Module "), QLatin1String("Raspberry Pi "));
    if (m.startsWith(QLatin1String("Raspberry Pi 5")))
        return Family::Pi5;
    if (m.startsWith(QLatin1String("Raspberry Pi 4")))
        return Family::Pi4;
    if (m.startsWith(QLatin1String("Raspberry Pi 3")))
        return Family::Pi3;
    return Family::Other;
}

bool isComputeModuleModel(const QString &model) {
    return model.startsWith(QLatin1String("Raspberry Pi Compute Module "));
}

Family family() {
    return familyOf(model());
}

bool isComputeModule() {
    return isComputeModuleModel(model());
}

bool isKeyboard() {
    const QString m = model();
    return m.startsWith(QLatin1String("Raspberry Pi 400"))
        || m.startsWith(QLatin1String("Raspberry Pi 500"));
}

int gpuPowerOf(Family family, bool armBoard) {
    if (family == Family::Pi3 || family == Family::Pi4)
        return 0;
    return armBoard ? 1 : 2;
}

int gpuPower() {
#if defined(Q_OS_MACOS) || !(defined(Q_PROCESSOR_ARM))
    return gpuPowerOf(family(), false);
#else
    return gpuPowerOf(family(), true);
#endif
}

} // namespace board
