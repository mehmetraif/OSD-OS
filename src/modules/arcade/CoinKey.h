#pragma once

#include <QtGlobal>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#endif

// The coin key pressed for a game of RetroArch's whose network gamepad isn't
// used (libretro::privateGamepad()): on Windows, the keyboard's 5 (player 1's
// Coin, controllers::arcadeKeysRetroArch()) by its place on the keyboard,
// whatever its layout, and only while RetroArch's own window has the
// keyboard, so that it is never typed into another program. Nowhere else can
// a program press a key for another without the user's leave.
namespace coinkey {

#ifdef Q_OS_WIN
constexpr bool kAvailable = true;

// Pressed or let go; whether it was sent. Let go wherever the keyboard is.
inline bool press(qint64 pid, bool down) {
    if (down) {
        DWORD front = 0;
        GetWindowThreadProcessId(GetForegroundWindow(), &front);
        if (pid <= 0 || qint64(front) != pid)
            return false;
    }
    INPUT input = {};
    input.type = INPUT_KEYBOARD;
    input.ki.wScan = 0x06;   // the top row's 5
    input.ki.dwFlags = KEYEVENTF_SCANCODE | (down ? 0 : KEYEVENTF_KEYUP);
    return SendInput(1, &input, sizeof input) == 1;
}
#else
constexpr bool kAvailable = false;
inline bool press(qint64, bool) { return false; }
#endif

} // namespace coinkey
