#pragma once
#include "NfcDriver.h"

#include <QStringList>

#include <cstdint>

// PC/SC (pcsc-lite on Linux and the BSDs, PCSC.framework on macOS) reader
// driver.
//
// Reads the card UID with the FF CA 00 00 00 "Get Data" pseudo-APDU, which is
// PC/SC-standard rather than vendor-specific, so this works with any CCID
// contactless reader.
//
// SCARDCONTEXT is stored as uintptr_t so this header stays free of PC/SC
// includes and can be included on builds without it.
class PcscDriver : public NfcDriver {
public:
    ~PcscDriver() override;

    QString id() const override { return QStringLiteral("pcsc"); }
    bool ensureConnected() override;
    QString deviceName() const override { return m_readerName; }
    // Whether the reader's name says it is a contactless one. Another may be
    // too, under a name not known here, so it is used where there is no other.
    bool readsNfc() const override;
    QString pollUid(bool &ok) override;
    void close() override;

    // True when PC/SC was compiled in. The QML layer uses this to tell "no
    // reader plugged in" apart from "this build has no PC/SC support".
    static bool compiledIn();

private:
#if defined(OSDOS_NFC_PCSC_AVAILABLE) && defined(Q_OS_UNIX)
    QString findReader();
    bool cardPresent(const QString &readerName);
    QString readCardUid(const QString &readerName);
    uintptr_t m_context = 0;
    // Only so debug logging can report the reader list when it changes rather
    // than on every 500 ms poll.
    QStringList m_lastListedReaders;
#endif
    QString m_readerName;
};
