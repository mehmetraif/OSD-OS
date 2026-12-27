#pragma once
#include <QByteArray>
#include <QFutureWatcher>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

// Google's Widevine, which Netflix and Prime Video play with, for a
// Chromium that comes without it: a Linux distribution's on an x86-64 PC (the
// PC image's, Debian's). It is Google's own program, and OSD/OS ships no copy
// of it: it is downloaded from Google to the user's device the first time one
// of these services opens (WebPlayerBackend::prepare()), as Firefox does,
// from the addresses, both Google's, and with the SHA-512 Mozilla publishes
// for it: the second where the first doesn't have it, as where a network
// blocks one of the two.
//
// It is Chrome's component, unpacked as it comes into
// <data>/widevine/<version>, once for both services, and each browser profile
// is told of it by the file Chromium's own updates of it write there:
//
//     <profile>/WidevineCdm/latest-component-updated-widevine-cdm
//     {"Path":"<data>/widevine/4.10.3112.0"}
//
// Chromium reads it as it starts. A newer one it has fetched since is named
// in that file in its place, which is left alone then; an older one, of a
// version of OSD/OS before, is replaced as the service next opens, and goes
// once no service's profile names it.
class WidevineCdm : public QObject {
    Q_OBJECT
public:
    struct Source {
        QString    version;
        QList<QUrl> urls;    // of the one file, in the order they are asked
        QByteArray sha512;   // in hexadecimal
    };
    // The one this version of OSD/OS brings.
    static Source source();

    // Whether browser, as WebPlayerBackend::browserProgram() has it, is one
    // this is for: a distribution's Chromium on an x86-64 Linux PC, not
    // Google Chrome, Flathub's or a snap, nor one with a copy beside it
    // (Raspberry Pi OS's libwidevinecdm0, a hand-made one).
    static bool wantedBy(const QString &browser);
    // Whether a browser profile names one that is there, of any version.
    static bool isIn(const QString &profile);
    // Whether it names one no older than this one's: install() has nothing to
    // do. An older one that couldn't be replaced does until the app starts
    // again.
    bool isCurrentIn(const QString &profile) const;

    WidevineCdm(const QString &dataRoot, const Source &source, QObject *parent = nullptr);

    // Puts it in a profile, downloading it where it isn't in <data>/widevine
    // yet. finished() follows, never before this has returned; an older one
    // in the profile stays there where this one can't be had, which is no
    // failure: the service plays with it.
    void install(const QString &profile);
    // Gives up on it: no finished() follows.
    void cancel();
    bool running() const { return m_running; }

signals:
    void progress(int percent);
    // "" once it is in the profile, else why not.
    void finished(const QString &why);

private:
    QString folder() const;
    QString part() const;
    // The file from the address after those asked before it; where it can't
    // be had there either, why the first hadn't it is what the user is told.
    void fetch(int index);
    void tryNext(const QString &why);
    void finish(const QString &why);
    void removeOlder() const;

    QString                m_dataRoot;
    Source                 m_source;
    QString                m_profile;
    QNetworkAccessManager *m_nam = nullptr;
    QPointer<QNetworkReply> m_reply;
    int                    m_address = 0;    // the one asked
    QString                m_firstWhy;
    QFutureWatcher<QString> m_unpacking;
    bool                   m_running = false;
    bool                   m_olderKept = false;
};
