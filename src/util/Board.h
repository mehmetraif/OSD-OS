#pragma once
#include <QString>

// The board OSD/OS runs on, as its device tree names it
// (/proc/device-tree/model, e.g. "Raspberry Pi 4 Model B Rev 1.5"); empty off
// a Raspberry Pi. OSDOS_BOARD_MODEL stands in for it, for tests. Read once.
namespace board {

enum class Family { Other, Pi3, Pi4, Pi5 };

QString model();
// The Raspberry Pi generation: the Pi 400 is a Pi 4, the Pi 500 a Pi 5, a
// Compute Module the Pi of its number (its chip: video decode, priorities).
Family family();
// A Compute Module, whose outputs are its carrier board's: no display preset
// is offered for one.
bool isComputeModule();
// The same of a model's name.
Family familyOf(const QString &model);
bool isComputeModuleModel(const QString &model);
// A keyboard model (Pi 400, Pi 500): no composite output of its own.
bool isKeyboard();
// How much its GPU can draw of the menus' effects: 0 a Raspberry Pi 4 or
// older, 1 a Pi 5 or another ARM board, 2 a PC or a Mac.
int gpuPower();
// The same of a board's family, on an ARM board that is no Mac or not.
int gpuPowerOf(Family family, bool armBoard);

} // namespace board
