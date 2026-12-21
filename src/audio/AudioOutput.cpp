#include "AudioOutput.h"
#include "../AppCore.h"
#include "../util/ChildEnvironment.h"
#include "../util/FileText.h"
#include "../util/LegacyNames.h"

#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QThread>
#include <algorithm>
#include <cstring>
#include <optional>

#ifdef Q_OS_LINUX
#include <ctime>
#include <fcntl.h>
#include <sys/ioctl.h>
#include <unistd.h>
#include <sound/asound.h>
#endif

namespace {

// Set by AudioOutput: whether the setting is offered, and the output chosen:
// its card by ALSA id, the device of it chosen apart (-1 for the card's own
// output, as every setting saved before a card's devices were listed apart
// has it), and the name it had then (for while it is unplugged); "" for
// Auto.
bool g_available = false;
QString g_card;
int g_device = -1;
QString g_name;

QString asoundDir() {
    return legacy::env("ASOUND_DIR", QStringLiteral("/proc/asound"));
}

#ifdef Q_OS_LINUX
// A sound server (PipeWire, PulseAudio) picks the card for what plays
// through it, so the setting would do nothing there.
bool soundServer() {
    if (qEnvironmentVariableIsSet("PULSE_SERVER"))
        return true;
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    return !runtime.isEmpty()
        && (QFileInfo::exists(runtime + QStringLiteral("/pipewire-0"))
            || QFileInfo::exists(runtime + QStringLiteral("/pulse/native")));
}
#endif

// The HDMI port a card plays to, the board's HDMI0 or HDMI1, else -1: under
// KMS vc4hdmi0 and vc4hdmi1, under the firmware's display driver (the Pi 4's
// fkms) "bcm2835 HDMI 1" and "bcm2835 HDMI 2".
int hdmiPort(const QString &id, const QString &shortName) {
    static const QRegularExpression kms(QStringLiteral("^vc4hdmi(\\d)$"));
    static const QRegularExpression firmware(QStringLiteral("^bcm2835 HDMI (\\d)$"));
    QRegularExpressionMatch m = kms.match(id);
    if (m.hasMatch())
        return m.captured(1).toInt();
    m = firmware.match(shortName);
    if (m.hasMatch())
        return m.captured(1).toInt() - 1;
    return -1;
}

// A card as /proc/asound/cards has it, on two lines:
//    0 [Headphones     ]: bcm2835_headpho - bcm2835 Headphones
//                         bcm2835 Headphones
struct AlsaCard {
    int index = -1;           // its number: card0 is ALSA's default
    QString id;
    QString driver;           // "USB-Audio" for a USB sound card, "HDA-Intel" for a PC's HD Audio
    QString shortName;
    QList<int> devices;       // its playback devices (pcm<N>p), by number
    bool playback() const { return !devices.isEmpty(); }
};

QList<AlsaCard> alsaCards() {
    QFile f(asoundDir() + QStringLiteral("/cards"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    static const QRegularExpression line(
        QStringLiteral("^\\s*(\\d+)\\s+\\[(\\S+)\\s*\\]:\\s*(\\S*)\\s+-\\s+(.*)$"));
    static const QRegularExpression pcm(QStringLiteral("^pcm(\\d+)p$"));
    QList<AlsaCard> cards;
    const QStringList lines = QString::fromUtf8(f.readAll()).split(QLatin1Char('\n'));
    for (const QString &text : lines) {
        const QRegularExpressionMatch m = line.match(text);
        if (!m.hasMatch())
            continue;
        const QDir card(asoundDir() + QStringLiteral("/card") + m.captured(1));
        QList<int> devices;
        for (const QString &entry : card.entryList({ QStringLiteral("pcm*p") }, QDir::Dirs | QDir::NoDotAndDotDot)) {
            const QRegularExpressionMatch d = pcm.match(entry);
            if (d.hasMatch())
                devices.append(d.captured(1).toInt());
        }
        std::sort(devices.begin(), devices.end());
        cards.append({ m.captured(1).toInt(), m.captured(2), m.captured(3), m.captured(4).trimmed(), devices });
    }
    return cards;
}

// The text of a small file of the kernel's (sysfs), trimmed; "" for none.
QString readSmall(const QString &path) {
    return QString::fromUtf8(filetext::readText(path, 256)).trimmed();
}

// The "key: value" or "key<tabs>value" lines of a file of ALSA's in
// /proc/asound (a device's info, a screen's ELD), by key; none where there
// is no such file.
QHash<QString, QString> procFields(const QString &path) {
    QHash<QString, QString> fields;
    static const QRegularExpression field(QStringLiteral("^([A-Za-z_0-9]+)(?::\\s*|\\s+)(.*)$"));
    const QStringList lines = QString::fromUtf8(filetext::readText(path, 8192)).split(QLatin1Char('\n'));
    for (const QString &text : lines) {
        const QRegularExpressionMatch m = field.match(text.trimmed());
        if (m.hasMatch() && !fields.contains(m.captured(1)))
            fields.insert(m.captured(1), m.captured(2).trimmed());
    }
    return fields;
}

// Whether a card's playback devices are each an output of its own. A PC's
// sound card has several, on one card: HD Audio's analog on device 0, the
// S/PDIF on 1 and its HDMI and DisplayPort ports on 3, 7, 8 and on (Intel's
// "HDA Intel PCH"), SOF's on 3, 4 and 5; or it plays on one other than 0
// (AMD's "HD-Audio Generic" HDMI card): ALSA's default device on the card
// (default:CARD=<id>) is device 0 alone. A card of one device, 0, is an
// output as it is: each of a Pi's (its AV jack, each HDMI port, under KMS
// or the firmware's driver) and a USB card's.
bool devicesApart(const AlsaCard &card) {
    return card.devices.size() > 1 || (card.devices.size() == 1 && card.devices.first() != 0);
}

#ifdef Q_OS_LINUX
// Whether a card can play now. The Pi 5's HDMI (KMS's vc4hdmi0 and
// vc4hdmi1) only while its port shows the picture: vc4-hdmi refuses to be
// opened (error 524) while that HDMI is off, as it is when the picture goes
// out through a JAMMA board, composite or the other port. DRM calls the
// board's HDMI0 and HDMI1 HDMI-A-1 and HDMI-A-2, each "enabled" while it
// has a picture; a port DRM doesn't list is taken to play, as is any other
// card.
bool playsNow(const AlsaCard &card) {
    if (!card.playback())
        return false;
    const int port = hdmiPort(card.id, card.shortName);
    if (port < 0 || !card.id.startsWith(QLatin1String("vc4hdmi")))
        return true;
    const QDir drm(legacy::env("DRM_DIR", QStringLiteral("/sys/class/drm")));
    const QStringList connectors = drm.entryList({ QStringLiteral("card*-HDMI-A-%1").arg(port + 1) },
                                                 QDir::Dirs | QDir::NoDotAndDotDot);
    return connectors.isEmpty()
        || std::any_of(connectors.cbegin(), connectors.cend(), [&drm](const QString &connector) {
               return readSmall(drm.filePath(connector + QStringLiteral("/enabled"))) == QLatin1String("enabled");
           });
}

// Whether ALSA's default card is set outside OSD/OS: ALSA_CARD (or
// ALSA_PCM_CARD) in OSD/OS's own environment, or an ALSA configuration, the
// system's (/etc/asound.conf, where INSTALL.md sets it) or the user's
// (~/.asoundrc, ~/.config/alsa/asoundrc). OSDOS_ALSA_CONFIG stands in for
// those files, for tests.
bool defaultSetElsewhere() {
    if (qEnvironmentVariableIsSet("ALSA_CARD") || qEnvironmentVariableIsSet("ALSA_PCM_CARD"))
        return true;
    if (legacy::envIsSet("ALSA_CONFIG"))
        return QFileInfo::exists(legacy::env("ALSA_CONFIG"));
    QString config = qEnvironmentVariable("XDG_CONFIG_HOME");
    if (config.isEmpty())
        config = QDir::homePath() + QStringLiteral("/.config");
    const QStringList files { QStringLiteral("/etc/asound.conf"), QDir::homePath() + QStringLiteral("/.asoundrc"),
                              config + QStringLiteral("/alsa/asoundrc") };
    return std::any_of(files.cbegin(), files.cend(), [](const QString &file) { return QFileInfo::exists(file); });
}

// Whether ALSA's jack of an HDMI or DisplayPort device of a card is on: a
// screen on its port that has said what sound it takes. The HD Audio driver
// has one for each such device, named for it ("HDMI/DP,pcm=3 Jack"; an
// older ASoC driver's "HDMI/DP, pcm=3 Jack"), which follows the port the
// driver gives that device, as no file of /proc/asound says. Read from the
// card's control device, as alsa-lib would; nothing where that can't be
// read, nor for a test's cards (OSDOS_ASOUND_DIR), which are not the
// system's.
std::optional<bool> jackOn(int card, int device) {
    if (legacy::envIsSet("ASOUND_DIR"))
        return std::nullopt;
    const QByteArray path = QStringLiteral("/dev/snd/controlC%1").arg(card).toLocal8Bit();
    const int fd = ::open(path.constData(), O_RDONLY | O_CLOEXEC);
    if (fd < 0)
        return std::nullopt;
    std::optional<bool> on;
    for (const char *name : { "HDMI/DP,pcm=%1 Jack", "HDMI/DP, pcm=%1 Jack" }) {
        snd_ctl_elem_value value;
        std::memset(&value, 0, sizeof value);
        value.id.iface = SNDRV_CTL_ELEM_IFACE_CARD;
        const QByteArray control = QString::fromLatin1(name).arg(device).toLatin1();
        std::strncpy(reinterpret_cast<char *>(value.id.name), control.constData(), sizeof value.id.name - 1);
        if (::ioctl(fd, SNDRV_CTL_IOCTL_ELEM_READ, &value) == 0) {
            on = value.value.integer.value[0] != 0;
            break;
        }
    }
    ::close(fd);
    return on;
}
#endif

// The HDMI and DisplayPort devices of a card (hdmi, by number, in order)
// that have a screen on them that takes sound. By ALSA's jacks (jackOn())
// where the card has them; else by the screens' ELD in /proc/asound
// (eld#<codec>.<n>: monitor_present 1 and eld_valid 1), each port's in the
// order of the ports, on the device of the same place among the HDMI ones,
// as the driver gives a port its device while that one is free (the first
// port HDMI 0, device 3 on Intel's). A port's second and later screens,
// over DisplayPort's daisy chain (codec_dev_id above 0), are left out.
QList<int> screens(const AlsaCard &card, const QList<int> &hdmi) {
    QList<int> found;
#ifdef Q_OS_LINUX
    bool jacks = false;
    for (int device : hdmi) {
        const std::optional<bool> on = jackOn(card.index, device);
        jacks = jacks || on.has_value();
        if (on.value_or(false))
            found.append(device);
    }
    if (jacks)
        return found;
#endif
    const QDir dir(asoundDir() + QStringLiteral("/card%1").arg(card.index));
    static const QRegularExpression eld(QStringLiteral("^eld#(\\d+)\\.(\\d+)$"));
    QList<std::pair<std::pair<int, int>, QString>> ports;
    for (const QString &entry : dir.entryList({ QStringLiteral("eld#*") }, QDir::Files)) {
        const QRegularExpressionMatch m = eld.match(entry);
        if (m.hasMatch())
            ports.append({ { m.captured(1).toInt(), m.captured(2).toInt() }, dir.filePath(entry) });
    }
    std::sort(ports.begin(), ports.end());
    int place = 0;
    for (const auto &port : ports) {
        const QHash<QString, QString> fields = procFields(port.second);
        bool ok = false;
        const int chained = fields.value(QStringLiteral("codec_dev_id")).toInt(&ok, 0);
        if (ok && chained > 0)
            continue;
        if (fields.value(QStringLiteral("monitor_present")) == QLatin1String("1")
            && fields.value(QStringLiteral("eld_valid")) == QLatin1String("1") && place < hdmi.size())
            found.append(hdmi.at(place));
        ++place;
    }
    return found;
}

// Whether a USB device is a keyboard or a pointer with a microphone, not a
// sound card: a remote's receiver whose voice key records (an air mouse's,
// XING WEI's 1915:1025), or a keyboard's. Its sound interface is an input
// alone, and it has a boot keyboard's or a boot mouse's interface (HID, class
// 03, subclass 01, protocol 01 or 02), which no sound card has: a USB sound
// adapter's buttons are a Consumer Control interface (protocol 00). `device`
// is its folder in /sys/bus/usb/devices ("1-1.3").
bool keyboardOrPointer(const QDir &devices, const QString &device) {
    const QStringList interfaces = devices.entryList({ device + QStringLiteral(":*") },
                                                     QDir::Dirs | QDir::NoDotAndDotDot);
    return std::any_of(interfaces.cbegin(), interfaces.cend(), [&devices](const QString &entry) {
        const QString protocol = readSmall(devices.filePath(entry + QStringLiteral("/bInterfaceProtocol")));
        return readSmall(devices.filePath(entry + QStringLiteral("/bInterfaceClass"))) == QLatin1String("03")
               && readSmall(devices.filePath(entry + QStringLiteral("/bInterfaceSubClass"))) == QLatin1String("01")
               && (protocol == QLatin1String("01") || protocol == QLatin1String("02"));
    });
}

// Whether ALSA's card is a keyboard's or a pointer's microphone
// (keyboardOrPointer()), by the USB device ALSA says it is (its usbid,
// "1915:1025").
bool microphoneOfAnInputDevice(const AlsaCard &card) {
    const QString usbid = readSmall(asoundDir() + QStringLiteral("/card%1/usbid").arg(card.index));
    if (usbid.isEmpty())
        return false;
    const QDir devices(legacy::env("USB_DEVICES_DIR", QStringLiteral("/sys/bus/usb/devices")));
    const QStringList entries = devices.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    return std::any_of(entries.cbegin(), entries.cend(), [&devices, &usbid](const QString &device) {
        return !device.contains(QLatin1Char(':'))
               && readSmall(devices.filePath(device + QStringLiteral("/idVendor"))) + QLatin1Char(':')
                          + readSmall(devices.filePath(device + QStringLiteral("/idProduct")))
                      == usbid
               && keyboardOrPointer(devices, device);
    });
}

// The USB devices plugged in that have a sound interface (class 01), by
// their product names, as the kernel lists them, whether ALSA made a card of
// them or not; and whether a driver (the kernel's snd-usb-audio) took one of
// their sound interfaces, which it does by itself when it is there. A
// keyboard or a remote with a microphone is none (keyboardOrPointer()).
struct UsbSoundDevice {
    QString name;
    bool driven = false;
};
QList<UsbSoundDevice> usbSoundDevices() {
    const QDir devices(legacy::env("USB_DEVICES_DIR", QStringLiteral("/sys/bus/usb/devices")));
    QList<UsbSoundDevice> found;
    // A device's interfaces are "<device>:<configuration>.<interface>"; a
    // driver bound to one is its "driver" link.
    for (const QString &entry : devices.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (!entry.contains(QLatin1Char(':'))
            || readSmall(devices.filePath(entry + QStringLiteral("/bInterfaceClass"))) != QLatin1String("01"))
            continue;
        const QString device = entry.section(QLatin1Char(':'), 0, 0);
        if (keyboardOrPointer(devices, device))
            continue;
        const QString product = readSmall(devices.filePath(device + QStringLiteral("/product")));
        const QString name = product.isEmpty() ? device : product;
        const bool driven = QFileInfo(devices.filePath(entry + QStringLiteral("/driver"))).isSymLink()
                            || QFileInfo::exists(devices.filePath(entry + QStringLiteral("/driver")));
        auto it = std::find_if(found.begin(), found.end(), [&name](const UsbSoundDevice &d) { return d.name == name; });
        if (it == found.end())
            found.append({ name, driven });
        else
            it->driven = it->driven || driven;
    }
    return found;
}

// The USB devices plugged in whose product names say they are for sound
// ("USB Audio"), whatever interfaces they show. Asked when none shows a sound
// interface: some adapters show their buttons' (HID) alone while nothing is
// in their jack, Realtek's USB Audio (0bda:4ef0) among them.
QStringList usbSoundNames() {
    const QDir devices(legacy::env("USB_DEVICES_DIR", QStringLiteral("/sys/bus/usb/devices")));
    QStringList names;
    for (const QString &device : devices.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (device.contains(QLatin1Char(':')))
            continue;
        const QString product = readSmall(devices.filePath(device + QStringLiteral("/product")));
        if ((product.contains(QLatin1String("audio"), Qt::CaseInsensitive)
             || product.contains(QLatin1String("sound"), Qt::CaseInsensitive))
            && !names.contains(product))
            names.append(product);
    }
    return names;
}

// Whether the Pi's power is too low, which can keep USB devices from coming
// up, as a sentence: since it started (its firmware's get_throttled, bit 16,
// or bit 0 for now), or, where the kernel no longer has that file (6.12 on),
// now (the rpi_volt hwmon's alarm, which says only what its last look saw).
// "" for neither, and where there is no such file (not a Pi).
QString underVoltage() {
    const QDir platform(legacy::env("PLATFORM_DIR", QStringLiteral("/sys/devices/platform")));
    for (const QString &soc : platform.entryList({ QStringLiteral("soc*") }, QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QDir socDir(platform.filePath(soc));
        for (const QString &fw : socDir.entryList({ QStringLiteral("*firmware") }, QDir::Dirs | QDir::NoDotAndDotDot)) {
            bool ok = false;
            const uint flags = readSmall(socDir.filePath(fw + QStringLiteral("/get_throttled"))).toUInt(&ok, 16);
            if (ok)
                return flags & 0x10001 ? QStringLiteral("The Pi's power has dropped too low since it started") : QString();
        }
    }
    const QDir hwmon(legacy::env("HWMON_DIR", QStringLiteral("/sys/class/hwmon")));
    for (const QString &entry : hwmon.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (readSmall(hwmon.filePath(entry + QStringLiteral("/name"))) == QLatin1String("rpi_volt"))
            return readSmall(hwmon.filePath(entry + QStringLiteral("/in0_lcrit_alarm"))) == QLatin1String("1")
                       ? QStringLiteral("The Pi's power is too low") : QString();
    }
    return QString();
}

// What Settings offers and a player is given: a card (each of a Pi's, a USB
// card), or a device of a card whose devices are outputs apart
// (devicesApart()).
struct Output {
    QString card;              // the card's ALSA id
    int device = -1;           // the device, where it is given apart; -1 for the card's own
    // The ALSA device that device plays through, "" for the card's own:
    // HD Audio's HDMI and DisplayPort through ALSA's hdmi: device
    // ("hdmi:CARD=PCH,DEV=0" for device 3), which its card file has for
    // each, in their order, and which switches the port's IEC958 output on
    // and marks what it sends as sound; any other through plughw
    // ("plughw:CARD=PCH,DEV=1"), which converts what the device can't take.
    QString pcm;
    QString label;             // its name in Settings
    QString autoLabel;         // what Auto says while it plays through it: "Auto (HDMI 0, HDA Intel PCH)"
    bool cardOwn = false;      // what a setting of the card alone (no device) is: device 0, else the card's first
    bool screen = false;       // an HDMI or DisplayPort device with a screen on it that takes sound (screens())
    bool plays = false;        // it can play now (playsNow(): a Pi 5's HDMI only with the picture)
};

// ALSA's hdmi: devices of an HD Audio card, by the devices they open: the
// driver numbers its HDMI and DisplayPort devices 3, 7, 8, then on from 9,
// and alsa-lib's HDA-Intel.conf names them hdmi:…,DEV=0 to 10 in that order.
int hdaHdmiIndex(int device) {
    static const QList<int> devices { 3, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16 };
    return devices.indexOf(device);
}

// The cards' outputs, in ALSA's order (a card's devices by number), each by
// its name in Settings, those that can't play now among them (plays).
QList<Output> outputs(const QList<AlsaCard> &all) {
    QList<Output> found;
    int hdmiCards = 0;
    for (const AlsaCard &card : all) {
        if (card.playback() && !devicesApart(card) && hdmiPort(card.id, card.shortName) >= 0)
            ++hdmiCards;
    }
    QStringList labels;
    for (const AlsaCard &card : all) {
        if (!card.playback())
            continue;
#ifdef Q_OS_LINUX
        const bool cardPlays = playsNow(card);
#else
        const bool cardPlays = true;
#endif
        if (!devicesApart(card)) {
            QString label;
            const int hdmi = hdmiPort(card.id, card.shortName);
            if (card.id == QLatin1String("Headphones") && card.shortName.startsWith(QLatin1String("bcm2835")))
                label = QStringLiteral("AV Jack");
            else if (hdmi >= 0)
                label = hdmiCards > 1 ? QStringLiteral("HDMI %1").arg(hdmi) : QStringLiteral("HDMI");
            else
                label = card.shortName.isEmpty() ? card.id : card.shortName;
            // Two of the same make: told apart by their ids.
            if (labels.contains(label))
                label += QStringLiteral(" (%1)").arg(card.id);
            labels.append(label);
            Output output;
            output.card = card.id;
            output.label = label;
            output.autoLabel = QStringLiteral("Auto (%1)").arg(label);
            output.cardOwn = true;
            output.plays = cardPlays;
            found.append(output);
            continue;
        }

        // Each device by ALSA's name for it, as aplay -l has it, shorter:
        // HDMI and DisplayPort by their number ("HDMI 0"; SOF's "HDMI1 (*)"
        // as "HDMI 1"), the codec's analog and S/PDIF outputs ("ALC892
        // Analog", "ALC892 Digital") as Analog and Digital; two of one name
        // on a card by ALSA's whole name; then the card's name.
        static const QRegularExpression hdmiName(QStringLiteral("\\b(HDMI|DisplayPort|DP)\\s*(\\d*)\\b"),
                                                 QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression analog(QStringLiteral("\\bAnalog\\b"), QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression digital(QStringLiteral("\\b(Digital|IEC958|S/?PDIF)\\b"),
                                                QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression any(QStringLiteral("\\s*\\(\\*\\)$"));
        struct Device {
            int number;
            QString alsaName;
            QString name;
            bool hdmi;
        };
        QList<Device> devices;
        QList<int> hdmi;
        for (int number : card.devices) {
            const QHash<QString, QString> info = procFields(asoundDir() + QStringLiteral("/card%1/pcm%2p/info")
                                                                              .arg(card.index).arg(number));
            QString alsaName = info.value(QStringLiteral("id"));
            if (alsaName.isEmpty())
                alsaName = info.value(QStringLiteral("name"));
            alsaName.remove(any);
            QString name;
            const QRegularExpressionMatch port = hdmiName.match(alsaName);
            if (port.hasMatch()) {
                const QString kind = port.captured(1).compare(QLatin1String("HDMI"), Qt::CaseInsensitive) == 0
                                         ? QStringLiteral("HDMI") : QStringLiteral("DisplayPort");
                name = port.captured(2).isEmpty() ? kind : kind + QLatin1Char(' ') + port.captured(2);
                hdmi.append(number);
            } else if (analog.match(alsaName).hasMatch()) {
                name = QStringLiteral("Analog");
            } else if (digital.match(alsaName).hasMatch()) {
                name = QStringLiteral("Digital");
            } else {
                name = alsaName;
            }
            devices.append({ number, alsaName, name, port.hasMatch() });
        }
        const auto settle = [&devices](const auto &otherwise) {
            QStringList names;
            for (const Device &device : devices)
                names.append(device.name);
            for (Device &device : devices) {
                if (device.name.isEmpty() || names.count(device.name) > 1)
                    device.name = otherwise(device);
            }
        };
        settle([](const Device &device) { return device.alsaName; });
        settle([](const Device &device) { return QStringLiteral("Device %1").arg(device.number); });
        const QList<int> withScreen = screens(card, hdmi);
        const QString cardName = card.shortName.isEmpty() ? card.id : card.shortName;
        const bool hasZero = card.devices.contains(0);
        for (const Device &device : devices) {
            QString where = cardName;
            QString label = QStringLiteral("%1 (%2)").arg(device.name, where);
            // Two cards of one name (AMD's HDMI card and its analog one are
            // both "HD-Audio Generic"): told apart by their ids.
            if (labels.contains(label)) {
                where += QStringLiteral(", ") + card.id;
                label = QStringLiteral("%1 (%2)").arg(device.name, where);
            }
            labels.append(label);
            Output output;
            output.card = card.id;
            output.label = label;
            output.autoLabel = QStringLiteral("Auto (%1, %2)").arg(device.name, where);
            output.cardOwn = hasZero ? device.number == 0 : device.number == card.devices.first();
            output.screen = withScreen.contains(device.number);
            output.plays = cardPlays;
            // Device 0 is ALSA's default device on the card: the card's own,
            // as before its devices were listed apart.
            if (device.number != 0) {
                output.device = device.number;
                const int index = device.hdmi && card.driver == QLatin1String("HDA-Intel") ? hdaHdmiIndex(device.number) : -1;
                output.pcm = index >= 0 ? QStringLiteral("hdmi:CARD=%1,DEV=%2").arg(card.id).arg(index)
                                        : QStringLiteral("plughw:CARD=%1,DEV=%2").arg(card.id).arg(device.number);
            }
            found.append(output);
        }
    }
    return found;
}

// Whether an output is the one chosen: its card's, and its device, or the
// card's own for a setting of the card alone (cardOwn), as every setting
// saved before a card's devices were listed apart is.
bool isChosen(const Output &output) {
    if (g_card.isEmpty() || output.card != g_card)
        return false;
    return g_device < 0 ? output.cardOwn : output.device == g_device;
}

// Why Auto gives the output it gives (autoOutput()).
enum class AutoWhy { Default, Screen, DefaultCantPlay };

// On Auto, the output the players are given in place of ALSA's default, by
// its place among outputs; -1 for ALSA's default (nothing given), and with
// none that can play. Nothing while ALSA's default is set elsewhere
// (defaultSetElsewhere()). Else an HDMI or DisplayPort device with a screen
// on it that takes sound, the first: a PC on a TV, whose card0's device 0,
// ALSA's default, is its analog output. Else ALSA's first card, card0, while
// it can play: nothing given where that is its own output, its device 0, or
// its first device where it has no device 0 (AMD's HDMI card as card0),
// which ALSA's default doesn't reach. Else, where card0 can't play, the
// first output that can: a Pi 5's HDMI0 can't while the picture goes out of
// HDMI1, a JAMMA board or composite, and the picture's HDMI or a USB sound
// card plays rather than none.
int autoOutput(const QList<Output> &found, const QList<AlsaCard> &cards, AutoWhy *why = nullptr) {
    AutoWhy reason = AutoWhy::Default;
    int at = -1;
#ifdef Q_OS_LINUX
    if (!defaultSetElsewhere()) {
        const auto screen = std::find_if(found.cbegin(), found.cend(), [](const Output &o) { return o.screen && o.plays; });
        const auto first = std::find_if(cards.cbegin(), cards.cend(), [](const AlsaCard &card) { return card.index == 0; });
        const auto own = first == cards.cend() ? found.cend()
                                               : std::find_if(found.cbegin(), found.cend(), [&first](const Output &o) {
                                                     return o.card == first->id && o.cardOwn;
                                                 });
        if (screen != found.cend()) {
            reason = AutoWhy::Screen;
            at = int(screen - found.cbegin());
        } else if (own != found.cend() && own->plays) {
            reason = AutoWhy::DefaultCantPlay;
            at = own->device < 0 ? -1 : int(own - found.cbegin());
        } else {
            const auto plays = std::find_if(found.cbegin(), found.cend(), [](const Output &o) { return o.plays; });
            reason = AutoWhy::DefaultCantPlay;
            at = plays == found.cend() ? -1 : int(plays - found.cbegin());
        }
    }
#else
    Q_UNUSED(found)
    Q_UNUSED(cards)
#endif
    if (why)
        *why = at < 0 ? AutoWhy::Default : reason;
    return at;
}

// What the players are given now: the output chosen while it is there
// (whether it can play or not); else Auto's (autoOutput()); none, an empty
// card, for ALSA's default. chosen says which; why, Auto's reason.
Output given(bool *chosen = nullptr, AutoWhy *why = nullptr) {
    if (chosen)
        *chosen = false;
    if (why)
        *why = AutoWhy::Default;
    if (!g_available)
        return Output();
    const QList<AlsaCard> cards = alsaCards();
    const QList<Output> found = outputs(cards);
    const auto it = std::find_if(found.cbegin(), found.cend(), isChosen);
    if (it != found.cend()) {
        if (chosen)
            *chosen = true;
        return *it;
    }
    const int at = autoOutput(found, cards, why);
    return at < 0 ? Output() : found.at(at);
}

// Without a USB sound card among those that can play: why, as far as the
// system can tell; "" with one.
QString usbNote(const QList<AlsaCard> &cards) {
    const bool usbCard = std::any_of(cards.cbegin(), cards.cend(), [](const AlsaCard &card) {
        return card.playback() && card.driver == QLatin1String("USB-Audio");
    });
    if (usbCard)
        return QString();
    QString note;
    // ALSA has a USB card, with nothing to play through: an input alone. Not
    // a remote's or a keyboard's microphone, which is no sound card: the
    // remote's receiver read as one plugged in that had no output.
    const auto inputOnly = std::find_if(cards.cbegin(), cards.cend(), [](const AlsaCard &card) {
        return !card.playback() && card.driver == QLatin1String("USB-Audio") && !microphoneOfAnInputDevice(card);
    });
    if (inputOnly != cards.cend()) {
        note = (inputOnly->shortName.isEmpty() ? inputOnly->id : inputOnly->shortName)
               + QStringLiteral(" is plugged in, but it has no output to play through");
    } else {
        const QList<UsbSoundDevice> usb = usbSoundDevices();
        QStringList names, driven;
        for (const UsbSoundDevice &d : usb) {
            names.append(d.name);
            if (d.driven)
                driven.append(d.name);
        }
        const QStringList silent = usb.isEmpty() ? usbSoundNames() : QStringList();
        if (!silent.isEmpty())
            note = silent.join(QStringLiteral(", "))
                   + QStringLiteral(" is plugged in, but shows no sound interface: some adapters show one only"
                                    " when something is in their jack as they are plugged in");
        else if (usb.isEmpty())
            note = QStringLiteral("No USB sound card is plugged in, as far as the system can tell");
        else if (driven.isEmpty())
            note = names.join(QStringLiteral(", "))
                   + QStringLiteral(" is plugged in, but the USB sound driver (snd-usb-audio) didn't take it");
        else
            note = driven.join(QStringLiteral(", "))
                   + QStringLiteral(" is plugged in and the USB sound driver took it, but ALSA made no card of it to play through");
    }
    const QString low = underVoltage();
    if (!low.isEmpty())
        note += QStringLiteral(". ") + low + QStringLiteral(", which can keep USB devices from working");
    // Asked each time Settings builds its row (GUI thread): in the log once
    // for each thing it has to say, not at every opening.
    static QString logged;
    if (note != logged) {
        logged = note;
        qInfo("[AudioOutput] %s", qPrintable(note));
    }
    return note;
}

// mpv's device for an output. A card's own: ALSA's default device on it, the
// card's own where ALSA has one (a USB card's mixes what plays at once, the
// Pi's HDMI wants its samples framed as IEC958), else the card's first
// device, converting. A device apart: its ALSA device (Output::pcm).
QString deviceOf(const Output &output) {
    return output.pcm.isEmpty() ? QStringLiteral("alsa/default:CARD=%1").arg(output.card)
                                : QStringLiteral("alsa/") + output.pcm;
}

// amixer, which sets a card's levels (keepFull()). OSDOS_AMIXER stands in for
// it in tests; without it a test's cards (OSDOS_ASOUND_DIR) get none, as
// they are not the system's.
QString amixer() {
    if (legacy::envIsSet("ASOUND_DIR"))
        return legacy::env("AMIXER");
    return legacy::env("AMIXER", QStringLiteral("amixer"));
}

// amixer on a card ("" for ALSA's default), for a second at most: whether it
// did what it was asked, and what it said.
bool runAmixer(const QString &program, const QString &id, const QStringList &args, QByteArray *output = nullptr) {
    QProcess process;
    process.setProcessEnvironment(childenv::forProgram(program));
    process.start(program, (id.isEmpty() ? QStringList() : QStringList { QStringLiteral("-c"), id }) + args);
    if (!process.waitForFinished(1000)) {
        process.kill();
        process.waitForFinished(500);
        return false;
    }
    if (output)
        *output = process.readAllStandardOutput();
    return process.exitStatus() == QProcess::NormalExit && process.exitCode() == 0;
}

// A card's levels raised, through amixer (keepFull()): on a thread of its
// own, as amixer reads alsa-lib's whole configuration and every control of
// the card (over USB for a USB card), tens of milliseconds, and a second and
// a half when the card doesn't answer, which held the GUI thread at every
// video's start.
void raiseLevels(const QString &program, const QString &id) {
    QByteArray contents;
    if (!runAmixer(program, id, { QStringLiteral("scontents") }, &contents))
        return;
    // amixer's words: a control's line, what it has (p for playback, c for
    // capture, volume and switch without either for both), its playback's
    // range, and each channel's level, raw, in percent and in dB where it
    // gives dB, then on or off.
    static const QRegularExpression head(QStringLiteral("^Simple mixer control '([^']*)',(\\d+)$"),
                                         QRegularExpression::MultilineOption);
    static const QRegularExpression capabilities(QStringLiteral("^\\s*Capabilities:(.*)$"),
                                                 QRegularExpression::MultilineOption);
    static const QRegularExpression limits(QStringLiteral("^\\s*Limits: Playback (-?\\d+) - (-?\\d+)"),
                                           QRegularExpression::MultilineOption);
    static const QRegularExpression level(QStringLiteral("Playback (-?\\d+) \\[(\\d+)%\\](?: \\[(-?\\d+\\.\\d+)dB\\])?"));
    static const QRegularExpression input(
        QStringLiteral("\\b(mic|line|capture|input|loopback|sidetone|monitor|aux|cd|phone|video|beep)\\b"),
        QRegularExpression::CaseInsensitiveOption);
    const QString text = QString::fromUtf8(contents);
    QList<QRegularExpressionMatch> heads;
    for (QRegularExpressionMatchIterator it = head.globalMatch(text); it.hasNext();)
        heads.append(it.next());
    QStringList raised;
    for (int i = 0; i < heads.size(); ++i) {
        const QRegularExpressionMatch &h = heads.at(i);
        const int end = i + 1 < heads.size() ? heads.at(i + 1).capturedStart() : text.size();
        const QString block = text.mid(h.capturedEnd(), end - h.capturedEnd());
        if (input.match(h.captured(1)).hasMatch())
            continue;
        const QStringList has = capabilities.match(block).captured(1).split(QLatin1Char(' '), Qt::SkipEmptyParts);
        const bool volume = has.contains(QLatin1String("pvolume"));
        if ((!volume && !has.contains(QLatin1String("pswitch"))) || has.contains(QLatin1String("cvolume"))
            || has.contains(QLatin1String("cswitch")) || has.contains(QLatin1String("volume"))
            || has.contains(QLatin1String("switch")))
            continue;
        QStringList set;
        if (volume) {
            const QRegularExpressionMatch range = limits.match(block);
            bool low = false, dB = false;
            for (QRegularExpressionMatchIterator it = level.globalMatch(block); it.hasNext();) {
                const QRegularExpressionMatch channel = it.next();
                if (!channel.captured(3).isEmpty()) {
                    dB = true;
                    const bool belowTop = !range.hasMatch()
                                          || channel.captured(1).toLongLong() < range.captured(2).toLongLong();
                    low = low || (channel.captured(3).toDouble() < 0 && belowTop);
                } else {
                    low = low || channel.captured(2).toInt() < 100;
                }
            }
            if (low)
                set.append(dB ? QStringLiteral("0dB") : QStringLiteral("100%"));
        }
        if (block.contains(QLatin1String("[off]")))
            set.append(QStringLiteral("unmute"));
        if (set.isEmpty())
            continue;
        const QString control = QStringLiteral("'%1',%2").arg(h.captured(1), h.captured(2));
        runAmixer(program, id, QStringList { QStringLiteral("-q"), QStringLiteral("sset"), control } + set);
        raised.append(control);
    }
    if (!raised.isEmpty())
        qInfo("[AudioOutput] %s at full level: %s", qPrintable(id.isEmpty() ? QStringLiteral("ALSA's default card") : id),
              qPrintable(raised.join(QStringLiteral(", "))));
}

// A card at its full level as it is given to a player ("" for ALSA's default
// card), as AudioOutput::card() says: an amplifier's knob may be a JAMMA
// board's. Never lower: one set above 0 dB (the AV jack goes to +4 dB, which
// can clip) stays so. A control of an input is left as it is, its capture's
// or its playback's, which plays what comes in (a microphone's, a line
// in's). Once for the players given it within a moment of each other, and
// off the GUI thread (raiseLevels()): the player starts meanwhile, and plays
// into the levels as they rise.
void keepFull(const QString &id) {
    static QString last;
    static QElapsedTimer since;
    if (since.isValid() && id == last && since.elapsed() < 2000)
        return;
    last = id;
    since.start();
    const QString program = amixer();
    if (program.isEmpty())
        return;
    QThread *thread = QThread::create([program, id] { raiseLevels(program, id); });
    thread->setObjectName(QStringLiteral("amixer"));
    QObject::connect(thread, &QThread::finished, thread, &QObject::deleteLater);
    thread->start();
}

QString describe() {
    bool chosen = false;
    AutoWhy why = AutoWhy::Default;
    const Output used = given(&chosen, &why);
    keepFull(used.card);
    // A card by its id, a device apart by its ALSA device.
    const QString name = used.pcm.isEmpty() ? used.card : used.pcm;
    if (chosen)
        return name;
    QString text = used.card.isEmpty()      ? QStringLiteral("ALSA's default card")
                   : why == AutoWhy::Screen ? QStringLiteral("%1, as a screen on it takes sound").arg(name)
                                            : QStringLiteral("%1, as ALSA's default card can't play now").arg(name);
    if (!g_card.isEmpty())
        text += QStringLiteral(", %1 being unplugged")
                    .arg(g_device < 0 ? g_card : QStringLiteral("%1 device %2").arg(g_card).arg(g_device));
    return text;
}

} // namespace

AudioOutput::AudioOutput(AppCore *appCore, QObject *parent)
    : QObject(parent), m_appCore(appCore) {
#ifdef Q_OS_LINUX
    g_available = QFileInfo::exists(asoundDir() + QStringLiteral("/cards")) && !soundServer();
#endif
    if (!g_available)
        return;
    load();
    qInfo("[AudioOutput] Sound through %s", qPrintable(describe()));
    connect(m_appCore, &AppCore::appSettingChanged, this, [this](const QString &key) {
        if (key != QLatin1String("audio_output"))
            return;
        load();
        qInfo("[AudioOutput] Sound through %s", qPrintable(describe()));
        emit cardChanged();
    });
}

bool AudioOutput::available() const {
    return g_available;
}

void AudioOutput::load() {
    const QVariantMap chosen = m_appCore->get_setting(QString(), QStringLiteral("audio_output")).toMap();
    g_card = chosen.value(QStringLiteral("card")).toString();
    // A device chosen apart; device 0 is the card's own output.
    bool numbered = false;
    const int device = chosen.value(QStringLiteral("device")).toInt(&numbered);
    g_device = numbered && device > 0 ? device : -1;
    g_name = chosen.value(QStringLiteral("name")).toString();
}

QVariantMap AudioOutput::settingRow() const {
    const QList<AlsaCard> all = alsaCards();
    const QList<Output> found = outputs(all);
    // Auto names the output it plays through where that isn't ALSA's default.
    const int autoAt = autoOutput(found, all);
    QStringList options { autoAt < 0 ? QStringLiteral("Auto") : found.at(autoAt).autoLabel };
    QVariantList values { QString() };
    QString value = options.first();
    bool plugged = false;
    for (const Output &o : found) {
        options.append(o.label);
        QVariantMap saved { { QStringLiteral("card"), o.card }, { QStringLiteral("name"), o.label } };
        if (o.device >= 0)
            saved.insert(QStringLiteral("device"), o.device);
        values.append(saved);
        if (isChosen(o)) {
            value = o.label;
            plugged = true;
        }
    }
    // Chosen but unplugged: it stays chosen, and comes back into use once it
    // is plugged in again, until another is chosen.
    if (!g_card.isEmpty() && !plugged) {
        value = (g_name.isEmpty() ? g_card : g_name) + QStringLiteral(" (Unplugged)");
        options.append(value);
        QVariantMap saved { { QStringLiteral("card"), g_card }, { QStringLiteral("name"), g_name } };
        if (g_device >= 0)
            saved.insert(QStringLiteral("device"), g_device);
        values.append(saved);
    }
    return { { QStringLiteral("options"), options },
             { QStringLiteral("values"), values },
             { QStringLiteral("value"), value },
             { QStringLiteral("note"), usbNote(all) } };
}

QString AudioOutput::card() {
    if (!g_available)
        return QString();
    const Output output = given();
    keepFull(output.card);
    return output.card;
}

QString AudioOutput::alsaDevice() {
    return given().pcm;
}

QString AudioOutput::mpvDevice() {
    if (!g_available)
        return QString();
    const Output output = given();
    keepFull(output.card);
    return output.card.isEmpty() ? QString() : deviceOf(output);
}

AudioOutput::Player AudioOutput::forPlayer(bool inApp) {
    Player player;
    QStringList &args = player.mpvArgs;
    // Inside the app, where plain ALSA plays (no PipeWire or PulseAudio
    // server): ALSA alone. Left to itself mpv tries PipeWire first, whose
    // library says so in the journal at every video ("pw.conf: can't load
    // config client.conf"), and with ALSA not answering goes on to
    // PulseAudio, JACK and sndio, the app's thread waiting 12 seconds for
    // JACK alone. A process keeps mpv's own order, and its mpv.conf's.
    if (inApp)
        args << alsaAlone();
    if (!g_available)
        return player;
    bool chosen = false;
    const Output output = given(&chosen);
    keepFull(output.card);
    player.card = output.card;
    player.device = output.pcm;
    // On a process's command line only an output chosen, and a device apart,
    // which ALSA's default on its card doesn't reach (Player::mpvArgs).
    if (!output.card.isEmpty() && (inApp || chosen || !output.pcm.isEmpty()))
        args << QStringLiteral("--audio-device=") + deviceOf(output);
    return player;
}

QStringList AudioOutput::mpvArgs(bool inApp) {
    return forPlayer(inApp).mpvArgs;
}

QStringList AudioOutput::alsaAlone() {
    return g_available ? QStringList{ QStringLiteral("--ao=alsa") } : QStringList();
}

bool AudioOutput::hasPlaybackCard() {
#ifdef Q_OS_LINUX
    if (!QFileInfo::exists(asoundDir() + QStringLiteral("/cards")) || soundServer())
        return true;
    const QList<AlsaCard> cards = alsaCards();
    return std::any_of(cards.cbegin(), cards.cend(), playsNow);
#else
    return true;
#endif
}

void AudioOutput::Player::applyTo(QProcessEnvironment &env) const {
    // ALSA's default device ("default") is then on that card, as above.
    if (!card.isEmpty())
        env.insert(QStringLiteral("ALSA_CARD"), card);
    // A device apart, which ALSA's default doesn't reach: SDL's default
    // device (MAME's sound, TAD reComp's and the other recomp programs'),
    // SoX's, and the web player's browser's (scripts/web-player.sh).
    if (!device.isEmpty())
        env.insert(QStringLiteral("AUDIODEV"), device);
}
