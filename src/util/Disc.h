#pragma once

#include "LegacyNames.h"

#include <QFileInfo>
#include <QString>

// OSD/OS for a PC run from its ISO (os/pc/iso.sh), installed to no disk yet:
// its system is in memory, a quarter of it at the most, and what is written
// there goes with it once the PC is off.
namespace disc {

// Where the ISO is mounted, and the system on it.
inline bool running() {
    return QFileInfo::exists(legacy::env("RUN_DIR", QStringLiteral("/run"))
                             + QStringLiteral("/osdos-iso/osdos/system.squashfs"));
}

} // namespace disc
