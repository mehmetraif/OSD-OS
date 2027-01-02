#pragma once

#include "AtomicFile.h"

#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QSet>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslError>
#include <QString>
#include <QUrl>
#include <memory>

// Which certificate each media server showed, so that no other machine can
// stand in for it.
//
// A server at home seldom has a certificate the system can check: it is its
// own, or a private authority's, or made out to another name. OSD/OS takes
// such a one, as the user has no other way to their films; but taken from
// whoever shows one, on a network shared with others (a hotel's, a cafe's)
// any machine could answer as the server and be handed the token, or the
// password being typed. So, as SSH does for a machine it logs in to, the
// certificate shown at the first connection is kept (server_certificates.json
// in the data folder) and no other is taken after it. A server whose
// certificate the system did check is kept as that: one it can't check is
// refused from then on.
//
// A server's certificate does change (made anew, the server moved): signing in
// again, twice where the sign-in finds another certificate than the one kept,
// or signing out first, keeps the new one. Where it changes too often for that
// (a proxy whose own authority renews it every day), the module's Server
// Certificate on Any takes whatever is shown, as OSD/OS once did for all.
//
// On the GUI thread, as the backends' requests are.
namespace servertrust {

// Why a reply failed, where its certificate was refused: serverlog::why()
// says it in place of the network's words.
inline constexpr char kRefused[] = "certificateRefused";

// Use: a server signed in to, or known. SignIn: one being signed in to. Plex:
// a *.plex.direct address, whose certificate is a public authority's, renewed
// every few months, and which fails only where the system lacks the
// authorities: never kept as its own, only as checked. Leave: one signed out
// of, its token taken back: held to what was kept of it, and nothing kept.
enum class Way { Use, SignIn, Plex, Leave };

struct Entry {
    bool checked = false;            // the system's authorities vouched for it
    QSslCertificate certificate;     // else the one it showed
    bool known() const { return checked || !certificate.isNull(); }
};

struct Store {
    QString path;
    QHash<QString, Entry> servers;
    QSet<QString> any;                      // Server Certificate on Any
    QHash<QString, QByteArray> offered;     // another certificate, shown at a sign-in once
};
inline Store &store() {
    static Store s;
    return s;
}

// A server by its host and port; a plex.direct address by the server's own
// part of it, its first being the machine's address of the day.
inline QString keyOf(const QUrl &url) {
    QString host = url.host().toLower();
    if (host.endsWith(QLatin1String(".plex.direct")) && host.count(QLatin1Char('.')) > 2)
        host = host.section(QLatin1Char('.'), -3);
    return host + QLatin1Char(':') + QString::number(url.port(443));
}

inline QByteArray digestOf(const QSslCertificate &certificate) {
    return certificate.isNull() ? QByteArray() : certificate.digest(QCryptographicHash::Sha256);
}

// The servers kept in a data folder, read once.
inline void open(const QString &dataRoot) {
    Store &s = store();
    const QString path = dataRoot + QStringLiteral("/server_certificates.json");
    if (s.path == path)
        return;
    s = Store();
    s.path = path;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const QJsonObject servers = QJsonDocument::fromJson(file.readAll()).object();
    for (auto it = servers.begin(); it != servers.end(); ++it) {
        Entry entry;
        entry.checked = it.value().toObject().value(QStringLiteral("checked")).toBool();
        entry.certificate = QSslCertificate(
            QByteArray::fromBase64(it.value().toObject().value(QStringLiteral("certificate")).toString().toLatin1()), QSsl::Der);
        if (entry.known())
            s.servers.insert(it.key(), entry);
    }
}

inline void save() {
    const Store &s = store();
    if (s.path.isEmpty())
        return;
    QJsonObject servers;
    for (auto it = s.servers.begin(); it != s.servers.end(); ++it)
        servers.insert(it.key(), it->checked
                                     ? QJsonObject{ { QStringLiteral("checked"), true } }
                                     : QJsonObject{ { QStringLiteral("certificate"),
                                                      QString::fromLatin1(it->certificate.toDer().toBase64()) } });
    writeFileAtomically(s.path, QJsonDocument(servers).toJson(QJsonDocument::Indented),
                        QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

inline Entry entryOf(const QUrl &url) { return store().servers.value(keyOf(url)); }

inline void keep(const QString &key, const Entry &entry) {
    Store &s = store();
    s.offered.remove(key);
    const Entry before = s.servers.value(key);
    if (before.known() && before.checked == entry.checked && digestOf(before.certificate) == digestOf(entry.certificate))
        return;
    s.servers.insert(key, entry);
    save();
}

// Signed out: the next sign-in is the first connection again.
inline void forget(const QUrl &url) {
    Store &s = store();
    s.offered.remove(keyOf(url));
    if (s.servers.remove(keyOf(url)) > 0)
        save();
}

// The module's Server Certificate: whatever is shown taken, and nothing kept.
inline void setAny(const QUrl &url, bool any) {
    if (url.host().isEmpty())
        return;
    if (any)
        store().any.insert(keyOf(url));
    else
        store().any.remove(keyOf(url));
}
inline bool isAny(const QUrl &url) { return store().any.contains(keyOf(url)); }

// What a server on the LAN typically comes with: a self-signed or privately
// issued certificate, or one made out to another name. Never one out of its
// time or taken back.
inline bool mayBeTaken(const QList<QSslError> &errors, Way way) {
    static const QSet<QSslError::SslError> kOwn = {
        QSslError::SelfSignedCertificate,
        QSslError::SelfSignedCertificateInChain,
        QSslError::HostNameMismatch,
        QSslError::UnableToGetLocalIssuerCertificate,
        QSslError::UnableToVerifyFirstCertificate,
    };
    static const QSet<QSslError::SslError> kPlex = {
        QSslError::UnableToGetLocalIssuerCertificate,
        QSslError::UnableToVerifyFirstCertificate,
        QSslError::SelfSignedCertificateInChain,
    };
    const QSet<QSslError::SslError> &taken = way == Way::Plex ? kPlex : kOwn;
    for (const QSslError &e : errors) {
        if (!taken.contains(e.error()))
            return false;
    }
    return !errors.isEmpty();
}

// Whether a certificate the system can't check is taken from the server at
// `url`, `kept` being what was kept of it as the request went out; "" for
// yes, else why not, for the user.
inline QString judge(const QUrl &url, const Entry &kept, const QSslCertificate &shown, Way way) {
    Store &s = store();
    const QString key = keyOf(url);
    if (s.any.contains(key))
        return QString();
    if (way == Way::Plex)
        return kept.checked ? QStringLiteral("The server's certificate can no longer be checked") : QString();
    const QByteArray digest = digestOf(shown);
    if (digest.isEmpty())
        return QStringLiteral("The server showed no certificate");
    if (!kept.known() || (!kept.checked && digestOf(kept.certificate) == digest)) {
        if (way != Way::Leave)
            keep(key, { false, shown });
        return QString();
    }
    if (way == Way::SignIn) {
        if (s.offered.value(key) == digest) {
            keep(key, { false, shown });
            return QString();
        }
        s.offered.insert(key, digest);
        return QStringLiteral("The server's certificate has changed since the last time: "
                              "sign in once more if that is right");
    }
    return QStringLiteral("The server's certificate has changed: sign out and in again if that is right");
}

// A request to a server of the user's, its certificate looked at as above;
// `server` is the host the request is for, so that one a redirect leads to is
// checked as any other on the internet.
inline void watch(QNetworkReply *reply, const QString &server, Way way, const Entry &kept) {
    if (reply->request().url().scheme() != QLatin1String("https"))
        return;
    const auto unchecked = std::make_shared<bool>(false);
    QObject::connect(reply, &QNetworkReply::sslErrors, reply, [=](const QList<QSslError> &errors) {
        *unchecked = true;
        if (reply->url().host() != server || !mayBeTaken(errors, way))
            return;
        const QString refused = judge(reply->url(), kept, reply->sslConfiguration().peerCertificate(), way);
        if (refused.isEmpty()) {
            reply->ignoreSslErrors(errors);
            return;
        }
        qWarning("[ServerTrust] %s: %s", qPrintable(server), qPrintable(refused));
        reply->setProperty(kRefused, refused);
    });
    QObject::connect(reply, &QNetworkReply::encrypted, reply, [=] {
        // The system's authorities vouch for it: kept as that, in place of
        // one of its own kept before.
        if (!*unchecked && way != Way::Leave && reply->url().host() == server && !isAny(reply->url()))
            keep(keyOf(reply->url()), { true, QSslCertificate() });
    });
}
inline void watch(QNetworkReply *reply, const QString &server, Way way) {
    watch(reply, server, way, entryOf(reply->request().url()));
}

// What mpv, which checks no certificate unless told to, is told for a stream
// from `url`: to check it, against the system's authorities for a server they
// vouch for, or against its own certificate where that is self-signed and
// made out to it. None for a server mpv has no way to check (made out to
// another name, a private authority's, Any), which plays as before. `file` is
// where the certificates go for it.
//
// On Linux and the BSDs only, whose Qt and mpv check a chain alike: Windows'
// and the Mac's fetch a certificate missing from a server's chain, which
// mpv's library doesn't, and a server Qt vouches for would play nothing.
inline QStringList mpvArgs(const QUrl &url, const QString &file) {
#if defined(Q_OS_UNIX) && !defined(Q_OS_DARWIN)
    if (url.scheme() != QLatin1String("https") || isAny(url) || file.isEmpty())
        return {};
    const Entry kept = entryOf(url);
    QByteArray pem;
    if (kept.checked) {
        const QList<QSslCertificate> authorities = QSslConfiguration::systemCaCertificates();
        for (const QSslCertificate &authority : authorities)
            pem += authority.toPem();
    } else if (!kept.certificate.isNull() && kept.certificate.isSelfSigned()) {
        QStringList names = kept.certificate.subjectInfo(QSslCertificate::CommonName);
        const auto others = kept.certificate.subjectAlternativeNames();
        if (!others.isEmpty())
            names = others.values();
        if (names.contains(url.host(), Qt::CaseInsensitive))
            pem = kept.certificate.toPem();
    }
    if (pem.isEmpty() || !writeFileAnew(file, pem, QFileDevice::ReadOwner | QFileDevice::WriteOwner))
        return {};
    return { QStringLiteral("--tls-verify=yes"), QStringLiteral("--tls-ca-file=") + file };
#else
    Q_UNUSED(url)
    Q_UNUSED(file)
    return {};
#endif
}

} // namespace servertrust
