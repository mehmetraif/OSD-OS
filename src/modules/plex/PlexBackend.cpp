#include "PlexBackend.h"
#include "../../AppCore.h"
#include "../../util/AtomicFile.h"
#include "../../util/ServerLog.h"
#include "../../util/OffThread.h"
#include "../../util/PlaybackOptions.h"
#include "../../util/RowList.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkRequest>
#include <QNetworkReply>
#include <QSslError>
#include <QUrlQuery>
#include <QCoreApplication>
#include <QSysInfo>
#include <QUuid>
#include <QSet>
#include <QVariantList>
#include <QVariantMap>
#include <QDebug>
#include <QDateTime>
#include <QRandomGenerator>

#include <memory>
#include <utility>

#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/bio.h>

static const QString PLEX_TV = QStringLiteral("https://plex.tv");
static const QString kModuleId = QStringLiteral("com.osdos.plex");

// plex.tv's list of the account's servers, with every kind of connection each
// has (HTTPS, relayed, IPv6), as sign-in, a profile switch and a server found
// again ask for it.
static QUrl serverResourcesUrl() {
    QUrl url(PLEX_TV + "/api/v2/resources");
    QUrlQuery q;
    q.addQueryItem("includeHttps", "1");
    q.addQueryItem("includeRelay", "1");
    q.addQueryItem("includeIPv6", "1");
    url.setQuery(q);
    return url;
}

// Auth logging helpers.  plex.tv issues JWTs while PMS only accepts opaque
// per-server tokens, so "which kind of token did we end up with" is the single
// most useful thing to see in a bug report — and it can be logged safely.
// tokenShape reports the kind and length only, midTail reduces a machine ID to
// its last four characters, which is enough to correlate lines.  Neither ever
// emits credential material; keep it that way if you add call sites.
static QString tokenShape(const QString &t) {
    if (t.isEmpty()) return QStringLiteral("<empty>");
    return QStringLiteral("%1 len=%2")
        .arg(t.startsWith(QLatin1String("eyJ")) ? QStringLiteral("JWT")
                                                : QStringLiteral("opaque"),
             QString::number(t.size()));
}

static QString midTail(const QString &mid) {
    if (mid.isEmpty()) return QStringLiteral("<empty>");
    return QStringLiteral("…") + mid.right(4);
}

// Whether plex.tv itself turned a request down: a 4xx, but for the two that
// ask for another try later (408, 429). No answer, a 5xx or a rate limit says
// nothing of the sign-in.
static bool refused(const QNetworkReply *reply) {
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    return status >= 400 && status < 500 && status != 408 && status != 429;
}

static const QString kPlexTvUnreached = QStringLiteral("PLEX.TV CAN'T BE REACHED: ");

static const QSet<QString> kSupportedLibraryTypes = {"movie", "show", "clip"};

#ifdef Q_OS_MAC
static const QString kPlexPlatform = QStringLiteral("macOS");
#else
static const QString kPlexPlatform = QStringLiteral("Linux");
#endif

// ---------------------------------------------------------------------------
// Construction
// ---------------------------------------------------------------------------

PlexBackend::PlexBackend(const QString &, const QString &dataRoot, AppCore *appCore,
                         QObject *parent)
    : QObject(parent)
    , m_dataRoot(dataRoot)
    , m_appCore(appCore)
    , m_nam(new QNetworkAccessManager(this))
    , m_pollTimer(new QTimer(this))
    , m_trackWait(new QTimer(this))
{
    m_trackWait->setSingleShot(true);
    m_trackWait->setInterval(kTrackWriteWaitMs);
    connect(m_trackWait, &QTimer::timeout, this, &PlexBackend::trackWritesOver);
    m_pollTimer->setInterval(2000);
    connect(m_pollTimer, &QTimer::timeout, this, &PlexBackend::pollPinTick);
    // A reply the server stops sending (a sleeping NAS, Wi-Fi gone) fails
    // after this long without a byte, instead of leaving its view on LOADING.
    m_nam->setTransferTimeout(30000);
}

// ---------------------------------------------------------------------------
// File I/O
// ---------------------------------------------------------------------------

QJsonObject PlexBackend::loadAuth() const {
    const QString path = m_dataRoot + "/plex_auth.json";
    const QFileInfo info(path);
    if (m_authCacheValid && info.exists() && info.lastModified() == m_authCacheModified
            && info.size() == m_authCacheSize)
        return m_authCache;
    m_authCacheValid = false;
    QFile f(path);
    if (f.open(QIODevice::ReadOnly)) {
        QJsonParseError err;
        auto doc = QJsonDocument::fromJson(f.readAll(), &err);
        if (err.error == QJsonParseError::NoError && doc.isObject()) {
            m_authCache = doc.object();
            m_authCacheModified = info.lastModified();
            m_authCacheSize = info.size();
            m_authCacheValid = info.exists();
            return m_authCache;
        }
    }
    return {};
}

bool PlexBackend::saveAuth(const QJsonObject &auth) const {
    m_authCacheValid = false;
    return writeFileAtomically(m_dataRoot + "/plex_auth.json", QJsonDocument(auth).toJson(QJsonDocument::Indented),
                               QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

// ---------------------------------------------------------------------------
// Plex HTTP helpers
// ---------------------------------------------------------------------------

QString PlexBackend::clientId() const {
    if (!m_clientId.isEmpty()) return m_clientId;
    QJsonObject auth = loadAuth();
    QString id = auth["client_identifier"].toString();
    if (id.isEmpty()) {
        id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        QJsonObject a = auth;
        a["client_identifier"] = id;
        saveAuth(a);
    }
    const_cast<PlexBackend*>(this)->m_clientId = id;
    return id;
}

QNetworkRequest PlexBackend::plexRequest(const QUrl &url, const QString &token) const {
    QNetworkRequest req(url);
    req.setRawHeader("Accept", "application/json");
    req.setRawHeader("X-Plex-Client-Identifier", clientId().toLatin1());
    req.setRawHeader("X-Plex-Product", "OSD/OS");
    req.setRawHeader("X-Plex-Version", QCoreApplication::applicationVersion().toLatin1());
    req.setRawHeader("X-Plex-Platform", kPlexPlatform.toLatin1());
    req.setRawHeader("X-Plex-Device", "OSD/OS");
    req.setRawHeader("X-Plex-Device-Name", QSysInfo::machineHostName().toLatin1());
    if (!token.isEmpty())
        req.setRawHeader("X-Plex-Token", token.toLatin1());
    return req;
}

void PlexBackend::ignoreSslErrors(QNetworkReply *reply) {
    connect(reply, &QNetworkReply::sslErrors, reply,
            [reply](const QList<QSslError> &errors) {
        // Only relax verification for Plex's LAN direct addresses. The *.plex.direct
        // wildcard cert is Let's Encrypt-signed but may fail on systems with an
        // incomplete CA bundle (e.g. RPi OS Lite without ca-certificates). Suppress
        // only the chain-verification errors we expect for that host — not globally.
        if (!reply->url().host().endsWith(QStringLiteral(".plex.direct")))
            return;
        static const QSet<QSslError::SslError> kExpected = {
            QSslError::UnableToGetLocalIssuerCertificate,
            QSslError::UnableToVerifyFirstCertificate,
            QSslError::SelfSignedCertificateInChain,
        };
        QList<QSslError> allowed;
        for (const QSslError &e : errors)
            if (kExpected.contains(e.error())) allowed.append(e);
        if (!allowed.isEmpty())
            reply->ignoreSslErrors(allowed);
    });
}

QNetworkReply *PlexBackend::plexGet(const QUrl &url, const QString &token) {
    auto *reply = m_nam->get(plexRequest(url, token));
    ignoreSslErrors(reply);
    return reply;
}

QNetworkReply *PlexBackend::plexPost(const QUrl &url, const QString &token) {
    auto *reply = m_nam->post(plexRequest(url, token), QByteArray{});
    ignoreSslErrors(reply);
    return reply;
}

QNetworkReply *PlexBackend::plexPut(const QUrl &url, const QString &token) {
    auto *reply = m_nam->put(plexRequest(url, token), QByteArray{});
    ignoreSslErrors(reply);
    return reply;
}

QNetworkReply *PlexBackend::plexDelete(const QUrl &url, const QString &token) {
    auto *reply = m_nam->deleteResource(plexRequest(url, token));
    ignoreSslErrors(reply);
    return reply;
}

QNetworkReply *PlexBackend::plexPostJson(const QUrl &url, const QString &token,
                                          const QByteArray &body) {
    QNetworkRequest req = plexRequest(url, token);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    auto *reply = m_nam->post(req, body);
    ignoreSslErrors(reply);
    return reply;
}

// ---------------------------------------------------------------------------
// JWT key management
// ---------------------------------------------------------------------------

QByteArray PlexBackend::generateKeyPair(const QString &keyId, QByteArray *pem) {
    EVP_PKEY_CTX *pctx = EVP_PKEY_CTX_new_id(EVP_PKEY_ED25519, nullptr);
    EVP_PKEY_keygen_init(pctx);
    EVP_PKEY *pkey = nullptr;
    EVP_PKEY_keygen(pctx, &pkey);
    EVP_PKEY_CTX_free(pctx);

    // Private key as PEM
    BIO *bio = BIO_new(BIO_s_mem());
    PEM_write_bio_PrivateKey(bio, pkey, nullptr, nullptr, 0, nullptr, nullptr);
    BUF_MEM *bptr = nullptr;
    BIO_get_mem_ptr(bio, &bptr);
    *pem = QByteArray(bptr->data, static_cast<int>(bptr->length));
    BIO_free(bio);

    // Export 32-byte raw public key for JWK
    size_t pubLen = 32;
    unsigned char pub[32];
    EVP_PKEY_get_raw_public_key(pkey, pub, &pubLen);
    EVP_PKEY_free(pkey);

    QString x = QByteArray(reinterpret_cast<const char*>(pub), 32)
                .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);

    QJsonObject jwk;
    jwk["kty"] = "OKP";
    jwk["crv"] = "Ed25519";
    jwk["x"]   = x;
    jwk["kid"] = keyId;
    jwk["alg"] = "EdDSA";

    QJsonObject body;
    body["jwk"] = jwk;
    return QJsonDocument(body).toJson(QJsonDocument::Compact);
}

bool PlexBackend::savePrivateKey(const QByteArray &pem) const {
    return writeFileAtomically(m_dataRoot + "/plex_key.pem", pem,
                               QFileDevice::ReadOwner | QFileDevice::WriteOwner);
}

QByteArray PlexBackend::loadPrivateKey() const {
    QFile f(m_dataRoot + "/plex_key.pem");
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

EVP_PKEY *PlexBackend::readPrivateKey(const QByteArray &pem) {
    if (pem.isEmpty()) return nullptr;
    BIO *bio = BIO_new_mem_buf(pem.constData(), pem.size());
    EVP_PKEY *pkey = PEM_read_bio_PrivateKey(bio, nullptr, nullptr, nullptr);
    BIO_free(bio);
    return pkey;
}

// ---------------------------------------------------------------------------
// JWT building + signing
// ---------------------------------------------------------------------------

QString PlexBackend::buildDeviceJwt(EVP_PKEY *key, const QString &keyId,
                                     const QString &nonce) const {
    qint64 now = QDateTime::currentSecsSinceEpoch();

    QJsonObject header;
    header["alg"] = "EdDSA";
    header["kid"] = keyId;
    header["typ"] = "JWT";

    QJsonObject payload;
    payload["aud"] = "plex.tv";
    payload["iss"] = clientId();
    payload["iat"] = now;
    payload["exp"] = now + 3600;
    if (!nonce.isEmpty()) {
        payload["nonce"] = nonce;
        payload["scope"] = "username,friendly_name";
    }

    auto b64url = [](const QByteArray &data) {
        return data.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    };

    QByteArray headerB64  = b64url(QJsonDocument(header).toJson(QJsonDocument::Compact));
    QByteArray payloadB64 = b64url(QJsonDocument(payload).toJson(QJsonDocument::Compact));
    QByteArray sigInput   = headerB64 + '.' + payloadB64;

    EVP_MD_CTX *mdctx = EVP_MD_CTX_new();
    EVP_DigestSignInit(mdctx, nullptr, nullptr, nullptr, key);
    size_t sigLen = 64;
    unsigned char sig[64];
    EVP_DigestSign(mdctx, sig, &sigLen,
                   reinterpret_cast<const unsigned char*>(sigInput.constData()), sigInput.size());
    EVP_MD_CTX_free(mdctx);

    QByteArray sigB64 = b64url(QByteArray(reinterpret_cast<const char*>(sig), sigLen));
    return QString::fromLatin1(sigInput + '.' + sigB64);
}

qint64 PlexBackend::jwtExpClaim(const QString &jwt) {
    QStringList parts = jwt.split('.');
    if (parts.size() < 2) return 0;
    QByteArray payload = QByteArray::fromBase64(
        parts[1].toLatin1(),
        QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    QJsonObject obj = QJsonDocument::fromJson(payload).object();
    return static_cast<qint64>(obj["exp"].toDouble());
}

QString PlexBackend::jwtUserIdClaim(const QString &jwt) {
    QStringList parts = jwt.split('.');
    if (parts.size() < 2) return {};
    QByteArray payload = QByteArray::fromBase64(
        parts[1].toLatin1(),
        QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
    QJsonObject obj = QJsonDocument::fromJson(payload).object();
    int id = obj["user"].toObject()["id"].toInt();
    return id > 0 ? QString::number(id) : QString{};
}

// ---------------------------------------------------------------------------
// JWT refresh + startup check
// ---------------------------------------------------------------------------

void PlexBackend::refreshJwt(std::function<void(Refresh result)> callback) {
    if (m_refreshInFlight) { callback(Refresh::Unreached); return; }
    m_refreshInFlight = true;

    // Step 1: get nonce
    auto *nonceReply = plexGet(QUrl(PLEX_TV + "/api/v2/auth/nonce"), {});
    connect(nonceReply, &QNetworkReply::finished, this, [this, nonceReply, callback]() {
        nonceReply->deleteLater();
        if (nonceReply->error() != QNetworkReply::NoError) {
            const QString why = serverlog::why(nonceReply);
            qWarning("[PlexBackend] JWT refresh: nonce request failed: %s", qPrintable(why));
            // Whatever plex.tv says here, it hasn't been shown the sign-in yet.
            finishRefresh(Refresh::Unreached, callback, why);
            return;
        }
        QString nonce = QJsonDocument::fromJson(nonceReply->readAll())
                        .object()["nonce"].toString();
        if (nonce.isEmpty()) {
            qWarning("[PlexBackend] JWT refresh: empty nonce");
            finishRefresh(Refresh::Unreached, callback, QStringLiteral("ANSWER NOT UNDERSTOOD"));
            return;
        }

        // Step 2: sign device JWT with nonce
        QJsonObject auth = loadAuth();
        QString kid = auth["jwt_key_id"].toString();
        EVP_PKEY *pkey = readPrivateKey(loadPrivateKey());
        if (!pkey || kid.isEmpty()) {
            qWarning("[PlexBackend] JWT refresh: no private key or key ID");
            if (pkey) EVP_PKEY_free(pkey);
            finishRefresh(Refresh::Refused, callback);
            return;
        }
        QString deviceJwt = buildDeviceJwt(pkey, kid, nonce);
        EVP_PKEY_free(pkey);

        // Step 3: exchange for Plex JWT
        QJsonObject body;
        body["jwt"] = deviceJwt;
        auto *tokenReply = plexPostJson(
            QUrl(PLEX_TV + "/api/v2/auth/token"), {},
            QJsonDocument(body).toJson(QJsonDocument::Compact));
        connect(tokenReply, &QNetworkReply::finished, this, [this, tokenReply, callback]() {
            tokenReply->deleteLater();
            if (tokenReply->error() != QNetworkReply::NoError) {
                const QString why = serverlog::why(tokenReply);
                qWarning("[PlexBackend] JWT refresh: token exchange failed: %s", qPrintable(why));
                finishRefresh(refused(tokenReply) ? Refresh::Refused : Refresh::Unreached, callback, why);
                return;
            }
            QString newJwt = QJsonDocument::fromJson(tokenReply->readAll())
                             .object()["auth_token"].toString();
            if (newJwt.isEmpty()) {
                qWarning("[PlexBackend] JWT refresh: empty token in response");
                finishRefresh(Refresh::Unreached, callback, QStringLiteral("ANSWER NOT UNDERSTOOD"));
                return;
            }
            qint64 exp = jwtExpClaim(newJwt);
            QJsonObject a = loadAuth();
            a["auth_token"] = newJwt;
            a["jwt_exp"]    = exp;
            QString uid = jwtUserIdClaim(newJwt);
            if (!uid.isEmpty()) a["account_user_id"] = uid;
            saveAuth(a);
            qDebug("[PlexBackend] JWT refreshed, exp=%lld", static_cast<long long>(exp));
            finishRefresh(Refresh::Renewed, callback);
        });
    });
}

void PlexBackend::checkAndRefreshOnStartup(std::function<void()> callback) {
    QJsonObject auth = loadAuth();
    QString token = auth["auth_token"].toString();

    if (token.isEmpty()) {
        callback();
        return;
    }

    bool hasKey = QFile::exists(m_dataRoot + "/plex_key.pem");

    if (!hasKey) {
        // Legacy token present but no key — run silent migration
        migrateLegacyToken(callback);
        return;
    }

    // After the JWT is confirmed valid (fresh or freshly refreshed), verify the
    // device is still registered with plex.tv. A 401 from the resources endpoint
    // means the device was deauthorized via the Plex admin UI. Check runs once
    // per session; subsequent load_libraries calls skip it via m_deviceVerified.
    auto proceed = [this, callback]() {
        if (m_deviceVerified) { callback(); return; }
        auto *reply = plexGet(QUrl(PLEX_TV + "/api/v2/resources"), accountToken());
        connect(reply, &QNetworkReply::finished, this, [this, reply, callback]() {
            reply->deleteLater();
            int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 401) {
                qWarning("[PlexBackend] Device no longer authorized — triggering reauth");
                emit authRevoked();
                return;
            }
            m_deviceVerified = true;
            callback();
        });
    };

    if (jwtStale()) {
        // Expired or within 24h — refresh proactively, then verify. Not with
        // plex.tv out of reach: there is nothing to verify with, and the
        // 401 an expired token gets would be taken for a device removed.
        // The server's own token may still be good: its answer decides.
        refreshJwt([proceed, callback](Refresh result) {
            if (result == Refresh::Unreached)
                callback();
            else
                proceed();
        });
    } else {
        proceed();
    }
}

void PlexBackend::migrateLegacyToken(std::function<void()> callback) {
    QString token = accountToken();
    if (token.isEmpty()) { callback(); return; }

    qDebug("[PlexBackend] Migrating legacy token to JWT");
    QString kid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QByteArray key;
    QByteArray jwkBody = generateKeyPair(kid, &key);
    savePrivateKey(key);

    // Save kid immediately so refreshJwt can find it even if we restart
    QJsonObject auth = loadAuth();
    auth["jwt_key_id"] = kid;
    saveAuth(auth);

    // Register public key with existing legacy token
    auto *regReply = plexPostJson(QUrl(PLEX_TV + "/api/v2/auth/jwk"), token, jwkBody);
    connect(regReply, &QNetworkReply::finished, this, [this, regReply, callback]() {
        regReply->deleteLater();
        int status = regReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (regReply->error() != QNetworkReply::NoError && status != 422) {
            // 422 = key already registered (e.g. retried) — still proceed with refresh
            qWarning("[PlexBackend] Migration: JWK registration failed (%d), will retry next launch",
                     status);
            // The key pair goes with it: checkAndRefreshOnStartup takes a key
            // file for a migration done, and would never try again.
            QFile::remove(m_dataRoot + "/plex_key.pem");
            QJsonObject a = loadAuth();
            a.remove("jwt_key_id");
            saveAuth(a);
            callback();
            return;
        }
        qDebug("[PlexBackend] Migration: JWK registered, fetching first JWT");
        refreshJwt([callback](Refresh) { callback(); });
    });
}

// ---------------------------------------------------------------------------
// 498 retry helper
// ---------------------------------------------------------------------------

void PlexBackend::handle498(std::function<void()> retryOp, std::function<void()> failed) {
    // Every request the server turned away with a 498 while one refresh runs
    // waits for it (finishRefresh()): two views asking together (a show's
    // seasons and its extras) both get their answer, not the first alone.
    m_pendingRetries.append({ std::move(retryOp), std::move(failed) });
    if (!m_refreshInFlight)
        refreshJwt([](Refresh) {});
}

// A refresh over, whoever started it: its caller told, then every request
// kept for it retried with the new token. With none, only plex.tv's own
// refusal gives the sign-in up (authRevoked); a plex.tv out of reach is an
// error, said to whichever view waits, and the sign-in stays for the next try.
void PlexBackend::finishRefresh(Refresh result, const std::function<void(Refresh)> &callback, const QString &why) {
    m_refreshInFlight = false;
    callback(result);
    const QList<PendingRetry> retries = std::exchange(m_pendingRetries, {});
    if (result != Refresh::Renewed) {
        // The view that waits is told, but not of a request that has its own
        // way to say it failed.
        bool waited = false;
        for (const auto &pending : retries) {
            if (pending.failed)
                pending.failed();
            else
                waited = true;
        }
        if (!waited)
            return;
    }
    if (result == Refresh::Refused) {
        emit authRevoked();
        return;
    }
    if (result == Refresh::Unreached) {
        emit errorOccurred(kPlexTvUnreached + why);
        return;
    }
    for (const auto &pending : retries)
        pending.retry();
}

// ---------------------------------------------------------------------------
// Auth state accessors
// ---------------------------------------------------------------------------

QString PlexBackend::serverUrl() const {
    return loadAuth()["active_server_uri"].toString();
}

QString PlexBackend::serverToken() const {
    QJsonObject auth = loadAuth();
    QString mid = auth["active_server_machine_id"].toString();

    // Managed user: their own per-server token, or none. The owner's tokens
    // below would show a managed profile the owner's libraries and write its
    // watch state into the owner's, so a server the profile has no token for
    // is asked with none and turns the request away.
    // Who is active says it where both are known; else tokens kept for a
    // managed profile do.
    QJsonObject managed = auth["managed_user_tokens"].toObject();
    const QString activeId = auth["active_user_id"].toString();
    const QString ownerId = auth["account_user_id"].toString();
    const bool managedActive = !activeId.isEmpty() && !ownerId.isEmpty()
        ? activeId != ownerId : !managed.isEmpty();
    if (managedActive)
        return mid.isEmpty() ? QString() : managed[mid].toString();

    if (mid.isEmpty()) return accountToken();

    // Owner: pre-swapped token stored at activateUser time
    QJsonObject ust = auth["user_server_tokens"].toObject();
    if (ust.contains(mid))
        return ust[mid].toString();

    return accountToken();
}

// The subset of a plex.tv Home user we persist and hand to QML. Single definition
// so the link-time fetch and the live PIN-flag check cannot drift apart.
QJsonObject PlexBackend::homeUserEntry(const QJsonObject &u) {
    QJsonObject entry;
    entry["id"]      = QString::number(u["id"].toInt());
    entry["uuid"]    = u["uuid"].toString();
    entry["title"]   = u["title"].toString(u["username"].toString()).toUpper();
    entry["managed"] = u["managed"].toBool();
    // "protected" means the profile has a PIN. Authoritative for prompting;
    // see activateUser for why it is re-read live rather than trusted from cache.
    entry["protected"] = u["protected"].toBool();
    entry["admin"]     = u["admin"].toBool();
    return entry;
}

QJsonObject PlexBackend::cachedUser(const QString &userId) const {
    for (const auto &v : loadAuth()["users"].toArray()) {
        if (v.toObject()["id"].toString() == userId) return v.toObject();
    }
    return {};
}

bool PlexBackend::isAccountOwner(const QString &userId) const {
    QString aid = loadAuth()["account_user_id"].toString();
    return !aid.isEmpty() && aid == userId;
}

// Reports whether a switch response is plex.tv refusing the switch for want of a
// PIN.  Error code 1041 ("A valid PIN is required to perform this action") covers
// both "the profile is PIN-protected and you sent none" and "that PIN was wrong".
//
// A 403 with no code we recognise is treated as a PIN refusal too, since that is
// what a forbidden switch has meant in every report so far — but a bare 401 is
// not: that is an invalid account token, and prompting for a PIN would send the
// user down the wrong path entirely.
static bool switchNeedsPin(int status, const QByteArray &body) {
    if (status != 401 && status != 403) return false;

    QJsonArray errors = QJsonDocument::fromJson(body).object()["errors"].toArray();
    for (const auto &ev : errors)
        if (ev.toObject()["code"].toInt() == 1041) return true;

    return status == 403 && errors.isEmpty();
}

// Single consolidated user-switch path.  All three public callers (select_user,
// reauth_select_user, applyCurrentUserSetting) delegate here and supply a callback
// that handles the caller-specific signal and any post-switch state writes.
//
// pin is empty on the first attempt and only set when the caller is retrying after
// userPinRequired.  It goes on the wire and is never written to disk.
//
// The profile chosen last is the one switched to: a switch another was asked
// for after, or one given up (cancel_user_switch), is dropped at whichever
// answer it waits for (m_switchRequest), and changes nothing: neither who is
// active nor whose PIN is waited for, and its caller isn't called.
void PlexBackend::activateUser(const QString &userId, const QString &pin,
                                std::function<void(const QVariantList &)> callback) {
    const int request = ++m_switchRequest;
    m_pendingPinUserId.clear();   // re-armed if this switch is refused for want of a PIN
    if (cachedUser(userId).isEmpty()) { emit errorOccurred("USER NOT FOUND"); return; }
    // The account's token is a JWT good for a week, refreshed as the
    // libraries load. A profile chosen first, before any library (the
    // profile list Plex opens on, Settings → Current User), went to plex.tv
    // on a token a week old, refused, and the switch failed every time:
    // refreshed first, then.
    if (jwtStale()) {
        refreshJwt([this, request, userId, pin, callback](Refresh) {
            if (request == m_switchRequest)
                activateUserNow(request, userId, pin, callback);
        });
        return;
    }
    activateUserNow(request, userId, pin, callback);
}

// The account's JWT is out of date, or will be within a day.
bool PlexBackend::jwtStale() const {
    const QJsonObject auth = loadAuth();
    const QString token = auth["auth_token"].toString();
    if (token.isEmpty() || !QFile::exists(m_dataRoot + "/plex_key.pem"))
        return false;
    qint64 exp = static_cast<qint64>(auth["jwt_exp"].toDouble());
    if (exp == 0) exp = jwtExpClaim(token);
    return exp == 0 || QDateTime::currentSecsSinceEpoch() >= exp - 86400;
}

void PlexBackend::activateUserNow(int request, const QString &userId, const QString &pin,
                                   std::function<void(const QVariantList &)> callback) {
    QJsonObject user = cachedUser(userId);
    if (user.isEmpty()) { emit errorOccurred("USER NOT FOUND"); return; }

    // Retrying with a PIN in hand: the gate has already been answered.
    if (!pin.isEmpty()) { performUserSwitch(request, userId, pin, callback); return; }

    // Honour the profile's own PIN gate before asking plex.tv to switch. plex.tv
    // only *validates* a PIN when one is supplied — on many accounts it will
    // happily switch into a "PIN Required" profile when none is sent — so this
    // flag is what makes the parental control mean anything, and it is what every
    // other Plex client prompts on. A supplied PIN is still checked server-side,
    // so this is a gate, not a pretence.
    //
    // Read it live rather than from plex_auth.json: the cached copy is written at
    // link time, so a PIN added in Plex afterwards would be silently ignored (and
    // a PIN removed would prompt forever). A switch is an explicit, infrequent
    // action that already costs two round trips, so one more is worth not having
    // a security gate depend on stale state. If the request fails we fall back to
    // the cached flag, and the 1041 refusal path still backstops us either way.
    auto *usersReply = plexGet(QUrl(PLEX_TV + "/api/v2/home/users"), accountToken());
    connect(usersReply, &QNetworkReply::finished, this,
            [this, request, usersReply, userId, user, callback]() {
        usersReply->deleteLater();
        if (request != m_switchRequest)
            return;

        bool isProtected = user["protected"].toBool();
        if (usersReply->error() == QNetworkReply::NoError) {
            QJsonArray fresh;
            for (const auto &v : QJsonDocument::fromJson(usersReply->readAll())
                                     .object()["users"].toArray()) {
                QJsonObject entry = homeUserEntry(v.toObject());
                if (entry["id"].toString() == userId)
                    isProtected = entry["protected"].toBool();
                fresh.append(entry);
            }
            // Keep the cache honest while we have the answer — this is also how
            // renamed, added and removed profiles get picked up.
            if (!fresh.isEmpty()) {
                QJsonObject a = loadAuth();
                a["users"] = fresh;
                saveAuth(a);
            }
        } else {
            qWarning().noquote() << "[PlexAuth] live PIN-flag check failed ("
                                 << serverlog::why(usersReply)
                                 << ") — falling back to cached flag";
        }

        if (isProtected) {
            qWarning().noquote() << "[PlexAuth] profile is PIN-protected — prompting";
            m_pendingPinUserId = userId;
            emit userPinRequired(userId, false);
            return;
        }
        performUserSwitch(request, userId, QString(), callback);
    });
}

// The switch itself, split out so activateUser can gate on the PIN flag first.
void PlexBackend::performUserSwitch(int request, const QString &userId, const QString &pin,
                                     std::function<void(const QVariantList &)> callback) {
    QJsonObject user = cachedUser(userId);
    if (user.isEmpty()) { emit errorOccurred("USER NOT FOUND"); return; }

    QString switchKey = user["uuid"].toString();
    if (switchKey.isEmpty()) switchKey = userId;
    QString masterToken = accountToken();
    bool owner = isAccountOwner(userId);

    QUrl switchUrl(PLEX_TV + "/api/v2/home/users/" + switchKey + "/switch");
    if (!pin.isEmpty()) {
        QUrlQuery pq;
        pq.addQueryItem("pin", pin);
        switchUrl.setQuery(pq);
    }
    bool hadPin = !pin.isEmpty();

    auto *switchReply = plexPost(switchUrl, masterToken);
    connect(switchReply, &QNetworkReply::finished, this,
            [this, request, switchReply, userId, masterToken, owner, hadPin, callback]() mutable {
        switchReply->deleteLater();
        if (request != m_switchRequest)
            return;
        int switchStatus = switchReply->attribute(
            QNetworkRequest::HttpStatusCodeAttribute).toInt();
        QByteArray switchBody = switchReply->readAll();

        // A PIN-protected profile refuses the switch outright.  Stop here rather
        // than falling through to the resource fetch: without a switch token the
        // owner's per-server tokens stay JWTs, PMS rejects every one of them, and
        // the failure only surfaces much later as an unexplained 401.
        if (switchNeedsPin(switchStatus, switchBody)) {
            qWarning().noquote() << "[PlexAuth] switch needs PIN — status=" << switchStatus
                                 << "retry=" << hadPin;
            // Park the user so a caller with no UI to prompt from (the
            // current_user_id setting) can hand off to Root.qml on module entry.
            // In-module callers prompt immediately and clear this on the retry.
            m_pendingPinUserId = userId;
            if (hadPin) emit errorOccurred("INCORRECT PIN");
            emit userPinRequired(userId, hadPin);
            return;
        }

        // A switch plex.tv didn't answer, or turned down for any other reason,
        // is not a switch. Carrying on made the profile the active one all the
        // same, on the tokens kept from before: with plex.tv out of reach, a
        // PIN-protected owner's profile opened on any PIN, and a managed
        // profile was shown while every request stayed the owner's. Refused,
        // then, wherever it would change who watches in a home of several
        // profiles. The profile already active goes on as before, on the
        // tokens it has, and so does an account of one profile, which plex.tv
        // has no switch for.
        const QString token = switchReply->error() == QNetworkReply::NoError
            ? QJsonDocument::fromJson(switchBody).object()["authToken"].toString() : QString();
        const QJsonObject before = loadAuth();
        const bool sameUser = before["active_user_id"].toString() == userId;
        const bool severalProfiles = before["users"].toArray().size() > 1;
        const bool failed = switchReply->error() != QNetworkReply::NoError || (!owner && token.isEmpty());
        if (failed && !sameUser && severalProfiles) {
            qWarning().noquote() << "[PlexAuth] switch failed, profile not changed — status=" << switchStatus
                                 << serverlog::why(switchReply);
            profileNotSwitched();
            return;
        }

        // Its servers aren't asked for on the account's token: that would
        // bring the owner's tokens, kept as the managed profile's own.
        if (failed && !owner && severalProfiles) {
            callback(accessibleServers(before));
            return;
        }

        const QString switchToken = token.isEmpty() ? masterToken : token;
        qWarning().noquote() << "[PlexAuth] switch status=" << switchStatus
                             << "token=" << tokenShape(switchToken)
                             << "differsFromMaster=" << (switchToken != masterToken);

        auto *resReply = plexGet(serverResourcesUrl(), owner ? masterToken : switchToken);
        connect(resReply, &QNetworkReply::finished, this,
                [this, request, resReply, userId, masterToken, switchToken, owner, sameUser, callback]() {
            resReply->deleteLater();
            if (request != m_switchRequest)
                return;

            QJsonArray resources;
            QJsonObject tokenMap;
            if (resReply->error() == QNetworkReply::NoError) {
                resources = QJsonDocument::fromJson(resReply->readAll()).array();
                for (const auto &rv : resources) {
                    QJsonObject r = rv.toObject();
                    if (!r["provides"].toString().contains("server")) continue;
                    QString mid = r["clientIdentifier"].toString();
                    QString at  = r["accessToken"].toString();
                    if (!mid.isEmpty() && !at.isEmpty()) tokenMap[mid] = at;
                }
            }

            // A managed profile switched to without its servers' tokens (the
            // fetch failed) would be shown on the tokens kept for the managed
            // profile before it: another person's library and watch state.
            if (!owner && !sameUser && tokenMap.isEmpty()) {
                profileNotSwitched();
                return;
            }

            if (owner) {
                // Swap JWT-bearing entries for the legacy switch token so PMS accepts
                // them, or, with no switch token to be had, for the one kept from the
                // last switch: it is still good, and all there is to open the server with.
                const bool switched = !switchToken.isEmpty() && switchToken != masterToken;
                const QJsonObject kept = loadAuth()["user_server_tokens"].toObject();
                for (auto it = tokenMap.begin(); it != tokenMap.end(); ++it) {
                    if (!it.value().toString().startsWith(QLatin1String("eyJ"))) continue;
                    if (switched)
                        it.value() = switchToken;
                    else if (kept.contains(it.key()))
                        it.value() = kept[it.key()];
                }
            }

            // Never persist a JWT as a server token.  plex.tv hands back the account
            // JWT as the accessToken for owned servers, and PMS rejects those, so a
            // JWT that survived the swap above is not a credential — storing it only
            // buys an unexplained 401 later.  Shared servers (owned=false) come with
            // real opaque tokens straight from /api/v2/resources and are unaffected.
            int dropped = 0;
            for (const QString &mid : tokenMap.keys()) {
                if (tokenMap[mid].toString().startsWith(QLatin1String("eyJ"))) {
                    tokenMap.remove(mid);
                    dropped++;
                }
            }
            qWarning().noquote() << "[PlexAuth] server tokens usable=" << tokenMap.size()
                                 << "dropped(JWT)=" << dropped;

            // Every token we were given is unusable — activating would leave the
            // module authenticated but unable to reach any server.  Say so now.
            // (An empty map with nothing dropped just means the resource fetch
            // failed; that path still falls through and keeps the previous tokens.)
            if (tokenMap.isEmpty() && dropped > 0) {
                emit errorOccurred("PLEX DID NOT ISSUE A SERVER TOKEN FOR THIS DEVICE");
                return;
            }

            // What is kept with the profile the active one, and with the servers
            // found for it since the sign-in.
            const auto switchedTo = [userId, owner, tokenMap, this](const QJsonArray &found) {
                QJsonObject a = loadAuth();
                a["active_user_id"] = userId;
                if (owner) {
                    if (!tokenMap.isEmpty())
                        a["user_server_tokens"] = tokenMap;
                    a["managed_user_tokens"] = QJsonObject{}; // cleared on owner switch
                } else {
                    // Managed user: store their tokens; leave owner's user_server_tokens intact
                    if (!tokenMap.isEmpty())
                        a["managed_user_tokens"] = tokenMap;
                    // else: preserve existing managed_user_tokens if fetch failed
                }
                withServers(a, found);
                return a;
            };

            // The sign-in keeps the servers it finds. One added or shared since,
            // or that had no address then, is in this answer alone: probed as
            // at the sign-in and kept with the others. A profile with none
            // but such waits for it; for any other it goes on behind the
            // switch, and those who show a server list are told.
            const QJsonObject a = switchedTo({});
            const QJsonArray known = a["servers"].toArray();
            const QVariantList accessible = accessibleServers(a);
            if (!accessible.isEmpty()) {
                saveAuth(a);
                callback(accessible);
                probeServers(resources, known, [this, request](const QJsonArray &found) {
                    if (found.isEmpty() || request != m_switchRequest) return;
                    QJsonObject auth = loadAuth();
                    withServers(auth, found);
                    saveAuth(auth);
                    getServers();
                    emit serversFound(accessibleServers(auth));
                });
                return;
            }
            probeServers(resources, known, [this, request, switchedTo, owner, sameUser, callback](const QJsonArray &found) {
                if (request != m_switchRequest) return;
                const QJsonObject auth = switchedTo(found);
                const QVariantList servers = accessibleServers(auth);
                // A managed profile none of whose servers this device can find
                // would be left on the server active before it, for which it
                // has no token: nothing it could watch. Not switched to.
                if (!owner && servers.isEmpty() && !sameUser) {
                    profileNotSwitched(QStringLiteral("COULD NOT SWITCH PROFILE: IT HAS NO SERVER ON THIS DEVICE"));
                    return;
                }
                saveAuth(auth);
                callback(servers);
            });
        });
    });
}

// The servers the profile active in auth can use, of those this device knows:
// all of them for the account's owner, those it has a token for otherwise.
QVariantList PlexBackend::accessibleServers(const QJsonObject &auth) {
    const bool owner = auth["active_user_id"] == auth["account_user_id"];
    const QJsonObject managed = auth["managed_user_tokens"].toObject();
    QVariantList out;
    for (const auto &sv : auth["servers"].toArray()) {
        const QJsonObject s = sv.toObject();
        if (owner || managed.contains(s["machineId"].toString()))
            out.append(s.toVariantMap());
    }
    return out;
}

// auth with the servers found added to those it has.
void PlexBackend::withServers(QJsonObject &auth, const QJsonArray &found) {
    QJsonArray servers = auth["servers"].toArray();
    for (const auto &fv : found) {
        const bool kept = std::any_of(servers.cbegin(), servers.cend(), [&fv](const QJsonValue &sv) {
            return sv.toObject()["machineId"] == fv.toObject()["machineId"];
        });
        if (!kept) servers.append(fv);
    }
    auth["servers"] = servers;
}

QString PlexBackend::accountToken() const {
    return loadAuth()["auth_token"].toString();
}

QString PlexBackend::videoQuality() const {
    return plexSetting("video_quality").toString("auto");
}

// ---------------------------------------------------------------------------
// Item formatting
// ---------------------------------------------------------------------------

QString PlexBackend::msToDisplay(int ms) {
    if (ms <= 0) return QStringLiteral("0MIN");
    int totalMin = ms / 60000;
    int hours = totalMin / 60;
    int mins  = totalMin % 60;
    if (hours > 0)
        return QStringLiteral("%1HR:%2MIN").arg(hours).arg(mins, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1MIN").arg(mins);
}

QVariantMap PlexBackend::formatItem(const QJsonObject &m) {
    return QVariantMap{
        {"ratingKey",              m["ratingKey"].toString()},
        {"guid",                   m["guid"].toString()},
        {"title",                  m["title"].toString().toUpper()},
        {"titleSort",              m["titleSort"].toString().toUpper()},
        {"editionTitle",           m["editionTitle"].toString()},
        {"year",                   m["year"].toVariant()},
        {"duration",               m["duration"].toInt()},
        {"viewOffset",             m["viewOffset"].toInt()},
        {"viewCount",              m["viewCount"].toInt()},
        {"summary",                m["summary"].toString()},
        {"type",                   m["type"].toString("movie")},
        {"durationDisplay",        msToDisplay(m["duration"].toInt())},
        {"grandparentTitle",       m["grandparentTitle"].toString()},
        {"parentTitle",            m["parentTitle"].toString()},
        {"parentRatingKey",        m["parentRatingKey"].toString()},
        // The show's year on a season row, and the show's key on an episode row.
        // Neither is derivable from the item itself: an episode's own "year" is
        // its air year, not the show's, and Plex never sends a grandparentYear.
        {"parentYear",             m["parentYear"].toVariant()},
        {"grandparentRatingKey",   m["grandparentRatingKey"].toString()},
        {"index",                  m["index"].toInt()},
        {"parentIndex",            m["parentIndex"].toInt()},
        {"leafCount",              m["leafCount"].toInt()},
        {"viewedLeafCount",        m["viewedLeafCount"].toInt()},
        {"originallyAvailableAt",  m["originallyAvailableAt"].toString()},
    };
}

// Shared by the season requests of one flattenSeasons call, and freed with
// the last of them: one waiting on a token refresh that fails (handle498) is
// dropped with it, never answered.
struct PlexBackend::Flattening {
    QList<QVariantList> itemSlots;
    int pending = 0;
    // Seasons whose episodes could not be had: their slots stay empty.
    int failed = 0;
    std::function<void(const QVariantList &, bool)> callback;
    std::function<bool()> wanted;
};

void PlexBackend::flattenSeasons(const QVariantList &rawItems,
                                  std::function<void(const QVariantList &, bool)> callback,
                                  std::function<bool()> wanted) {
    int seasonCount = 0;
    for (const auto &v : rawItems) {
        if (v.toMap()["type"].toString() == "season") seasonCount++;
    }
    if (seasonCount == 0) { callback(rawItems, true); return; }

    // One slot per raw item; non-seasons fill their slot immediately,
    // seasons fill theirs once their children arrive.
    auto flattening = std::make_shared<Flattening>();
    flattening->itemSlots.resize(rawItems.size());
    flattening->pending = seasonCount;
    flattening->callback = std::move(callback);
    flattening->wanted = std::move(wanted);

    for (int i = 0; i < rawItems.size(); i++) {
        QVariantMap item = rawItems[i].toMap();
        if (item["type"].toString() == "season")
            flattenSeason(flattening, i, item["ratingKey"].toString());
        else
            flattening->itemSlots[i] = {rawItems[i]};
    }
}

void PlexBackend::flattenSeason(const std::shared_ptr<Flattening> &flattening, int slot,
                                const QString &ratingKey) {
    queuedGet(QUrl(serverUrl() + "/library/metadata/" + ratingKey + "/children"),
              [this, flattening, slot, ratingKey](QNetworkReply *reply) {
        if (!reply) {
            // The list or the card left: not asked for.
            ++flattening->failed;
        } else if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                handle498([this, flattening, slot, ratingKey] {
                    flattenSeason(flattening, slot, ratingKey);
                });
                return;
            }
            // A season timed out or refused is not an empty one: the rows
            // are told short of it, and said to be.
            ++flattening->failed;
        } else {
            flattening->itemSlots[slot] = formatItems(QJsonDocument::fromJson(reply->readAll())
                                                      .object()["MediaContainer"].toObject()["Metadata"].toArray());
        }
        if (--flattening->pending == 0) {
            QVariantList result;
            for (const auto &bucket : flattening->itemSlots) result.append(bucket);
            flattening->callback(result, flattening->failed == 0);
        }
    }, flattening->wanted);
}

QVariantList PlexBackend::formatItems(const QJsonArray &metadata) {
    QVariantList items;
    items.reserve(metadata.size());
    for (const auto &mv : metadata) items.append(formatItem(mv.toObject()));
    return items;
}

void PlexBackend::queuedGet(const QUrl &url, std::function<void(QNetworkReply *)> done,
                            std::function<bool()> wanted) {
    m_queuedGets.append({ url, std::move(done), std::move(wanted) });
    sendQueuedGets();
}

void PlexBackend::sendQueuedGets() {
    // Enough to keep the server busy, few enough to leave it (and the Wi-Fi)
    // room for the view's own requests.
    constexpr int kAtOnce = 4;
    while (m_queuedGetsSent < kAtOnce && !m_queuedGets.isEmpty()) {
        QueuedGet get = m_queuedGets.takeFirst();
        // Its asker gone meanwhile: not asked, so the next go sooner.
        if (get.wanted && !get.wanted()) {
            get.done(nullptr);
            continue;
        }
        ++m_queuedGetsSent;
        auto *reply = plexGet(get.url, serverToken());
        connect(reply, &QNetworkReply::finished, this, [this, reply, done = std::move(get.done)]() {
            reply->deleteLater();
            --m_queuedGetsSent;
            done(reply);
            sendQueuedGets();
        });
    }
}

void PlexBackend::loadList(void (PlexBackend::*answer)(const QVariant &), const QString &keep,
                           const QUrl &url, const QString &failure, std::function<void()> retry,
                           std::function<QVariantList(const QByteArray &)> read, bool flatten) {
    const int request = ++m_listRequest;
    // Kept per server and user, whose token it is: a list of another's isn't.
    const QString kept = keep.isEmpty() ? QString() : serverUrl() + QLatin1Char(' ') + serverToken()
                                                       + QLatin1Char(' ') + keep;
    if (const auto found = m_keptLists.find(kept)) {
        // Told as a reply is: once the view that asked has done asking.
        QTimer::singleShot(0, this, [this, request, answer, rows = *found]() {
            if (request == m_listRequest)
                emit (this->*answer)(RowList::of(rows));
        });
        return;
    }
    auto *reply = plexGet(url, serverToken());
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, request, answer, kept, failure, retry, read, flatten]() {
        reply->deleteLater();
        if (request != m_listRequest)
            return;
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                handle498([this, request, retry] {
                    if (request == m_listRequest)
                        retry();
                });
                return;
            }
            emit errorOccurred(failure + serverlog::why(reply));
            return;
        }
        offThread(this, [read, data = reply->readAll()] { return read(data); },
                  [this, request, answer, kept, flatten](const QVariantList &read) {
            if (request != m_listRequest)
                return;
            auto tell = [this, request, answer, kept](const QVariantList &rows, bool complete) {
                if (request != m_listRequest)
                    return;
                // Short of a season that could not be had: shown as it
                // is, but not kept, so going back to it asks again rather
                // than showing it short for the next ten minutes.
                if (complete)
                    m_keptLists.keep(kept, rows);
                emit (this->*answer)(RowList::of(rows));
            };
            if (flatten)
                flattenSeasons(read, tell, [this, request] { return request == m_listRequest; });
            else
                tell(read, true);
        });
    });
}

// ---------------------------------------------------------------------------
// Sync Q_INVOKABLE slots
// ---------------------------------------------------------------------------

void PlexBackend::reset_device_check() {
    m_deviceVerified = false;
}

QString PlexBackend::get_auth_state() {
    QJsonObject auth = loadAuth();
    if (auth["auth_token"].toString().isEmpty()) return QStringLiteral("none");
    if (auth["active_server_uri"].toString().isEmpty()) return QStringLiteral("needs_user");
    return QStringLiteral("authed");
}

QString PlexBackend::get_active_user_name() {
    QJsonObject auth = loadAuth();
    QString uid = auth["active_user_id"].toString();
    for (const auto &v : auth["users"].toArray()) {
        QJsonObject u = v.toObject();
        if (u["id"].toString() == uid)
            return u["title"].toString();
    }
    return {};
}

QString PlexBackend::get_active_server_name() {
    QJsonObject auth = loadAuth();
    QString mid = auth["active_server_machine_id"].toString();
    for (const auto &v : auth["servers"].toArray()) {
        QJsonObject s = v.toObject();
        if (s["machineId"].toString() == mid)
            return s["name"].toString();
    }
    return {};
}

// Servers the active user can switch to, in {name, machineId} form for
// ServerSelect.qml. Mirrors getServers() filtering (managed users only see their
// own servers) but returns synchronously from cached auth so the main menu can
// offer an in-place server switch without a round-trip.
QVariantList PlexBackend::get_switchable_servers() {
    QJsonObject auth = loadAuth();
    QJsonObject managed = auth["managed_user_tokens"].toObject();
    bool managedActive = !managed.isEmpty();
    QVariantList list;
    for (const auto &v : auth["servers"].toArray()) {
        QJsonObject s = v.toObject();
        QString mid = s["machineId"].toString();
        if (managedActive && !managed.contains(mid)) continue;
        list.append(QVariantMap{{"name", s["name"].toString()}, {"machineId", mid}});
    }
    return list;
}

void PlexBackend::build_stream_url(const QString &ratingKey,
                                   const QString &partKey,
                                   const QString &sessionId) {
    QString uri = serverUrl();
    QString token = serverToken();
    // Cloud-hosted extras have part keys that already carry a query string
    // (e.g. /services/iva/assets/…/video.mp4?fmt=4&bitrate=750), so join with
    // '&' in that case — a second '?' makes PMS reject the request with a 400.
    QString url = uri + partKey
                + (partKey.contains('?') ? "&" : "?")
                + "X-Plex-Client-Identifier="   + clientId()
                + "&X-Plex-Session-Identifier=" + sessionId;
    qDebug() << "[Plex] Playback: DIRECT PLAY";
    // Answered at once, and a transcode asked for before it is no longer wanted.
    ++m_streamRequest;
    emit streamUrlReady(url, token);
}

QString PlexBackend::new_session_id() const {
    static const char kChars[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    QString id;
    for (int i = 0; i < 12; ++i)
        id += QLatin1Char(kChars[QRandomGenerator::global()->bounded(int(sizeof(kChars) - 1))]);
    return id;
}

void PlexBackend::start_stream(const QVariantMap &detail, const QString &sessionId,
                               const QString &audioId, const QString &subtitleId) {
    const QString ratingKey = detail.value(QStringLiteral("ratingKey")).toString();
    const QString partKey = detail.value(QStringLiteral("partKey")).toString();
    if (detail.value(QStringLiteral("forceTranscode")).toBool())
        request_transcode(ratingKey, partKey, sessionId, audioId, subtitleId, 0);
    else
        build_stream_url(ratingKey, partKey, sessionId);
}

void PlexBackend::cancel_stream() {
    ++m_streamRequest;
    ++m_nextRequest;
    ++m_queueRequest;
    ++m_cardRequest;
}

// ---------------------------------------------------------------------------
// PIN auth
// ---------------------------------------------------------------------------

int PlexBackend::start_pin_auth() {
    // Generate a fresh ED25519 key pair for this registration. Kept aside
    // until the code is claimed (pollPinTick()): a sign-in there still is
    // can only be renewed with the key it was made with, and the code may
    // never come, or never be entered.
    m_pinKeyId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QByteArray body = generateKeyPair(m_pinKeyId, &m_pinKey);

    QUrl url(PLEX_TV + "/api/v2/pins");
    const int request = ++m_pinRequest;
    auto *reply = plexPostJson(url, {}, body);
    connect(reply, &QNetworkReply::finished, this, [this, reply, request]() {
        reply->deleteLater();
        if (request != m_pinRequest)
            return;    // backed out of the sign-in meanwhile (cancel_pin_auth)
        if (reply->error() != QNetworkReply::NoError) {
            emit errorOccurred((refused(reply) ? QStringLiteral("PIN REQUEST FAILED: ") : kPlexTvUnreached)
                               + serverlog::why(reply));
            return;
        }
        QJsonObject data = QJsonDocument::fromJson(reply->readAll()).object();
        m_pendingPinId = QString::number(data["id"].toInt());
        QString code   = data["code"].toString();
        emit pinReady(code, m_pendingPinId);
        m_pollTimer->start();
    });
    return request;
}

void PlexBackend::pollPinTick() {
    if (m_pendingPinId.isEmpty()) { m_pollTimer->stop(); return; }

    QUrl url(PLEX_TV + "/api/v2/pins/" + m_pendingPinId);
    if (EVP_PKEY *pkey = readPrivateKey(m_pinKey)) {
        // JWT flow: sign a device JWT and include it as a query param
        QString deviceJwt = buildDeviceJwt(pkey, m_pinKeyId);
        EVP_PKEY_free(pkey);
        QUrlQuery q;
        q.addQueryItem("deviceJWT", deviceJwt);
        url.setQuery(q);
    }

    const int request = m_pinRequest;
    auto *reply = plexGet(url, {});
    connect(reply, &QNetworkReply::finished, this, [this, reply, request]() {
        reply->deleteLater();
        // Backed out of the sign-in meanwhile (cancel_pin_auth), or an
        // earlier poll has answered.
        if (request != m_pinRequest || m_pendingPinId.isEmpty())
            return;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 404 || status == 410) {
            // plex.tv forgets a PIN left unclaimed: nothing to poll for any more.
            m_pollTimer->stop();
            m_pendingPinId.clear();
            emit errorOccurred("THE CODE EXPIRED: TRY AGAIN FOR A NEW ONE");
            return;
        }
        if (reply->error() != QNetworkReply::NoError) return; // silent — keep polling
        QJsonObject data = QJsonDocument::fromJson(reply->readAll()).object();
        QString token = data["authToken"].toString();
        if (token.isEmpty()) return;
        m_pollTimer->stop();
        m_pendingPinId.clear();
        // Claimed: the key takes the place of the one before, with the
        // token that goes with it. Where it can't be written (a full disk),
        // the sign-in before stays whole.
        if (!savePrivateKey(m_pinKey)) {
            emit errorOccurred("THE SIGN-IN COULD NOT BE SAVED");
            return;
        }
        QJsonObject a = loadAuth();
        a["jwt_key_id"] = m_pinKeyId;
        a["auth_token"] = token;
        qint64 exp = jwtExpClaim(token);
        if (exp > 0) a["jwt_exp"] = exp;
        QString uid = jwtUserIdClaim(token);
        if (!uid.isEmpty()) a["account_user_id"] = uid;
        if (!saveAuth(a)) {
            emit errorOccurred("THE SIGN-IN COULD NOT BE SAVED");
            return;
        }
        m_pinKey.clear();
        m_pinKeyId.clear();
        fetchUsersAndServers(token);
    });
}

// The sign-in left (back on its screen): the PIN is polled for no longer, an
// answer still on its way is dropped, and with it the key made for it. A
// sign-in there was before is as it was.
void PlexBackend::cancel_pin_auth(int request) {
    // A sign-in screen replaced by another: the one going is destroyed after
    // the new one has asked for its code, and must not take that one with it.
    if (request != m_pinRequest)
        return;
    ++m_pinRequest;
    m_pollTimer->stop();
    m_pendingPinId.clear();
    m_pinKey.clear();
    m_pinKeyId.clear();
}

// ---------------------------------------------------------------------------
// fetchUsersAndServers — called after PIN auth succeeds
// ---------------------------------------------------------------------------

void PlexBackend::fetchUsersAndServers(const QString &token) {
    // Step 1: fetch home users
    QUrl usersUrl(PLEX_TV + "/api/v2/home/users");
    auto *usersReply = plexGet(usersUrl, token);
    connect(usersReply, &QNetworkReply::finished, this, [this, token, usersReply]() {
        usersReply->deleteLater();
        if (usersReply->error() != QNetworkReply::NoError) {
            emit errorOccurred("FAILED TO LOAD ACCOUNT: " + serverlog::why(usersReply));
            return;
        }
        QJsonObject usersData = QJsonDocument::fromJson(usersReply->readAll()).object();
        QJsonArray rawUsers = usersData["users"].toArray();
        QJsonArray users;
        for (const auto &v : rawUsers)
            users.append(homeUserEntry(v.toObject()));

        // Step 2: fetch resources (servers)
        auto *resReply = plexGet(serverResourcesUrl(), token);
        connect(resReply, &QNetworkReply::finished, this, [this, users, resReply, token]() {
            resReply->deleteLater();
            if (resReply->error() != QNetworkReply::NoError) {
                // Said, and nothing kept: users told without their servers
                // were users nothing was kept of, whom select_user() then
                // didn't know. The users page asks for both again
                // (load_users_from_cache()).
                emit errorOccurred("FAILED TO LOAD SERVERS: " + serverlog::why(resReply));
                return;
            }
            QJsonArray resources = QJsonDocument::fromJson(resReply->readAll()).array();

            // Per-server access tokens for all discovered servers, so
            // serverToken() can use the right token for each server (critical
            // for shared/friend servers whose token differs from the account JWT).
            QJsonObject serverTokens;
            for (const auto &rv : resources) {
                const QJsonObject res = rv.toObject();
                if (!res["provides"].toString().contains("server")) continue;
                const QString accessToken = res["accessToken"].toString(token);
                if (!accessToken.isEmpty())
                    serverTokens[res["clientIdentifier"].toString()] = accessToken;
            }

            probeServers(resources, {}, [this, users, serverTokens](const QJsonArray &servers) {
                QJsonObject auth = loadAuth();
                auth["users"]   = users;
                auth["servers"] = servers;
                if (!serverTokens.isEmpty())
                    auth["user_server_tokens"] = serverTokens;
                saveAuth(auth);
                QVariantList ul;
                for (const auto &v : users) ul.append(v.toObject().toVariantMap());
                emit usersLoaded(ul);
            });
        });
    });
}

// ---------------------------------------------------------------------------
// Connection probing
// ---------------------------------------------------------------------------

// Every server of plex.tv's resources not in known, probed at once, each its
// connections in turn: done gets those there is an address for, as servers[]
// keeps them, once the last has answered (at once when there is none to probe).
void PlexBackend::probeServers(const QJsonArray &resources, const QJsonArray &known,
                               std::function<void(const QJsonArray &found)> done) {
    QSet<QString> skip;
    for (const auto &kv : known) skip.insert(kv.toObject()["machineId"].toString());

    QList<QJsonObject> pending;
    for (const auto &rv : resources) {
        const QJsonObject res = rv.toObject();
        if (res["provides"].toString().contains("server")
            && !skip.contains(res["clientIdentifier"].toString()))
            pending.append(res);
    }
    if (pending.isEmpty()) { done({}); return; }

    auto found = std::make_shared<QJsonArray>();
    auto remaining = std::make_shared<int>(pending.size());
    for (const QJsonObject &res : pending) {
        const QJsonArray connections = res["connections"].toArray();
        probeConnections(connections, [res, connections, found, remaining, done](QString uri) {
            if (uri.isEmpty()) {
                // No local connection found. Prefer relay (Plex's own proxy,
                // works for both API calls and file streaming from WAN).
                for (const auto &cv : connections) {
                    QJsonObject c = cv.toObject();
                    if (c["relay"].toBool()) { uri = c["uri"].toString(); break; }
                }
                // Owned servers often have no relay entry — fall back to a
                // WAN IPv4 direct URL so the server still appears in the list.
                // Skip IPv6-encoded plex.direct addresses (ULA range, local-only):
                // IPv4 hostnames contain only digits+dashes; IPv6 contain hex letters.
                if (uri.isEmpty()) {
                    for (const auto &cv : connections) {
                        QJsonObject c = cv.toObject();
                        if (c["relay"].toBool() || c["local"].toBool()) continue;
                        QString host = QUrl(c["uri"].toString()).host();
                        QString encoded = host.left(host.indexOf('.'));
                        bool isIpv6 = std::any_of(encoded.cbegin(), encoded.cend(),
                                                   [](QChar ch){ return ch.isLetter(); });
                        if (!isIpv6) { uri = c["uri"].toString(); break; }
                    }
                }
            }
            if (!uri.isEmpty())
                found->append(QJsonObject{{"machineId", res["clientIdentifier"]},
                                          {"name", res["name"].toString().toUpper()},
                                          {"uri", uri}});
            if (--*remaining == 0) done(*found);
        });
    }
}

void PlexBackend::probeConnections(const QJsonArray &connections,
                                   std::function<void(QString)> callback) {
    // Priority: local → remote (WAN direct) → relay.
    // Relay is last because it adds relay-server latency and not all PMS instances
    // support relay-based direct play. Remote WAN direct is tried before relay so
    // servers with proper external connectivity (NEWMINIFLIX etc.) get their best URL.
    // If direct play fails at playback time, Player.qml retries with transcode.
    QList<QString> uris;
    QList<QString> remote, relay;
    for (const auto &cv : connections) {
        QJsonObject c = cv.toObject();
        QString uri = c["uri"].toString();
        if (uri.isEmpty()) continue;
        if (!c["relay"].toBool() && c["local"].toBool())
            uris.append(uri);
        else if (c["relay"].toBool())
            relay.append(uri);
        else
            remote.append(uri);
    }
    uris += remote;
    uris += relay;

    if (uris.isEmpty()) { callback({}); return; }
    probeNext(uris, 0, callback);
}

void PlexBackend::probeNext(const QList<QString> &uris, int index,
                            std::function<void(QString)> callback) {
    if (index >= uris.size()) { callback({}); return; }
    QString uri = uris[index];
    auto *reply = plexGet(QUrl(uri + "/"), {});

    auto *timer = new QTimer(this);
    timer->setSingleShot(true);
    timer->setInterval(3000);
    connect(timer, &QTimer::timeout, this, [reply, timer]() {
        timer->deleteLater();
        reply->abort();
    });
    timer->start();

    connect(reply, &QNetworkReply::finished, this,
            [this, reply, timer, uris, index, uri, callback]() {
        timer->stop();
        timer->deleteLater();
        reply->deleteLater();
        if (reply->error() == QNetworkReply::NoError ||
            reply->error() == QNetworkReply::AuthenticationRequiredError) {
            // Any HTTP response means the host is reachable
            callback(uri);
        } else if (reply->error() == QNetworkReply::OperationCanceledError) {
            // Timed out — try next
            probeNext(uris, index + 1, callback);
        } else {
            probeNext(uris, index + 1, callback);
        }
    });
}

// The active server's connections asked of plex.tv again and probed as at the
// sign-in, and the one that answers kept for it (servers[].uri and
// active_server_uri): the address found then is otherwise the only one ever
// tried. found is false, and nothing changed, when plex.tv doesn't answer,
// no longer lists the server, or none of its connections does.
void PlexBackend::probeActiveServer(std::function<void(bool found)> done) {
    const QString machineId = loadAuth()["active_server_machine_id"].toString();
    if (machineId.isEmpty()) { done(false); return; }

    auto *resReply = plexGet(serverResourcesUrl(), accountToken());
    connect(resReply, &QNetworkReply::finished, this, [this, resReply, machineId, done]() {
        resReply->deleteLater();
        QJsonArray connections;
        if (resReply->error() == QNetworkReply::NoError) {
            for (const auto &rv : QJsonDocument::fromJson(resReply->readAll()).array()) {
                const QJsonObject res = rv.toObject();
                if (res["clientIdentifier"].toString() == machineId
                    && res["provides"].toString().contains("server")) {
                    connections = res["connections"].toArray();
                    break;
                }
            }
        }
        probeConnections(connections, [this, machineId, done](QString uri) {
            QJsonObject auth = loadAuth();
            // None answered; or signed out, or another server chosen, meanwhile.
            if (uri.isEmpty() || auth["active_server_machine_id"].toString() != machineId) {
                done(false);
                return;
            }
            QJsonArray servers = auth["servers"].toArray();
            for (int i = 0; i < servers.size(); ++i) {
                QJsonObject s = servers[i].toObject();
                if (s["machineId"].toString() != machineId) continue;
                s["uri"] = uri;
                servers[i] = s;
            }
            auth["servers"]           = servers;
            auth["active_server_uri"] = uri;
            saveAuth(auth);
            done(true);
        });
    });
}

// ---------------------------------------------------------------------------
// load_users_from_cache
// ---------------------------------------------------------------------------

void PlexBackend::load_users_from_cache() {
    QJsonObject auth = loadAuth();
    QVariantList users;
    for (const auto &v : auth["users"].toArray())
        users.append(v.toObject().toVariantMap());
    // Signed in, with no one kept to choose: the account didn't come once
    // the sign-in's code was claimed (plex.tv a moment away), and only the
    // token was kept. Asked for again, as the sign-in does, rather than
    // answered with none: the users page would be empty at every opening.
    if (users.isEmpty() && !auth["auth_token"].toString().isEmpty()) {
        fetchUsersAndServers(auth["auth_token"].toString());
        return;
    }
    emit usersLoaded(users);
}

// ---------------------------------------------------------------------------
// select_user
// ---------------------------------------------------------------------------

void PlexBackend::select_user(const QString &userId, const QString &pin) {
    activateUser(userId, pin, [this, userId](const QVariantList &accessibleServers) {
        savePlexSetting("current_user_id", userId);
        emit serversLoaded(accessibleServers);
    });
}

// The module's settings in config.json (modules.<id>), through AppCore: a
// setting, and one saved. AppCore leaves a config.json it can't read as it
// is: this one key written over it would replace every setting the user has.
QJsonValue PlexBackend::plexSetting(const QString &key) const {
    return m_appCore ? QJsonValue::fromVariant(m_appCore->get_setting(kModuleId, key)) : QJsonValue();
}

void PlexBackend::savePlexSetting(const QString &key, const QJsonValue &value) {
    if (m_appCore)
        m_appCore->save_setting(kModuleId, key, value.toVariant());
}

// The server every request goes to from now on. ratingKeys are server-local,
// so the years cached for shows go with it: a key would name an unrelated
// show on the next server.
void PlexBackend::setActiveServer(const QString &uri, const QString &machineId) {
    m_showYears.clear();
    QJsonObject auth = loadAuth();
    auth["active_server_uri"]        = uri;
    auth["active_server_machine_id"] = machineId;
    saveAuth(auth);
}

// ---------------------------------------------------------------------------
// select_server
// ---------------------------------------------------------------------------

void PlexBackend::select_server(const QString &machineId) {
    QJsonObject auth = loadAuth();
    QJsonObject server;
    for (const auto &v : auth["servers"].toArray()) {
        QJsonObject s = v.toObject();
        if (s["machineId"].toString() == machineId) { server = s; break; }
    }
    if (server.isEmpty()) { emit errorOccurred("SERVER NOT FOUND"); return; }

    setActiveServer(server["uri"].toString(), machineId);
    savePlexSetting("server_machine_id", machineId);

    emit authSuccess();
}

// ---------------------------------------------------------------------------
// logout
// ---------------------------------------------------------------------------

void PlexBackend::logout() {
    QString token = accountToken();
    auto finish = [this]() {
        ++m_switchRequest;    // a switch under way would write the file again
        m_pendingPinUserId.clear();
        QFile::remove(m_dataRoot + "/plex_auth.json");
        QFile::remove(m_dataRoot + "/plex_key.pem");
        m_clientId.clear();
        m_deviceVerified = false;
        emit logoutComplete();
        emit authStateChanged();
    };
    if (token.isEmpty()) { finish(); return; }
    deleteDeviceThenAuth(token, finish);
}

void PlexBackend::deleteDeviceThenAuth(const QString &token, std::function<void()> finish) {
    // Fetch the device list to find our device's numeric Plex ID (not the UUID)
    auto *listReply = plexGet(QUrl(PLEX_TV + "/api/v2/devices"), token);
    connect(listReply, &QNetworkReply::finished, this,
            [this, listReply, token, finish]() {
        listReply->deleteLater();

        // No JWT-era self-deregistration endpoint exists yet in Plex's public API.
        // DELETE /api/v2/devices/{uuid} → 405, DELETE /api/v2/auth/jwk/{kid} → 404.
        // The legacy XML path returns 200 but only removes the legacy device record,
        // not the JWT registration visible in app.plex.tv. We fire it anyway as a
        // best-effort cleanup. The device is functionally dead after logout regardless:
        // plex_key.pem is deleted so it can never sign a refresh JWT.
        QString numericId;
        if (listReply->error() == QNetworkReply::NoError) {
            QJsonArray devices = QJsonDocument::fromJson(listReply->readAll()).array();
            QString ourId = clientId();
            for (const auto &dv : devices) {
                QJsonObject d = dv.toObject();
                if (d["clientIdentifier"].toString() == ourId) {
                    numericId = QString::number(d["id"].toInt());
                    break;
                }
            }
        }

        if (numericId.isEmpty()) { finish(); return; }

        auto *devReply = plexDelete(QUrl(PLEX_TV + "/devices/" + numericId + ".xml"), token);
        connect(devReply, &QNetworkReply::finished, this, [devReply, finish]() {
            devReply->deleteLater();
            finish();
        });
    });
}

// ---------------------------------------------------------------------------
// Browse
// ---------------------------------------------------------------------------

void PlexBackend::load_libraries() {
    const int request = ++m_librariesRequest;
    m_serverAuthRetried = false;
    m_serverProbeRetried = false;
    checkAndRefreshOnStartup([this, request]() {
        load_libraries_impl(request);
    });
}

void PlexBackend::load_libraries_impl(int request) {
    // A server slow to answer, left for another or its profile for another's,
    // doesn't put its libraries, nor why they didn't come, in the next one's
    // place: opened there, a library would be the other server's by its number.
    const int switches = m_switchRequest;
    const auto wanted = [this, request, switches] {
        return request == m_librariesRequest && switches == m_switchRequest;
    };
    if (!wanted()) return;

    QString uri   = serverUrl();
    QString token = serverToken();
    if (uri.isEmpty()) { emit errorOccurred("NO SERVER CONFIGURED"); return; }

    // The one line that says whether we are about to hand PMS something it can
    // use.  "JWT" here means a 401 is coming; see tokenShape.
    qWarning().noquote() << "[PlexAuth] load_libraries mid="
                         << midTail(loadAuth()["active_server_machine_id"].toString())
                         << "token=" << tokenShape(token);

    // Check continue watching
    QUrl cwUrl(uri + "/hubs/continueWatching");
    QUrlQuery cwq; cwq.addQueryItem("limit","1");
    cwUrl.setQuery(cwq);
    auto *cwReply = plexGet(cwUrl, token);
    connect(cwReply, &QNetworkReply::finished, this, [this, request, wanted, cwReply, uri, token]() {
        cwReply->deleteLater();
        if (!wanted()) return;
        bool hasCw = false;
        if (cwReply->error() == QNetworkReply::NoError) {
            QJsonArray hubs = QJsonDocument::fromJson(cwReply->readAll())
                              .object()["MediaContainer"].toObject()["Hub"].toArray();
            hasCw = !hubs.isEmpty() && !hubs[0].toObject()["Metadata"].toArray().isEmpty();
        }

        auto *secReply = plexGet(QUrl(uri + "/library/sections"), token);
        connect(secReply, &QNetworkReply::finished, this, [this, request, wanted, secReply, hasCw]() {
            secReply->deleteLater();
            if (!wanted()) return;
            int secStatus = secReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (secReply->error() != QNetworkReply::NoError) {
                const bool probed = m_serverProbeRetried;
                m_serverProbeRetried = false;
                if (secStatus == 498) {
                    handle498([this, request]{ load_libraries_impl(request); });
                } else if (secStatus == 401) {
                    // 401 from PMS means this server rejected our token — the plex.tv account
                    // auth is NOT invalidated. Do not delete plex_auth.json.
                    //
                    // The usual cause is a stale per-server token: the map is first written at
                    // link time straight from /api/v2/resources, where servers the user owns
                    // come back with a plex.tv JWT that PMS does not accept. activateUser swaps
                    // those for a PMS-usable token during user selection, but that swap is
                    // skipped silently if either of its two requests fails (a brief network
                    // blip during first-run setup is enough), leaving the JWT in place forever.
                    //
                    // So before surfacing an error, re-run activateUser for the active user to
                    // refetch and rewrite the token map, then retry once. m_serverAuthRetried
                    // keeps that to a single attempt.
                    // activateUser emits its own "USER NOT FOUND" if the id isn't in the
                    // cached users array, which would be a confusing thing to show here —
                    // so only take the retry path when we know it will resolve.
                    QJsonObject a = loadAuth();
                    QString uid = a["active_user_id"].toString();
                    bool known = false;
                    for (const auto &v : a["users"].toArray())
                        if (v.toObject()["id"].toString() == uid) { known = true; break; }
                    if (!m_serverAuthRetried && !uid.isEmpty() && known) {
                        m_serverAuthRetried = true;
                        qWarning("[PlexBackend] PMS rejected our token — refreshing server tokens and retrying");
                        // No PIN here: if the profile needs one, activateUser emits
                        // userPinRequired and the view prompts.
                        activateUser(uid, QString(),
                                     [this, request](const QVariantList &) { load_libraries_impl(request); });
                    } else {
                        m_serverAuthRetried = false;
                        // A JWT-shaped token means plex.tv never issued a server
                        // credential for us — naming that is more use than "try again".
                        emit errorOccurred(
                            serverToken().startsWith(QLatin1String("eyJ"))
                                ? "PLEX DID NOT ISSUE A SERVER TOKEN FOR THIS DEVICE. "
                                  "SIGN OUT AND SIGN IN AGAIN."
                                : "SERVER REJECTED THIS DEVICE. PLEASE TRY AGAIN.");
                    }
                } else if (secStatus == 0 && !probed) {
                    // No answer at all, as against a refusal: the server is no
                    // longer at the address kept for it since the sign-in (the
                    // router gave it another, or it was linked from another
                    // network or through the relay). Its connections are probed
                    // again, and the libraries asked for once more at the one
                    // that answers; m_serverProbeRetried keeps that to one go.
                    m_serverProbeRetried = true;
                    const QString failure = serverlog::why(secReply);
                    qWarning("[PlexBackend] server not reached — probing its connections again");
                    probeActiveServer([this, request, wanted, failure](bool found) {
                        if (!wanted()) return;
                        if (found) {
                            load_libraries_impl(request);
                            return;
                        }
                        m_serverProbeRetried = false;
                        emit errorOccurred("LOAD LIBRARIES FAILED: " + failure);
                    });
                } else {
                    emit errorOccurred("LOAD LIBRARIES FAILED: " + serverlog::why(secReply));
                }
                return;
            }
            m_serverAuthRetried = false; // this server accepted our token; re-arm the retry
            m_serverProbeRetried = false;
            QJsonArray sections = QJsonDocument::fromJson(secReply->readAll())
                                  .object()["MediaContainer"].toObject()["Directory"].toArray();

            QJsonObject auth = loadAuth();
            QString machineId = auth["active_server_machine_id"].toString();
            QJsonObject libEnabled = plexSetting("libraries").toObject();

            QVariantList items;
            if (hasCw)
                items.append(QVariantMap{{"key","continue_watching"},{"title","CONTINUE WATCHING"},
                                         {"sectionId",QVariant()},{"sectionType",QVariant()}});

            for (const auto &sv : sections) {
                QJsonObject s = sv.toObject();
                if (!kSupportedLibraryTypes.contains(s["type"].toString())) continue;
                QString key = s["key"].toString();
                QString libKey = machineId.isEmpty() ? key : machineId + "_" + key;
                if (!libEnabled.isEmpty() && !libEnabled[libKey].toBool(true)) continue;
                items.append(QVariantMap{
                    {"key",         key},
                    {"title",       s["title"].toString().toUpper()},
                    {"sectionId",   key},
                    {"sectionType", s["type"].toString()},
                });
            }

            // Probe for a live-TV DVR. When present, inject a synthetic "LIVE TV"
            // row right after CONTINUE WATCHING (mirrors that synthetic row). The
            // emit is deferred into this callback so the row's position is stable.
            QString uri = serverUrl(), token = serverToken();
            bool hadCw = hasCw;
            auto *dvrReply = plexGet(QUrl(uri + "/livetv/dvrs"), token);
            connect(dvrReply, &QNetworkReply::finished, this,
                    [this, wanted, dvrReply, items, hadCw]() mutable {
                dvrReply->deleteLater();
                if (!wanted()) return;
                bool hasLive = false;
                if (dvrReply->error() == QNetworkReply::NoError) {
                    QJsonArray dvrs = QJsonDocument::fromJson(dvrReply->readAll())
                                      .object()["MediaContainer"].toObject()["Dvr"].toArray();
                    for (const auto &dv : dvrs)
                        if (!dv.toObject()["lineup"].toString().isEmpty()) { hasLive = true; break; }
                }
                if (hasLive) {
                    items.insert(hadCw ? 1 : 0, QVariantMap{
                        {"key","live_tv"},{"title","LIVE TV"},
                        {"sectionId",QVariant()},{"sectionType",QVariant()}});
                }
                emit librariesLoaded(items);
            });
        });
    });
}

// A list like any other (loadList()), so a library's reply coming after it
// was asked for doesn't take its place; never kept, as a playback changes it.
void PlexBackend::load_continue_watching() {
    loadList(&PlexBackend::continueWatchingLoaded, QString(), QUrl(serverUrl() + "/hubs/continueWatching"),
             "CONTINUE WATCHING FAILED: ", [this] { load_continue_watching(); },
             [](const QByteArray &data) {
        QJsonArray hubs = QJsonDocument::fromJson(data)
                          .object()["MediaContainer"].toObject()["Hub"].toArray();
        QVariantList items;
        for (const auto &hv : hubs)
            for (const auto &mv : hv.toObject()["Metadata"].toArray())
                items.append(formatItem(mv.toObject()));
        return items;
    }, true);
}

void PlexBackend::load_section_hubs(const QString &sectionId) {
    QUrl url(serverUrl() + "/hubs/sections/" + sectionId);
    QUrlQuery q; q.addQueryItem("count","20"); url.setQuery(q);
    loadList(&PlexBackend::hubsLoaded, QString(), url, "LOAD HUBS FAILED: ",
             [this, sectionId] { load_section_hubs(sectionId); },
             [](const QByteArray &data) {
        QJsonArray hubs = QJsonDocument::fromJson(data)
                          .object()["MediaContainer"].toObject()["Hub"].toArray();
        QVariantList result;
        for (const auto &hv : hubs) {
            QJsonObject h = hv.toObject();
            if (h["Metadata"].toArray().isEmpty() && h["size"].toInt() == 0) continue;
            result.append(QVariantMap{
                {"title",   h["title"].toString().toUpper()},
                {"key",     h["key"].toString()},
                {"hubKey",  h["hubKey"].toString()},
            });
        }
        return result;
    }, false);
}

void PlexBackend::load_items_for_hub(const QString &hubKey) {
    QUrl url = hubKey.startsWith("http") ? QUrl(hubKey) : QUrl(serverUrl() + hubKey);
    loadList(&PlexBackend::itemsLoaded, "hub " + hubKey, url, "LOAD HUB ITEMS FAILED: ",
             [this, hubKey] { load_items_for_hub(hubKey); },
             [](const QByteArray &data) {
        QJsonObject container = QJsonDocument::fromJson(data).object();
        QJsonObject mc = container["MediaContainer"].toObject();
        return formatItems(mc.isEmpty() ? container["Metadata"].toArray() : mc["Metadata"].toArray());
    }, true);
}

QVariantList PlexBackend::readMetadata(const QByteArray &data) {
    return formatItems(QJsonDocument::fromJson(data)
                       .object()["MediaContainer"].toObject()["Metadata"].toArray());
}

void PlexBackend::load_library_all(const QString &sectionId) {
    QUrl url(serverUrl() + "/library/sections/" + sectionId + "/all");
    QUrlQuery q; q.addQueryItem("sort","titleSort"); url.setQuery(q);
    loadList(&PlexBackend::itemsLoaded, "library " + sectionId, url, "LOAD LIBRARY FAILED: ",
             [this, sectionId] { load_library_all(sectionId); }, readMetadata, true);
}

void PlexBackend::load_collections(const QString &sectionId) {
    loadList(&PlexBackend::collectionsLoaded, QString(),
             QUrl(serverUrl() + "/library/sections/" + sectionId + "/collections"),
             "LOAD COLLECTIONS FAILED: ", [this, sectionId] { load_collections(sectionId); },
             [](const QByteArray &data) {
        QJsonArray metadata = QJsonDocument::fromJson(data)
                              .object()["MediaContainer"].toObject()["Metadata"].toArray();
        QVariantList items;
        for (const auto &mv : metadata) {
            QJsonObject m = mv.toObject();
            items.append(QVariantMap{{"ratingKey",m["ratingKey"].toString()},
                                     {"title",m["title"].toString().toUpper()},{"type","collection"}});
        }
        return items;
    }, false);
}

void PlexBackend::load_collection_items(const QString &ratingKey) {
    loadList(&PlexBackend::itemsLoaded, "collection " + ratingKey,
             QUrl(serverUrl() + "/library/collections/" + ratingKey + "/items"),
             "LOAD COLLECTION ITEMS FAILED: ", [this, ratingKey] { load_collection_items(ratingKey); },
             readMetadata, true);
}

void PlexBackend::load_playlists(const QString &sectionId) {
    QUrl url(serverUrl() + "/playlists");
    QUrlQuery q; q.addQueryItem("sectionID",sectionId); q.addQueryItem("playlistType","video"); url.setQuery(q);
    loadList(&PlexBackend::playlistsLoaded, QString(), url, "LOAD PLAYLISTS FAILED: ",
             [this, sectionId] { load_playlists(sectionId); },
             [](const QByteArray &data) {
        QJsonArray metadata = QJsonDocument::fromJson(data)
                              .object()["MediaContainer"].toObject()["Metadata"].toArray();
        QVariantList items;
        for (const auto &mv : metadata) {
            QJsonObject m = mv.toObject();
            items.append(QVariantMap{{"ratingKey",m["ratingKey"].toString()},
                                     {"title",m["title"].toString().toUpper()},{"type","playlist"}});
        }
        return items;
    }, false);
}

void PlexBackend::load_playlist_items(const QString &ratingKey) {
    loadList(&PlexBackend::itemsLoaded, "playlist " + ratingKey,
             QUrl(serverUrl() + "/playlists/" + ratingKey + "/items"),
             "LOAD PLAYLIST ITEMS FAILED: ", [this, ratingKey] { load_playlist_items(ratingKey); },
             readMetadata, true);
}

void PlexBackend::load_categories(const QString &sectionId) {
    loadList(&PlexBackend::categoriesLoaded, QString(),
             QUrl(serverUrl() + "/library/sections/" + sectionId + "/filters"),
             "LOAD CATEGORIES FAILED: ", [this, sectionId] { load_categories(sectionId); },
             [sectionId](const QByteArray &data) {
        QJsonArray dirs = QJsonDocument::fromJson(data)
                          .object()["MediaContainer"].toObject()["Directory"].toArray();
        QVariantList items;
        for (const auto &fv : dirs) {
            QJsonObject f = fv.toObject();
            items.append(QVariantMap{
                {"key",        f["filter"].toString()},
                {"title",      f["title"].toString().toUpper()},
                {"sectionId",  sectionId},
                {"filterType", f["filterType"].toString("string")},
            });
        }
        return items;
    }, false);
}

void PlexBackend::load_category_items(const QString &sectionId, const QString &filterKey) {
    QString uri = serverUrl();
    auto retry = [this, sectionId, filterKey] { load_category_items(sectionId, filterKey); };
    if (filterKey.contains('=')) {
        // Filtered items: /library/sections/{id}/all?genre=50553
        QStringList parts = filterKey.split('=', Qt::KeepEmptyParts);
        QUrl url(uri + "/library/sections/" + sectionId + "/all");
        QUrlQuery q; q.addQueryItem(parts[0], parts[1]); q.addQueryItem("sort","titleSort"); url.setQuery(q);
        loadList(&PlexBackend::itemsLoaded, "category " + sectionId + ' ' + filterKey, url,
                 "LOAD CATEGORY ITEMS FAILED: ", retry, readMetadata, true);
    } else {
        // Filter values: /library/sections/{id}/genre
        loadList(&PlexBackend::itemsLoaded, QString(),
                 QUrl(uri + "/library/sections/" + sectionId + "/" + filterKey),
                 "LOAD CATEGORY ITEMS FAILED: ", retry,
                 [sectionId, filterKey](const QByteArray &data) {
            QJsonArray dirs = QJsonDocument::fromJson(data)
                              .object()["MediaContainer"].toObject()["Directory"].toArray();
            QVariantList items;
            for (const auto &dv : dirs) {
                QJsonObject d = dv.toObject();
                items.append(QVariantMap{
                    {"ratingKey", d["key"].toString()},
                    {"title",     d["title"].toString().toUpper()},
                    {"year",      QVariant()},
                    {"duration",  QVariant()},
                    {"viewOffset",0},
                    {"summary",   QString{}},
                    {"type",      "genre_item"},
                    {"_filterKey",filterKey},
                    {"_sectionId",sectionId},
                });
            }
            return items;
        }, false);
    }
}

// Folder browsing — Plex's "by folder" library view, which walks the library's
// on-disk directory tree instead of its metadata. A section's top level is
// /library/sections/{id}/folder; every level below it is reached by following the
// key the server put on the folder row (…/folder?parent=<n>), passed back here
// verbatim rather than rebuilt, so the parent ids stay the server's business.
//
// The response mixes two shapes: folder rows arrive under Directory on some PMS
// versions and under Metadata (type "folder") on others, while leaf media always
// arrives under Metadata. Both arrays are read, and a Metadata entry only counts
// as media when it carries a ratingKey.
void PlexBackend::load_folder(const QString &sectionId, const QString &folderKey) {
    QUrl url(serverUrl() + (folderKey.isEmpty() ? "/library/sections/" + sectionId + "/folder"
                                                : folderKey));
    loadList(&PlexBackend::folderLoaded, "folder " + sectionId + ' ' + folderKey, url,
             "LOAD FOLDERS FAILED: ", [this, sectionId, folderKey] { load_folder(sectionId, folderKey); },
             [sectionId](const QByteArray &data) {
        QJsonObject mc = QJsonDocument::fromJson(data).object()["MediaContainer"].toObject();
        QVariantList items;
        // A folder row with no key is not openable, so it is dropped rather than
        // listed as a dead end.
        auto appendFolder = [&items, &sectionId](const QJsonObject &d) {
            QString key = d["key"].toString();
            if (key.isEmpty()) return;
            items.append(QVariantMap{
                {"title",     d["title"].toString().toUpper()},
                {"type",      "folder"},
                {"folderKey", key},
                {"sectionId", sectionId},
            });
        };
        for (const auto &dv : mc["Directory"].toArray()) appendFolder(dv.toObject());
        for (const auto &mv : mc["Metadata"].toArray()) {
            QJsonObject m = mv.toObject();
            if (m["ratingKey"].toString().isEmpty() || m["type"].toString() == "folder")
                appendFolder(m);
            else
                items.append(formatItem(m));
        }
        return items;
    }, false);
}

void PlexBackend::check_section_capabilities(const QString &sectionId) {
    // Whether the section has hubs, which is all its menu (Library.qml) asks:
    // the menu offers its other lists whatever they hold. The library asked
    // about last is the one answered (m_capabilitiesRequest).
    const int request = ++m_capabilitiesRequest;
    QUrl hubsUrl(serverUrl() + "/hubs/sections/" + sectionId);
    QUrlQuery hq; hq.addQueryItem("count","1"); hubsUrl.setQuery(hq);
    auto *hubReply = plexGet(hubsUrl, serverToken());
    connect(hubReply, &QNetworkReply::finished, this, [this, hubReply, request, sectionId]() {
        hubReply->deleteLater();
        bool recommended = false;
        if (hubReply->error() == QNetworkReply::NoError) {
            QJsonArray hubs = QJsonDocument::fromJson(hubReply->readAll())
                              .object()["MediaContainer"].toObject()["Hub"].toArray();
            recommended = !hubs.isEmpty();
        } else if (hubReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
            // Asked again with the token renewed, unless the library was left meanwhile.
            handle498([this, request, sectionId] {
                if (request == m_capabilitiesRequest)
                    check_section_capabilities(sectionId);
            });
        }
        // Another library opened since: its menu is not this one's.
        if (request == m_capabilitiesRequest)
            emit capabilitiesLoaded(QVariantMap{{"recommended", recommended}});
    });
}

// ---------------------------------------------------------------------------
// Item detail & playback
// ---------------------------------------------------------------------------

QString PlexBackend::mediaFilePath(const QJsonObject &meta) {
    QJsonArray mediaArr = meta["Media"].toArray();
    if (mediaArr.isEmpty()) return {};
    QJsonArray partArr = mediaArr.first().toObject()["Part"].toArray();
    if (partArr.isEmpty()) return {};
    return partArr.first().toObject()["file"].toString();
}

QVariantMap PlexBackend::buildItemDetail(const QJsonObject &meta) const {
    const QString uri = serverUrl();
    // Guard against metadata with no media/part (e.g. an item the server can't
    // play). Return an empty map so callers fall back to their no-detail path
    // instead of emitting a detail with empty stream/part keys.
    QJsonArray mediaArr = meta["Media"].toArray();
    if (mediaArr.isEmpty()) return {};
    QJsonObject media = mediaArr.first().toObject();
    QJsonArray partArr = media["Part"].toArray();
    if (partArr.isEmpty()) return {};
    QJsonObject part  = partArr.first().toObject();
    QJsonArray streams = part["Stream"].toArray();

    static const QSet<QString> IMAGE_SUB_CODECS = {
        "pgssub","dvdsub","dvbsub","hdmv_pgs_subtitle","dvd_subtitle"
    };

    QVariantList audioStreams;
    QVariantList subtitleStreams;
    // The "OFF" pseudo-stream uses an empty language so subtitles-off carry-over
    // is matched by the Player via its explicit "__off__" sentinel, not by language.
    subtitleStreams.append(QVariantMap{{"id","0"},{"displayTitle","OFF"},
                                       {"language",""},
                                       {"selected",false},{"imageSubtitle",false}});
    QString selectedAudio, selectedSubtitle = "0";
    QString videoCodec;

    for (const auto &sv : streams) {
        QJsonObject s = sv.toObject();
        int st  = s["streamType"].toInt();
        QString sid   = QString::number(s["id"].toInt());
        QString title = s["displayTitle"].toString(s["language"].toString("UNKNOWN")).toUpper();
        // Prefer the ISO language code (stable across episodes); fall back to the
        // human-readable language name. Used for audio/subtitle carry-over matching.
        QString lang  = s["languageCode"].toString(s["language"].toString()).toLower();
        QString codec = s["codec"].toString().toLower();
        if (st == 1) {
            videoCodec = codec;
        } else if (st == 2) {
            audioStreams.append(QVariantMap{{"id",sid},{"displayTitle",title},{"language",lang}});
            if (s["selected"].toBool() && selectedAudio.isEmpty())
                selectedAudio = sid;
        } else if (st == 3) {
            bool isImage = IMAGE_SUB_CODECS.contains(codec);
            QString subKey = s["key"].toString();
            QString subUrl = subKey.isEmpty() ? "" : uri + subKey;
            subtitleStreams.append(QVariantMap{{"id",sid},{"displayTitle",title},{"language",lang},{"imageSubtitle",isImage},{"subUrl",subUrl}});
            if (s["selected"].toBool() && selectedSubtitle == "0")
                selectedSubtitle = sid;
        }
    }
    if (selectedAudio.isEmpty() && !audioStreams.isEmpty())
        selectedAudio = audioStreams[0].toMap()["id"].toString();

    bool forceTranscode = (videoQuality() != "auto");
    qDebug() << "[Plex] Item detail loaded — codec:" << videoCodec
             << "| quality:" << videoQuality()
             << "| playback:" << (forceTranscode ? "transcode" : "direct play");
    int duration = meta["duration"].toInt();

    return QVariantMap{
        {"ratingKey",        meta["ratingKey"].toString()},
        {"guid",             meta["guid"].toString()},
        {"title",            meta["title"].toString().toUpper()},
        {"editionTitle",     meta["editionTitle"].toString()},
        {"year",             meta["year"].toVariant()},
        {"duration",         duration},
        {"viewOffset",       meta["viewOffset"].toInt()},
        {"summary",          meta["summary"].toString()},
        {"partKey",          part["key"].toString()},
        {"partId",           QString::number(part["id"].toInt())},
        {"audioStreams",     audioStreams},
        {"subtitleStreams",  subtitleStreams},
        {"selectedAudioId",  selectedAudio},
        {"selectedSubtitleId", selectedSubtitle},
        {"durationDisplay",  msToDisplay(duration)},
        {"forceTranscode",   forceTranscode},
        {"type",             meta["type"].toString()},
        {"index",            meta["index"].toInt()},
        {"parentIndex",      meta["parentIndex"].toInt()},
        {"parentRatingKey",  meta["parentRatingKey"].toString()},
        {"grandparentTitle", meta["grandparentTitle"].toString()},
        {"parentTitle",      meta["parentTitle"].toString()},
        {"parentYear",       meta["parentYear"].toVariant()},
        {"grandparentRatingKey", meta["grandparentRatingKey"].toString()},
    };
}

void PlexBackend::load_show_year(const QString &showRatingKey) {
    if (showRatingKey.isEmpty()) return;
    const auto cached = m_showYears.constFind(showRatingKey);
    if (cached != m_showYears.constEnd()) {
        emit showYearReady(showRatingKey, *cached);
        return;
    }

    QString uri = serverUrl(), token = serverToken();
    auto *reply = plexGet(QUrl(uri + "/library/metadata/" + showRatingKey), token);
    connect(reply, &QNetworkReply::finished, this, [this, reply, showRatingKey]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                handle498([this, showRatingKey]{ load_show_year(showRatingKey); }); return;
            }
            // Only a card's filename depends on this, so a failure is silent —
            // the caller falls back to a name without the year.
            return;
        }
        QJsonArray metaArr = QJsonDocument::fromJson(reply->readAll())
                             .object()["MediaContainer"].toObject()["Metadata"].toArray();
        if (metaArr.isEmpty()) return;
        const int year = metaArr[0].toObject()["year"].toInt();
        m_showYears.insert(showRatingKey, year);
        emit showYearReady(showRatingKey, year);
    });
}

void PlexBackend::load_item_detail(const QString &ratingKey) {
    QString uri = serverUrl(), token = serverToken();
    const int request = ++m_detailRequest;
    auto *reply = plexGet(QUrl(uri + "/library/metadata/" + ratingKey), token);
    connect(reply, &QNetworkReply::finished, this, [this, reply, ratingKey, request]() {
        reply->deleteLater();
        // Another item asked for since: this one was left.
        if (request != m_detailRequest) return;
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                handle498([this, ratingKey]{ load_item_detail(ratingKey); }); return;
            }
            // The detail page says that its item didn't come, the log which
            // and from where (serverlog): here, for an answer without the
            // item, and for an item with nothing to play.
            serverlog::loadFailed("Plex", "item " + ratingKey, reply);
            emit errorOccurred("LOAD DETAIL FAILED: " + serverlog::why(reply)); return;
        }
        QJsonArray metaArr = QJsonDocument::fromJson(reply->readAll())
                             .object()["MediaContainer"].toObject()["Metadata"].toArray();
        if (metaArr.isEmpty()) {
            serverlog::loadFailed("Plex", "item " + ratingKey, reply, QStringLiteral("the answer has no such item"));
            emit errorOccurred("LOAD DETAIL FAILED: empty metadata"); return;
        }
        const QVariantMap detail = buildItemDetail(metaArr[0].toObject());
        if (detail.isEmpty())
            serverlog::loadFailed("Plex", "item " + ratingKey, reply,
                                  QStringLiteral("the server has nothing of it to play"));
        emit itemLoaded(detail);
    });
}

void PlexBackend::load_children(const QString &ratingKey) {
    QString uri = serverUrl(), token = serverToken();
    const int request = ++m_childrenRequest;
    auto *reply = plexGet(QUrl(uri + "/library/metadata/" + ratingKey + "/children"), token);
    connect(reply, &QNetworkReply::finished, this, [this, reply, ratingKey, request]() {
        reply->deleteLater();
        // Another item's children asked for since: this one was left.
        if (request != m_childrenRequest) return;
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                handle498([this, ratingKey]{ load_children(ratingKey); }); return;
            }
            // As the detail page's item: a show's page without its seasons,
            // or a season's without its episodes, is said and logged.
            serverlog::loadFailed("Plex", "the seasons or episodes of item " + ratingKey, reply);
            emit errorOccurred("LOAD CHILDREN FAILED: " + serverlog::why(reply)); return;
        }
        struct Children { bool isList; QVariantList rows; };
        auto read = [data = reply->readAll()] {
            const QJsonObject answer = QJsonDocument::fromJson(data).object();
            return Children{ answer.contains(QLatin1String("MediaContainer")),
                             formatItems(answer["MediaContainer"].toObject()["Metadata"].toArray()) };
        };
        offThread(this, read, [this, url = reply->url(), ratingKey, request](const Children &children) {
            if (request != m_childrenRequest) return;
            if (!children.isList)
                serverlog::loadFailed("Plex", "the seasons or episodes of item " + ratingKey, url,
                                      QStringLiteral("the answer is not a list"));
            emit childrenLoaded(RowList::of(children.rows));
        });
    });
}

void PlexBackend::load_extras(const QString &ratingKey) {
    QString uri = serverUrl(), token = serverToken();
    const int request = ++m_extrasRequest;
    auto *reply = plexGet(QUrl(uri + "/library/metadata/" + ratingKey + "/extras"), token);
    connect(reply, &QNetworkReply::finished, this, [this, reply, ratingKey, request]() {
        reply->deleteLater();
        // Another item's extras asked for since: this one was left, and its
        // extras are not the page's that is shown now.
        if (request != m_extrasRequest) return;
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                // Left meanwhile, it isn't asked again in the next one's place.
                handle498([this, request, ratingKey] {
                    if (request == m_extrasRequest)
                        load_extras(ratingKey);
                });
                return;
            }
            // No errorOccurred here: the detail views' error handlers reset
            // loading/play state, and a failed extras fetch must not do that.
            // The page then has no EXTRAS row and no word of why: the log
            // says it, in a release build too.
            serverlog::loadFailed("Plex", "the extras of item " + ratingKey, reply);
            emit extrasLoaded(QVariantList{}); return;
        }
        QJsonArray metadata = QJsonDocument::fromJson(reply->readAll())
                              .object()["MediaContainer"].toObject()["Metadata"].toArray();
        QVariantList items;
        for (const auto &mv : metadata) {
            QJsonObject meta = mv.toObject();
            QVariantMap detail = buildItemDetail(meta);
            if (detail.isEmpty()) continue; // metadata-only extra, nothing playable

            // "behindTheScenes" → "BEHIND THE SCENES". Plex's own UI shortens
            // the raw "sceneOrSample" subtype to just "Scene"; match that.
            QString subtype = meta["subtype"].toString();
            QString label;
            if (subtype == "sceneOrSample") {
                label = QStringLiteral("SCENE");
            } else {
                for (const QChar &c : subtype) {
                    if (c.isUpper() && !label.isEmpty()) label += ' ';
                    label += c.toUpper();
                }
            }
            detail["extraTypeLabel"] = label.isEmpty() ? QStringLiteral("EXTRA") : label;
            items.append(detail);
        }
        emit extrasLoaded(items);
    });
}

void PlexBackend::load_on_deck_for(const QString &ratingKey) {
    QString uri = serverUrl(), token = serverToken();
    const int request = ++m_onDeckRequest;
    auto *reply = plexGet(QUrl(uri + "/library/metadata/" + ratingKey + "/onDeck"), token);
    connect(reply, &QNetworkReply::finished, this, [this, reply, ratingKey, request]() {
        reply->deleteLater();
        // Another show's asked for since (its PLAY): this one was left, and
        // opens no episode from that show's page.
        if (request != m_onDeckRequest) return;
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                // Left meanwhile, it isn't asked again in the next one's place.
                handle498([this, request, ratingKey] {
                    if (request == m_onDeckRequest)
                        load_on_deck_for(ratingKey);
                });
                return;
            }
            emit inProgressEpisodeLoaded(QVariantMap{}); return;
        }
        // The show's On Deck is the episode to watch next, whether started or
        // not: the server's own pick, which passes over Specials. Only an
        // empty one leaves the choice to the page.
        QJsonArray metadata = QJsonDocument::fromJson(reply->readAll())
                              .object()["MediaContainer"].toObject()["Metadata"].toArray();
        for (const auto &mv : metadata) {
            QJsonObject m = mv.toObject();
            if (!m["ratingKey"].toString().isEmpty()) {
                emit inProgressEpisodeLoaded(formatItem(m));
                return;
            }
        }
        emit inProgressEpisodeLoaded(QVariantMap{});
    });
}

void PlexBackend::load_next_episode(const QString &currentRatingKey) {
    const int request = ++m_nextRequest;
    QString uri = serverUrl(), token = serverToken();
    // Step 1: fetch the current episode's metadata to learn its season
    // (parentRatingKey) and episode number (index).
    auto *reply = plexGet(QUrl(uri + "/library/metadata/" + currentRatingKey), token);
    connect(reply, &QNetworkReply::finished, this, [this, reply, request, currentRatingKey, uri, token]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                // A lookup given up meanwhile isn't tried again.
                handle498([this, request, currentRatingKey] {
                    if (request == m_nextRequest)
                        load_next_episode(currentRatingKey);
                });
                return;
            }
            nextFailed(request, reply); return;
        }
        QJsonArray metaArr = QJsonDocument::fromJson(reply->readAll())
                             .object()["MediaContainer"].toObject()["Metadata"].toArray();
        if (metaArr.isEmpty()) { answerNext(request, {}); return; }
        QJsonObject meta = metaArr[0].toObject();

        const QString seasonKey   = meta["parentRatingKey"].toString();
        const int     currentIndex = meta["index"].toInt();
        const QString showKey     = meta["grandparentRatingKey"].toString();
        const int     seasonIndex = meta["parentIndex"].toInt();
        // Server-side file of the episode that just finished. Stacked shows back
        // several episode entries with ONE physical file (e.g. an "E01-E02" file);
        // advancing into such a sibling would just replay the same file, so we
        // skip every sibling sharing this path and land on the next distinct file.
        const QString currentFile = mediaFilePath(meta);
        if (meta["type"].toString() != "episode" || seasonKey.isEmpty()) {
            answerNext(request, {}); return;
        }

        // Step 2: fetch the season's episodes and pick the one whose index is the
        // smallest value strictly greater than the current episode (robust to gaps
        // and arbitrary ordering), skipping siblings backed by the same file.
        auto *childReply = plexGet(QUrl(uri + "/library/metadata/" + seasonKey + "/children"), token);
        connect(childReply, &QNetworkReply::finished, this,
                [this, childReply, request, currentRatingKey, currentIndex, currentFile, showKey, seasonIndex,
                 uri, token]() {
            childReply->deleteLater();
            if (childReply->error() != QNetworkReply::NoError) {
                if (childReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                    // A lookup given up meanwhile isn't tried again.
                    handle498([this, request, currentRatingKey] {
                        if (request == m_nextRequest)
                            load_next_episode(currentRatingKey);
                    });
                    return;
                }
                nextFailed(request, childReply); return;
            }
            QJsonArray eps = QJsonDocument::fromJson(childReply->readAll())
                             .object()["MediaContainer"].toObject()["Metadata"].toArray();
            QString nextKey;
            int nextIndex = 0;
            for (const auto &ev : eps) {
                QJsonObject e = ev.toObject();
                int idx = e["index"].toInt();
                const QString file = mediaFilePath(e);
                // Skip siblings that share the just-played file (stacked entries).
                const bool sameFile = (!currentFile.isEmpty() && file == currentFile);
                if (idx > currentIndex && !sameFile && (nextKey.isEmpty() || idx < nextIndex)) {
                    nextIndex = idx;
                    nextKey   = e["ratingKey"].toString();
                }
            }
            if (!nextKey.isEmpty()) {
                nextEpisodeDetail(request, currentRatingKey, nextKey);
                return;
            }
            // The season's last: the next season's first episode, from the
            // show's episodes in order (allLeaves). Specials (season 0) are
            // passed over, and a special that ends goes nowhere.
            if (showKey.isEmpty() || seasonIndex <= 0) { answerNext(request, {}); return; }
            auto *leavesReply = plexGet(QUrl(uri + "/library/metadata/" + showKey + "/allLeaves"), token);
            connect(leavesReply, &QNetworkReply::finished, this,
                    [this, leavesReply, request, currentRatingKey, currentFile, seasonIndex]() {
                leavesReply->deleteLater();
                if (leavesReply->error() != QNetworkReply::NoError) {
                    if (leavesReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                        handle498([this, request, currentRatingKey] {
                            if (request == m_nextRequest)
                                load_next_episode(currentRatingKey);
                        });
                        return;
                    }
                    nextFailed(request, leavesReply); return;
                }
                auto first = [data = leavesReply->readAll(), currentFile, seasonIndex] {
                    QString firstKey;
                    int firstSeason = 0, firstIndex = 0;
                    for (const auto &lv : QJsonDocument::fromJson(data).object()["MediaContainer"]
                                              .toObject()["Metadata"].toArray()) {
                        const QJsonObject e = lv.toObject();
                        const int season = e["parentIndex"].toInt();
                        const int idx = e["index"].toInt();
                        if (season <= seasonIndex) continue;
                        if (!currentFile.isEmpty() && mediaFilePath(e) == currentFile) continue;
                        if (firstKey.isEmpty() || season < firstSeason
                            || (season == firstSeason && idx < firstIndex)) {
                            firstKey = e["ratingKey"].toString();
                            firstSeason = season;
                            firstIndex = idx;
                        }
                    }
                    return firstKey;
                };
                offThread(this, first, [this, request, currentRatingKey](const QString &firstKey) {
                    if (firstKey.isEmpty()) answerNext(request, {});
                    else nextEpisodeDetail(request, currentRatingKey, firstKey);
                });
            });
        });
    });
}

// The episode load_next_episode() found, with the detail to play it.
void PlexBackend::nextEpisodeDetail(int request, const QString &currentRatingKey, const QString &nextKey) {
    auto *detailReply = plexGet(QUrl(serverUrl() + "/library/metadata/" + nextKey), serverToken());
    connect(detailReply, &QNetworkReply::finished, this,
            [this, detailReply, request, currentRatingKey]() {
        detailReply->deleteLater();
        if (detailReply->error() != QNetworkReply::NoError) {
            if (detailReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                // A lookup given up meanwhile isn't tried again.
                handle498([this, request, currentRatingKey] {
                    if (request == m_nextRequest)
                        load_next_episode(currentRatingKey);
                });
                return;
            }
            nextFailed(request, detailReply); return;
        }
        QJsonArray arr = QJsonDocument::fromJson(detailReply->readAll())
                         .object()["MediaContainer"].toObject()["Metadata"].toArray();
        if (arr.isEmpty()) { answerNext(request, {}); return; }
        answerNext(request, buildItemDetail(arr[0].toObject()));
    });
}

// ---------------------------------------------------------------------------
// NFC card resolution
//
// An NFC card stores a Plex guid verbatim (e.g. "plex://show/5f57bdaf…"), never
// a ratingKey: guids survive library re-scans and moves between servers, which a
// physical card on a shelf needs and a ratingKey cannot promise.
//
// Resolution starts with an unscoped /library/all?guid= query. Unscoped matters
// twice over: it searches every section, so the card says *what* to play and we
// decide *where* it lives, and it needs no "type" hint (a section-scoped query
// would require type=4 to match episodes).
//
// That query identifies the item but never returns a playable one: /library/all
// omits Media/Part unless a type= filter is supplied, and the type is exactly
// what we are asking it for. So the chosen item is always re-fetched by
// ratingKey, which does carry Media.
//
// Verified against PMS 2026-08-20 at movie/show/season/episode level. External
// ids (imdb://, tmdb://, tvdb://) do NOT resolve through this filter even though
// they appear in the item's Guid[] array — only plex:// guids work.
// ---------------------------------------------------------------------------

// Every episode under a show or season, in season/episode order: its
// allLeaves, one request whatever the seasons, where asking for the show's
// seasons and then each one's episodes was a request per season (a PLAY ALL
// of a collection of shows, hundreds). Errors yield an empty pool, which
// every caller here treats as "nothing to play": it is never short of a
// season, as an on-deck card would then play the wrong episode and a
// shuffle keep a bag short of it for a whole cycle. A stale token (498) is
// refreshed and the episodes asked for again first.
void PlexBackend::fetchEpisodePool(const QString &scopeRatingKey,
                                   std::function<void(const QVariantList &)> callback,
                                   std::function<bool()> wanted) {
    queuedGet(QUrl(serverUrl() + "/library/metadata/" + scopeRatingKey + "/allLeaves"),
              [this, scopeRatingKey, callback, wanted](QNetworkReply *reply) {
        if (!reply) { callback({}); return; }
        if (reply->error() != QNetworkReply::NoError
            && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
            handle498([this, scopeRatingKey, callback, wanted] { fetchEpisodePool(scopeRatingKey, callback, wanted); });
            return;
        }
        if (reply->error() != QNetworkReply::NoError) { callback({}); return; }
        offThread(this, [data = reply->readAll()] { return readMetadata(data); }, callback);
    }, wanted);
}

// Picks the episode an on-deck (default) show/season card should play.
//
// Derived from the pool rather than /library/metadata/{key}/onDeck, for two
// reasons: that endpoint 404s outright when a show has nothing on deck (fully
// unwatched or fully watched), and load_on_deck_for only reports episodes with
// viewOffset > 0, so it answers "what's part-watched", not "what's next". The
// pool is already in season/episode order, so first-in-progress →
// first-unwatched → first is exactly on-deck.
QVariantMap PlexBackend::pickOnDeckEpisode(const QVariantList &pool) {
    if (pool.isEmpty()) return {};
    for (const auto &v : pool) {
        if (v.toMap()["viewOffset"].toInt() > 0) return v.toMap();
    }
    for (const auto &v : pool) {
        if (v.toMap()["viewCount"].toInt() == 0) return v.toMap();
    }
    return pool.first().toMap();
}

// Draws the next episode for a shuffle card.
//
// A bag — a shuffled permutation played to exhaustion, then reshuffled — rather
// than an independent random draw each time. Independent draws repeat and clump
// badly over the hours a jukebox card runs, and because shuffle playback reports
// no timeline there is no watched state to fall back on for variety. The bag is
// rebuilt when the card's scope changes or the permutation runs out, which also
// bounds how stale it can get if the library changes mid-session.
QString PlexBackend::takeFromShuffleBag(const QString &scopeRatingKey,
                                        const QVariantList &pool) {
    if (pool.isEmpty()) return {};

    if (m_shuffleScope != scopeRatingKey || m_shuffleBag.isEmpty()) {
        m_shuffleScope = scopeRatingKey;
        m_shuffleBag.clear();
        for (const auto &v : pool) {
            const QString key = v.toMap()["ratingKey"].toString();
            if (!key.isEmpty()) m_shuffleBag.append(key);
        }
        // Fisher-Yates.
        for (qsizetype i = m_shuffleBag.size() - 1; i > 0; --i)
            m_shuffleBag.swapItemsAt(i, QRandomGenerator::global()->bounded(int(i) + 1));

        // Don't let a reshuffle replay the episode that just finished.
        if (m_shuffleBag.size() > 1 && m_shuffleBag.constLast() == m_lastShuffledKey)
            m_shuffleBag.swapItemsAt(m_shuffleBag.size() - 1, 0);

        qDebug("[Plex] Shuffle bag rebuilt for scope %s — %lld episodes",
               qPrintable(scopeRatingKey), qlonglong(m_shuffleBag.size()));
    }

    // Drawn from the back so the swap above targets the next one out.
    m_lastShuffledKey = m_shuffleBag.takeLast();
    return m_lastShuffledKey;
}

// Loads a chosen episode's full detail and emits it as the card's result.
void PlexBackend::emitCardDetail(int request, const QString &ratingKey, bool trackProgress,
                                 const QString &scopeRatingKey) {
    auto *reply = plexGet(QUrl(serverUrl() + "/library/metadata/" + ratingKey), serverToken());
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, request, ratingKey, trackProgress, scopeRatingKey]() {
        reply->deleteLater();
        // The card given up, or another tapped, as its item came.
        if (request != m_cardRequest) return;
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                handle498([this, request, ratingKey, trackProgress, scopeRatingKey] {
                    if (request == m_cardRequest)
                        emitCardDetail(request, ratingKey, trackProgress, scopeRatingKey);
                });
                return;
            }
            emit cardError(QStringLiteral("COULD NOT LOAD ITEM")); return;
        }
        QJsonArray arr = QJsonDocument::fromJson(reply->readAll())
                         .object()["MediaContainer"].toObject()["Metadata"].toArray();
        if (arr.isEmpty()) { emit cardError(QStringLiteral("COULD NOT LOAD ITEM")); return; }
        QVariantMap detail = buildItemDetail(arr[0].toObject());
        if (detail.isEmpty()) {
            emit cardError(QStringLiteral("THIS ITEM HAS NO PLAYABLE MEDIA")); return;
        }
        detail["trackProgress"] = trackProgress;
        // Non-empty only for a shuffle card: it tells the Player which show or
        // season to draw the next episode from when this one ends.
        detail["cardScope"] = scopeRatingKey;
        emit cardItemReady(detail);
    });
}

// Same fetch, reported through the signal the Player's autoplay already handles.
// An empty map means "nothing to advance to", which the Player treats as the end.
void PlexBackend::emitNextEpisode(int request, const QString &ratingKey) {
    if (ratingKey.isEmpty()) { answerNext(request, {}); return; }
    auto *reply = plexGet(QUrl(serverUrl() + "/library/metadata/" + ratingKey), serverToken());
    connect(reply, &QNetworkReply::finished, this, [this, reply, request, ratingKey]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                // A lookup given up meanwhile isn't tried again.
                handle498([this, request, ratingKey] {
                    if (request == m_nextRequest)
                        emitNextEpisode(request, ratingKey);
                });
                return;
            }
            nextFailed(request, reply); return;
        }
        QJsonArray arr = QJsonDocument::fromJson(reply->readAll())
                         .object()["MediaContainer"].toObject()["Metadata"].toArray();
        if (arr.isEmpty()) { answerNext(request, {}); return; }
        answerNext(request, buildItemDetail(arr[0].toObject()));
    });
}

void PlexBackend::answerNext(int request, const QVariantMap &detail) {
    if (request == m_nextRequest)
        emit nextEpisodeReady(detail);
}

// A request for the next item failed. One the server turns down (gone from
// it, or not for this profile) is an item to pass over. Anything else, the
// network gone or the server restarting, or the server taking none of this
// device's requests (401), says nothing of the item: told as an error, or a
// queue would run through every item it has left.
void PlexBackend::nextFailed(int request, const QNetworkReply *reply) {
    if (request != m_nextRequest)
        return;
    if (refused(reply) && reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 401)
        emit nextEpisodeReady(QVariantMap{});
    else
        emit errorOccurred("LOAD NEXT VIDEO FAILED: " + serverlog::why(reply));
}

void PlexBackend::load_random_episode(const QString &scopeRatingKey) {
    const int request = ++m_nextRequest;
    if (scopeRatingKey.isEmpty()) { answerNext(request, {}); return; }
    // The bag kept for this show or season still has episodes in it: the
    // next is drawn from it as it is. Only a new bag is made of the pool:
    // asking for that at every episode was a request to the server for a
    // bag that didn't need it.
    if (m_shuffleScope == scopeRatingKey && !m_shuffleBag.isEmpty()) {
        m_lastShuffledKey = m_shuffleBag.takeLast();
        emitNextEpisode(request, m_lastShuffledKey);
        return;
    }
    fetchEpisodePool(scopeRatingKey, [this, request, scopeRatingKey](const QVariantList &pool) {
        // Nothing drawn from the bag for a draw no longer waited for.
        if (request == m_nextRequest)
            emitNextEpisode(request, takeFromShuffleBag(scopeRatingKey, pool));
    }, [this, request] { return request == m_nextRequest; });
}

// A guard, not a policy: a queue is just a list of ratingKeys, but a very large
// collection of shows would otherwise fan out into thousands of entries — and
// every one of them was a request. Nothing real comes close.
static constexpr int kMaxQueueItems = 2000;

// Expands a PLAY ALL / SHUFFLE selection into what actually plays.
//
// Shows are the only rows that need expanding: seasons were already flattened
// when the list was loaded, so everything else is a leaf. flattenSeasons itself
// can't do this job — it builds the *displayed* list, and expanding shows there
// would make a collection of shows browse as a wall of episodes.
//
// The shows fan out in parallel into ordered slots, so a collection's episodes
// stay grouped by show, in season/episode order, however the replies land. A
// show whose fetch fails contributes nothing and never stalls the queue:
// fetchEpisodePool reports an empty pool on error rather than not reporting.
void PlexBackend::expand_queue(const QVariantList &items) {
    const int request = ++m_queueRequest;
    int showCount = 0;
    for (const auto &v : items) {
        if (v.toMap()["type"].toString() == QLatin1String("show")) showCount++;
    }

    // No shows: the selection is already the queue, so answer without a round trip.
    if (showCount == 0) {
        QStringList keys;
        for (const auto &v : items) {
            const QString key = v.toMap()["ratingKey"].toString();
            if (!key.isEmpty()) keys.append(key);
        }
        emit queueReady(keys);
        return;
    }

    auto *keySlots =  new QList<QStringList>(items.size());
    auto *pending = new int(showCount);

    for (int i = 0; i < items.size(); i++) {
        const QVariantMap item = items[i].toMap();
        const QString key = item["ratingKey"].toString();
        if (item["type"].toString() != QLatin1String("show")) {
            if (!key.isEmpty()) (*keySlots)[i] = QStringList{key};
            continue;
        }
        const int idx = i;
        fetchEpisodePool(key, [this, keySlots, pending, idx, request](const QVariantList &pool) {
            QStringList episodes;
            for (const auto &v : pool) {
                const QString epKey = v.toMap()["ratingKey"].toString();
                if (!epKey.isEmpty()) episodes.append(epKey);
            }
            (*keySlots)[idx] = episodes;
            if (--(*pending) == 0) {
                QStringList result;
                for (const auto &bucket : *keySlots) result.append(bucket);
                delete keySlots;
                delete pending;
                // Given up on (cancel_stream), or another set asked for
                // since: this one plays nowhere.
                if (request != m_queueRequest) return;
                if (result.size() > kMaxQueueItems) {
                    qWarning("[Plex] queue truncated from %lld to %d items",
                             qlonglong(result.size()), kMaxQueueItems);
                    result = result.mid(0, kMaxQueueItems);
                }
                emit queueReady(result);
            }
        }, [this, request] { return request == m_queueRequest; });
    }
}

// A queue's order is decided in QML from rows that are already loaded, so this
// only has to resolve one ratingKey — which emitNextEpisode already does, through
// the signal the Player's advance path consumes. An empty key (queue exhausted)
// reports an empty map, which the Player treats as the end.
void PlexBackend::load_queue_item(const QString &ratingKey) {
    emitNextEpisode(++m_nextRequest, ratingKey);
}

void PlexBackend::resolve_card(const QString &guid, const QString &mode) {
    // The card asked for last is the one answered (m_cardRequest): every
    // step of the lookup below is for this one, or dropped.
    const int request = ++m_cardRequest;
    if (guid.isEmpty()) { emit cardError(QStringLiteral("THIS CARD HAS NO PLEX ITEM")); return; }
    const QString uri = serverUrl(), token = serverToken();
    if (uri.isEmpty() || token.isEmpty()) {
        emit cardError(QStringLiteral("NOT SIGNED IN TO PLEX")); return;
    }

    // A shuffle card is a jukebox: it must not disturb the show's real progress,
    // so its playback reports no timeline at all (see Player.qml trackProgress).
    const bool trackProgress = (mode != QLatin1String("shuffle"));

    QUrl url(uri + "/library/all");
    QUrlQuery q;
    q.addQueryItem("guid", guid);
    url.setQuery(q);

    auto *reply = plexGet(url, token);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, request, guid, mode, trackProgress]() {
        reply->deleteLater();
        // The card given up, or another tapped, meanwhile: nothing more is
        // asked for this one, and no one is told of it.
        if (request != m_cardRequest) return;
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                handle498([this, request, guid, mode] {
                    if (request == m_cardRequest)
                        resolve_card(guid, mode);
                });
                return;
            }
            emit cardError(QStringLiteral("PLEX SERVER UNREACHABLE")); return;
        }
        QJsonArray arr = QJsonDocument::fromJson(reply->readAll())
                         .object()["MediaContainer"].toObject()["Metadata"].toArray();
        if (arr.isEmpty()) {
            // Also the "this user can't see it" case: Plex filters by the token's
            // access rather than returning 403, so a permission miss looks the same.
            emit cardError(QStringLiteral("NOT FOUND ON THIS SERVER")); return;
        }

        const QJsonObject meta = arr[0].toObject();
        const QString type = meta["type"].toString();
        const QString ratingKey = meta["ratingKey"].toString();
        qDebug() << "[Plex] Card resolved —" << type << meta["title"].toString()
                 << "| mode:" << (mode.isEmpty() ? QStringLiteral("(default)") : mode);

        // The guid query identifies the item but cannot play it: /library/all omits
        // Media/Part unless given a type= filter, and the type isn't known until
        // this response arrives. So every path re-fetches the chosen item by
        // ratingKey, which always carries Media. Shows and seasons additionally
        // have to be resolved down to an episode first — buildItemDetail on one of
        // them returns an empty map that would read as a generic failure.
        if (type == QLatin1String("movie") || type == QLatin1String("episode")
            || type == QLatin1String("clip")) {
            // No scope: a single item has nothing to shuffle within.
            emitCardDetail(request, ratingKey, trackProgress, QString());
            return;
        }

        if (type != QLatin1String("season") && type != QLatin1String("show")) {
            emit cardError(QStringLiteral("UNSUPPORTED ITEM TYPE"));
            return;
        }

        const bool shuffle = (mode == QLatin1String("shuffle"));
        fetchEpisodePool(ratingKey, [this, request, ratingKey, shuffle, trackProgress](const QVariantList &pool) {
            // Left as its episodes came: nothing drawn from the bag for it.
            if (request != m_cardRequest) return;
            if (pool.isEmpty()) { emit cardError(QStringLiteral("NO EPISODES FOUND")); return; }
            if (shuffle) {
                // The first episode is drawn from the same bag the autoplay
                // advance draws from, so a card's whole run is one permutation
                // rather than a random first pick followed by a separate cycle.
                // The scope travels with the detail so the Player can ask for the
                // next draw when this episode ends.
                emitCardDetail(request, takeFromShuffleBag(ratingKey, pool), trackProgress, ratingKey);
                return;
            }
            const QVariantMap pick = pickOnDeckEpisode(pool);
            if (pick.isEmpty()) { emit cardError(QStringLiteral("NO EPISODES FOUND")); return; }
            emitCardDetail(request, pick["ratingKey"].toString(), trackProgress, QString());
        }, [this, request] { return request == m_cardRequest; });
    });
}

// An NFC card can also name a whole set. Its ref carries the ratingKey rather
// than a guid: collections and playlists are server-local, user-created objects
// with no metadata-agent guid to be portable with, so a server-local id costs
// nothing and buys a one-request resolve.
//
// The rows come back in the same shape the list view hands to expand_queue —
// formatItem plus flattenSeasons, exactly as load_collection_items and
// load_playlist_items build them — so the card path and the in-app PLAY ALL /
// SHUFFLE rows expand and order a set identically.
void PlexBackend::resolve_card_queue(const QString &ref) {
    static const QString kCollectionPrefix = QStringLiteral("plex://collection/");
    static const QString kPlaylistPrefix   = QStringLiteral("plex://playlist/");

    // A card as resolve_card()'s is: the one asked for last is answered.
    const int request = ++m_cardRequest;
    QString path;
    if (ref.startsWith(kCollectionPrefix))
        path = "/library/collections/" + ref.mid(kCollectionPrefix.size()) + "/items";
    else if (ref.startsWith(kPlaylistPrefix))
        path = "/playlists/" + ref.mid(kPlaylistPrefix.size()) + "/items";
    else { emit cardError(QStringLiteral("UNSUPPORTED ITEM TYPE")); return; }

    const QString uri = serverUrl(), token = serverToken();
    if (uri.isEmpty() || token.isEmpty()) {
        emit cardError(QStringLiteral("NOT SIGNED IN TO PLEX")); return;
    }

    auto *reply = plexGet(QUrl(uri + path), token);
    connect(reply, &QNetworkReply::finished, this, [this, reply, request, ref]() {
        reply->deleteLater();
        // The card given up, or another tapped, meanwhile.
        if (request != m_cardRequest) return;
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                handle498([this, request, ref] {
                    if (request == m_cardRequest)
                        resolve_card_queue(ref);
                });
                return;
            }
            // A deleted collection or playlist 404s here rather than answering
            // empty, so it has to read as the same "gone" message.
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 404) {
                emit cardError(QStringLiteral("NOT FOUND ON THIS SERVER")); return;
            }
            emit cardError(QStringLiteral("PLEX SERVER UNREACHABLE")); return;
        }
        QJsonArray metadata = QJsonDocument::fromJson(reply->readAll())
                              .object()["MediaContainer"].toObject()["Metadata"].toArray();
        if (metadata.isEmpty()) {
            // Also the "this user can't see it" case: Plex filters by the token's
            // access rather than returning 403, so a permission miss looks the same.
            emit cardError(QStringLiteral("NOT FOUND ON THIS SERVER")); return;
        }
        QVariantList items;
        for (const auto &mv : metadata) items.append(formatItem(mv.toObject()));
        flattenSeasons(items, [this, request](const QVariantList &flat, bool complete) {
            if (request != m_cardRequest) return;
            // A season whose episodes could not be had would leave the set
            // short of it, unsaid: failed as the set's own request is.
            if (!complete) { emit cardError(QStringLiteral("PLEX SERVER UNREACHABLE")); return; }
            qDebug() << "[Plex] Card resolved — set of" << flat.size() << "rows";
            emit cardQueueReady(flat);
        }, [this, request] { return request == m_cardRequest; });
    });
}

QUrlQuery PlexBackend::transcodeQuery(const QString &path, const QString &sessionId, bool seekable) const {
    const QString quality = videoQuality();
    QUrlQuery q;
    q.addQueryItem("hasMDE",      "1");
    q.addQueryItem("path",        path);
    q.addQueryItem("mediaIndex",  "0");
    q.addQueryItem("partIndex",   "0");
    q.addQueryItem("protocol",    "hls");
    if (seekable) {
        q.addQueryItem("fastSeek", "1");
        q.addQueryItem("copyts",   "1");
    }
    q.addQueryItem("directPlay",  "0");
    q.addQueryItem("directStream","0");
    // Auto: no cap, the server's own choice.
    if (quality != "auto") q.addQueryItem("maxVideoBitrate", quality);
    q.addQueryItem("subtitleSize","100");
    q.addQueryItem("audioBoost",  "100");
    q.addQueryItem("session",     sessionId);
    // "Chrome" selects a well-known server-side transcode profile that defines
    // target codecs/containers. This is separate from the X-Plex-Platform header
    // (which identifies the calling application for auth/logging purposes).
    q.addQueryItem("X-Plex-Platform", "Chrome");
    q.addQueryItem("X-Plex-Client-Identifier", clientId());
    return q;
}

QNetworkReply *PlexBackend::startTranscode(const QUrlQuery &query, const QString &token) {
    QUrl url(serverUrl() + "/video/:/transcode/universal/start.m3u8");
    url.setQuery(query);
    // Build the request with Chrome as the platform in the header too, so it
    // matches the query param. Plex uses the Chrome profile for transcoding.
    QNetworkRequest req = plexRequest(url, token);
    req.setRawHeader("X-Plex-Platform", "Chrome");
    auto *reply = m_nam->get(req);
    ignoreSslErrors(reply);
    return reply;
}

QString PlexBackend::transcodeStreamUrl(QNetworkReply *reply) {
    // The server returns a master m3u8 with a relative variant URL.
    // Parse it to find the first non-comment line, then resolve to absolute.
    QString variantPath;
    for (const QString &line : QString::fromUtf8(reply->readAll()).split('\n')) {
        QString t = line.trimmed();
        if (!t.isEmpty() && !t.startsWith('#')) { variantPath = t; break; }
    }
    if (variantPath.isEmpty())
        return reply->url().toString();
    QUrl base = reply->url();
    base.setQuery(QString());
    return base.resolved(QUrl(variantPath)).toString();
}

void PlexBackend::request_transcode(const QString &ratingKey, const QString &partKey,
                                    const QString &sessionId,
                                    const QString &audioId, const QString &subtitleId,
                                    int offsetMs) {
    const int request = ++m_streamRequest;
    m_afterTracks = [this, request, ratingKey, partKey, sessionId, audioId, subtitleId, offsetMs] {
        // Not wanted any more, as below.
        if (request == m_streamRequest)
            requestTranscodeNow(request, ratingKey, partKey, sessionId, audioId, subtitleId, offsetMs);
    };
    if (m_trackWrites > 0)
        m_trackWait->start();
    else
        trackWritesOver();
}

// The tracks are written, or not waited for any longer: the transcode that
// waits for them, if any, goes on.
void PlexBackend::trackWritesOver() {
    m_trackWait->stop();
    if (const auto go = std::exchange(m_afterTracks, nullptr))
        go();
}

void PlexBackend::requestTranscodeNow(int request, const QString &ratingKey, const QString &partKey,
                                      const QString &sessionId,
                                      const QString &audioId, const QString &subtitleId,
                                      int offsetMs) {
    QString token = serverToken();

    qDebug() << "[Plex] Playback: TRANSCODE — full re-encode, quality cap:" << videoQuality() << "kbps";
    QUrlQuery q = transcodeQuery("/library/metadata/" + ratingKey, sessionId, true);
    if (offsetMs > 0)
        q.addQueryItem("offset", QString::number(offsetMs / 1000));
    if (!audioId.isEmpty())
        q.addQueryItem("audioStreamID", audioId);
    if (!subtitleId.isEmpty() && subtitleId != "0") {
        q.addQueryItem("subtitleStreamID", subtitleId);
        q.addQueryItem("subtitles", "burn");
    }

    auto *reply = startTranscode(q, token);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, request, token, ratingKey, partKey, sessionId, audioId, subtitleId, offsetMs]() {
        reply->deleteLater();
        // Not wanted any more: another stream asked for since, or given up.
        if (request != m_streamRequest)
            return;
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                handle498([this, request, ratingKey, partKey, sessionId, audioId, subtitleId, offsetMs]{
                    if (request == m_streamRequest)
                        request_transcode(ratingKey, partKey, sessionId, audioId, subtitleId, offsetMs);
                }); return;
            }
            emit errorOccurred("TRANSCODE FAILED: " + serverlog::why(reply)); return;
        }
        const QString streamUrl = transcodeStreamUrl(reply);
        qDebug() << "[Plex] Transcode stream URL for mpv:" << streamUrl;
        emit streamUrlReady(streamUrl, token);
    });
}

void PlexBackend::update_timeline(const QString &ratingKey, const QString &partKey,
                                  const QString &state, int timeMs, int durationMs) {
    QString uri = serverUrl(), token = serverToken();
    QUrl url(uri + "/:/timeline");
    QUrlQuery q;
    q.addQueryItem("ratingKey", ratingKey);
    q.addQueryItem("key",       "/library/metadata/" + ratingKey);
    q.addQueryItem("state",     state);
    q.addQueryItem("time",      QString::number(timeMs));
    q.addQueryItem("duration",  QString::number(durationMs));
    q.addQueryItem("hasMDE",    "1");
    q.addQueryItem("X-Plex-Client-Identifier", clientId());
    url.setQuery(q);
    // Fire-and-forget. Turned away with a 498, where it plays is told again in
    // ten seconds; where it stopped, its resume point, is told this once, so
    // again after the token is refreshed. No view waits for either.
    const bool stopped = state == QLatin1String("stopped");
    auto *reply = plexGet(url, token);
    connect(reply, &QNetworkReply::finished, this, [this, reply, url, stopped]() {
        reply->deleteLater();
        if (!stopped || reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() != 498)
            return;
        handle498([this, url] {
            auto *again = plexGet(url, serverToken());
            connect(again, &QNetworkReply::finished, again, &QNetworkReply::deleteLater);
        }, [] {});
    });
    // What was played is watched, or partly, now: the lists kept show it as
    // it was.
    if (stopped)
        m_keptLists.clear();
}

void PlexBackend::set_audio_stream(const QString &streamId, const QString &partId) {
    writeTrack(QStringLiteral("audioStreamID"), streamId, partId);
}

void PlexBackend::set_subtitle_stream(const QString &streamId, const QString &partId) {
    writeTrack(QStringLiteral("subtitleStreamID"), streamId, partId);
}

void PlexBackend::writeTrack(const QString &kind, const QString &streamId, const QString &partId) {
    QUrl url(serverUrl() + "/library/parts/" + partId);
    QUrlQuery q; q.addQueryItem(kind, streamId); url.setQuery(q);
    ++m_trackWrites;
    auto *reply = plexPut(url, serverToken());
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (--m_trackWrites == 0)
            trackWritesOver();
    });
}

// ---------------------------------------------------------------------------
// Live TV (minimal — watch live channels only, no DVR/recording features)
//
// NOTE: the live endpoints below are reverse-engineered/version-sensitive (Plex's
// API documentation describes the shapes but real PMS responses vary). Each parse
// logs its raw input on miss so field mappings can be confirmed against a live
// DVR server. The channel list is built from
// the EPG lineup; tuning produces an HLS transcode reusing the same master-m3u8
// parse + streamUrlReady hand-off as request_transcode.
// ---------------------------------------------------------------------------

void PlexBackend::load_live_channels() {
    QString uri = serverUrl(), token = serverToken();
    if (uri.isEmpty()) { emit errorOccurred("NO SERVER CONFIGURED"); return; }

    auto *reply = plexGet(QUrl(uri + "/livetv/dvrs"), token);
    connect(reply, &QNetworkReply::finished, this, [this, reply, uri, token]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                handle498([this]{ load_live_channels(); }); return;
            }
            emit errorOccurred("LOAD DVRS FAILED: " + serverlog::why(reply)); return;
        }
        QJsonObject mc = QJsonDocument::fromJson(reply->readAll())
                         .object()["MediaContainer"].toObject();
        // The Dvr array can mix the EPG-backed DVR (carries a "lineup" URI) with
        // raw tuner devices. Pick the one with a lineup — that's what we tune.
        QString lineup;
        for (const auto &dv : mc["Dvr"].toArray()) {
            QJsonObject d = dv.toObject();
            if (!d["lineup"].toString().isEmpty()) {
                m_liveDvrId = d["key"].toString();
                lineup      = d["lineup"].toString();
                break;
            }
        }
        if (m_liveDvrId.isEmpty() || lineup.isEmpty()) {
            qDebug() << "[Plex] No tunable DVR/lineup in /livetv/dvrs";
            emit liveChannelsLoaded(QVariantList{});
            return;
        }

        // Resolve channel names/numbers via the EPG media provider's proxied
        // "lineups/dvr/channels" route — the same one Plex Web uses. PMS forbids
        // managed/restricted Home users from the raw /livetv/epg/* endpoints (403),
        // but routes everyone through this provider-proxy path uniformly, so it
        // works regardless of account type.
        auto *provReply = plexGet(QUrl(uri + "/media/providers"), token);
        connect(provReply, &QNetworkReply::finished, this, [this, uri, token, provReply]() {
            provReply->deleteLater();
            if (provReply->error() != QNetworkReply::NoError) {
                if (provReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                    handle498([this]{ load_live_channels(); }); return;
                }
                emit errorOccurred("LOAD PROVIDERS FAILED: " + serverlog::why(provReply)); return;
            }
            QJsonArray providers = QJsonDocument::fromJson(provReply->readAll())
                                    .object()["MediaContainer"].toObject()["MediaProvider"].toArray();
            QString providerId;
            for (const auto &pv : providers) {
                QJsonObject p = pv.toObject();
                if (p["protocols"].toString().contains("livetv")) {
                    providerId = p["identifier"].toString();
                    break;
                }
            }
            if (providerId.isEmpty()) {
                qDebug() << "[Plex] No livetv media provider in /media/providers";
                emit liveChannelsLoaded(QVariantList{});
                return;
            }

            auto *chReply = plexGet(QUrl(uri + "/" + providerId + "/lineups/dvr/channels"), token);
            connect(chReply, &QNetworkReply::finished, this, [this, chReply]() {
                chReply->deleteLater();
                if (chReply->error() != QNetworkReply::NoError) {
                    if (chReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                        handle498([this]{ load_live_channels(); }); return;
                    }
                    emit errorOccurred("LOAD CHANNELS FAILED: " + serverlog::why(chReply)); return;
                }
                QByteArray body = chReply->readAll();
                QJsonObject cmc = QJsonDocument::fromJson(body)
                                  .object()["MediaContainer"].toObject();
                QVariantList channels;
                for (const auto &cv : cmc["Channel"].toArray()) {
                    QJsonObject c = cv.toObject();
                    QString id    = c["id"].toString();
                    if (id.isEmpty()) continue;
                    QString number = c["vcn"].toString();
                    QString name   = c["title"].toString(c["callSign"].toString());
                    channels.append(QVariantMap{
                        {"channelId", id},
                        {"number",    number},
                        {"title",     name.toUpper()},
                    });
                }
                if (channels.isEmpty())
                    qDebug() << "[Plex] Live lineup parsed empty — raw:" << body.left(800);
                emit liveChannelsLoaded(channels);
            });
        });
    });
}

void PlexBackend::tune_channel(const QString &channelId, const QString &sessionId) {
    QString uri = serverUrl(), token = serverToken();
    if (m_liveDvrId.isEmpty()) { emit errorOccurred("NO LIVE DVR"); return; }

    QUrl url(uri + "/livetv/dvrs/" + m_liveDvrId + "/channels/" + channelId + "/tune");
    QUrlQuery q;
    q.addQueryItem("X-Plex-Client-Identifier",  clientId());
    q.addQueryItem("X-Plex-Session-Identifier", sessionId);
    url.setQuery(q);
    // A stream as a transcode's is (m_streamRequest): a channel left while it
    // tuned (cancel_stream), or another stream asked for since, answers no one.
    const int request = ++m_streamRequest;
    auto *reply = plexPost(url, token);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, request, channelId, sessionId]() {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            // Not wanted any more, and nothing tuned: no one to tell.
            if (request != m_streamRequest)
                return;
            if (reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt() == 498) {
                handle498([this, request, channelId, sessionId]{
                    if (request == m_streamRequest)
                        tune_channel(channelId, sessionId);
                }); return;
            }
            emit errorOccurred("TUNE FAILED: " + serverlog::why(reply)); return;
        }
        QByteArray body = reply->readAll();
        QJsonObject mc = QJsonDocument::fromJson(body).object()["MediaContainer"].toObject();

        // The grab operation's Metadata (a single object, not an array) carries the
        // playable live-session key, e.g. "/livetv/sessions/{uuid}". That's the path
        // we hand to the universal transcoder and report the timeline against, plus
        // the airing's ratingKey/duration that the keep-alive needs. A failed tune
        // (busy tuner / no signal) returns size 0 with a "message".
        QJsonObject meta;
        QJsonArray subs = mc["MediaSubscription"].toArray();
        if (!subs.isEmpty()) {
            QJsonArray ops = subs[0].toObject()["MediaGrabOperation"].toArray();
            if (!ops.isEmpty()) meta = ops[0].toObject()["Metadata"].toObject();
        }
        QString livePath = meta["key"].toString();
        const QString ratingKey = meta["ratingKey"].toVariant().toString();
        const int durationMs    = meta["duration"].toInt();
        if (request != m_streamRequest) {
            // Tuned for a player that has gone, or that waits for another
            // stream by now: no transcode is started and no view told, and
            // the tuner is let go of here, the player's own
            // stop_live_session() having come before there was a session.
            if (!livePath.isEmpty())
                reportLiveTimeline("stopped", livePath, ratingKey, sessionId, durationMs, 0);
            return;
        }
        if (livePath.isEmpty()) {
            QString msg = mc["message"].toString();
            qDebug() << "[Plex] Tune produced no stream — raw:" << body.left(600);
            emit errorOccurred("TUNE FAILED: " + (msg.isEmpty() ? QString("no playable stream") : msg));
            return;
        }
        m_liveTimelineKey = livePath;
        m_liveRatingKey   = ratingKey;
        m_liveDurationMs  = durationMs;
        m_liveSessionId   = sessionId;
        m_liveStartedMs   = QDateTime::currentMSecsSinceEpoch();

        // Start the HLS transcode against the tuned path, as a film's is.
        const QString token = serverToken();
        QUrlQuery sq = transcodeQuery(livePath, sessionId, false);
        sq.addQueryItem("X-Plex-Session-Identifier", sessionId);
        auto *startReply = startTranscode(sq, token);
        connect(startReply, &QNetworkReply::finished, this, [this, startReply, request, token, sessionId]() {
            startReply->deleteLater();
            if (request != m_streamRequest) {
                // Left as its transcode started: stopped again, the player's
                // own stop having reached the server before it had begun,
                // with the tuner if that stop hasn't let go of it.
                if (m_liveSessionId == sessionId)
                    update_live_timeline("stopped");
                stopLiveTranscode(sessionId);
                return;
            }
            if (startReply->error() != QNetworkReply::NoError) {
                emit errorOccurred("LIVE STREAM FAILED: " + serverlog::why(startReply)); return;
            }
            const QString streamUrl = transcodeStreamUrl(startReply);
            qDebug() << "[Plex] Live stream URL for mpv:" << streamUrl;
            emit streamUrlReady(streamUrl, token);
        });
    });
}

void PlexBackend::update_live_timeline(const QString &state) {
    if (m_liveTimelineKey.isEmpty()) return;
    // The ratingKey + session + an advancing time are what let Plex match this
    // timeline to the active airing and keep the DVR grab rolling. Without them the
    // grab is reaped after a few minutes and the HLS playlist starts returning 404.
    qint64 elapsed = QDateTime::currentMSecsSinceEpoch() - m_liveStartedMs;
    if (elapsed < 0) elapsed = 0;
    if (m_liveDurationMs > 0 && elapsed > m_liveDurationMs) elapsed = m_liveDurationMs;
    reportLiveTimeline(state, m_liveTimelineKey, m_liveRatingKey, m_liveSessionId, m_liveDurationMs, elapsed);
    // Releasing the tuner ends this session; forget the key so a stray timer tick
    // can't re-ping a dead session.
    if (state == "stopped") m_liveTimelineKey.clear();
}

void PlexBackend::reportLiveTimeline(const QString &state, const QString &key, const QString &ratingKey,
                                     const QString &sessionId, int durationMs, qint64 timeMs) {
    QString uri = serverUrl(), token = serverToken();
    QUrl url(uri + "/:/timeline");
    QUrlQuery q;
    q.addQueryItem("ratingKey", ratingKey);
    q.addQueryItem("key",       key);
    q.addQueryItem("state",     state);
    q.addQueryItem("time",      QString::number(timeMs));
    q.addQueryItem("duration",  QString::number(durationMs));
    q.addQueryItem("hasMDE",    "1");
    q.addQueryItem("X-Plex-Session-Identifier", sessionId);
    q.addQueryItem("X-Plex-Client-Identifier",  clientId());
    url.setQuery(q);
    auto *reply = plexGet(url, token);
    connect(reply, &QNetworkReply::finished, reply, &QNetworkReply::deleteLater);
}

void PlexBackend::stop_live_session(const QString &sessionId) {
    // Stop the universal transcode consuming the tuner. Also report the timeline
    // stopped (best effort) before forgetting the key, so the server reclaims the
    // tuner promptly instead of waiting for the idle timeout.
    update_live_timeline("stopped");
    if (sessionId.isEmpty()) return;
    stopLiveTranscode(sessionId);
}

void PlexBackend::stopLiveTranscode(const QString &sessionId) {
    QString uri = serverUrl(), token = serverToken();
    QUrl url(uri + "/video/:/transcode/universal/stop");
    QUrlQuery q;
    q.addQueryItem("session", sessionId);
    q.addQueryItem("X-Plex-Client-Identifier", clientId());
    url.setQuery(q);
    auto *reply = plexGet(url, token);
    connect(reply, &QNetworkReply::finished, reply, &QNetworkReply::deleteLater);
}

// ---------------------------------------------------------------------------
// Settings dynamic options
// ---------------------------------------------------------------------------

void PlexBackend::getUsers() {
    QJsonObject auth = loadAuth();
    QVariantList options;
    for (const auto &v : auth["users"].toArray()) {
        QJsonObject u = v.toObject();
        options.append(QVariantMap{{"id",u["id"].toString()},{"label",u["title"].toString()}});
    }
    emit dynamicOptionsReady("current_user_id", options);
}

void PlexBackend::getServers() {
    QJsonObject auth = loadAuth();
    QJsonObject managed = auth["managed_user_tokens"].toObject();
    bool managedActive = !managed.isEmpty();
    QVariantList options;
    for (const auto &v : auth["servers"].toArray()) {
        QJsonObject s = v.toObject();
        QString mid = s["machineId"].toString();
        if (managedActive && !managed.contains(mid)) continue;
        options.append(QVariantMap{{"id", mid}, {"label", s["name"].toString()}});
    }
    emit dynamicOptionsReady("server_machine_id", options);
}

// Video Quality, as the media servers' read: Direct Play, then 1080p down to
// 480p, each saved as the bitrate it caps a transcode at.
void PlexBackend::getVideoQualities() {
    QVariantList options = {
        QVariantMap{{"id","auto"}, {"label","Direct Play"}},
        QVariantMap{{"id","8000"}, {"label","1080p"}},
        QVariantMap{{"id","4000"}, {"label","720p"}},
        QVariantMap{{"id","2000"}, {"label","480p"}},
    };
    emit dynamicOptionsReady("video_quality", options);
}

// Resume Playback, as every module's: Ask, Always, Never.
void PlexBackend::get_resume_playback_options() {
    emit dynamicOptionsReady("resume_playback", playbackoptions::resumePlayback());
}

void PlexBackend::get_account() {
    QVariantList options;
    const QString name = get_auth_state() == QLatin1String("none") ? QString() : get_active_user_name();
    if (!name.isEmpty())
        options.append(QVariantMap{{"id", name}, {"label", name}});
    emit dynamicOptionsReady("sign_in", options);
}

void PlexBackend::getLibraries() {
    askLibraryChoices(true);
}

// renew: a token turned away with a 498 is refreshed and the server asked
// once more.
void PlexBackend::askLibraryChoices(bool renew) {
    QString uri = serverUrl(), token = serverToken();
    if (uri.isEmpty()) { emit dynamicOptionsReady("libraries", QVariantList{}); return; }
    QString machineId = loadAuth()["active_server_machine_id"].toString();
    auto *reply = plexGet(QUrl(uri + "/library/sections"), token);
    connect(reply, &QNetworkReply::finished, this, [this, reply, machineId, renew]() {
        reply->deleteLater();
        // No libraries, and why: one entry that is no choice, which the page
        // says in their place (MultiSelectSettings.qml).
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const auto failed = [this, status] {
            emit dynamicOptionsReady("libraries", QVariantList{ QVariantMap{{"problem", status > 0
                ? QStringLiteral("The server answered with an error (HTTP %1)").arg(status)
                : QStringLiteral("The server could not be reached")}} });
        };
        if (status == 498 && renew) {
            handle498([this] { askLibraryChoices(false); }, failed);
            return;
        }
        if (reply->error() != QNetworkReply::NoError) { failed(); return; }
        QVariantList options;
        QJsonArray sections = QJsonDocument::fromJson(reply->readAll())
                              .object()["MediaContainer"].toObject()["Directory"].toArray();
        for (const auto &sv : sections) {
            QJsonObject s = sv.toObject();
            if (!kSupportedLibraryTypes.contains(s["type"].toString())) continue;
            QString key = s["key"].toString();
            QString id = machineId.isEmpty() ? key : machineId + "_" + key;
            options.append(QVariantMap{{"id",id},{"label",s["title"].toString().toUpper()}});
        }
        emit dynamicOptionsReady("libraries", options);
    });
}

void PlexBackend::applyCurrentUserSetting() {
    QString userId = plexSetting("current_user_id").toString();
    if (userId.isEmpty()) return;

    // This runs from the app Settings screen, where the Plex views are not loaded
    // and so cannot prompt.  activateUser parks the user in m_pendingPinUserId and
    // Root.qml drains it on the next module entry, ahead of the auto_sign_in branch.
    const int libraries = m_librariesRequest;
    activateUser(userId, QString(), [this, libraries](const QVariantList &accessibleServers) {
        QJsonObject a = loadAuth();
        QString curMid = a["active_server_machine_id"].toString();
        bool curAccessible = false;
        for (const auto &sv : accessibleServers)
            if (sv.toMap()["machineId"].toString() == curMid) { curAccessible = true; break; }

        if (!accessibleServers.isEmpty() && !curAccessible) {
            const QVariantMap ns = accessibleServers[0].toMap();
            const QString newMid = ns["machineId"].toString();
            setActiveServer(ns["uri"].toString(), newMid);
            savePlexSetting("server_machine_id", newMid);
        }

        QVariantList serverOptions;
        for (const auto &sv : accessibleServers)
            serverOptions.append(QVariantMap{{"id", sv.toMap()["machineId"]},
                                             {"label", sv.toMap()["name"]}});
        emit dynamicOptionsReady("server_machine_id", serverOptions);

        // Plex opened before the switch was over: the libraries it asked for
        // are the profile's before.
        if (m_librariesRequest != libraries) load_libraries();
    });
}

void PlexBackend::applyCurrentServerSetting() {
    QString machineId = plexSetting("server_machine_id").toString();
    if (machineId.isEmpty()) return;
    QJsonObject auth = loadAuth();
    QJsonObject server;
    for (const auto &v : auth["servers"].toArray()) {
        if (v.toObject()["machineId"].toString() == machineId) { server = v.toObject(); break; }
    }
    if (server.isEmpty()) return;
    setActiveServer(server["uri"].toString(), machineId);
}

// ---------------------------------------------------------------------------
// reauth_select_user
// ---------------------------------------------------------------------------

// Backing out of a PIN prompt, or of the profiles while one is switched to: a
// switch under way is dropped.  The current_user_id setting may already name the
// user we failed to switch to, so put it back to whoever is actually active —
// otherwise config claims a user the app never activated.
void PlexBackend::cancel_user_switch() {
    ++m_switchRequest;
    m_pendingPinUserId.clear();

    const QString activeId = loadAuth()["active_user_id"].toString();
    if (plexSetting("current_user_id").toString() == activeId) return;
    savePlexSetting("current_user_id", activeId);
}

// A switch that failed leaves the profile as it was. Settings saves its
// Current User row before it asks for the switch, so the setting is put back
// and the choices sent again: the row there shows who is still watching.
void PlexBackend::profileNotSwitched(const QString &why) {
    emit errorOccurred(why);
    const QString activeId = loadAuth()["active_user_id"].toString();
    if (!activeId.isEmpty() && plexSetting("current_user_id").toString() != activeId)
        savePlexSetting("current_user_id", activeId);
    getUsers();
}

void PlexBackend::reauth_select_user(const QString &userId, const QString &pin) {
    activateUser(userId, pin, [this, userId](const QVariantList &accessibleServers) {
        savePlexSetting("current_user_id", userId);

        // Apply saved server, falling back to first accessible if current is unreachable
        QString machineId = plexSetting("server_machine_id").toString();
        if (!machineId.isEmpty()) {
            bool found = false;
            for (const auto &sv : accessibleServers)
                if (sv.toMap()["machineId"].toString() == machineId) { found = true; break; }
            if (!found && !accessibleServers.isEmpty())
                machineId = accessibleServers[0].toMap()["machineId"].toString();
        }
        if (!machineId.isEmpty()) {
            for (const auto &sv : loadAuth()["servers"].toArray()) {
                const QJsonObject s = sv.toObject();
                if (s["machineId"].toString() == machineId) {
                    setActiveServer(s["uri"].toString(), machineId);
                    savePlexSetting("server_machine_id", machineId);
                    break;
                }
            }
        }
        emit authSuccess();
    });
}
