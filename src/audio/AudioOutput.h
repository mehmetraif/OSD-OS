#pragma once
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantMap>

class AppCore;
class QProcessEnvironment;

// Settings → Sound → Audio Output: the output OSD/OS plays through, among
// those ALSA has (/proc/asound): the Pi's AV jack, its HDMI, a USB sound
// card, each a card of its own; and a PC's analog, S/PDIF, HDMI and
// DisplayPort outputs, each a device of one card, listed apart. ALSA's own
// default is left as it is; each player is told the output as it starts:
// mpv (a video, Ambient Mode's and Weather's music) with --audio-device,
// every program OSD/OS starts (a web player's browser, a script, MAME,
// RetroArch, those mpvs) with ALSA_CARD in its environment, and a device
// apart with AUDIODEV too, and a video playing behind the menus moves to a
// new one at once (MpvController::followAudioOutput). An output chosen but
// unplugged is passed over until it is back: sound goes as on Auto, where
// ALSA's default plays, or, while that can't (a Pi 5's HDMI without the
// picture), the first output that can, and on a PC the HDMI a screen is on.
// The card given is at its full level (card()): the volume is what it plays
// into, a TV's or an amplifier's knob.
//
// Offered on Linux where nothing between the players and ALSA picks the card
// itself, no PipeWire or PulseAudio server: the OS image, and a PC installed
// with install.sh. OSDOS_ASOUND_DIR stands in for /proc/asound, for tests.
class AudioOutput : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)

public:
    explicit AudioOutput(AppCore *appCore, QObject *parent = nullptr);

    bool available() const;

    // Settings' row, { options, values, value, note }: Auto (naming the
    // output it plays through where that isn't ALSA's default), then each
    // output that can play by its name, and the chosen one marked when it is
    // unplugged. A card of one device is an output (AV Jack, HDMI 0, a USB
    // card by its name); a card of several, or of one other than device 0
    // (a PC's), has each device apart, by ALSA's name for it and the card's:
    // "Analog (HDA Intel PCH)", "HDMI 0 (HDA Intel PCH)". A value is the
    // setting as saved (app.audio_output): "" for Auto, else { card, name },
    // the card's ALSA id and the output's name then, with device, the
    // device's number, for one apart other than device 0. A setting of the
    // card alone, as every one saved before devices were listed apart, is
    // the card's own output: its device 0, else its first. note, for the
    // row's help, without a USB sound card among those that can play: why,
    // as far as the system can tell ("" with one): no USB sound device
    // plugged in, or one plugged in that ALSA made no card of; and the Pi's
    // power having dropped too low, which can keep USB devices from working.
    // OSDOS_USB_DEVICES_DIR, OSDOS_PLATFORM_DIR and OSDOS_HWMON_DIR stand in
    // for /sys/bus/usb/devices, /sys/devices/platform and /sys/class/hwmon,
    // for tests.
    Q_INVOKABLE QVariantMap settingRow() const;

    // The card the players are given, by its ALSA id: the chosen output's
    // while it is plugged in; else Auto's. That is "" for ALSA's default,
    // unless nothing outside OSD/OS sets it (/etc/asound.conf, ~/.asoundrc,
    // ALSA_CARD) and either an HDMI or DisplayPort device has a screen on it
    // that takes sound (a PC on a TV: ALSA's jack for the device, else the
    // screen's ELD in /proc/asound), or ALSA's default can't play now (a
    // Pi 5's HDMI0 without the picture, or a card0 with no device 0): then
    // that HDMI, or the first output that can play, a USB sound card beside
    // a Pi 5 whose picture goes out of a JAMMA board say. "" with none. The
    // card is put at its full level as it is given, through amixer: its
    // playback controls below 0 dB at 0 dB (their top where that is lower,
    // 100% where they give no dB), and on; never lowered, an input's left
    // as they are. OSDOS_AMIXER stands in for amixer, for tests.
    static QString card();
    // The ALSA device the players are given where that is a device apart,
    // which ALSA's default on card() doesn't reach: "hdmi:CARD=PCH,DEV=0"
    // (HD Audio's HDMI and DisplayPort, ALSA's own device for them),
    // "plughw:CARD=PCH,DEV=1" (any other); "" for a card's own output.
    static QString alsaDevice();
    // mpv's --audio-device for it: "alsa/default:CARD=<id>" for a card's own
    // output, "alsa/<alsaDevice()>" for a device apart; else "".
    static QString mpvDevice();
    // What a player about to start is told of the output, worked out once
    // for both: the options its mpv takes and what its environment names.
    struct Player {
        // An output chosen, none on Auto, whose card a process has through
        // ALSA_CARD (applyTo()), so that its mpv.conf's audio-device still
        // applies; a device apart, which ALSA_CARD doesn't reach, chosen or
        // Auto's. inApp, for libmpv, which reads neither: Auto's card too,
        // and ALSA as the only output to try (--ao) where plain ALSA plays.
        QStringList mpvArgs;
        // card(): ALSA_CARD, "" for none.
        QString card;
        // alsaDevice(): AUDIODEV, the device SDL (MAME, the recomp
        // programs), SoX and the web player's browser open, "" for none.
        QString device;
        void applyTo(QProcessEnvironment &env) const;
    };
    static Player forPlayer(bool inApp = false);
    // Its mpvArgs alone.
    static QStringList mpvArgs(bool inApp = false);
    // "--ao=alsa" where plain ALSA plays (no PipeWire or PulseAudio server),
    // nothing elsewhere: for an mpv that reads no mpv.conf (libmpv, the menu
    // music's), so that it tries ALSA alone, not PipeWire first, whose
    // library says in the journal that it has no config each time.
    static QStringList alsaAlone();
    // For a program about to start: ALSA_CARD names the card, AUDIODEV a
    // device apart.
    static void applyTo(QProcessEnvironment &env) { forPlayer().applyTo(env); }
    // Whether there is a card that can play now, as far as ALSA says: false
    // only where ALSA is all there is and it lists none that can (the Pi 5's
    // HDMI counts only while that port shows the picture). A program that
    // can't open one may not start at all (MAME), and is better told to play
    // no sound.
    static bool hasPlaybackCard();

signals:
    // Settings → Sound → Audio Output was saved (another output, or the same again).
    void cardChanged();

private:
    void load();

    AppCore *m_appCore;
};
