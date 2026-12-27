#pragma once
#include "NfcDriver.h"
#include "SerialPort.h"

#include <QByteArray>
#include <QElapsedTimer>
#include <QHash>
#include <QSet>

// PN532 over USB serial.
//
// This is the portable path: a PN532 USB module is the chip behind a
// CH340/CP210x/FTDI USB-serial bridge, so it needs no daemon and no driver
// package — only the usb-serial kernel module every distro already ships, plus
// read/write permission on the device node. That is what makes it work on an
// immutable distro like SteamOS, where the PC/SC stack (libpcsclite client →
// host pcscd → CCID driver) cannot be installed.
//
// Speaks the PN532 UART protocol directly rather than going through libnfc.
// Zaparoo reached the same conclusion in Core v2.6.0, replacing their libnfc
// PN532 driver with a native one to get rid of the C library dependency.
class Pn532SerialDriver : public NfcDriver {
public:
    QString id() const override { return QStringLiteral("pn532"); }
    bool ensureConnected() override;
    QString deviceName() const override { return m_deviceName; }
    // A port found that the user has no permission on: "No access to
    // /dev/ttyUSB0: run scripts/setup-nfc-reader.sh". Empty otherwise.
    QString problem() const override;
    QString pollUid(bool &ok) override;
    void close() override;

protected:
    // The ports to probe (SerialPort::enumerateCandidates()); a test's own.
    virtual QList<SerialPortInfo> candidates() const { return SerialPort::enumerateCandidates(); }
    // How long a port that didn't answer is left alone before it is tried again.
    virtual qint64 retryAfterMs() const { return 10000; }

private:
    // Wake the chip and confirm it answers GetFirmwareVersion. This is the
    // handshake that promotes a candidate port to "this really is a PN532".
    bool probe(const QString &path);
    bool configure();
    // Whether the probe of `path` just made found it refused for want of
    // permission (m_denied), said as a warning the first time.
    bool denied(const QString &path);

    // One command/response exchange: frame `cmd` + `params`, write it, consume
    // the ACK, then read the response frame and verify it answers `cmd`.
    // `response` receives the payload with TFI and the command byte stripped.
    bool transceive(quint8 cmd, const QByteArray &params, QByteArray &response, int timeoutMs = 600);

    SerialPort m_port;
    QString m_deviceName;

    // Ports that opened but failed the firmware handshake. Without this, a
    // device that merely shares a USB-serial bridge chip with a PN532 gets
    // reopened on every detection pass, which for an Arduino-class board means
    // a reset every couple of seconds. A reader can miss a handshake too (it
    // is still starting as the app does), so a port is tried kMaxTries times in
    // all, retryAfterMs() apart, and then left alone. Entries are dropped once
    // the port stops being enumerated, so unplugging and replugging retries
    // cleanly.
    struct Unanswered {
        int           tries = 0;
        QElapsedTimer since;
    };
    static constexpr int kMaxTries = 3;
    QHash<QString, Unanswered> m_unanswered;
    void unanswered(const QString &path);
    // Whether `path` is to be left alone at this pass.
    bool rejected(const QString &path) const;

    // Ports that had a reader on them since they were plugged in. One that
    // stops answering for a moment is looked for on each pass until it does,
    // however often that fails: it is known to be a reader.
    QSet<QString> m_readers;

    // Ports open() refused for want of permission (EACCES, EPERM). Not
    // rejected: nothing was opened, so nothing was disturbed, and each pass
    // tries them again, so the reader is picked up once the user has access
    // (scripts/setup-nfc-reader.sh's udev rule), with no restart. Those said
    // in the log, once each while they stay plugged in.
    QSet<QString> m_denied;
    QSet<QString> m_deniedSaid;
};
