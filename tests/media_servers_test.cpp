#include "AppCore.h"
#include "modules/emby/EmbyBackend.h"
#include "modules/jellyfin/JellyfinBackend.h"
#include "modules/plex/PlexBackend.h"
#include "util/ServerLog.h"
#include "util/ServerTrust.h"
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRandomGenerator>
#include <QSignalSpy>
#include <QSslKey>
#include <QSslServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QThreadPool>
#include <QUrlQuery>
#include <QtTest>
#include <cstring>
#include <openssl/ec.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/x509.h>

// The Jellyfin, Emby and Plex backends against a stand-in network, whose
// replies the test completes when it chooses: a list asked for after another
// drops the first's reply (and so do a season's episodes, a show's seasons
// and its next episode on Jellyfin and Emby), a list kept is shown again without asking the
// server until a playback ends, a stream given up is dropped unreported, an
// auth check that changes nothing isn't announced, Plex's next item looked
// for by a player left answers no one, the next episode is found beyond a
// series' first five hundred (and the whole series asked for from a server
// that doesn't skip to the episode), what a Jellyfin server could do is
// forgotten at sign-out, Plex's PIN is polled for no longer once it expires
// or the sign-in is left, every request turned away with a 498 while one
// refresh runs is retried after it, a plex.tv out of reach is said and
// keeps the sign-in, as a new sign-in left before its code is claimed does,
// a refused key registration is tried again at the next start, Auto quality caps no transcode, a live channel
// left while it tuned plays in no one's player, a Plex server that moved is
// found again at the address it has now, Emby Connect tries a server's
// address from outside when its LAN address gives no sign-in, Settings'
// Libraries are told why there are none when the server can't be reached,
// Jellyfin's Quick Connect says a server's refusal by its status and
// trusts a self-signed certificate of its own server's only, an error
// says a refusal's status and never the address asked, a
// Server Address changed while signed in to Jellyfin or Emby signs out of
// the server that issued the token, which goes to no other host, and
// Jellyfin's and Emby's backends, one code, ask each in its own way where
// their servers differ: PlaybackInfo with their own device profiles, the
// URLs mpv is handed, Emby's Dolby Vision transcoded. A Plex sign-in left
// with a token and no account asks plex.tv for it again. An NFC card's
// lookup left for another card's answers no one. Plex's shuffle asks for a
// show's episodes once for each bag it makes of them. A Plex list short of
// a season that couldn't be had is shown but not kept, a season turned away
// with a 498 is asked for again after the refresh, and a card with such a
// season fails rather than playing without it. Plex's extras, a
// library's menu and a show's episode in progress answer the page that
// asked last. Signing out of Jellyfin or Emby forgets the tracks chosen
// last.

class Reply : public QNetworkReply {
public:
    explicit Reply(const QNetworkRequest &request, QObject *parent) : QNetworkReply(parent) {
        setRequest(request); setUrl(request.url()); open(ReadOnly);
    }
    void abort() override {}
    void complete(QByteArray body) { m_body = body; setFinished(true); emit readyRead(); emit finished(); }
    // The server's refusal, by its status (404, 498, 500...).
    void fail(int status) {
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        setError(status == 404 ? ContentNotFoundError : UnknownContentError, QStringLiteral("HTTP %1").arg(status));
        setFinished(true);
        emit errorOccurred(error());
        emit finished();
    }
    // The server's refusal in Qt's own words for it, which have the address
    // asked whole (the user's id in it), and the phrase the server sent.
    void refuse(int status, const char *phrase) {
        setAttribute(QNetworkRequest::HttpStatusCodeAttribute, status);
        setAttribute(QNetworkRequest::HttpReasonPhraseAttribute, QByteArray(phrase));
        setError(status == 404 ? ContentNotFoundError : UnknownContentError,
                 QStringLiteral("Error transferring %1 - server replied: %2")
                     .arg(url().toString(), QLatin1String(phrase)));
        setFinished(true);
        emit errorOccurred(error());
        emit finished();
    }
    // No answer at all: nothing at the address (the server moved, the
    // network down), so no status either.
    void drop() {
        setError(ConnectionRefusedError, QStringLiteral("Connection refused"));
        setFinished(true);
        emit errorOccurred(error());
        emit finished();
    }
    qint64 bytesAvailable() const override { return m_body.size() + QNetworkReply::bytesAvailable(); }
    QByteArray sent;    // the body the request sent (a POST's)
protected:
    qint64 readData(char *data, qint64 max) override {
        const qint64 size = qMin(max, qint64(m_body.size()));
        if (!size) return -1;
        std::memcpy(data, m_body.constData(), size); m_body.remove(0, size); return size;
    }
private:
    QByteArray m_body;
};
class Network : public QNetworkAccessManager {
public:
    using QNetworkAccessManager::QNetworkAccessManager;
    QList<Reply *> replies;
    Reply *last() const { return replies.last(); }
protected:
    QNetworkReply *createRequest(Operation, const QNetworkRequest &request, QIODevice *data) override {
        auto *reply = new Reply(request, this); replies << reply;
        if (data)
            reply->sent = data->readAll();
        return reply;
    }
};

// A machine with a certificate of its own, as a server at home has one:
// made here, self-signed, for these names. A request answered by its
// path: a redirect for /elsewhere, else the body.
struct TlsServer {
    explicit TlsServer(const char *name) {
        EVP_PKEY *key = nullptr;   // EVP_EC_gen() would do, which LibreSSL (OpenBSD's) hasn't
        EVP_PKEY_CTX *making = EVP_PKEY_CTX_new_id(EVP_PKEY_EC, nullptr);
        EVP_PKEY_keygen_init(making);
        EVP_PKEY_CTX_set_ec_paramgen_curve_nid(making, NID_X9_62_prime256v1);
        EVP_PKEY_CTX_set_ec_param_enc(making, OPENSSL_EC_NAMED_CURVE);
        EVP_PKEY_keygen(making, &key);
        EVP_PKEY_CTX_free(making);
        X509 *x509 = X509_new();
        X509_set_version(x509, 2);
        ASN1_INTEGER_set(X509_get_serialNumber(x509), 1 + int(QRandomGenerator::global()->bounded(1 << 30)));
        X509_gmtime_adj(X509_getm_notBefore(x509), -3600);
        X509_gmtime_adj(X509_getm_notAfter(x509), 86400);
        X509_set_pubkey(x509, key);
        X509_NAME *subject = X509_get_subject_name(x509);
        X509_NAME_add_entry_by_txt(subject, "CN", MBSTRING_ASC, reinterpret_cast<const unsigned char *>(name), -1, -1, 0);
        X509_set_issuer_name(x509, subject);
        X509_sign(x509, key, EVP_sha256());
        const auto pem = [](auto write) {
            BIO *bio = BIO_new(BIO_s_mem());
            write(bio);
            char *data = nullptr;
            const long size = BIO_get_mem_data(bio, &data);
            const QByteArray text(data, int(size));
            BIO_free(bio);
            return text;
        };
        certificate = QSslCertificate(pem([x509](BIO *bio) { PEM_write_bio_X509(bio, x509); }));
        const QSslKey own(pem([key](BIO *bio) { PEM_write_bio_PrivateKey(bio, key, nullptr, nullptr, 0, nullptr, nullptr); }),
                          QSsl::Ec);
        X509_free(x509);
        EVP_PKEY_free(key);
        QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
        configuration.setLocalCertificate(certificate);
        configuration.setPrivateKey(own);
        server.setSslConfiguration(configuration);
        QObject::connect(&server, &QTcpServer::pendingConnectionAvailable, &server, [this] {
            while (QTcpSocket *socket = server.nextPendingConnection()) {
                QObject::connect(socket, &QTcpSocket::readyRead, socket, [this, socket] {
                    const QByteArray request = socket->readAll();
                    asked << request;
                    const bool away = request.contains("elsewhere");
                    socket->write(away ? "HTTP/1.1 302 Found\r\nLocation: " + elsewhere + "\r\nContent-Length: 0\r\n"
                                       : "HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) + "\r\n");
                    socket->write("Connection: close\r\n\r\n" + (away ? QByteArray() : body));
                    socket->disconnectFromHost();
                });
            }
        });
    }
    bool listen(quint16 port = 0) { return server.listen(QHostAddress::LocalHost, port); }
    QString url() const { return QStringLiteral("https://127.0.0.1:%1").arg(server.serverPort()); }
    QSslServer server;
    QSslCertificate certificate;
    QByteArrayList asked;
    QByteArray body = R"({"Secret": "s", "Code": "123456", "Items": [], "ServerName": "Home"})";
    QByteArray elsewhere;
};

class MediaServersTest : public QObject {
    Q_OBJECT

    // The certificates kept in the data folder are read as the app starts.
    static void forgetKept() { servertrust::store() = servertrust::Store(); }

    // A backend signed in to a server that is the stand-in network.
    template <typename Backend> static Network *signIn(Backend &backend) {
        delete backend.m_nam;
        auto *network = new Network(&backend);
        backend.m_nam = network;
        backend.m_serverUrl = QStringLiteral("http://server");
        backend.m_accessToken = QStringLiteral("token");
        backend.m_userId = QStringLiteral("user");
        backend.m_lastAuthState = QStringLiteral("authed");
        return network;
    }
    // A list of films, as /Users/{id}/Items answers.
    static QByteArray films(const QStringList &names) {
        QJsonArray items;
        for (const QString &name : names)
            items.append(QJsonObject{ { "Id", name }, { "Name", name }, { "Type", "Movie" } });
        return QJsonDocument(QJsonObject{ { "Items", items } }).toJson();
    }
    // Plex signed in to a server that is the stand-in network.
    static Network *signInPlex(PlexBackend &backend, const QString &dataRoot) {
        QFile auth(dataRoot + QStringLiteral("/plex_auth.json"));
        if (!auth.open(QIODevice::WriteOnly))
            return nullptr;
        auth.write(QJsonDocument(QJsonObject{ { "auth_token", "token" },
                                              { "active_server_uri", "http://server" } }).toJson());
        auth.close();
        delete backend.m_nam;
        auto *network = new Network(&backend);
        backend.m_nam = network;
        return network;
    }
    // A key of its own for the sign-in, as the PIN's gives it one: what the
    // account's token is renewed with. Its token runs out at `expires`.
    static bool keyed(PlexBackend &backend, qint64 expires = 0) {
        QByteArray key;
        PlexBackend::generateKeyPair(QStringLiteral("kid"), &key);
        backend.clientId();    // made and stored the first time it is asked for
        QJsonObject auth = backend.loadAuth();
        auth["jwt_key_id"] = QStringLiteral("kid");
        if (expires)
            auth["jwt_exp"] = expires;
        return backend.savePrivateKey(key) && backend.saveAuth(auth);
    }
    static QByteArray contents(const QString &path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
    // Plex's answer: films by their ratingKeys, each with a part to play.
    static QJsonArray plexFilms(const QStringList &keys) {
        QJsonArray items;
        for (const QString &key : keys) {
            const QJsonObject part{ { "key", "/library/parts/" + key }, { "id", key.toInt() } };
            items.append(QJsonObject{ { "ratingKey", key }, { "title", key }, { "type", "movie" },
                                      { "Media", QJsonArray{ QJsonObject{ { "Part", QJsonArray{ part } } } } } });
        }
        return items;
    }
    static QByteArray plexContainer(const QJsonObject &container) {
        return QJsonDocument(QJsonObject{ { "MediaContainer", container } }).toJson();
    }
    static QStringList titles(const QSignalSpy &spy, int at) {
        QStringList out;
        for (const QVariant &row : spy.at(at).at(0).toList())
            out << row.toMap().value(QStringLiteral("title")).toString();
        return out;
    }
    // A Plex Home of four, on two servers: 1 the account's owner, 2 Ann and
    // 3 Bob, managed profiles, 4 Cat, one with a PIN; `active` the one in use.
    static bool plexHome(PlexBackend &backend, const QString &active) {
        const auto user = [](const char *id, const char *uuid, const char *title, bool locked) {
            return QJsonObject{ { "id", id }, { "uuid", uuid }, { "title", title }, { "protected", locked } };
        };
        const auto server = [](const char *id, const char *uri) {
            return QJsonObject{ { "machineId", id }, { "name", id }, { "uri", uri } };
        };
        return backend.saveAuth(QJsonObject{
            { "auth_token", "token" }, { "account_user_id", "1" }, { "active_user_id", active },
            { "active_server_uri", "http://a" }, { "active_server_machine_id", "a" },
            { "users", QJsonArray{ user("1", "owner", "OWNER", false), user("2", "ann", "ANN", false),
                                   user("3", "bob", "BOB", false), user("4", "cat", "CAT", true) } },
            { "servers", QJsonArray{ server("a", "http://a"), server("b", "http://b") } },
            { "user_server_tokens", QJsonObject{ { "a", "owner-a" }, { "b", "owner-b" } } },
            { "managed_user_tokens", active == QLatin1String("1") ? QJsonObject()
                                         : QJsonObject{ { "a", "kept-a" }, { "b", "kept-b" } } } });
    }
    // plex.tv's answers as a profile is switched to: the home's users, the
    // switch's token and the servers it opens, each token `who`'s own.
    static QByteArray plexHomeUsers() {
        const auto user = [](int id, const char *uuid, const char *title, bool locked) {
            return QJsonObject{ { "id", id }, { "uuid", uuid }, { "title", title }, { "protected", locked } };
        };
        return QJsonDocument(QJsonObject{ { "users", QJsonArray{
            user(1, "owner", "Owner", false), user(2, "ann", "Ann", false),
            user(3, "bob", "Bob", false), user(4, "cat", "Cat", true) } } }).toJson();
    }
    static QByteArray plexSwitched(const QString &who) {
        return QJsonDocument(QJsonObject{ { "authToken", who + "-switch" } }).toJson();
    }
    static QByteArray plexServersOf(const QString &who) {
        QJsonArray list;
        for (const QString id : { QStringLiteral("a"), QStringLiteral("b") })
            list.append(QJsonObject{ { "provides", "server" }, { "clientIdentifier", id }, { "name", id },
                                     { "accessToken", QString(who + '-' + id) } });
        return QJsonDocument(list).toJson();
    }

    // An episode as the server describes it, and a list of them.
    struct Episode { const char *id; int season; int index; };
    static QByteArray episodes(std::initializer_list<Episode> list) {
        QJsonArray items;
        for (const Episode &e : list)
            items.append(QJsonObject{ { "Id", e.id }, { "Type", "Episode" }, { "SeriesId", "show" },
                                      { "ParentIndexNumber", e.season }, { "IndexNumber", e.index } });
        return QJsonDocument(QJsonObject{ { "Items", items } }).toJson();
    }

    // The next episode of a long series: the episodes from the current one
    // on are asked for (startItemId), so the next is found past the five
    // hundred a list of the whole series was cut at. A server that doesn't
    // skip to the episode (its page starts at the first) is asked once more
    // for the whole series.
    template <typename Backend> void nextEpisodeFoundBeyondTheFirstPage() {
        QTemporaryDir tmp;
        Backend backend(tmp.path());
        Network *network = signIn(backend);
        QSignalSpy next(&backend, &Backend::nextEpisodeReady);
        const QByteArray current = episodes({ { "e501", 21, 1 } });
        const QByteArray detail = QJsonDocument(QJsonDocument::fromJson(current).object()["Items"]
                                                    .toArray().first().toObject()).toJson();
        backend.load_next_episode(QStringLiteral("e501"));
        network->last()->complete(detail);
        Reply *page = network->last();
        QCOMPARE(QUrlQuery(page->url()).queryItemValue(QStringLiteral("startItemId")), QStringLiteral("e501"));
        page->complete(episodes({ { "e501", 21, 1 }, { "e503", 21, 3 }, { "e502", 21, 2 } }));
        QCOMPARE(next.count(), 1);
        QCOMPARE(next.at(0).at(0).toMap().value(QStringLiteral("itemId")).toString(), QStringLiteral("e502"));

        backend.load_next_episode(QStringLiteral("e501"));
        network->last()->complete(detail);
        Reply *first = network->last();
        first->complete(episodes({ { "e1", 1, 1 }, { "e2", 1, 2 } }));
        QCOMPARE(next.count(), 1);
        Reply *whole = network->last();
        QVERIFY(whole != first);
        QVERIFY(!QUrlQuery(whole->url()).hasQueryItem(QStringLiteral("startItemId")));
        whole->complete(episodes({ { "e1", 1, 1 }, { "e501", 21, 1 }, { "e502", 21, 2 } }));
        QCOMPARE(next.count(), 2);
        QCOMPARE(next.at(1).at(0).toMap().value(QStringLiteral("itemId")).toString(), QStringLiteral("e502"));
        // The last of the series: none.
        backend.load_next_episode(QStringLiteral("e502"));
        network->last()->complete(QJsonDocument(QJsonObject{ { "Id", "e502" }, { "Type", "Episode" }, { "SeriesId", "show" },
                                                             { "ParentIndexNumber", 21 }, { "IndexNumber", 2 } }).toJson());
        network->last()->complete(episodes({ { "e502", 21, 2 } }));
        QCOMPARE(next.count(), 3);
        QVERIFY(next.at(2).at(0).toMap().isEmpty());
    }

    // Library A asked for, then library B (back, and another opened): A's
    // reply, coming last, is dropped; B's is the one shown.
    template <typename Backend> void listAskedForLaterWins() {
        QTemporaryDir tmp;
        Backend backend(tmp.path());
        Network *network = signIn(backend);
        QSignalSpy shown(&backend, &Backend::itemsLoaded);
        backend.load_items(QStringLiteral("A"), QStringLiteral("Movie"), QStringLiteral("SortName"));
        Reply *a = network->last();
        backend.load_items(QStringLiteral("B"), QStringLiteral("Movie"), QStringLiteral("SortName"));
        Reply *b = network->last();
        QVERIFY(a != b);
        b->complete(films({ "B1", "B2" }));
        QTRY_COMPARE(shown.count(), 1);
        a->complete(films({ "A1" }));
        QTest::qWait(50);
        QCOMPARE(shown.count(), 1);
        QCOMPARE(titles(shown, 0), QStringList({ "B1", "B2" }));
    }

    // A library shown, then asked for again (back from a film's detail
    // screen): it comes without a request, as it was; a playback ending
    // forgets it, and the next asks the server.
    template <typename Backend> void listKeptUntilPlaybackEnds() {
        QTemporaryDir tmp;
        Backend backend(tmp.path());
        Network *network = signIn(backend);
        QSignalSpy shown(&backend, &Backend::itemsLoaded);
        backend.load_items(QStringLiteral("A"), QStringLiteral("Movie"), QStringLiteral("SortName"));
        network->last()->complete(films({ "A1", "A2" }));
        QTRY_COMPARE(shown.count(), 1);
        const qsizetype asked = network->replies.size();
        backend.load_items(QStringLiteral("A"), QStringLiteral("Movie"), QStringLiteral("SortName"));
        QCOMPARE(shown.count(), 1);    // told once the view has done asking
        QTRY_COMPARE(shown.count(), 2);
        QCOMPARE(network->replies.size(), asked);
        QCOMPARE(titles(shown, 1), QStringList({ "A1", "A2" }));
        backend.report_playback_stopped(QStringLiteral("A1"), QStringLiteral("A1"), 0);
        const qsizetype reported = network->replies.size();
        backend.load_items(QStringLiteral("A"), QStringLiteral("Movie"), QStringLiteral("SortName"));
        QCOMPARE(network->replies.size(), reported + 1);
    }

    // A stream asked for and given up (back on the launch screen): its
    // reply neither tells a view nor reports a playback to the server; the
    // next one asked for does both.
    template <typename Backend> void streamGivenUpIsDropped() {
        QTemporaryDir tmp;
        Backend backend(tmp.path());
        Network *network = signIn(backend);
        QSignalSpy ready(&backend, &Backend::streamUrlReady);
        const QByteArray info = QJsonDocument(QJsonObject{
            { "PlaySessionId", "session" },
            { "MediaSources", QJsonArray{ QJsonObject{ { "Id", "film" }, { "SupportsDirectPlay", true } } } }
        }).toJson();
        backend.get_playback_url(QStringLiteral("film"), QStringLiteral("film"), -1, -1);
        Reply *givenUp = network->last();
        backend.cancel_playback_url();
        const qsizetype asked = network->replies.size();
        givenUp->complete(info);
        QCOMPARE(ready.count(), 0);
        QCOMPARE(network->replies.size(), asked);    // no playback start reported
        backend.get_playback_url(QStringLiteral("film"), QStringLiteral("film"), -1, -1);
        network->last()->complete(info);
        QCOMPARE(ready.count(), 1);
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/Sessions/Playing")));
    }

    // Settings → Libraries (getLibraries()) with the server out of reach, or
    // answering with an error: no choices, and why, as the one entry the page
    // says in their place ({ problem }); answered, its libraries.
    static QVariantList libraries(const QSignalSpy &spy) {
        for (qsizetype i = spy.count() - 1; i >= 0; --i) {
            if (spy.at(i).at(0).toString() == QLatin1String("libraries"))
                return spy.at(i).at(1).toList();
        }
        return { QStringLiteral("not answered") };
    }
    template <typename Backend> void librariesSayWhyThereAreNone(Backend &backend, Network *network,
                                                                 const QByteArray &answer) {
        QSignalSpy options(&backend, &Backend::dynamicOptionsReady);
        backend.getLibraries();
        network->last()->drop();
        QVariantList got = libraries(options);
        QCOMPARE(got.size(), 1);
        QCOMPARE(got.first().toMap().value(QStringLiteral("problem")).toString(),
                 QStringLiteral("The server could not be reached"));
        QVERIFY(!got.first().toMap().contains(QStringLiteral("id")));
        backend.getLibraries();
        network->last()->fail(500);
        got = libraries(options);
        QCOMPARE(got.size(), 1);
        QCOMPARE(got.first().toMap().value(QStringLiteral("problem")).toString(),
                 QStringLiteral("The server answered with an error (HTTP 500)"));
        backend.getLibraries();
        network->last()->complete(answer);
        got = libraries(options);
        QCOMPARE(got.size(), 1);
        QCOMPARE(got.first().toMap().value(QStringLiteral("label")).toString(), QStringLiteral("FILMS"));
        QVERIFY(!got.first().toMap().contains(QStringLiteral("problem")));
    }
    template <typename Backend> void librariesSayWhyThereAreNone() {
        QTemporaryDir tmp;
        Backend backend(tmp.path());
        Network *network = signIn(backend);
        const QJsonObject films{ { "Id", "1" }, { "Name", "Films" }, { "CollectionType", "movies" } };
        librariesSayWhyThereAreNone(backend, network,
                                    QJsonDocument(QJsonObject{ { "Items", QJsonArray{ films } } }).toJson());
    }

    // The warnings written to the log while `what` runs, each as it is
    // written.
    static inline QStringList *s_logged = nullptr;
    static void keepWarning(QtMsgType type, const QMessageLogContext &, const QString &message) {
        if (type == QtWarningMsg && s_logged)
            s_logged->append(message);
    }
    // What a reply holds is read off the screen's thread (util/OffThread.h):
    // read, and what follows from it done.
    static void settle() {
        QThreadPool::globalInstance()->waitForDone();
        QCoreApplication::processEvents();
    }

    template <typename What> static QStringList logged(What what) {
        QStringList lines;
        s_logged = &lines;
        const QtMessageHandler previous = qInstallMessageHandler(keepWarning);
        what();
        settle();
        qInstallMessageHandler(previous);
        s_logged = nullptr;
        return lines;
    }

    // A sign-in that came without the user's name (Emby Connect's exchange
    // gives an id alone, and the request for the name can fail): it is asked
    // for again as the settings page is opened, and taken from the check made
    // as the module is.
    template <typename Backend> void nameAskedForUntilItComes() {
        QTemporaryDir tmp;
        Backend backend(tmp.path());
        Network *network = signIn(backend);
        QSignalSpy options(&backend, &Backend::dynamicOptionsReady);
        const auto named = [&options] {
            QVariantList choices;
            for (const QList<QVariant> &sent : std::as_const(options)) {
                if (sent.at(0).toString() == QLatin1String("sign_in"))
                    choices = sent.at(1).toList();
            }
            return choices.isEmpty() ? QString() : choices.first().toMap().value("label").toString();
        };
        const QByteArray ann = QJsonDocument(QJsonObject{ { "Name", "Ann" } }).toJson();

        backend.get_account();
        QCOMPARE(named(), QString());
        QCOMPARE(network->replies.size(), 1);
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/Users/user")));
        network->last()->drop();
        QCOMPARE(named(), QString());
        backend.get_account();
        QCOMPARE(network->replies.size(), 2);
        network->last()->complete(ann);
        QCOMPARE(named(), QStringLiteral("Ann"));
        // Known now, and kept for the next start.
        backend.get_account();
        QCOMPARE(network->replies.size(), 2);
        Backend again(tmp.path());
        QCOMPARE(again.get_user_name(), QStringLiteral("Ann"));

        backend.m_userName.clear();
        backend.check_auth();
        network->last()->complete(ann);
        QCOMPARE(backend.get_user_name(), QStringLiteral("Ann"));

        // Signed in as another before it came: not that one's name.
        backend.m_userName.clear();
        backend.get_account();
        Reply *late = network->last();
        backend.m_userId = QStringLiteral("other");
        late->complete(ann);
        QCOMPARE(backend.get_user_name(), QString());
        // Signed out as the check is on its way: nothing kept again.
        backend.check_auth();
        late = network->last();
        backend.clearAuthState();
        late->complete(ann);
        QCOMPARE(backend.get_user_name(), QString());
        QVERIFY(!QFile::exists(tmp.path() + QLatin1Char('/') + backend.m_authFile));
        const qsizetype asked = network->replies.size();
        backend.get_account();
        QCOMPARE(named(), QString());
        QCOMPARE(network->replies.size(), asked);
    }

    // A detail, show or season page shows nothing when what it asked the
    // server for doesn't come, so each such load that fails is one line in
    // the log: what was asked for, by the item's id, the server's host, and
    // the status it answered with or the network's own word. Neither the
    // token nor the address asked, the user's id in it, is ever written. An
    // answer that isn't what was asked for (a proxy's sign-in page in its
    // place) is said too; one that is, an empty list among them, writes
    // nothing. The page is told as before.
    template <typename Backend> void failedPageLoadsAreLogged(const char *tag) {
        QTemporaryDir tmp;
        Backend backend(tmp.path());
        Network *network = signIn(backend);
        backend.m_serverUrl = QStringLiteral("http://nas.example:8096");
        backend.m_accessToken = QStringLiteral("made-up-token");
        backend.m_userId = QStringLiteral("made-up-user");
        QSignalSpy errors(&backend, &Backend::errorOccurred);
        QSignalSpy item(&backend, &Backend::itemLoaded);
        QSignalSpy seasons(&backend, &Backend::seasonsLoaded);
        const auto line = [tag](const char *what, const char *why) {
            return QStringList{ QStringLiteral("[%1] %2 could not be loaded from nas.example: %3")
                                    .arg(QLatin1String(tag), QLatin1String(what), QLatin1String(why)) };
        };
        QCOMPARE(logged([&] { backend.load_item_detail(QStringLiteral("film")); network->last()->fail(404); }),
                 line("item film", "HTTP 404"));
        QCOMPARE(logged([&] { backend.load_seasons(QStringLiteral("show")); network->last()->drop(); }),
                 line("the seasons of show show", "Connection refused"));
        QCOMPARE(logged([&] {
                     backend.load_episodes(QStringLiteral("show"), QStringLiteral("season"));
                     network->last()->fail(500);
                 }),
                 line("the episodes of season season", "HTTP 500"));
        QCOMPARE(logged([&] { backend.load_series_next_up(QStringLiteral("show")); network->last()->fail(502); }),
                 line("the next episode of show show", "HTTP 502"));
        QCOMPARE(errors.count(), 4);
        QVERIFY(errors.at(0).at(0).toString().startsWith(QLatin1String("LOAD ITEM DETAIL FAILED: ")));

        const QByteArray signInPage = "<html><body>Sign in to go on</body></html>";
        QCOMPARE(logged([&] { backend.load_item_detail(QStringLiteral("film")); network->last()->complete(signInPage); }),
                 line("item film", "the answer is not the item"));
        QCOMPARE(logged([&] { backend.load_seasons(QStringLiteral("show")); network->last()->complete(signInPage); }),
                 line("the seasons of show show", "the answer is not a list"));
        QCOMPARE(logged([&] {
                     backend.load_episodes(QStringLiteral("show"), QStringLiteral("season"));
                     network->last()->complete(signInPage);
                 }),
                 line("the episodes of season season", "the answer is not a list"));
        QCOMPARE(errors.count(), 4);

        // Answered: nothing to say, a show without seasons included.
        QCOMPARE(logged([&] {
                     backend.load_item_detail(QStringLiteral("film"));
                     network->last()->complete(QJsonDocument(QJsonObject{ { "Id", "film" }, { "Name", "Film" } }).toJson());
                     backend.load_seasons(QStringLiteral("show"));
                     network->last()->complete(films({}));
                     backend.load_episodes(QStringLiteral("show"), QStringLiteral("season"));
                     network->last()->complete(films({ "e1" }));
                 }),
                 QStringList());
        QCOMPARE(item.last().at(0).toMap().value(QStringLiteral("itemId")).toString(), QStringLiteral("film"));
        QVERIFY(seasons.last().at(0).toList().isEmpty());
    }

    // What the screen says of a request the server turned down (errorOccurred,
    // which the views write to the log too) is the server's status, never
    // Qt's words for it, which have the address asked whole, the user's id
    // in it; where nothing answered, the network's own word.
    static void errorsSayNoAddress(const QSignalSpy &errors) {
        QVERIFY(!errors.isEmpty());
        for (const QList<QVariant> &error : errors) {
            const QString said = error.at(0).toString();
            QVERIFY2(said.endsWith(QLatin1String(": HTTP 404 Not Found")), qPrintable(said));
            QVERIFY2(!said.contains(QLatin1String("made-up-user")) && !said.contains(QLatin1String("://")),
                     qPrintable(said));
        }
    }
    template <typename Backend> void errorsShowNoAddress() {
        QTemporaryDir tmp;
        Backend backend(tmp.path());
        Network *network = signIn(backend);
        backend.m_serverUrl = QStringLiteral("http://nas.example:8096");
        backend.m_userId = QStringLiteral("made-up-user");
        QSignalSpy errors(&backend, &Backend::errorOccurred);
        const QList<std::function<void()>> asks{
            [&] { backend.check_auth(); },
            [&] { backend.load_item_detail(QStringLiteral("film")); },
            [&] { backend.load_seasons(QStringLiteral("show")); },
            [&] { backend.load_episodes(QStringLiteral("show"), QStringLiteral("season")); },
            [&] { backend.load_series_next_up(QStringLiteral("show")); },
            [&] { backend.load_continue_watching(); },
            [&] { backend.load_up_next(); },
            [&] { backend.load_items(QStringLiteral("library"), QStringLiteral("Movie"), QStringLiteral("SortName")); },
            [&] { backend.get_playback_url(QStringLiteral("film"), QStringLiteral("film"), -1, -1); },
        };
        for (const auto &ask : asks) {
            ask();
            network->last()->refuse(404, "Not Found");
        }
        QCOMPARE(errors.count(), asks.size());
        errorsSayNoAddress(errors);
        backend.load_seasons(QStringLiteral("show"));
        network->last()->drop();
        QCOMPARE(errors.last().at(0).toString(), QStringLiteral("LOAD SEASONS FAILED: Connection refused"));
    }

    // A season longer than a page (500 episodes, a daily show's): the next
    // page is asked for from where the first ended, and the season listed
    // whole. A server that doesn't skip to startIndex, giving the first
    // page again, ends it with what came.
    template <typename Backend> void seasonOverAPageIsListedWhole() {
        QTemporaryDir tmp;
        Backend backend(tmp.path());
        Network *network = signIn(backend);
        QSignalSpy episodes(&backend, &Backend::episodesLoaded);
        const auto page = [](int from, int count, int total) {
            QJsonArray items;
            for (int i = from; i < from + count; ++i)
                items.append(QJsonObject{ { "Id", QStringLiteral("e%1").arg(i) }, { "Name", QStringLiteral("E%1").arg(i) },
                                          { "Type", "Episode" } });
            QJsonObject answer{ { "Items", items } };
            if (total > 0)
                answer.insert("TotalRecordCount", total);
            return QJsonDocument(answer).toJson();
        };
        const auto startOf = [](Reply *reply) {
            return QUrlQuery(reply->url()).queryItemValue(QStringLiteral("startIndex")).toInt();
        };

        backend.load_episodes(QStringLiteral("show"), QStringLiteral("season"));
        QCOMPARE(startOf(network->last()), 0);
        network->last()->complete(page(0, 500, 502));
        settle();
        QCOMPARE(episodes.count(), 0);
        QCOMPARE(startOf(network->last()), 500);
        network->last()->complete(page(500, 2, 502));
        settle();
        QCOMPARE(episodes.count(), 1);
        QCOMPARE(episodes.last().at(0).toList().size(), 502);
        QCOMPARE(episodes.last().at(0).toList().last().toMap().value(QStringLiteral("title")).toString(),
                 QStringLiteral("E501"));

        backend.load_episodes(QStringLiteral("show"), QStringLiteral("season"));
        network->last()->complete(page(0, 500, 0));
        settle();
        network->last()->complete(page(0, 500, 0));
        settle();
        QCOMPARE(episodes.count(), 2);
        QCOMPARE(episodes.last().at(0).toList().size(), 500);
    }

    // A season opened and left before its episodes came, another opened:
    // the first's, answering last, are dropped, and so are a show's seasons
    // left the same way. A show's PLAY left for another show's: the first
    // show's next episode, answering last, opens nothing, nor does its
    // failure cancel the second's.
    template <typename Backend> void showOrSeasonLeftIsDropped() {
        QTemporaryDir tmp;
        Backend backend(tmp.path());
        Network *network = signIn(backend);
        QSignalSpy seasons(&backend, &Backend::seasonsLoaded);
        QSignalSpy episodes(&backend, &Backend::episodesLoaded);
        QSignalSpy nextUp(&backend, &Backend::seriesNextUpReady);
        QSignalSpy errors(&backend, &Backend::errorOccurred);

        backend.load_episodes(QStringLiteral("show"), QStringLiteral("season1"));
        Reply *season1 = network->last();
        backend.load_episodes(QStringLiteral("show"), QStringLiteral("season2"));
        Reply *season2 = network->last();
        season2->complete(films({ "S2E1", "S2E2" }));
        season1->complete(films({ "S1E1" }));
        settle();
        QCOMPARE(episodes.count(), 1);
        // Left while its episodes were being read.
        backend.load_episodes(QStringLiteral("show"), QStringLiteral("season3"));
        network->last()->complete(films({ "S3E1" }));
        backend.load_episodes(QStringLiteral("show"), QStringLiteral("season4"));
        settle();
        QCOMPARE(episodes.count(), 1);
        QCOMPARE(titles(episodes, 0), QStringList({ "S2E1", "S2E2" }));

        backend.load_seasons(QStringLiteral("showA"));
        Reply *showA = network->last();
        backend.load_seasons(QStringLiteral("showB"));
        Reply *showB = network->last();
        showA->complete(films({ "A1" }));
        showB->complete(films({ "B1" }));
        QCOMPARE(seasons.count(), 1);
        QCOMPARE(titles(seasons, 0), QStringList({ "B1" }));

        // An item's page: its answer, and its failure, which would be said
        // over the one opened since.
        QSignalSpy items(&backend, &Backend::itemLoaded);
        const auto item = [](const char *id) {
            return QJsonDocument(QJsonObject{ { "Id", id }, { "Name", id } }).toJson();
        };
        backend.load_item_detail(QStringLiteral("filmA"));
        Reply *filmA = network->last();
        backend.load_item_detail(QStringLiteral("filmB"));
        network->last()->complete(item("filmB"));
        filmA->complete(item("filmA"));
        QCOMPARE(items.count(), 1);
        QCOMPARE(items.at(0).at(0).toMap().value(QStringLiteral("itemId")).toString(), QStringLiteral("filmB"));
        backend.load_item_detail(QStringLiteral("filmA"));
        filmA = network->last();
        backend.load_item_detail(QStringLiteral("filmB"));
        filmA->fail(500);
        QCOMPARE(errors.count(), 0);
        network->last()->complete(item("filmB"));
        QCOMPARE(items.count(), 2);

        backend.load_series_next_up(QStringLiteral("showA"));
        Reply *playA = network->last();
        backend.load_series_next_up(QStringLiteral("showB"));
        Reply *playB = network->last();
        playB->complete(films({ "B-next" }));
        playA->complete(films({ "A-next" }));
        QCOMPARE(nextUp.count(), 1);
        QCOMPARE(nextUp.at(0).at(0).toMap().value(QStringLiteral("itemId")).toString(), QStringLiteral("B-next"));
        backend.load_series_next_up(QStringLiteral("showA"));
        playA = network->last();
        backend.load_series_next_up(QStringLiteral("showB"));
        playB = network->last();
        playA->fail(500);
        QCOMPARE(errors.count(), 0);
        playB->complete(films({ "B-next" }));
        QCOMPARE(nextUp.count(), 2);
    }

    // Settings → Server Address changed while signed in: the token goes to
    // no host but the one that issued it. The backend signs out (the revoke
    // sent to the server signed into), and what is asked after goes nowhere;
    // the same address again, as the sign-in saves it, changes nothing.
    template <typename Backend> void serverAddressChangedSignsOut(const QString &moduleId) {
        QTemporaryDir tmp;
        Backend backend(tmp.path());
        Network *network = signIn(backend);
        QSignalSpy auth(&backend, &Backend::authStateChanged);
        backend.onSettingChanged(moduleId, QStringLiteral("server_url"), QStringLiteral("http://server/"));
        QVERIFY(backend.has_auth());
        QCOMPARE(auth.count(), 0);
        QVERIFY(network->replies.isEmpty());

        backend.onSettingChanged(moduleId, QStringLiteral("server_url"), QStringLiteral("http://elsewhere:8096"));
        QVERIFY(!backend.has_auth());
        QCOMPARE(auth.count(), 1);
        // Emby's revoke follows its device's deauth.
        for (qsizetype i = 0; i < network->replies.size(); ++i)
            network->replies.at(i)->complete(QByteArray());
        QVERIFY(!network->replies.isEmpty());
        backend.load_seasons(QStringLiteral("show"));
        backend.load_item_detail(QStringLiteral("film"));
        for (const Reply *reply : std::as_const(network->replies)) {
            QCOMPARE(reply->url().host(), QStringLiteral("server"));
            QVERIFY(!reply->url().path().contains(QLatin1String("/Items/")));
        }
    }

private slots:
    void jellyfinErrorsShowNoAddress() { errorsShowNoAddress<JellyfinBackend>(); }
    void embyErrorsShowNoAddress() { errorsShowNoAddress<EmbyBackend>(); }
    void plexErrorsShowNoAddress() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        backend.load_item_detail(QStringLiteral("10"));
        network->last()->refuse(404, "Not Found");
        backend.load_children(QStringLiteral("20"));
        network->last()->refuse(404, "Not Found");
        backend.load_continue_watching();
        network->last()->refuse(404, "Not Found");
        backend.request_transcode(QStringLiteral("10"), QStringLiteral("/library/parts/10"), QStringLiteral("session"),
                                  QString(), QStringLiteral("0"), 0);
        network->last()->refuse(404, "Not Found");
        QCOMPARE(errors.count(), 4);
        errorsSayNoAddress(errors);
    }
    void jellyfinShowOrSeasonLeftIsDropped() { showOrSeasonLeftIsDropped<JellyfinBackend>(); }
    void embyShowOrSeasonLeftIsDropped() { showOrSeasonLeftIsDropped<EmbyBackend>(); }
    void jellyfinSeasonOverAPageIsListedWhole() { seasonOverAPageIsListedWhole<JellyfinBackend>(); }
    void embySeasonOverAPageIsListedWhole() { seasonOverAPageIsListedWhole<EmbyBackend>(); }
    void jellyfinServerAddressChangedSignsOut() {
        serverAddressChangedSignsOut<JellyfinBackend>(QStringLiteral("com.osdos.jellyfin"));
    }
    void embyServerAddressChangedSignsOut() {
        serverAddressChangedSignsOut<EmbyBackend>(QStringLiteral("com.osdos.emby"));
    }
    void jellyfinLibrariesSayWhyThereAreNone() { librariesSayWhyThereAreNone<JellyfinBackend>(); }
    void embyLibrariesSayWhyThereAreNone() { librariesSayWhyThereAreNone<EmbyBackend>(); }
    void plexLibrariesSayWhyThereAreNone() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        const QJsonObject films{ { "key", "1" }, { "title", "Films" }, { "type", "movie" } };
        librariesSayWhyThereAreNone(backend, network, plexContainer({ { "Directory", QJsonArray{ films } } }));
    }
    // The lists the three backends keep: a while, the last six, the oldest
    // going first, and never one without a key.
    void keptListsKeepTheLastFewAWhile() {
        KeptLists kept;
        const QVariantList rows{ QStringLiteral("Film") };
        kept.keep(QString(), rows, 0);
        QVERIFY(!kept.find(QString(), 0));
        kept.keep(QStringLiteral("a"), rows, 0);
        QCOMPARE(kept.find(QStringLiteral("a"), KeptLists::kKeepMs - 1), rows);
        QVERIFY(!kept.find(QStringLiteral("a"), KeptLists::kKeepMs));
        for (int i = 1; i <= KeptLists::kKept; ++i)
            kept.keep(QString::number(i), rows, 0);
        QVERIFY(!kept.find(QStringLiteral("a"), 0));
        QVERIFY(kept.find(QStringLiteral("1"), 0));
        kept.keep(QStringLiteral("1"), rows, 0);    // kept again: the newest now
        kept.keep(QStringLiteral("b"), rows, 0);
        QVERIFY(kept.find(QStringLiteral("1"), 0));
        QVERIFY(!kept.find(QStringLiteral("2"), 0));
        kept.clear();
        QVERIFY(!kept.find(QStringLiteral("1"), 0));
    }
    // A Plex library's menu asks the server one thing: whether the section
    // has hubs, which is what RECOMMENDED is offered on.
    void plexLibraryMenuAsksForHubsOnly() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QSignalSpy caps(&backend, &PlexBackend::capabilitiesLoaded);
        backend.check_section_capabilities(QStringLiteral("1"));
        QCOMPARE(network->replies.size(), 1);
        QCOMPARE(network->last()->url().path(), QStringLiteral("/hubs/sections/1"));
        network->last()->complete(plexContainer({ { "Hub", QJsonArray{ QJsonObject{ { "title", "Recently Added" } } } } }));
        QCOMPARE(caps.count(), 1);
        QVERIFY(caps.last().at(0).toMap().value(QStringLiteral("recommended")).toBool());
        backend.check_section_capabilities(QStringLiteral("1"));
        network->last()->fail(500);
        QCOMPARE(caps.count(), 2);
        QVERIFY(!caps.last().at(0).toMap().value(QStringLiteral("recommended")).toBool());
    }
    // A Plex item's stream as its detail says to play it (start_stream()):
    // direct play answered at once, the session's identifier in its
    // address; an item to transcode asks the server for a transcode from 0
    // with that session and its tracks. Each play's session is new.
    void plexStreamAsItsDetailSays() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        const QString session = backend.new_session_id();
        static const QRegularExpression form(QStringLiteral("^[A-Z0-9]{12}$"));
        QVERIFY2(form.match(session).hasMatch(), qPrintable(session));
        QVERIFY(backend.new_session_id() != session);

        QSignalSpy ready(&backend, &PlexBackend::streamUrlReady);
        const int asked = network->replies.size();
        backend.start_stream({ { "ratingKey", "10" }, { "partKey", "/library/parts/10/file.mkv" } },
                             session, QStringLiteral("1"), QStringLiteral("0"));
        QCOMPARE(ready.count(), 1);
        QVERIFY(ready.first().at(0).toString().contains(QStringLiteral("/library/parts/10/file.mkv?")));
        QVERIFY(ready.first().at(0).toString().contains(QStringLiteral("X-Plex-Session-Identifier=") + session));
        QCOMPARE(network->replies.size(), asked);

        backend.start_stream({ { "ratingKey", "10" }, { "partKey", "/library/parts/10/file.mkv" },
                               { "forceTranscode", true } },
                             session, QStringLiteral("1"), QStringLiteral("0"));
        QCOMPARE(network->replies.size(), asked + 1);
        const QUrlQuery query(network->last()->url());
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/transcode/universal/start.m3u8")));
        QCOMPARE(query.queryItemValue(QStringLiteral("session")), session);
        QCOMPARE(query.queryItemValue(QStringLiteral("path")), QStringLiteral("/library/metadata/10"));
    }
    void jellyfinFailedPageLoadsAreLogged() { failedPageLoadsAreLogged<JellyfinBackend>("Jellyfin"); }
    void embyFailedPageLoadsAreLogged() { failedPageLoadsAreLogged<EmbyBackend>("Emby"); }
    // Plex's: an item, what is under it (a show's seasons, a season's
    // episodes) and its extras, whose failure the page isn't told of. An
    // item the server has nothing to play of leaves its page as empty as
    // one that didn't come, and is said as well.
    void plexFailedPageLoadsAreLogged() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        QSignalSpy item(&backend, &PlexBackend::itemLoaded);
        QSignalSpy extras(&backend, &PlexBackend::extrasLoaded);
        const auto line = [](const char *what, const char *why) {
            return QStringList{ QStringLiteral("[Plex] %1 could not be loaded from server: %2")
                                    .arg(QLatin1String(what), QLatin1String(why)) };
        };
        QCOMPARE(logged([&] { backend.load_item_detail(QStringLiteral("10")); network->last()->fail(404); }),
                 line("item 10", "HTTP 404"));
        QCOMPARE(logged([&] { backend.load_children(QStringLiteral("20")); network->last()->drop(); }),
                 line("the seasons or episodes of item 20", "Connection refused"));
        QCOMPARE(errors.count(), 2);
        QCOMPARE(logged([&] { backend.load_extras(QStringLiteral("10")); network->last()->fail(500); }),
                 line("the extras of item 10", "HTTP 500"));
        QCOMPARE(errors.count(), 2);
        QCOMPARE(extras.count(), 1);
        QVERIFY(extras.first().at(0).toList().isEmpty());

        QCOMPARE(logged([&] {
                     backend.load_item_detail(QStringLiteral("10"));
                     network->last()->complete(plexContainer({ { "Metadata", QJsonArray() } }));
                 }),
                 line("item 10", "the answer has no such item"));
        QCOMPARE(errors.count(), 3);
        const QJsonObject bare{ { "ratingKey", "10" }, { "title", "Film" }, { "type", "movie" } };
        QCOMPARE(logged([&] {
                     backend.load_item_detail(QStringLiteral("10"));
                     network->last()->complete(plexContainer({ { "Metadata", QJsonArray{ bare } } }));
                 }),
                 line("item 10", "the server has nothing of it to play"));
        QCOMPARE(logged([&] {
                     backend.load_children(QStringLiteral("20"));
                     network->last()->complete("<html><body>Sign in to go on</body></html>");
                 }),
                 line("the seasons or episodes of item 20", "the answer is not a list"));

        // Answered: nothing to say, an item without extras included.
        QCOMPARE(logged([&] {
                     backend.load_item_detail(QStringLiteral("10"));
                     network->last()->complete(plexContainer({ { "Metadata", plexFilms({ "10" }) } }));
                     backend.load_children(QStringLiteral("20"));
                     network->last()->complete(plexContainer({ { "Metadata", QJsonArray() } }));
                     backend.load_extras(QStringLiteral("10"));
                     network->last()->complete(plexContainer({ { "size", 0 } }));
                 }),
                 QStringList());
        QCOMPARE(item.last().at(0).toMap().value(QStringLiteral("ratingKey")).toString(), QStringLiteral("10"));
    }
    void jellyfinListAskedForLaterWins() { listAskedForLaterWins<JellyfinBackend>(); }
    void embyListAskedForLaterWins() { listAskedForLaterWins<EmbyBackend>(); }
    void jellyfinListKeptUntilPlaybackEnds() { listKeptUntilPlaybackEnds<JellyfinBackend>(); }
    void embyListKeptUntilPlaybackEnds() { listKeptUntilPlaybackEnds<EmbyBackend>(); }
    void jellyfinStreamGivenUpIsDropped() { streamGivenUpIsDropped<JellyfinBackend>(); }
    void embyStreamGivenUpIsDropped() { streamGivenUpIsDropped<EmbyBackend>(); }
    void jellyfinNextEpisodeFoundBeyondTheFirstPage() { nextEpisodeFoundBeyondTheFirstPage<JellyfinBackend>(); }
    void embyNextEpisodeFoundBeyondTheFirstPage() { nextEpisodeFoundBeyondTheFirstPage<EmbyBackend>(); }

    // What a server could do (MediaSegments) says nothing of the next one
    // signed into: forgotten at sign-out, and asked again.
    void jellyfinCapabilitiesForgottenOnSignOut() {
        QTemporaryDir tmp;
        JellyfinBackend backend(tmp.path());
        Network *network = signIn(backend);
        backend.probeCapabilities();
        network->last()->fail(400);
        QVERIFY(backend.m_capabilitiesProbed);
        QVERIFY(backend.m_hasCapability);
        const qsizetype asked = network->replies.size();
        backend.probeCapabilities();
        QCOMPARE(network->replies.size(), asked);    // known: not asked again
        backend.logout();
        QVERIFY(!backend.m_capabilitiesProbed);
        QVERIFY(!backend.m_hasCapability);
        backend.m_serverUrl = QStringLiteral("http://other");
        backend.m_accessToken = QStringLiteral("token");
        backend.m_userId = QStringLiteral("user");
        backend.probeCapabilities();
        QVERIFY(network->replies.size() > asked + 1);
    }

    // The settings page learns what the server can do as it opens, with the
    // choices it asks for: Intro Skip and Credit Skip are usable there, on
    // every opening, the server asked once.
    void jellyfinSettingsPageLearnsCapabilities() {
        QTemporaryDir tmp;
        JellyfinBackend backend(tmp.path());
        Network *network = signIn(backend);
        QSignalSpy options(&backend, &JellyfinBackend::dynamicOptionsReady);
        const auto capabilities = [&options]() {
            QVariantList last;
            int times = 0;
            for (const QList<QVariant> &sent : options) {
                if (sent.at(0).toString() == QLatin1String("_capabilities")) {
                    last = sent.at(1).toList();
                    ++times;
                }
            }
            return qMakePair(times, last);
        };
        backend.getVideoQualities();
        QCOMPARE(capabilities().first, 0);          // not known yet: asked
        network->last()->fail(400);
        QCOMPARE(capabilities().first, 1);
        QCOMPARE(capabilities().second, QVariantList{QStringLiteral("mediasegments")});
        const qsizetype asked = network->replies.size();
        backend.getVideoQualities();                // the page opened again
        QCOMPARE(network->replies.size(), asked);
        QCOMPARE(capabilities().first, 2);
    }

    // A profile chosen on a JWT a week old (Plex unused for a week, its
    // profile list opened before any library refreshed it): the token is
    // refreshed first, and only then plex.tv asked about the profile.
    void plexProfileSwitchRefreshesAStaleJwtFirst() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QFile key(tmp.path() + QStringLiteral("/plex_key.pem"));
        QVERIFY(key.open(QIODevice::WriteOnly));
        key.close();
        QFile auth(tmp.path() + QStringLiteral("/plex_auth.json"));
        QVERIFY(auth.open(QIODevice::WriteOnly | QIODevice::Truncate));
        auth.write(QJsonDocument(QJsonObject{
            { "auth_token", "token" }, { "active_server_uri", "http://server" }, { "active_user_id", "1" },
            { "jwt_exp", double(QDateTime::currentSecsSinceEpoch() - 3600) },
            { "users", QJsonArray{ QJsonObject{ { "id", "1" }, { "title", "Owner" } },
                                   QJsonObject{ { "id", "2" }, { "title", "Kid" } } } } }).toJson());
        auth.close();

        backend.select_user(QStringLiteral("2"));
        QVERIFY2(network->last()->url().path().endsWith(QLatin1String("/auth/nonce")),
                 qPrintable(network->last()->url().path()));
        network->last()->fail(500);
        QVERIFY2(network->last()->url().path().endsWith(QLatin1String("/home/users")),
                 qPrintable(network->last()->url().path()));

        // Fresh, the profile is asked about at once.
        QVERIFY(auth.open(QIODevice::WriteOnly | QIODevice::Truncate));
        auth.write(QJsonDocument(QJsonObject{
            { "auth_token", "token" }, { "active_server_uri", "http://server" }, { "active_user_id", "1" },
            { "jwt_exp", double(QDateTime::currentSecsSinceEpoch() + 5 * 86400) },
            { "users", QJsonArray{ QJsonObject{ { "id", "1" }, { "title", "Owner" } },
                                   QJsonObject{ { "id", "2" }, { "title", "Kid" } } } } }).toJson());
        auth.close();
        backend.select_user(QStringLiteral("2"));
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/home/users")));
    }

    // The PIN polled for every so often: no longer once plex.tv has
    // forgotten it (404), nor once the sign-in is left, whose PIN still on
    // its way is dropped.
    // A profile switch plex.tv doesn't answer changes nothing: the profile
    // that was active stays, whatever PIN was typed, and nothing more is
    // asked. The profile already active is refreshed as before.
    // SIGN IN's value, the name of who is signed in, as its one choice: none
    // while no one is, the user signed in as on Jellyfin and Emby, Plex's
    // profile in use.
    void signInRowNamesTheAccount() {
        const auto named = [](const QSignalSpy &spy) {
            const QList<QVariant> &last = spy.last();
            [&] { QCOMPARE(last.at(0).toString(), QStringLiteral("sign_in")); }();
            const QVariantList choices = last.at(1).toList();
            return choices.isEmpty() ? QString() : choices.first().toMap().value("label").toString();
        };
        QTemporaryDir tmp;
        JellyfinBackend jellyfin(tmp.path());
        QSignalSpy options(&jellyfin, &JellyfinBackend::dynamicOptionsReady);
        jellyfin.get_account();
        QCOMPARE(named(options), QString());
        signIn(jellyfin);
        jellyfin.m_userName = QStringLiteral("Ann");
        jellyfin.get_account();
        QCOMPARE(named(options), QStringLiteral("Ann"));

        QTemporaryDir plexData;
        PlexBackend plex(plexData.path(), plexData.path());
        QSignalSpy plexOptions(&plex, &PlexBackend::dynamicOptionsReady);
        plex.get_account();
        QCOMPARE(named(plexOptions), QString());
        QFile auth(plexData.path() + QStringLiteral("/plex_auth.json"));
        QVERIFY(auth.open(QIODevice::WriteOnly));
        auth.write(QJsonDocument(QJsonObject{
            { "auth_token", "token" }, { "active_server_uri", "http://server" }, { "active_user_id", "2" },
            { "users", QJsonArray{ QJsonObject{ { "id", "1" }, { "title", "Owner" } },
                                   QJsonObject{ { "id", "2" }, { "title", "Kid" } } } } }).toJson());
        auth.close();
        plex.get_account();
        QCOMPARE(named(plexOptions), QStringLiteral("Kid"));
    }

    void jellyfinNameAskedForUntilItComes() { nameAskedForUntilItComes<JellyfinBackend>(); }
    void embyNameAskedForUntilItComes() { nameAskedForUntilItComes<EmbyBackend>(); }

    // Resume Playback and Video Quality read the same on the three servers:
    // Ask, Always, Never; Direct Play, then 1080p down to 480p. Each choice
    // is saved as it was before.
    void resumeAndQualityReadTheSame() {
        const auto choices = [](const QSignalSpy &spy, const QString &key) {
            QStringList out;
            for (const QList<QVariant> &sent : spy) {
                if (sent.at(0).toString() != key)
                    continue;
                out.clear();
                for (const QVariant &v : sent.at(1).toList())
                    out << v.toMap().value("label").toString() + QLatin1Char('=') + v.toMap().value("id").toString();
            }
            return out;
        };
        QTemporaryDir tmp;
        JellyfinBackend jellyfin(tmp.path());
        QSignalSpy jf(&jellyfin, &JellyfinBackend::dynamicOptionsReady);
        jellyfin.get_resume_playback_options();
        jellyfin.EmbyApiBackend::getVideoQualities();
        QCOMPARE(choices(jf, "resume_playback"), QStringList({ "Ask=ask", "Always=always", "Never=never" }));
        QCOMPARE(choices(jf, "video_quality"),
                 QStringList({ "Direct Play=auto", "1080p=1080p", "720p=720p", "576p=576p", "480p=480p" }));

        QTemporaryDir plexData;
        PlexBackend plex(plexData.path(), plexData.path());
        QSignalSpy px(&plex, &PlexBackend::dynamicOptionsReady);
        plex.get_resume_playback_options();
        plex.getVideoQualities();
        QCOMPARE(choices(px, "resume_playback"), QStringList({ "Ask=ask", "Always=yes", "Never=no" }));
        QCOMPARE(choices(px, "video_quality"),
                 QStringList({ "Direct Play=auto", "1080p=8000", "720p=4000", "480p=2000" }));
    }

    void plexAFailedSwitchChangesNoProfile() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString file = tmp.path() + QStringLiteral("/plex_auth.json");
        const auto write = [&](const QString &active) {
            QFile auth(file);
            QVERIFY(auth.open(QIODevice::WriteOnly | QIODevice::Truncate));
            auth.write(QJsonDocument(QJsonObject{
                { "auth_token", "token" }, { "active_server_uri", "http://server" },
                { "account_user_id", "1" }, { "active_user_id", active },
                { "users", QJsonArray{ QJsonObject{ { "id", "1" }, { "uuid", "owner" }, { "protected", true } },
                                       QJsonObject{ { "id", "2" }, { "uuid", "kid" } } } },
                { "user_server_tokens", QJsonObject{ { "m", "owner-token" } } },
                { "managed_user_tokens", QJsonObject{ { "m", "kid-token" } } } }).toJson());
        };
        const auto active = [&] {
            QFile auth(file);
            if (!auth.open(QIODevice::ReadOnly))
                return QString();
            return QJsonDocument::fromJson(auth.readAll()).object().value("active_user_id").toString();
        };
        write(QStringLiteral("2"));
        // The module's settings are kept by AppCore, as in the app.
        AppCore core(tmp.path(), tmp.path());
        PlexBackend backend(tmp.path(), tmp.path(), &core);
        delete backend.m_nam;
        auto *network = new Network(&backend);
        backend.m_nam = network;
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        QSignalSpy loaded(&backend, &PlexBackend::serversLoaded);

        // The kid's profile is on; the owner's is asked for with some PIN,
        // and plex.tv is out of reach.
        backend.select_user(QStringLiteral("1"), QStringLiteral("0000"));
        QCOMPARE(network->replies.size(), 1);
        QVERIFY(network->last()->url().path().endsWith(QStringLiteral("/owner/switch")));
        network->last()->fail(500);
        QCOMPARE(errors.count(), 1);
        QVERIFY2(errors.first().first().toString().startsWith(QStringLiteral("COULD NOT SWITCH PROFILE")),
                 qPrintable(errors.first().first().toString()));
        QCOMPARE(loaded.count(), 0);
        QCOMPARE(network->replies.size(), 1);
        QCOMPARE(active(), QStringLiteral("2"));

        // The other way: from the owner's to the kid's, the same.
        write(QStringLiteral("1"));
        QTest::qWait(20);
        errors.clear();
        backend.select_user(QStringLiteral("2"), QStringLiteral("0000"));
        network->last()->fail(500);
        QCOMPARE(errors.count(), 1);
        QCOMPARE(active(), QStringLiteral("1"));

        // From Settings, whose Current User row is saved before the switch is
        // asked for: the setting is put back, and the choices sent again for
        // the row to show it.
        const auto setting = [&] { return backend.plexSetting("current_user_id").toString(); };
        backend.savePlexSetting("current_user_id", QStringLiteral("2"));
        QSignalSpy options(&backend, &PlexBackend::dynamicOptionsReady);
        errors.clear();
        backend.applyCurrentUserSetting();
        network->last()->fail(500);     // the profiles asked for anew: the kept ones do
        network->last()->fail(500);     // the switch itself
        QCOMPARE(errors.count(), 1);
        QCOMPARE(active(), QStringLiteral("1"));
        QCOMPARE(setting(), QStringLiteral("1"));
        QCOMPARE(options.count(), 1);
        QCOMPARE(options.first().first().toString(), QStringLiteral("current_user_id"));

        // A config.json that can't be read is left as it is: one key written
        // over it would be all the settings there are.
        const QString config = tmp.path() + QStringLiteral("/config.json");
        const QByteArray broken = "{ \"app\": { \"theme\": \"orb\" }, }";
        {
            QFile f(config);
            QVERIFY(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
            f.write(broken);
        }
        backend.savePlexSetting("current_user_id", QStringLiteral("2"));
        {
            QFile f(config);
            QVERIFY(f.open(QIODevice::ReadOnly));
            QCOMPARE(f.readAll(), broken);
        }
        QVERIFY(QFile::remove(config));

        // The profile that is active already goes on, on what is kept: its
        // servers' tokens are asked for next.
        const int asked = network->replies.size();
        errors.clear();
        backend.select_user(QStringLiteral("1"), QStringLiteral("0000"));
        network->last()->fail(500);
        QCOMPARE(network->replies.size(), asked + 2);
        QVERIFY(network->last()->url().path().endsWith(QStringLiteral("/resources")));
        network->last()->fail(500);
        QCOMPARE(errors.count(), 0);
        QCOMPARE(loaded.count(), 1);
        QCOMPARE(active(), QStringLiteral("1"));
    }

    // Two profiles chosen one after the other (the profile page's second
    // press, Settings' steps through Current User): the last is the one
    // switched to, whichever answers last. The first is dropped at whichever
    // of plex.tv's three answers it was waiting for: no profile, no token, no
    // PIN waited for and no word of it, nothing more asked. A switch given up
    // (the page left, its PIN's too) changes nothing either.
    void plexOnlyTheProfileChosenLastIsSwitchedTo() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QSignalSpy loaded(&backend, &PlexBackend::serversLoaded);
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        QSignalSpy pins(&backend, &PlexBackend::userPinRequired);
        const auto active = [&] { return backend.loadAuth()["active_user_id"].toString(); };
        // A switch brought as far as its answer number `step`: that one, still
        // to come, and what it says.
        const auto upTo = [&](int step, const QString &who) {
            const QList<QByteArray> answers = { plexHomeUsers(), plexSwitched(who), plexServersOf(who) };
            for (int i = 0; i < step; ++i)
                network->last()->complete(answers[i]);
            return qMakePair(network->last(), answers[step]);
        };

        for (int step = 0; step < 3; ++step) {
            QVERIFY(plexHome(backend, QStringLiteral("1")));
            loaded.clear();
            // Ann chosen, then Bob, whose switch is over first.
            backend.select_user(QStringLiteral("2"));
            const auto ann = upTo(step, QStringLiteral("ann"));
            backend.select_user(QStringLiteral("3"));
            const auto bob = upTo(2, QStringLiteral("bob"));
            bob.first->complete(bob.second);
            QCOMPARE(active(), QStringLiteral("3"));
            const qsizetype asked = network->replies.size();
            ann.first->complete(ann.second);
            QCOMPARE(active(), QStringLiteral("3"));
            QCOMPARE(backend.serverToken(), QStringLiteral("bob-a"));
            QCOMPARE(loaded.count(), 1);
            QCOMPARE(network->replies.size(), asked);

            // Given up at the same answer, come or failed: as it was.
            for (const bool answered : { true, false }) {
                backend.select_user(QStringLiteral("2"));
                const auto left = upTo(step, QStringLiteral("ann"));
                backend.cancel_user_switch();
                const qsizetype before = network->replies.size();
                if (answered)
                    left.first->complete(left.second);
                else
                    left.first->fail(500);
                QCOMPARE(active(), QStringLiteral("3"));
                QCOMPARE(backend.serverToken(), QStringLiteral("bob-a"));
                QCOMPARE(loaded.count(), 1);
                QCOMPARE(network->replies.size(), before);
            }
        }

        // Past a profile with a PIN and on: its PIN is asked for by no one,
        // whether plex.tv said so before the next was chosen or after.
        QVERIFY(plexHome(backend, QStringLiteral("1")));
        backend.select_user(QStringLiteral("4"));
        network->last()->complete(plexHomeUsers());
        QCOMPARE(pins.count(), 1);
        QCOMPARE(backend.pending_pin_user(), QStringLiteral("4"));
        backend.select_user(QStringLiteral("1"));
        QCOMPARE(backend.pending_pin_user(), QString());
        backend.select_user(QStringLiteral("4"));
        Reply *late = network->last();
        backend.select_user(QStringLiteral("1"));
        late->complete(plexHomeUsers());
        QCOMPARE(pins.count(), 1);
        QCOMPARE(backend.pending_pin_user(), QString());
        // Its PIN page left while the PIN is checked: right or wrong, nothing.
        for (const bool right : { true, false }) {
            backend.select_user(QStringLiteral("4"), QStringLiteral("0000"));
            Reply *checked = network->last();
            QVERIFY(checked->url().path().endsWith(QLatin1String("/cat/switch")));
            backend.cancel_user_switch();
            const qsizetype asked = network->replies.size();
            if (right)
                checked->complete(plexSwitched(QStringLiteral("cat")));
            else
                checked->fail(403);
            QCOMPARE(network->replies.size(), asked);
            QCOMPARE(pins.count(), 1);
            QCOMPARE(backend.pending_pin_user(), QString());
            QCOMPARE(active(), QStringLiteral("1"));
        }
        QCOMPARE(errors.count(), 0);

        // The libraries turned away (401) as the page they were for has given
        // way to the profiles: Bob, chosen there, is not dropped for the
        // profile whose tokens would be asked for again.
        loaded.clear();
        backend.load_libraries_impl(++backend.m_librariesRequest);
        network->last()->complete(plexContainer({}));    // Continue Watching
        Reply *sections = network->last();
        backend.select_user(QStringLiteral("3"));
        const auto bob = upTo(1, QStringLiteral("bob"));
        sections->fail(401);
        bob.first->complete(bob.second);
        network->last()->complete(plexServersOf(QStringLiteral("bob")));
        QCOMPARE(active(), QStringLiteral("3"));
        QCOMPARE(loaded.count(), 1);
    }

    // A managed profile is never sent to a server on the owner's token: a
    // server it has no token of its own for gets none, and a switch to a
    // profile none of whose servers this device knows is refused.
    void plexAManagedProfileNeverUsesTheOwnersToken() {
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString file = tmp.path() + QStringLiteral("/plex_auth.json");
        const auto write = [&](const QString &active, const QJsonObject &managed) {
            QFile auth(file);
            QVERIFY(auth.open(QIODevice::WriteOnly | QIODevice::Truncate));
            auth.write(QJsonDocument(QJsonObject{
                { "auth_token", "token" }, { "active_server_uri", "http://owners" },
                { "active_server_machine_id", "owners" },
                { "account_user_id", "1" }, { "active_user_id", active },
                { "users", QJsonArray{ QJsonObject{ { "id", "1" }, { "uuid", "owner" } },
                                       QJsonObject{ { "id", "2" }, { "uuid", "kid" } } } },
                { "servers", QJsonArray{ QJsonObject{ { "machineId", "owners" }, { "uri", "http://owners" },
                                                      { "name", "OWNERS" } } } },
                { "user_server_tokens", QJsonObject{ { "owners", "owner-token" } } },
                { "managed_user_tokens", managed } }).toJson());
        };
        AppCore core(tmp.path(), tmp.path());
        PlexBackend backend(tmp.path(), tmp.path(), &core);
        // Each file written read afresh: two can share a time and a size.
        const auto set = [&](const QString &active, const QJsonObject &managed) {
            write(active, managed);
            backend.m_authCacheValid = false;
        };

        // The owner's own server, on the owner's token.
        set(QStringLiteral("1"), QJsonObject{});
        QCOMPARE(backend.serverToken(), QStringLiteral("owner-token"));

        // The kid's profile, on a server it has no token for: none.
        set(QStringLiteral("2"), QJsonObject{ { "kids", "kid-token" } });
        QCOMPARE(backend.serverToken(), QString());
        // Nor with no token kept for it at all.
        set(QStringLiteral("2"), QJsonObject{});
        QCOMPARE(backend.serverToken(), QString());

        // From the owner's profile to the kid's, whose only server is one
        // this device was never told of: refused, the owner's left on.
        set(QStringLiteral("1"), QJsonObject{});
        delete backend.m_nam;
        auto *network = new Network(&backend);
        backend.m_nam = network;
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        QSignalSpy loaded(&backend, &PlexBackend::serversLoaded);
        backend.select_user(QStringLiteral("2"), QStringLiteral("0000"));
        network->last()->complete(QJsonDocument(QJsonObject{ { "authToken", "kid-switch" } }).toJson());
        QVERIFY(network->last()->url().path().endsWith(QStringLiteral("/resources")));
        network->last()->complete(QJsonDocument(QJsonArray{ QJsonObject{
            { "provides", "server" }, { "clientIdentifier", "kids" }, { "accessToken", "kid-token" } } }).toJson());
        QCOMPARE(loaded.count(), 0);
        QCOMPARE(errors.count(), 1);
        QCOMPARE(backend.loadAuth().value("active_user_id").toString(), QStringLiteral("1"));
        QCOMPARE(backend.serverToken(), QStringLiteral("owner-token"));
    }

    // The profile already active chosen again (each opening, with Auto Sign
    // In off) while plex.tv fails the switch alone: the module opens, on the
    // tokens it has. A managed profile's servers aren't asked for on the
    // account's token, whose answer has the owner's tokens; the owner's are,
    // and a token of no use to the server (a JWT) doesn't take the place of
    // the one kept.
    void plexServersAddedSinceTheSignInAreFound() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QSignalSpy loaded(&backend, &PlexBackend::serversLoaded);
        QSignalSpy found(&backend, &PlexBackend::serversFound);
        QSignalSpy options(&backend, &PlexBackend::dynamicOptionsReady);
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        const auto server = [](const char *id, const QString &who, const QStringList &local, const QString &relay) {
            QJsonArray connections;
            for (const QString &uri : local)
                connections.append(QJsonObject{ { "uri", uri }, { "local", true } });
            if (!relay.isEmpty())
                connections.append(QJsonObject{ { "uri", relay }, { "relay", true } });
            return QJsonObject{ { "provides", "server" }, { "clientIdentifier", id }, { "name", id },
                                { "accessToken", QString(who + '-' + QLatin1String(id)) }, { "connections", connections } };
        };
        // The switch up to plex.tv's list of servers.
        const auto choose = [&](const QString &user, const QString &who) {
            loaded.clear();
            found.clear();
            backend.select_user(user);
            network->last()->complete(plexHomeUsers());
            network->last()->complete(plexSwitched(who));
            QVERIFY(network->last()->url().path().endsWith(QLatin1String("/resources")));
        };
        const auto ids = [](const QVariant &servers) {
            QStringList list;
            for (const QVariant &s : servers.toList()) list << s.toMap().value(QStringLiteral("machineId")).toString();
            return list;
        };

        // Shared with the profile since: it is switched to at once, on the
        // servers known, and the new one is kept once an address answers.
        QVERIFY(plexHome(backend, QStringLiteral("1")));
        choose(QStringLiteral("2"), QStringLiteral("ann"));
        network->last()->complete(QJsonDocument(QJsonArray{
            server("a", QStringLiteral("ann"), { QStringLiteral("http://a") }, {}),
            server("c", QStringLiteral("ann"), { QStringLiteral("http://c-old"), QStringLiteral("http://c") }, {}) }).toJson());
        QCOMPARE(loaded.count(), 1);
        QCOMPARE(ids(loaded.first().first()), QStringList({ "a" }));
        QCOMPARE(network->last()->url().host(), QStringLiteral("c-old"));
        network->last()->drop();
        QCOMPARE(network->last()->url().host(), QStringLiteral("c"));
        options.clear();
        network->last()->complete("{}");
        QCOMPARE(found.count(), 1);
        QCOMPARE(ids(found.first().first()), QStringList({ "a", "c" }));
        QCOMPARE(options.count(), 1);
        QCOMPARE(options.first().first().toString(), QStringLiteral("server_machine_id"));
        QCOMPARE(options.first().at(1).toList().size(), 2);
        backend.select_server(QStringLiteral("c"));
        QCOMPARE(backend.serverUrl(), QStringLiteral("http://c"));
        QCOMPARE(backend.serverToken(), QStringLiteral("ann-c"));

        // Known now, and not looked for again.
        choose(QStringLiteral("2"), QStringLiteral("ann"));
        const int asked = network->replies.size();
        network->last()->complete(QJsonDocument(QJsonArray{
            server("c", QStringLiteral("ann"), { QStringLiteral("http://c") }, {}) }).toJson());
        QCOMPARE(ids(loaded.first().first()), QStringList({ "c" }));
        QCOMPARE(network->replies.size(), asked);

        // One found for a profile left for another meanwhile, or signed out
        // of, is kept with nothing.
        choose(QStringLiteral("2"), QStringLiteral("ann"));
        network->last()->complete(QJsonDocument(QJsonArray{
            server("a", QStringLiteral("ann"), {}, {}),
            server("d", QStringLiteral("ann"), { QStringLiteral("http://d") }, {}) }).toJson());
        Reply *probe = network->last();
        backend.cancel_user_switch();
        probe->complete("{}");
        QCOMPARE(found.count(), 0);
        QCOMPARE(backend.loadAuth()["servers"].toArray().size(), 3);

        // None known for the profile: the switch waits for the one there is,
        // through the relay where no address answers.
        choose(QStringLiteral("3"), QStringLiteral("bob"));
        network->last()->complete(QJsonDocument(QJsonArray{
            server("d", QStringLiteral("bob"), { QStringLiteral("http://d") }, QStringLiteral("http://relay")) }).toJson());
        QCOMPARE(loaded.count(), 0);
        QCOMPARE(network->last()->url().host(), QStringLiteral("d"));
        network->last()->drop();
        QCOMPARE(network->last()->url().host(), QStringLiteral("relay"));
        network->last()->drop();
        QCOMPARE(loaded.count(), 1);
        QCOMPARE(ids(loaded.first().first()), QStringList({ "d" }));
        QCOMPARE(backend.loadAuth()["active_user_id"].toString(), QStringLiteral("3"));
        QCOMPARE(errors.count(), 0);

        // An account whose sign-in found none finds them too.
        QVERIFY(plexHome(backend, QStringLiteral("1")));
        QJsonObject auth = backend.loadAuth();
        auth["servers"] = QJsonArray();
        QVERIFY(backend.saveAuth(auth));
        choose(QStringLiteral("1"), QStringLiteral("owner"));
        network->last()->complete(QJsonDocument(QJsonArray{
            server("a", QStringLiteral("owner"), { QStringLiteral("http://a") }, {}) }).toJson());
        network->last()->complete("{}");
        QCOMPARE(ids(loaded.first().first()), QStringList({ "a" }));
        choose(QStringLiteral("1"), QStringLiteral("owner"));
        network->last()->complete("[]");
        QCOMPARE(loaded.count(), 1);
        QCOMPARE(errors.count(), 0);
    }

    // PLAY after a track was changed: the transcode is asked for once the
    // server has the tracks, whether it took them or not, and never waits
    // long for an answer; given up meanwhile, it isn't asked for. A direct
    // play doesn't wait: mpv picks its tracks itself.
    void plexTranscodeWaitsForTheTracksWritten() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QSignalSpy streams(&backend, &PlexBackend::streamUrlReady);
        const auto transcodes = [network] {
            return std::count_if(network->replies.cbegin(), network->replies.cend(), [](const Reply *r) {
                return r->url().path().contains(QLatin1String("/transcode/"));
            });
        };
        QList<Reply *> writes;
        const auto play = [&](bool transcoded) {
            backend.set_audio_stream(QStringLiteral("7"), QStringLiteral("part"));
            writes = { network->last() };
            backend.set_subtitle_stream(QStringLiteral("8"), QStringLiteral("part"));
            writes << network->last();
            backend.start_stream({ { "ratingKey", "10" }, { "partKey", "/library/parts/10" }, { "forceTranscode", transcoded } },
                                 QStringLiteral("session"), QStringLiteral("7"), QStringLiteral("8"));
        };

        play(true);
        QCOMPARE(QUrlQuery(writes.at(0)->url()).queryItemValue(QStringLiteral("audioStreamID")), QStringLiteral("7"));
        QCOMPARE(QUrlQuery(writes.at(1)->url()).queryItemValue(QStringLiteral("subtitleStreamID")), QStringLiteral("8"));
        QCOMPARE(transcodes(), 0);
        writes.at(1)->complete({});
        QCOMPARE(transcodes(), 0);
        writes.at(0)->complete({});
        QCOMPARE(transcodes(), 1);
        QVERIFY(!backend.m_trackWait->isActive());

        play(true);
        writes.at(0)->fail(500);
        writes.at(1)->drop();
        QCOMPARE(transcodes(), 2);

        play(true);
        writes.at(0)->complete({});
        backend.cancel_stream();
        writes.at(1)->complete({});
        QCOMPARE(transcodes(), 2);

        // No answer: the wait's end, without spending it.
        play(true);
        QVERIFY(backend.m_trackWait->isActive());
        QVERIFY(backend.m_trackWait->interval() <= 10000);
        QVERIFY(QMetaObject::invokeMethod(backend.m_trackWait, "timeout"));
        QCOMPARE(transcodes(), 3);
        for (Reply *write : std::as_const(writes)) write->complete({});
        QCOMPARE(transcodes(), 3);

        streams.clear();
        play(false);
        QCOMPARE(streams.count(), 1);
        QCOMPARE(transcodes(), 3);
    }

    void plexTheActiveProfileKeepsItsTokensWhenTheSwitchFails() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QSignalSpy loaded(&backend, &PlexBackend::serversLoaded);
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        const auto choose = [&](const QString &user) {
            loaded.clear();
            backend.select_user(user);
            network->last()->complete(plexHomeUsers());
            QVERIFY(network->last()->url().path().endsWith(QLatin1String("/switch")));
        };

        for (const bool answered : { false, true }) {
            QVERIFY(plexHome(backend, QStringLiteral("2")));
            const QJsonObject before = backend.loadAuth()["managed_user_tokens"].toObject();
            choose(QStringLiteral("2"));
            Reply *switching = network->last();
            if (answered)
                switching->complete("{}");    // an answer with no token in it
            else
                switching->fail(429);
            QCOMPARE(network->last(), switching);
            QCOMPARE(loaded.count(), 1);
            QCOMPARE(loaded.first().first().toList().size(), 2);
            QCOMPARE(backend.loadAuth()["managed_user_tokens"].toObject(), before);
            QCOMPARE(backend.serverToken(), QStringLiteral("kept-a"));
        }

        // The owner: server b's new token, and the one kept for a.
        QVERIFY(plexHome(backend, QStringLiteral("1")));
        choose(QStringLiteral("1"));
        network->last()->fail(429);
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/resources")));
        network->last()->complete(QJsonDocument(QJsonArray{
            QJsonObject{ { "provides", "server" }, { "clientIdentifier", "a" }, { "accessToken", "eyJ.account.jwt" } },
            QJsonObject{ { "provides", "server" }, { "clientIdentifier", "b" }, { "accessToken", "new-b" } } }).toJson());
        QCOMPARE(loaded.count(), 1);
        QCOMPARE(backend.loadAuth()["user_server_tokens"].toObject(),
                 QJsonObject({ { "a", "owner-a" }, { "b", "new-b" } }));
        // Nothing but such a token in the answer: it opens all the same.
        choose(QStringLiteral("1"));
        network->last()->fail(429);
        network->last()->complete(QJsonDocument(QJsonArray{
            QJsonObject{ { "provides", "server" }, { "clientIdentifier", "a" }, { "accessToken", "eyJ.account.jwt" } } }).toJson());
        QCOMPARE(loaded.count(), 1);
        QCOMPARE(backend.serverToken(), QStringLiteral("owner-a"));
        QCOMPARE(errors.count(), 0);
    }

    void plexPinPollingStopsOnceTheCodeExpires() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        delete backend.m_nam;
        auto *network = new Network(&backend);
        backend.m_nam = network;
        backend.m_pollTimer->setInterval(10);
        QSignalSpy pin(&backend, &PlexBackend::pinReady);
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        backend.start_pin_auth();
        network->last()->complete(QJsonDocument(QJsonObject{ { "id", 7 }, { "code", "ABCD" } }).toJson());
        QCOMPARE(pin.count(), 1);
        QVERIFY(backend.m_pollTimer->isActive());
        const qsizetype asked = network->replies.size();
        QTRY_VERIFY(network->replies.size() > asked);
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/api/v2/pins/7")));
        network->last()->fail(404);
        QVERIFY(!backend.m_pollTimer->isActive());
        QVERIFY(backend.m_pendingPinId.isEmpty());
        QCOMPARE(errors.count(), 1);
        const qsizetype stopped = network->replies.size();
        QTest::qWait(50);
        QCOMPARE(network->replies.size(), stopped);

        // A sign-in screen replaced by another is destroyed after the new one
        // asked for its code: its cancel, of its own request, takes nothing
        // from the new one.
        const int request = backend.start_pin_auth();
        backend.cancel_pin_auth(request - 1);
        network->last()->complete(QJsonDocument(QJsonObject{ { "id", 8 }, { "code", "EFGH" } }).toJson());
        QCOMPARE(pin.count(), 2);
        QVERIFY(backend.m_pollTimer->isActive());
        // Backed out of the sign-in: the answer still on its way is dropped.
        const int gone = backend.start_pin_auth();
        Reply *late = network->last();
        backend.cancel_pin_auth(gone);
        late->complete(QJsonDocument(QJsonObject{ { "id", 9 }, { "code", "IJKL" } }).toJson());
        QCOMPARE(pin.count(), 2);
        QVERIFY(!backend.m_pollTimer->isActive());
    }

    // Two requests turned away with a 498 (the token stale) while one
    // refresh runs: one refresh, and both retried after it.
    void plex498RetriesAllWaitForOneRefresh() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QVERIFY(keyed(backend));
        QSignalSpy revoked(&backend, &PlexBackend::authRevoked);
        backend.load_item_detail(QStringLiteral("1"));
        Reply *detail = network->last();
        backend.load_extras(QStringLiteral("1"));
        Reply *extras = network->last();
        detail->fail(498);
        Reply *nonce = network->last();
        QVERIFY(nonce->url().path().endsWith(QLatin1String("/api/v2/auth/nonce")));
        extras->fail(498);
        QCOMPARE(network->last(), nonce);    // one refresh
        nonce->complete(QJsonDocument(QJsonObject{ { "nonce", "n" } }).toJson());
        Reply *token = network->last();
        QVERIFY(token->url().path().endsWith(QLatin1String("/api/v2/auth/token")));
        const qsizetype before = network->replies.size();
        token->complete(QJsonDocument(QJsonObject{ { "auth_token", "jwt2" } }).toJson());
        QCOMPARE(network->replies.size(), before + 2);
        QStringList paths;
        for (qsizetype i = before; i < network->replies.size(); ++i)
            paths << network->replies.at(i)->url().path();
        paths.sort();
        QCOMPARE(paths, QStringList({ QStringLiteral("/library/metadata/1"), QStringLiteral("/library/metadata/1/extras") }));
        QCOMPARE(revoked.count(), 0);
        // A refresh plex.tv refuses gives the sign-in up, once.
        network->last()->fail(498);
        network->last()->complete(QJsonDocument(QJsonObject{ { "nonce", "n" } }).toJson());
        network->last()->fail(401);
        QCOMPARE(revoked.count(), 1);
    }

    // The token stale as a queue or a shuffle goes on, a card is read, a
    // video's stop is reported, the live channels or the settings' libraries
    // are asked for: renewed, and asked again, as for any page. What
    // can't be renewed is told to whoever waits, and only there: a stop
    // reported signs no one out in the middle of the next video, and the
    // settings page is told its libraries didn't come.
    void plexStaleTokenIsRenewedOnTheWayToo() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network && keyed(backend));
        QSignalSpy next(&backend, &PlexBackend::nextEpisodeReady);
        QSignalSpy card(&backend, &PlexBackend::cardItemReady);
        QSignalSpy cardErrors(&backend, &PlexBackend::cardError);
        QSignalSpy channels(&backend, &PlexBackend::liveChannelsLoaded);
        QSignalSpy options(&backend, &PlexBackend::dynamicOptionsReady);
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        QSignalSpy revoked(&backend, &PlexBackend::authRevoked);
        const QByteArray nonce = QJsonDocument(QJsonObject{ { "nonce", "n" } }).toJson();
        const auto renew = [&] {
            network->last()->fail(498);
            network->last()->complete(nonce);
            network->last()->complete(QJsonDocument(QJsonObject{ { "auth_token", "jwt2" } }).toJson());
        };
        const auto path = [network] { return network->last()->url().path(); };
        const QByteArray episode = plexContainer({ { "Metadata", QJsonArray{ QJsonObject{
            { "ratingKey", "7" }, { "type", "episode" }, { "title", "Seven" },
            { "Media", QJsonArray{ QJsonObject{ { "Part", QJsonArray{ QJsonObject{
                { "id", 70 }, { "key", "/library/parts/70" } } } } } } } } } } });

        backend.load_queue_item(QStringLiteral("7"));
        renew();
        QCOMPARE(path(), QStringLiteral("/library/metadata/7"));
        network->last()->complete(episode);
        QCOMPARE(next.count(), 1);
        QCOMPARE(next.first().first().toMap().value(QStringLiteral("ratingKey")).toString(), QStringLiteral("7"));
        // Given up as the token is renewed: not asked again.
        backend.load_queue_item(QStringLiteral("7"));
        network->last()->fail(498);
        backend.cancel_stream();
        network->last()->complete(nonce);
        network->last()->complete(QJsonDocument(QJsonObject{ { "auth_token", "jwt2" } }).toJson());
        QVERIFY(path().endsWith(QLatin1String("/api/v2/auth/token")));

        backend.resolve_card(QStringLiteral("plex://show/x"), QStringLiteral("shuffle"));
        network->last()->complete(plexContainer({ { "Metadata", QJsonArray{
            QJsonObject{ { "ratingKey", "show" }, { "type", "show" } } } } }));
        network->last()->complete(episode);
        settle();
        QCOMPARE(path(), QStringLiteral("/library/metadata/7"));
        renew();
        QCOMPARE(path(), QStringLiteral("/library/metadata/7"));
        network->last()->complete(episode);
        QCOMPARE(card.count(), 1);
        QCOMPARE(card.first().first().toMap().value(QStringLiteral("cardScope")).toString(), QStringLiteral("show"));
        QCOMPARE(cardErrors.count(), 0);

        const QByteArray dvrs = plexContainer({ { "Dvr", QJsonArray{ QJsonObject{ { "key", "1" }, { "lineup", "l" } } } } });
        const QByteArray providers = plexContainer({ { "MediaProvider", QJsonArray{
            QJsonObject{ { "identifier", "epg" }, { "protocols", "livetv" } } } } });
        const QByteArray lineup = plexContainer({ { "Channel", QJsonArray{
            QJsonObject{ { "id", "c1" }, { "vcn", "1" }, { "title", "One" } } } } });
        backend.load_live_channels();
        network->last()->complete(dvrs);
        QCOMPARE(path(), QStringLiteral("/media/providers"));
        renew();
        network->last()->complete(dvrs);
        network->last()->complete(providers);
        QCOMPARE(path(), QStringLiteral("/epg/lineups/dvr/channels"));
        renew();
        network->last()->complete(dvrs);
        network->last()->complete(providers);
        network->last()->complete(lineup);
        QCOMPARE(channels.count(), 1);
        QCOMPARE(channels.first().first().toList().size(), 1);

        // The stop, told once more; where it plays, again in ten seconds.
        backend.update_timeline(QStringLiteral("7"), QStringLiteral("/library/parts/70"), QStringLiteral("stopped"), 5000, 60000);
        const QUrl stop = network->last()->url();
        const qsizetype asked = network->replies.size();
        renew();
        QCOMPARE(network->replies.size(), asked + 3);    // the nonce, the token, the stop
        QCOMPARE(network->last()->url(), stop);
        network->last()->fail(498);
        QCOMPARE(network->replies.size(), asked + 3);
        backend.update_timeline(QStringLiteral("7"), QStringLiteral("/library/parts/70"), QStringLiteral("playing"), 5000, 60000);
        Reply *playing = network->last();
        playing->fail(498);
        QCOMPARE(network->last(), playing);

        const auto choices = [&options] {
            for (qsizetype i = options.count() - 1; i >= 0; --i) {
                if (options.at(i).first().toString() == QLatin1String("libraries"))
                    return options.at(i).at(1).toList();
            }
            return QVariantList();
        };
        const auto problem = [&choices] { return choices().value(0).toMap().value(QStringLiteral("problem")).toString(); };
        backend.getLibraries();
        renew();
        QCOMPARE(path(), QStringLiteral("/library/sections"));
        network->last()->complete(plexContainer({ { "Directory", QJsonArray{
            QJsonObject{ { "key", "1" }, { "type", "movie" }, { "title", "Films" } } } } }));
        QCOMPARE(choices().value(0).toMap().value(QStringLiteral("label")).toString(), QStringLiteral("FILMS"));
        backend.getLibraries();
        renew();
        network->last()->fail(498);    // the new one too: no third time
        QCOMPARE(path(), QStringLiteral("/library/sections"));
        QCOMPARE(problem(), QStringLiteral("The server answered with an error (HTTP 498)"));
        QCOMPARE(errors.count(), 0);

        // Not renewed: the settings page is told, and a stop tells no one.
        options.clear();
        backend.getLibraries();
        network->last()->fail(498);
        network->last()->drop();
        QCOMPARE(problem(), QStringLiteral("The server answered with an error (HTTP 498)"));
        backend.update_timeline(QStringLiteral("7"), QStringLiteral("/library/parts/70"), QStringLiteral("stopped"), 5000, 60000);
        network->last()->fail(498);
        network->last()->complete(nonce);
        network->last()->fail(401);
        QCOMPARE(errors.count(), 0);
        QCOMPARE(revoked.count(), 0);
        // A queue's player waits for its next: told.
        backend.load_queue_item(QStringLiteral("7"));
        network->last()->fail(498);
        network->last()->drop();
        QCOMPARE(errors.count(), 1);
        QCOMPARE(next.count(), 1);
    }

    // plex.tv out of reach as the token is renewed (no network, plex.tv
    // failing, asking for less) is no word of the sign-in: the view that
    // waits is told so, nothing of what is stored goes, and the next try
    // renews it.
    void plexTvOutOfReachKeepsTheSignIn() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network && keyed(backend));
        const QByteArray stored = contents(tmp.path() + QStringLiteral("/plex_auth.json"));
        const QByteArray key = contents(tmp.path() + QStringLiteral("/plex_key.pem"));
        QSignalSpy revoked(&backend, &PlexBackend::authRevoked);
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        const QByteArray nonce = QJsonDocument(QJsonObject{ { "nonce", "n" } }).toJson();

        backend.load_item_detail(QStringLiteral("1"));
        network->last()->fail(498);
        network->last()->drop();    // the nonce
        QCOMPARE(errors.count(), 1);
        QCOMPARE(errors.at(0).at(0).toString(), QStringLiteral("PLEX.TV CAN'T BE REACHED: Connection refused"));
        for (const int status : { 0, 408, 429, 503 }) {
            errors.clear();
            backend.load_item_detail(QStringLiteral("1"));
            network->last()->fail(498);
            network->last()->complete(nonce);
            QVERIFY(network->last()->url().path().endsWith(QLatin1String("/api/v2/auth/token")));
            if (status)
                network->last()->fail(status);
            else
                network->last()->drop();
            QCOMPARE(errors.count(), 1);
            QVERIFY(errors.at(0).at(0).toString().startsWith(QLatin1String("PLEX.TV CAN'T BE REACHED: ")));
        }
        QCOMPARE(revoked.count(), 0);
        QCOMPARE(contents(tmp.path() + QStringLiteral("/plex_auth.json")), stored);
        QCOMPARE(contents(tmp.path() + QStringLiteral("/plex_key.pem")), key);

        // Back in reach: renewed, and the page asked for again.
        backend.load_item_detail(QStringLiteral("1"));
        network->last()->fail(498);
        network->last()->complete(nonce);
        network->last()->complete(QJsonDocument(QJsonObject{ { "auth_token", "jwt2" } }).toJson());
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/library/metadata/1")));
        QCOMPARE(backend.accountToken(), QStringLiteral("jwt2"));
    }

    // A token run out while the device was off, and the module opened with
    // no network: plex.tv isn't asked whether the device is still one of the
    // account's with a token it would refuse, and the server is asked on.
    // Reached, and refusing: the sign-in is given up.
    void plexOpenedOfflineWithAStaleTokenStaysSignedIn() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network && keyed(backend, 1000));
        QSignalSpy revoked(&backend, &PlexBackend::authRevoked);
        int done = 0;
        backend.checkAndRefreshOnStartup([&done] { ++done; });
        QCOMPARE(network->replies.size(), 1);
        network->last()->drop();    // the nonce
        QCOMPARE(done, 1);
        QCOMPARE(network->replies.size(), 1);
        QCOMPARE(revoked.count(), 0);

        backend.checkAndRefreshOnStartup([&done] { ++done; });
        network->last()->complete(QJsonDocument(QJsonObject{ { "nonce", "n" } }).toJson());
        network->last()->fail(401);
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/api/v2/resources")));
        network->last()->fail(401);
        QCOMPARE(done, 1);
        QCOMPARE(revoked.count(), 1);
    }

    // The key made for a sign-in takes the place of the one before only once
    // the code is claimed: a code left (backed out of, or plex.tv out of
    // reach) leaves the sign-in there was whole, able to be renewed.
    void plexSignInLeftKeepsTheOneBefore() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network && keyed(backend));
        const QString keyFile = tmp.path() + QStringLiteral("/plex_key.pem");
        const QByteArray stored = contents(tmp.path() + QStringLiteral("/plex_auth.json"));
        const QByteArray key = contents(keyFile);
        QVERIFY(!key.isEmpty());
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        const QByteArray code = QJsonDocument(QJsonObject{ { "id", 7 }, { "code", "ABCD" } }).toJson();
        const QByteArray claimed = QJsonDocument(QJsonObject{ { "authToken", "claimed" } }).toJson();

        int request = backend.start_pin_auth();
        network->last()->drop();
        QCOMPARE(errors.count(), 1);
        QCOMPARE(errors.at(0).at(0).toString(), QStringLiteral("PLEX.TV CAN'T BE REACHED: Connection refused"));
        backend.cancel_pin_auth(request);
        // Backed out with the code on the screen, a poll still on its way.
        request = backend.start_pin_auth();
        network->last()->complete(code);
        backend.pollPinTick();
        Reply *late = network->last();
        backend.cancel_pin_auth(request);
        late->complete(claimed);
        QCOMPARE(contents(tmp.path() + QStringLiteral("/plex_auth.json")), stored);
        QCOMPARE(contents(keyFile), key);

        // Claimed: the poll is signed with the new key, and both files are
        // the new sign-in's, for their owner alone.
        backend.start_pin_auth();
        const QString kid = QJsonDocument::fromJson(network->last()->sent).object()["jwk"].toObject()["kid"].toString();
        QVERIFY(!kid.isEmpty());
        network->last()->complete(code);
        QCOMPARE(contents(keyFile), key);
        backend.pollPinTick();
        const QString signedWith = QUrlQuery(network->last()->url()).queryItemValue(QStringLiteral("deviceJWT"));
        QCOMPARE(QJsonDocument::fromJson(QByteArray::fromBase64(signedWith.section(QLatin1Char('.'), 0, 0).toLatin1(),
                                                                QByteArray::Base64UrlEncoding))
                     .object()["kid"].toString(), kid);
        network->last()->complete(claimed);
        QCOMPARE(backend.accountToken(), QStringLiteral("claimed"));
        QCOMPARE(backend.loadAuth().value("jwt_key_id").toString(), kid);
        QVERIFY(contents(keyFile).contains("PRIVATE KEY") && contents(keyFile) != key);
        QCOMPARE(QFile::permissions(keyFile) & (QFile::ReadGroup | QFile::WriteGroup | QFile::ReadOther | QFile::WriteOther),
                 QFile::Permissions());
    }

    // A key registration plex.tv refused (or that never reached it): the key
    // pair goes, so the next start migrates the token again rather than
    // taking the key file for a migration done.
    void plexRefusedKeyRegistrationIsRetriedAtTheNextStart() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        int done = 0;
        backend.checkAndRefreshOnStartup([&done] { ++done; });
        Reply *registration = network->last();
        QVERIFY(registration->url().path().endsWith(QLatin1String("/api/v2/auth/jwk")));
        QVERIFY(QFile::exists(tmp.path() + QStringLiteral("/plex_key.pem")));
        registration->fail(500);
        QCOMPARE(done, 1);
        QVERIFY(!QFile::exists(tmp.path() + QStringLiteral("/plex_key.pem")));
        QVERIFY(!backend.loadAuth().contains(QStringLiteral("jwt_key_id")));
        backend.checkAndRefreshOnStartup([&done] { ++done; });
        QVERIFY(network->last() != registration);
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/api/v2/auth/jwk")));
    }

    // Video Quality Auto: no cap on the transcode, the server's own choice.
    void plexAutoQualityCapsNoTranscode() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        backend.request_transcode(QStringLiteral("1"), QStringLiteral("/library/parts/1"), QStringLiteral("s"),
                                  QString(), QString(), 0);
        const QUrlQuery query(network->last()->url());
        QVERIFY(query.hasQueryItem(QStringLiteral("session")));
        QVERIFY(!query.hasQueryItem(QStringLiteral("maxVideoBitrate")));
    }

    // The stored token checked and still good, as every time the module
    // opens: nothing changed, so nothing is announced (Root.qml would show
    // Libraries again over the library opened meanwhile). Signing out is.
    void jellyfinAuthCheckThatChangesNothingIsQuiet() {
        QTemporaryDir tmp;
        JellyfinBackend backend(tmp.path());
        Network *network = signIn(backend);
        QSignalSpy changed(&backend, &JellyfinBackend::authStateChanged);
        backend.check_auth();
        network->replies.first()->complete(QJsonDocument(QJsonObject{ { "Id", "user" } }).toJson());
        QCOMPARE(changed.count(), 0);
        backend.logout();
        QCOMPARE(changed.count(), 1);
    }

    // Jellyfin's and Emby's backends are one code (EmbyApiBackend) but where
    // their servers differ: the header the token goes in, Emby's Continue
    // Watching asked for videos by name, Jellyfin's episodes asked for in air
    // order, the token in a subtitle's URL for Emby, and Emby's device
    // dropped as it signs out, before the token is revoked. The settings
    // page's choices, asked for by name as AppCore does, reach Jellyfin's own
    // (which asks what the server can do too).
    void jellyfinAndEmbyAskEachInItsOwnWay() {
        QTemporaryDir tmp;
        JellyfinBackend jellyfin(tmp.path());
        EmbyBackend emby(tmp.path());
        Network *jf = signIn(jellyfin);
        Network *em = signIn(emby);

        jellyfin.load_continue_watching();
        emby.load_continue_watching();
        const QNetworkRequest jfAsked = jf->last()->request(), emAsked = em->last()->request();
        QVERIFY(jfAsked.rawHeader("Authorization").contains("Token=\"token\""));
        QVERIFY(!jfAsked.hasRawHeader("X-Emby-Token"));
        QVERIFY(emAsked.rawHeader("X-Emby-Authorization").contains("Token=\"token\""));
        QCOMPARE(emAsked.rawHeader("X-Emby-Token"), QByteArray("token"));
        QVERIFY(!emAsked.hasRawHeader("Authorization"));
        QVERIFY(!QUrlQuery(jfAsked.url()).hasQueryItem(QStringLiteral("mediaTypes")));
        QCOMPARE(QUrlQuery(emAsked.url()).queryItemValue(QStringLiteral("mediaTypes")), QStringLiteral("Video"));

        jellyfin.load_episodes(QStringLiteral("show"), QStringLiteral("season"));
        emby.load_episodes(QStringLiteral("show"), QStringLiteral("season"));
        QCOMPARE(QUrlQuery(jf->last()->url()).queryItemValue(QStringLiteral("sortBy")),
                 QStringLiteral("AiredEpisodeOrder"));
        QVERIFY(!QUrlQuery(em->last()->url()).hasQueryItem(QStringLiteral("sortBy")));

        const QJsonObject subtitle{ { "Type", "Subtitle" }, { "Index", 3 }, { "Codec", "subrip" },
                                    { "IsTextSubtitleStream", true } };
        // One in a file beside the video, said so: not in the stream mpv counts.
        const QJsonObject beside{ { "Type", "Subtitle" }, { "Index", 4 }, { "Codec", "pgssub" },
                                  { "IsExternal", true } };
        const QJsonObject source{ { "Id", "src" }, { "MediaStreams", QJsonArray{ subtitle, beside } } };
        const QByteArray film = QJsonDocument(QJsonObject{ { "Id", "film" },
                                                           { "MediaSources", QJsonArray{ source } } }).toJson();
        QSignalSpy jfItem(&jellyfin, &JellyfinBackend::itemLoaded);
        QSignalSpy emItem(&emby, &EmbyBackend::itemLoaded);
        jellyfin.load_item_detail(QStringLiteral("film"));
        jf->last()->complete(film);
        emby.load_item_detail(QStringLiteral("film"));
        em->last()->complete(film);
        const auto subUrl = [](const QSignalSpy &spy) {
            return spy.last().at(0).toMap().value(QStringLiteral("subtitleStreams")).toList().first().toMap()
                .value(QStringLiteral("subUrl")).toString();
        };
        QCOMPARE(subUrl(jfItem), QStringLiteral("http://server/Videos/film/src/Subtitles/3/Stream.srt"));
        QCOMPARE(subUrl(emItem), QStringLiteral("http://server/Videos/film/src/Subtitles/3/Stream.srt?api_key=token"));
        for (const QSignalSpy *spy : { &jfItem, &emItem }) {
            const QVariantList subs = spy->last().at(0).toMap().value(QStringLiteral("subtitleStreams")).toList();
            QCOMPARE(subs.size(), 2);
            QVERIFY(!subs.at(0).toMap().value(QStringLiteral("external")).toBool());
            QVERIFY(subs.at(1).toMap().value(QStringLiteral("external")).toBool());
        }

        qsizetype asked = jf->replies.size();
        QVERIFY(QMetaObject::invokeMethod(&jellyfin, "getVideoQualities"));
        QCOMPARE(jf->replies.size(), asked + 1);
        QVERIFY(jf->last()->url().path().startsWith(QLatin1String("/MediaSegments/")));
        asked = em->replies.size();
        QVERIFY(QMetaObject::invokeMethod(&emby, "getVideoQualities"));
        QCOMPARE(em->replies.size(), asked);

        asked = jf->replies.size();
        jellyfin.logout();
        QCOMPARE(jf->replies.size(), asked + 1);
        QCOMPARE(jf->last()->url().path(), QStringLiteral("/Sessions/Logout"));
        asked = em->replies.size();
        emby.logout();
        QCOMPARE(em->replies.size(), asked + 1);
        QCOMPARE(em->last()->url().path(), QStringLiteral("/Devices"));
        em->last()->complete(QByteArray());
        QCOMPARE(em->last()->url().path(), QStringLiteral("/Sessions/Logout"));
        QCOMPARE(em->last()->request().rawHeader("X-Emby-Token"), QByteArray("token"));
        QVERIFY(!jellyfin.has_auth() && !emby.has_auth());
    }

    // The URL mpv plays a transcode from, made of the server's TranscodingUrl
    // (rewriteTranscodeUrl): Jellyfin's without the token, which mpv sends
    // in a header, Emby's with it, the server's own kept or the backend's
    // added; the subtitle the server took from the item's defaults taken out
    // when the user chose none; the session the one reported with; the
    // height held to Video Quality's, replaced or added, and left as it is
    // for Direct Play's none. And the URL mpv plays the original file from
    // (directStreamUrl), with Emby's token.
    void transcodeAndDirectUrlsAreMadeForMpv() {
        const QString server = QStringLiteral("http://server");
        const QString asked = QStringLiteral("/videos/film/master.m3u8?DeviceId=d&MediaSourceId=film&api_key=old"
                                             "&PlaySessionId=p1&SubtitleStreamIndex=3&SubtitleMethod=Encode&MaxHeight=1080");
        QCOMPARE(EmbyApiBackend::rewriteTranscodeUrl(server, asked, QStringLiteral("p2"), -1, 480, false,
                                                     QStringLiteral("token")),
                 QStringLiteral("http://server/videos/film/master.m3u8?DeviceId=d&MediaSourceId=film"
                                "&PlaySessionId=p2&MaxHeight=480"));
        QCOMPARE(EmbyApiBackend::rewriteTranscodeUrl(server, asked, QStringLiteral("p2"), 3, 0, true,
                                                     QStringLiteral("token")),
                 QStringLiteral("http://server/videos/film/master.m3u8?DeviceId=d&MediaSourceId=film&api_key=old"
                                "&PlaySessionId=p2&SubtitleStreamIndex=3&SubtitleMethod=Encode&MaxHeight=1080"));
        // The token spelt as Jellyfin spells it too, a height by another
        // name, and no session to pin.
        QCOMPARE(EmbyApiBackend::rewriteTranscodeUrl(server, QStringLiteral("/videos/film/master.m3u8?ApiKey=old&height=2160"),
                                                     QString(), 3, 576, false, QString()),
                 QStringLiteral("http://server/videos/film/master.m3u8?MaxHeight=576"));
        QCOMPARE(EmbyApiBackend::rewriteTranscodeUrl(server, QStringLiteral("/videos/film/master.m3u8?MediaSourceId=film"),
                                                     QString(), -1, 720, true, QStringLiteral("token")),
                 QStringLiteral("http://server/videos/film/master.m3u8?MediaSourceId=film&api_key=token&MaxHeight=720"));
        // Signed out meanwhile: no token to add.
        QCOMPARE(EmbyApiBackend::rewriteTranscodeUrl(server, QStringLiteral("/videos/film/master.m3u8?MediaSourceId=film"),
                                                     QString(), -1, 0, true, QString()),
                 QStringLiteral("http://server/videos/film/master.m3u8?MediaSourceId=film"));

        QCOMPARE(EmbyApiBackend::directStreamUrl(server, QStringLiteral("film"), QStringLiteral("src"),
                                                 QStringLiteral("p1"), QString()),
                 QStringLiteral("http://server/Videos/film/stream?static=true&mediaSourceId=src&PlaySessionId=p1"));
        QCOMPARE(EmbyApiBackend::directStreamUrl(server, QStringLiteral("film"), QStringLiteral("src"),
                                                 QString(), QStringLiteral("token")),
                 QStringLiteral("http://server/Videos/film/stream?static=true&mediaSourceId=src&api_key=token"));
    }

    // The body a request sent, and the methods its device profile says a
    // subtitle format comes by.
    static QJsonObject sentBody(const Reply *reply) { return QJsonDocument::fromJson(reply->sent).object(); }
    static QString subtitleMethods(const QJsonObject &body, const char *format) {
        QStringList methods;
        for (const QJsonValue &v : body["DeviceProfile"].toObject()["SubtitleProfiles"].toArray()) {
            if (v.toObject()["Format"].toString() == QLatin1String(format))
                methods << v.toObject()["Method"].toString();
        }
        return methods.join(QLatin1Char(','));
    }
    // Settings → Video Quality for both servers, in config.json.
    static void setVideoQuality(const QString &dataRoot, const char *quality) {
        QFile config(dataRoot + QStringLiteral("/config.json"));
        QVERIFY(config.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const QJsonObject module{ { "video_quality", quality } };
        config.write(QJsonDocument(QJsonObject{ { "modules", QJsonObject{ { "com.osdos.jellyfin", module },
                                                                          { "com.osdos.emby", module } } } }).toJson());
    }

    // What PlaybackInfo is asked for, each server's way: Direct Play (Video
    // Quality Auto) with a profile that matches anything; Jellyfin's text
    // subtitles as sidecars or embedded, burnt in for a transcode, and
    // Emby's always as sidecars, its image ones burnt in for a transcode;
    // Jellyfin's Direct Play bitrate at 1000 Mbps, Emby's in its profile,
    // which it needs; a quality's caps for a transcode, and a Direct Play
    // the server can't give asked for again as one. Direct Play's URL
    // carries Emby's token and not Jellyfin's; a transcode's is held to the
    // height asked for.
    void playbackInfoIsAskedEachServersWay() {
        QTemporaryDir tmp;
        JellyfinBackend jellyfin(tmp.path());
        EmbyBackend emby(tmp.path());
        Network *jf = signIn(jellyfin);
        Network *em = signIn(emby);
        QSignalSpy jfReady(&jellyfin, &JellyfinBackend::streamUrlReady);
        QSignalSpy emReady(&emby, &EmbyBackend::streamUrlReady);

        jellyfin.get_playback_url(QStringLiteral("film"), QStringLiteral("film"), -1, -1);
        emby.get_playback_url(QStringLiteral("film"), QStringLiteral("film"), -1, -1);
        Reply *jfInfo = jf->last(), *emInfo = em->last();
        QJsonObject jfBody = sentBody(jfInfo), emBody = sentBody(emInfo);
        QVERIFY(jfInfo->url().path().endsWith(QLatin1String("/Items/film/PlaybackInfo")));
        QVERIFY(jfBody["EnableDirectPlay"].toBool() && emBody["EnableDirectPlay"].toBool());
        QCOMPARE(jfBody["MaxStreamingBitrate"].toInt(), 1000000000);
        QVERIFY(!emBody.contains(QLatin1String("MaxStreamingBitrate")));
        QVERIFY(!jfBody.contains(QLatin1String("MaxHeight")) && !emBody.contains(QLatin1String("MaxHeight")));
        QVERIFY(!jfBody["DeviceProfile"].toObject().contains(QLatin1String("MaxStreamingBitrate")));
        QCOMPARE(emBody["DeviceProfile"].toObject()["MaxStreamingBitrate"].toInt(), 2000000000);
        QCOMPARE(jfBody["DeviceProfile"].toObject()["DirectPlayProfiles"].toArray().size(), 1);
        QCOMPARE(emBody["DeviceProfile"].toObject()["DirectPlayProfiles"].toArray().size(), 1);
        QCOMPARE(subtitleMethods(jfBody, "subrip"), QStringLiteral("External,Embed"));
        QCOMPARE(subtitleMethods(jfBody, "pgssub"), QStringLiteral("Embed"));
        QCOMPARE(subtitleMethods(emBody, "subrip"), QStringLiteral("External"));
        QCOMPARE(subtitleMethods(emBody, "pgssub"), QStringLiteral("Embed"));
        const QByteArray direct = QJsonDocument(QJsonObject{
            { "PlaySessionId", "ps" },
            { "MediaSources", QJsonArray{ QJsonObject{ { "Id", "film" }, { "SupportsDirectPlay", true } } } } }).toJson();
        jfInfo->complete(direct);
        emInfo->complete(direct);
        QCOMPARE(jfReady.last().at(0).toString(),
                 QStringLiteral("http://server/Videos/film/stream?static=true&mediaSourceId=film&PlaySessionId=ps"));
        QCOMPARE(emReady.last().at(0).toString(),
                 QStringLiteral("http://server/Videos/film/stream?static=true&mediaSourceId=film&PlaySessionId=ps"
                                "&api_key=token"));
        // Played whole, a text subtitle beside it for both.
        for (const QSignalSpy *ready : { &jfReady, &emReady }) {
            QCOMPARE(ready->last().at(1).toString(), QStringLiteral("DirectPlay"));
            QVERIFY(ready->last().at(2).toBool());
        }

        // Direct Play asked, and the source can't be (a bitrate limit the
        // server holds the user to): no transcode built on the Direct Play
        // profile, whose subtitles the server would not burn in, but
        // PlaybackInfo asked again for a transcode, the same tracks with it.
        const QByteArray denied = QJsonDocument(QJsonObject{
            { "PlaySessionId", "ps1" },
            { "MediaSources", QJsonArray{ QJsonObject{ { "Id", "film" }, { "TranscodingUrl",
                "/videos/film/master.m3u8?PlaySessionId=ps1&SubtitleStreamIndex=2&SubtitleMethod=External" } } } } }).toJson();
        for (auto [backend, network, ready] : { std::tuple<EmbyApiBackend *, Network *, QSignalSpy *>{ &jellyfin, jf, &jfReady },
                                                std::tuple<EmbyApiBackend *, Network *, QSignalSpy *>{ &emby, em, &emReady } }) {
            const qsizetype told = ready->count();
            backend->get_playback_url(QStringLiteral("film"), QStringLiteral("film"), 1, 2);
            const qsizetype asked = network->replies.size();
            network->last()->complete(denied);
            QCOMPARE(ready->count(), told);
            QCOMPARE(network->replies.size(), asked + 1);
            const QJsonObject again = sentBody(network->last());
            QVERIFY(again["DeviceProfile"].toObject()["DirectPlayProfiles"].toArray().isEmpty());
            QVERIFY(!again["EnableDirectPlay"].toBool());
            QCOMPARE(again["AudioStreamIndex"].toInt(), 1);
            QCOMPARE(again["SubtitleStreamIndex"].toInt(), 2);
            QCOMPARE(subtitleMethods(again, "pgssub"), QStringLiteral("Encode"));
            QCOMPARE(subtitleMethods(again, "subrip"),
                     backend == &jellyfin ? QStringLiteral("Encode") : QStringLiteral("External"));
            network->last()->complete(QJsonDocument(QJsonObject{
                { "PlaySessionId", "ps1" },
                { "MediaSources", QJsonArray{ QJsonObject{ { "Id", "film" }, { "TranscodingUrl",
                    "/videos/film/master.m3u8?PlaySessionId=ps1&SubtitleStreamIndex=2" } } } } }).toJson());
            QCOMPARE(ready->count(), told + 1);
            QVERIFY(ready->last().at(0).toString().contains(QLatin1String("master.m3u8")));
            // A transcode: Jellyfin's text subtitle burnt in, Emby's beside it.
            QCOMPARE(ready->last().at(1).toString(), QStringLiteral("Transcode"));
            QCOMPARE(ready->last().at(2).toBool(), backend == &emby);
        }

        setVideoQuality(tmp.path(), "720p");
        jellyfin.get_playback_url(QStringLiteral("film"), QStringLiteral("film"), -1, 2);
        emby.get_playback_url(QStringLiteral("film"), QStringLiteral("film"), -1, 2);
        jfInfo = jf->last();
        emInfo = em->last();
        jfBody = sentBody(jfInfo);
        emBody = sentBody(emInfo);
        for (const QJsonObject &body : { jfBody, emBody }) {
            QVERIFY(!body["EnableDirectPlay"].toBool());
            QCOMPARE(body["MaxStreamingBitrate"].toInt(), 6000000);
            QCOMPARE(body["MaxHeight"].toInt(), 720);
            QCOMPARE(body["SubtitleStreamIndex"].toInt(), 2);
            QVERIFY(body["DeviceProfile"].toObject()["DirectPlayProfiles"].toArray().isEmpty());
        }
        QCOMPARE(emBody["DeviceProfile"].toObject()["MaxStreamingBitrate"].toInt(), 6000000);
        QCOMPARE(subtitleMethods(jfBody, "subrip"), QStringLiteral("Encode"));
        QCOMPARE(subtitleMethods(jfBody, "webvtt"), QString());
        QCOMPARE(subtitleMethods(jfBody, "pgssub"), QStringLiteral("Encode"));
        QCOMPARE(subtitleMethods(emBody, "subrip"), QStringLiteral("External"));
        QCOMPARE(subtitleMethods(emBody, "pgssub"), QStringLiteral("Encode"));
        // Video Quality changed before the server answers: the transcode is
        // held to the height it was asked for at.
        setVideoQuality(tmp.path(), "480p");
        const QByteArray transcode = QJsonDocument(QJsonObject{
            { "PlaySessionId", "ps2" },
            { "MediaSources", QJsonArray{ QJsonObject{ { "Id", "film" }, { "TranscodingUrl",
                "/videos/film/master.m3u8?api_key=server&PlaySessionId=ps2&SubtitleStreamIndex=2&MaxHeight=1080" } } } } }).toJson();
        jfInfo->complete(transcode);
        emInfo->complete(transcode);
        QCOMPARE(jfReady.last().at(0).toString(),
                 QStringLiteral("http://server/videos/film/master.m3u8?PlaySessionId=ps2&SubtitleStreamIndex=2&MaxHeight=720"));
        QCOMPARE(emReady.last().at(0).toString(),
                 QStringLiteral("http://server/videos/film/master.m3u8?api_key=server&PlaySessionId=ps2"
                                "&SubtitleStreamIndex=2&MaxHeight=720"));
    }

    // Made as main.cpp makes it, with AppCore, a backend reads its settings
    // through it, a value AppCore holds back from config.json included (a
    // slider's steps), and a library turned off in Settings is hidden.
    // Registered (registerModule), it is wired by what it declares, its base
    // class's included: the choices the settings page asked for and a
    // sign-out reach AppCore, and a Server Address changed reaches it.
    void settingsComeThroughAppCore() {
        QTemporaryDir tmp;
        AppCore appCore(tmp.path(), tmp.path());
        EmbyBackend emby(tmp.path(), &appCore);
        Network *network = signIn(emby);
        appCore.registerModule(QStringLiteral("com.osdos.emby"), QStringLiteral("embyBackend"), &emby, nullptr);
        QSignalSpy options(&appCore, &AppCore::dynamicOptionsReady);
        QSignalSpy auth(&appCore, &AppCore::moduleAuthStateChanged);

        QVERIFY(appCore.save_setting_soon(QStringLiteral("com.osdos.emby"), QStringLiteral("video_quality"),
                                          QStringLiteral("720p")));
        {
            QFile config(tmp.path() + QStringLiteral("/config.json"));
            QVERIFY(!config.open(QIODevice::ReadOnly) || !config.readAll().contains("720p"));
        }
        emby.get_playback_url(QStringLiteral("film"), QStringLiteral("film"), -1, -1);
        QCOMPARE(sentBody(network->last())["MaxHeight"].toInt(), 720);

        QVERIFY(appCore.save_setting(QStringLiteral("com.osdos.emby"), QStringLiteral("libraries.2"), false));
        QSignalSpy libraries(&emby, &EmbyBackend::librariesLoaded);
        emby.load_libraries();
        const QJsonArray views{ QJsonObject{ { "Id", "1" }, { "Name", "Films" }, { "CollectionType", "movies" } },
                                QJsonObject{ { "Id", "2" }, { "Name", "Shows" }, { "CollectionType", "tvshows" } } };
        network->last()->complete(QJsonDocument(QJsonObject{ { "Items", views } }).toJson());
        network->last()->complete(films({}));    // Continue Watching: nothing
        network->last()->complete(films({}));    // Next Up: nothing
        QCOMPARE(libraries.count(), 1);
        QCOMPARE(titles(libraries, 0), QStringList({ "FILMS" }));

        emby.getVideoQualities();
        QCOMPARE(options.count(), 1);
        QCOMPARE(options.first().at(0).toString(), QStringLiteral("com.osdos.emby"));
        QCOMPARE(options.first().at(1).toString(), QStringLiteral("video_quality"));

        QVERIFY(appCore.save_setting(QStringLiteral("com.osdos.emby"), QStringLiteral("server_url"),
                                     QStringLiteral("http://elsewhere")));
        QVERIFY(!emby.has_auth());
        QCOMPARE(auth.count(), 1);
        QCOMPARE(auth.first().at(0).toString(), QStringLiteral("com.osdos.emby"));
    }

    // An Emby source in Dolby Vision, which mpv can't show, is asked for
    // again as a transcode to SDR held to 1080p and 20 Mbps (Video Quality
    // Auto caps none), an image subtitle dropped (burnt in, it would fail
    // the transcode) and a text one kept; the transcode's URL keeps the
    // server's height, Auto having none of its own. The cap is the re-ask's
    // alone: the next stream is asked for as before.
    void embyDolbyVisionIsTranscodedCapped() {
        QTemporaryDir tmp;
        EmbyBackend emby(tmp.path());
        Network *network = signIn(emby);
        QSignalSpy ready(&emby, &EmbyBackend::streamUrlReady);
        const auto dolbyVision = [](int subtitle, bool text) {
            const QJsonArray streams{ QJsonObject{ { "Type", "Video" }, { "VideoRangeType", "DOVI" } },
                                      QJsonObject{ { "Type", "Subtitle" }, { "Index", subtitle },
                                                   { "IsTextSubtitleStream", text } } };
            return QJsonDocument(QJsonObject{ { "PlaySessionId", "ps" }, { "MediaSources", QJsonArray{ QJsonObject{
                { "Id", "film" }, { "SupportsDirectPlay", true }, { "MediaStreams", streams } } } } }).toJson();
        };

        emby.get_playback_url(QStringLiteral("film"), QStringLiteral("film"), 1, 4);
        network->last()->complete(dolbyVision(4, false));
        QCOMPARE(ready.count(), 0);
        QJsonObject body = sentBody(network->last());
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/Items/film/PlaybackInfo")));
        QVERIFY(!body["EnableDirectPlay"].toBool());
        QCOMPARE(body["MaxStreamingBitrate"].toInt(), 20000000);
        QCOMPARE(body["MaxHeight"].toInt(), 1080);
        QCOMPARE(body["DeviceProfile"].toObject()["MaxStreamingBitrate"].toInt(), 20000000);
        QCOMPARE(body["AudioStreamIndex"].toInt(), 1);
        QVERIFY(!body.contains(QLatin1String("SubtitleStreamIndex")));
        network->last()->complete(QJsonDocument(QJsonObject{ { "PlaySessionId", "t" }, { "MediaSources", QJsonArray{
            QJsonObject{ { "Id", "film" }, { "TranscodingUrl", "/videos/film/master.m3u8?Height=2160&PlaySessionId=t" } } } } })
                                      .toJson());
        QCOMPARE(ready.count(), 1);
        QCOMPARE(ready.last().at(0).toString(),
                 QStringLiteral("http://server/videos/film/master.m3u8?Height=2160&PlaySessionId=t&api_key=token"));

        emby.get_playback_url(QStringLiteral("film"), QStringLiteral("film"), 1, 5);
        network->last()->complete(dolbyVision(5, true));
        QCOMPARE(sentBody(network->last())["SubtitleStreamIndex"].toInt(), 5);

        // A transcode the player forces (a track switched in the middle of
        // one, a direct play that failed) is held to the same cap, and drops
        // an image subtitle the same way.
        emby.get_playback_url(QStringLiteral("film"), QStringLiteral("film"), 2, 4, /*forceTranscode=*/true);
        network->last()->complete(dolbyVision(4, false));
        body = sentBody(network->last());
        QVERIFY(!body["EnableDirectPlay"].toBool());
        QCOMPARE(body["MaxStreamingBitrate"].toInt(), 20000000);
        QCOMPARE(body["MaxHeight"].toInt(), 1080);
        QCOMPARE(body["AudioStreamIndex"].toInt(), 2);
        QVERIFY(!body.contains(QLatin1String("SubtitleStreamIndex")));
        const int streams = ready.count();
        network->last()->complete(QJsonDocument(QJsonObject{ { "PlaySessionId", "t" }, { "MediaSources", QJsonArray{
            QJsonObject{ { "Id", "film" }, { "TranscodingUrl", "/videos/film/master.m3u8?PlaySessionId=t" } } } } })
                                      .toJson());
        QCOMPARE(ready.count(), streams + 1);
        QVERIFY(ready.last().at(0).toString().startsWith(QLatin1String("http://server/videos/film/master.m3u8")));

        emby.get_playback_url(QStringLiteral("other"), QStringLiteral("other"), -1, -1);
        body = sentBody(network->last());
        QVERIFY(body["EnableDirectPlay"].toBool());
        QVERIFY(!body.contains(QLatin1String("MaxStreamingBitrate")));
        QVERIFY(!body.contains(QLatin1String("MaxHeight")));
        QCOMPARE(body["DeviceProfile"].toObject()["MaxStreamingBitrate"].toInt(), 2000000000);
    }

    // The certificate a server showed first is the only one taken after it:
    // another machine at its address gets nothing, the token least of all,
    // and the user is told. A sign-in finding another says so once and takes
    // it the second time; signing out forgets it; Any takes whatever is
    // shown. Kept over a restart.
    void aServersCertificateIsKept() {
        if (QSslSocket::activeBackend() != QLatin1String("openssl"))
            QSKIP("A server with a key made here needs OpenSSL");
        QTemporaryDir tmp;
        const QString file = tmp.path() + QStringLiteral("/server_certificates.json");
        forgetKept();
        TlsServer home("home.lan");
        TlsServer stranger("home.lan");
        QVERIFY(home.listen());
        const quint16 port = home.server.serverPort();
        const QString address = home.url();
        const auto newcomer = [&] {
            home.server.close();
            return stranger.listen(port);
        };
        const auto back = [&] {
            stranger.server.close();
            return home.listen(port);
        };

        auto backend = std::make_unique<JellyfinBackend>(tmp.path());
        QSignalSpy code(backend.get(), &JellyfinBackend::quickConnectCodeReady);
        QSignalSpy failed(backend.get(), &JellyfinBackend::quickConnectFailed);
        backend->quick_connect_initiate(address);
        QTRY_COMPARE(code.size(), 1);
        QVERIFY(QFile::exists(file));
        QCOMPARE(QFileInfo(file).permissions() & (QFileDevice::ReadGroup | QFileDevice::ReadOther), QFileDevice::Permissions());
        QCOMPARE(servertrust::entryOf(QUrl(address)).certificate, home.certificate);

        // Another machine in its place, after a restart: a sign-in is told,
        // nothing sent, and once more takes it.
        QVERIFY(newcomer());
        const auto restart = [&] {
            forgetKept();
            backend = std::make_unique<JellyfinBackend>(tmp.path());
            backend->m_serverUrl = address;
            backend->m_accessToken = QStringLiteral("SecretToken123");
            backend->m_userId = QStringLiteral("user");
        };
        const auto get = [&](QString *why) {
            QNetworkReply *reply = backend->serverGet(QUrl(backend->m_serverUrl + QStringLiteral("/Items")));
            QSignalSpy finished(reply, &QNetworkReply::finished);
            const bool over = finished.wait(5000);
            *why = reply->error() == QNetworkReply::NoError ? QString() : serverlog::why(reply);
            reply->deleteLater();
            return over;
        };
        restart();
        QString why;
        QVERIFY(get(&why));
        QCOMPARE(why, QStringLiteral("The server's certificate has changed: sign out and in again if that is right"));
        QVERIFY(stranger.asked.isEmpty());
        QCOMPARE(servertrust::entryOf(QUrl(address)).certificate, home.certificate);

        // The server itself, as before.
        QVERIFY(back());
        restart();
        QVERIFY(get(&why));
        QCOMPARE(why, QString());
        QVERIFY(home.asked.last().contains("SecretToken123"));

        // Any: whatever is shown, and nothing kept of it.
        QVERIFY(newcomer());
        restart();
        servertrust::setAny(QUrl(backend->m_serverUrl), true);
        QVERIFY(get(&why));
        QCOMPARE(why, QString());
        QCOMPARE(servertrust::entryOf(QUrl(address)).certificate, home.certificate);

        // Signing in to it again: told once, taken the second time.
        stranger.asked.clear();
        restart();
        QSignalSpy newCode(backend.get(), &JellyfinBackend::quickConnectCodeReady);
        QSignalSpy newFailed(backend.get(), &JellyfinBackend::quickConnectFailed);
        backend->quick_connect_initiate(address);
        QTRY_COMPARE(newFailed.size(), 1);
        QCOMPARE(newFailed.last().at(0).toString(),
                 QStringLiteral("CONNECTION FAILED: The server's certificate has changed since the last time: "
                                "sign in once more if that is right"));
        QVERIFY(stranger.asked.isEmpty());
        backend->quick_connect_initiate(address);
        QTRY_COMPARE(newCode.size(), 1);
        QCOMPARE(servertrust::entryOf(QUrl(address)).certificate, stranger.certificate);

        // Signed out of the stranger's: its token's revoke goes to it, held
        // to what was kept, and the next first connection is the server's.
        backend->logout();
        QVERIFY(!servertrust::entryOf(QUrl(address)).known());
        QTRY_VERIFY(stranger.asked.last().contains("/Sessions/Logout"));
        QVERIFY(!servertrust::entryOf(QUrl(address)).known());
        QVERIFY(back());
        restart();
        QVERIFY(get(&why));
        QCOMPARE(why, QString());
        QCOMPARE(servertrust::entryOf(QUrl(address)).certificate, home.certificate);
        // A revoke finds another machine: nothing is sent to it.
        stranger.asked.clear();
        QVERIFY(newcomer());
        restart();
        backend->logout();
        QTest::qWait(300);
        QVERIFY(stranger.asked.isEmpty());

        // A host the server sends a request on to is checked as any other.
        QVERIFY(back());
        TlsServer other("localhost");
        QVERIFY(other.listen());
        home.elsewhere = "https://localhost:" + QByteArray::number(other.server.serverPort()) + "/Items";
        restart();
        QNetworkReply *sentOn = backend->serverGet(QUrl(backend->m_serverUrl + QStringLiteral("/elsewhere")));
        QSignalSpy finished(sentOn, &QNetworkReply::finished);
        QVERIFY(finished.wait(5000));
        QVERIFY(sentOn->error() != QNetworkReply::NoError);
        QVERIFY(other.asked.isEmpty());
        delete sentOn;
        forgetKept();
    }

    // What is taken of a server by how its certificate fails, and a server the
    // system vouched for held to that; what mpv is told of each.
    void certificatesJudged() {
        using servertrust::Way;
        forgetKept();
        const QList<QSslError> own{ QSslError(QSslError::SelfSignedCertificate), QSslError(QSslError::HostNameMismatch) };
        QVERIFY(servertrust::mayBeTaken(own, Way::Use));
        QVERIFY(!servertrust::mayBeTaken(own, Way::Plex));
        QVERIFY(!servertrust::mayBeTaken({}, Way::Use));
        QVERIFY(!servertrust::mayBeTaken(own + QList<QSslError>{ QSslError(QSslError::CertificateExpired) }, Way::Use));
        QVERIFY(!servertrust::mayBeTaken({ QSslError(QSslError::CertificateRevoked) }, Way::SignIn));
        QVERIFY(servertrust::mayBeTaken({ QSslError(QSslError::UnableToGetLocalIssuerCertificate) }, Way::Plex));

        const TlsServer one("nas.lan"), two("nas.lan");
        const QUrl nas(QStringLiteral("https://NAS.lan:8920/x"));
        QVERIFY(servertrust::judge(nas, servertrust::entryOf(nas), one.certificate, Way::Use).isEmpty());
        QCOMPARE(servertrust::entryOf(QUrl(QStringLiteral("https://nas.lan:8920"))).certificate, one.certificate);
        QVERIFY(!servertrust::entryOf(QUrl(QStringLiteral("https://nas.lan"))).known());   // another port's
        QVERIFY(!servertrust::judge(nas, servertrust::entryOf(nas), two.certificate, Way::Use).isEmpty());
        QVERIFY(!servertrust::judge(nas, servertrust::entryOf(nas), two.certificate, Way::Leave).isEmpty());
        QVERIFY(!servertrust::judge(nas, servertrust::entryOf(nas), QSslCertificate(), Way::Use).isEmpty());
        servertrust::keep(servertrust::keyOf(nas), { true, QSslCertificate() });
        QVERIFY(!servertrust::judge(nas, servertrust::entryOf(nas), one.certificate, Way::Use).isEmpty());

        // A plex.direct server by its own part of the address.
        const QUrl plex(QStringLiteral("https://192-168-1-5.0123abcd.plex.direct:32400/"));
        const QUrl moved(QStringLiteral("https://192-168-1-9.0123abcd.plex.direct:32400/"));
        QVERIFY(servertrust::judge(plex, servertrust::entryOf(plex), one.certificate, Way::Plex).isEmpty());
        QVERIFY(!servertrust::entryOf(plex).known());
        servertrust::keep(servertrust::keyOf(plex), { true, QSslCertificate() });
        QVERIFY(!servertrust::judge(moved, servertrust::entryOf(moved), one.certificate, Way::Plex).isEmpty());

#if defined(Q_OS_LINUX)
        QTemporaryDir tmp;
        const QString pem = tmp.path() + QStringLiteral("/a.pem");
        const QStringList checks{ QStringLiteral("--tls-verify=yes"), QStringLiteral("--tls-ca-file=") + pem };
        const QUrl stranger(QStringLiteral("https://stranger.lan/x")), named(QStringLiteral("https://nas.lan/x")),
            other(QStringLiteral("https://192.168.1.5/x"));
        QCOMPARE(servertrust::mpvArgs(stranger, pem), QStringList());
        servertrust::keep(servertrust::keyOf(named), { false, one.certificate });
        QCOMPARE(servertrust::mpvArgs(named, pem), checks);
        QCOMPARE(QSslCertificate::fromPath(pem), QList<QSslCertificate>{ one.certificate });
        QCOMPARE(servertrust::mpvArgs(QUrl(QStringLiteral("http://nas.lan/x")), pem), QStringList());
        servertrust::setAny(named, true);
        QCOMPARE(servertrust::mpvArgs(named, pem), QStringList());
        // Made out to another name than its address: mpv couldn't check it.
        servertrust::keep(servertrust::keyOf(other), { false, one.certificate });
        QCOMPARE(servertrust::mpvArgs(other, pem), QStringList());
        if (!QSslConfiguration::systemCaCertificates().isEmpty()) {
            QCOMPARE(servertrust::mpvArgs(plex, pem), checks);
            QVERIFY(QSslCertificate::fromPath(pem).size() >= QSslConfiguration::systemCaCertificates().size() / 2);
        }
#endif
        forgetKept();
    }

    // Quick Connect's cancel frees its reply.
    void jellyfinQuickConnectCancelFreesItsReply() {
        QTemporaryDir tmp;
        JellyfinBackend backend(tmp.path());
        delete backend.m_nam;
        auto *network = new Network(&backend);
        backend.m_nam = network;
        backend.m_quickConnectServerUrl = QStringLiteral("https://jellyfin.lan:8920");
        backend.m_quickConnectSecret = QStringLiteral("secret");
        backend.quick_connect_cancel();
        QPointer<Reply> cancel = network->last();
        QVERIFY(cancel->url().path().endsWith(QLatin1String("/QuickConnect/Connect")));
        cancel->complete(QByteArray());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(cancel.isNull());
        network->replies.removeLast();
    }

    // Quick Connect says what the server answered, as it starts and at the
    // exchange after the approval: a 401 to the start is Quick Connect
    // turned off on the server, any other refusal the server's error with
    // its status, and only no answer at all, with no status either, a
    // connection that failed, in the network's own words. Qt marks every
    // answer of 400 and above as an error too: asked first, the error hid
    // the status behind Qt's words for it.
    void jellyfinQuickConnectSaysWhatTheServerAnswered() {
        QTemporaryDir tmp;
        JellyfinBackend backend(tmp.path());
        delete backend.m_nam;
        auto *network = new Network(&backend);
        backend.m_nam = network;
        QSignalSpy failed(&backend, &JellyfinBackend::quickConnectFailed);
        QSignalSpy errors(&backend, &JellyfinBackend::errorOccurred);
        QSignalSpy code(&backend, &JellyfinBackend::quickConnectCodeReady);
        QSignalSpy approved(&backend, &JellyfinBackend::quickConnectApproved);
        QSignalSpy changed(&backend, &JellyfinBackend::authStateChanged);
        const QString server = QStringLiteral("http://server");

        // The start.
        backend.quick_connect_initiate(server);
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/QuickConnect/Initiate")));
        network->last()->fail(401);
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed.at(0).at(0).toString(), QStringLiteral("QUICK CONNECT NOT ENABLED ON SERVER"));
        backend.quick_connect_initiate(server);
        network->last()->fail(503);
        QCOMPARE(failed.count(), 2);
        QCOMPARE(failed.at(1).at(0).toString(), QStringLiteral("SERVER ERROR (HTTP 503)"));
        backend.quick_connect_initiate(server);
        network->last()->drop();
        QCOMPARE(failed.count(), 3);
        QCOMPARE(failed.at(2).at(0).toString(), QStringLiteral("CONNECTION FAILED: Connection refused"));
        QCOMPARE(code.count(), 0);
        backend.quick_connect_initiate(server);
        network->last()->complete(QJsonDocument(QJsonObject{ { "Code", "123456" }, { "Secret", "secret" } }).toJson());
        QCOMPARE(code.count(), 1);
        QCOMPARE(code.at(0).at(0).toString(), QStringLiteral("123456"));
        QCOMPARE(failed.count(), 3);

        // The wait for the approval, which reads the status first already: a
        // poll that didn't get through says nothing, the next one asks again.
        backend.quick_connect_poll(QStringLiteral("secret"));
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/QuickConnect/Connect")));
        network->last()->drop();
        QCOMPARE(failed.count(), 3);
        backend.quick_connect_poll(QStringLiteral("secret"));
        network->last()->fail(404);
        QCOMPARE(failed.count(), 4);
        QCOMPARE(failed.at(3).at(0).toString(), QStringLiteral("CODE EXPIRED — RETRY"));
        backend.quick_connect_poll(QStringLiteral("secret"));
        network->last()->fail(500);
        QCOMPARE(failed.count(), 5);
        QCOMPARE(failed.at(4).at(0).toString(), QStringLiteral("SERVER ERROR (HTTP 500)"));
        QCOMPARE(approved.count(), 0);
        backend.quick_connect_poll(QStringLiteral("secret"));
        network->last()->complete(QJsonDocument(QJsonObject{ { "Authenticated", true } }).toJson());
        QCOMPARE(approved.count(), 1);
        QCOMPARE(errors.count(), 0);

        // The exchange after the approval.
        backend.quick_connect_authenticate(QStringLiteral("secret"));
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/Users/AuthenticateWithQuickConnect")));
        network->last()->fail(401);
        QCOMPARE(errors.count(), 1);
        QCOMPARE(errors.at(0).at(0).toString(), QStringLiteral("AUTH FAILED (HTTP 401)"));
        backend.quick_connect_authenticate(QStringLiteral("secret"));
        network->last()->fail(500);
        QCOMPARE(errors.count(), 2);
        QCOMPARE(errors.at(1).at(0).toString(), QStringLiteral("AUTH FAILED (HTTP 500)"));
        backend.quick_connect_authenticate(QStringLiteral("secret"));
        network->last()->drop();
        QCOMPARE(errors.count(), 3);
        QCOMPARE(errors.at(2).at(0).toString(), QStringLiteral("AUTH FAILED: Connection refused"));
        QVERIFY(!backend.has_auth());
        QCOMPARE(changed.count(), 0);
        backend.quick_connect_authenticate(QStringLiteral("secret"));
        network->last()->complete(QJsonDocument(QJsonObject{
            { "AccessToken", "token" },
            { "User", QJsonObject{ { "Id", "user" }, { "Name", "User" } } } }).toJson());
        QVERIFY(backend.has_auth());
        QCOMPARE(changed.count(), 1);
        QCOMPARE(errors.count(), 3);
        QCOMPARE(failed.count(), 5);
    }

    // Plex's Continue Watching is a list like the others: a library left
    // before it came, answering after Continue Watching was opened, is
    // dropped rather than shown in its place.
    void plexContinueWatchingSupersedesAList() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QSignalSpy items(&backend, &PlexBackend::itemsLoaded);
        QSignalSpy continuing(&backend, &PlexBackend::continueWatchingLoaded);
        backend.load_library_all(QStringLiteral("1"));
        Reply *library = network->last();
        backend.load_continue_watching();
        Reply *continueWatching = network->last();
        QVERIFY(library != continueWatching);
        continueWatching->complete(plexContainer(
            { { "Hub", QJsonArray{ QJsonObject{ { "Metadata", plexFilms({ "7" }) } } } } }));
        QTRY_COMPARE(continuing.count(), 1);
        library->complete(plexContainer({ { "Metadata", plexFilms({ "1", "2" }) } }));
        QTest::qWait(50);
        QCOMPARE(items.count(), 0);
    }

    // Plex's Autoplay Next Episode at a season's last episode: the next
    // season's first, from the show's episodes in order, Specials passed
    // over; at the show's last, none. A special that ends goes nowhere.
    void plexNextEpisodeCrossesIntoTheNextSeason() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QSignalSpy next(&backend, &PlexBackend::nextEpisodeReady);
        const auto episode = [](const char *key, int season, int index) {
            const QJsonObject part{ { "key", QStringLiteral("/library/parts/%1").arg(key) },
                                    { "file", QStringLiteral("/tv/%1.mkv").arg(key) } };
            return QJsonObject{ { "ratingKey", key }, { "title", key }, { "type", "episode" },
                                { "parentRatingKey", QStringLiteral("season%1").arg(season) },
                                { "grandparentRatingKey", "show" },
                                { "parentIndex", season }, { "index", index },
                                { "Media", QJsonArray{ QJsonObject{ { "Part", QJsonArray{ part } } } } } };
        };
        const QJsonArray show{ episode("s1", 0, 1), episode("a1", 1, 1), episode("a2", 1, 2),
                               episode("b2", 2, 2), episode("b1", 2, 1) };
        // Every request answered as the server would: what was asked for.
        const auto answer = [&]() {
            QStringList asked;
            for (int guard = 0; guard < 8; ++guard) {
                Reply *reply = network->last();
                if (reply->isFinished())
                    break;
                const QString path = reply->url().path();
                asked << path.section(QLatin1Char('/'), -2);
                if (path.endsWith(QLatin1String("/children"))) {
                    const QString season = path.section(QLatin1Char('/'), -2, -2);
                    QJsonArray its;
                    for (const QJsonValue &e : show) {
                        if (e.toObject().value("parentRatingKey").toString() == season)
                            its.append(e);
                    }
                    reply->complete(plexContainer({ { "Metadata", its } }));
                }
                else if (path.endsWith(QLatin1String("/allLeaves")))
                    reply->complete(plexContainer({ { "Metadata", show } }));
                else {
                    const QString key = path.section(QLatin1Char('/'), -1);
                    for (const QJsonValue &e : show) {
                        if (e.toObject().value("ratingKey").toString() == key)
                            reply->complete(plexContainer({ { "Metadata", QJsonArray{ e } } }));
                    }
                }
            }
            return asked;
        };

        backend.load_next_episode(QStringLiteral("a1"));
        answer();
        QCOMPARE(next.count(), 1);
        QCOMPARE(next.last().at(0).toMap().value(QStringLiteral("ratingKey")).toString(), QStringLiteral("a2"));
        backend.load_next_episode(QStringLiteral("a2"));
        QVERIFY(answer().contains(QStringLiteral("show/allLeaves")));
        settle();
        answer();
        QCOMPARE(next.count(), 2);
        QCOMPARE(next.last().at(0).toMap().value(QStringLiteral("ratingKey")).toString(), QStringLiteral("b1"));
        backend.load_next_episode(QStringLiteral("b2"));
        answer();
        settle();
        QCOMPARE(next.count(), 3);
        QVERIFY(next.last().at(0).toMap().isEmpty());
        backend.load_next_episode(QStringLiteral("s1"));
        QVERIFY(!answer().contains(QStringLiteral("show/allLeaves")));
        QCOMPARE(next.count(), 4);
        QVERIFY(next.last().at(0).toMap().isEmpty());
    }

    // The item a queue's player looked for as it was left (cancel_stream())
    // answers no one, though it comes before the queue played again asks
    // for its own first; that one is told.
    void plexNextItemOfAPlayerLeftIsDropped() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QSignalSpy next(&backend, &PlexBackend::nextEpisodeReady);
        backend.load_queue_item(QStringLiteral("4"));
        Reply *fourth = network->last();
        backend.cancel_stream();
        fourth->complete(plexContainer({ { "Metadata", plexFilms({ "4" }) } }));
        QCOMPARE(next.count(), 0);
        backend.load_queue_item(QStringLiteral("1"));
        network->last()->complete(plexContainer({ { "Metadata", plexFilms({ "1" }) } }));
        QCOMPARE(next.count(), 1);
        QCOMPARE(next.first().at(0).toMap().value(QStringLiteral("ratingKey")).toString(), QStringLiteral("1"));
    }

    // The next video of a queue, a shuffle or autoplay whose request fails:
    // one the server turns down is one to pass over (no detail), and what
    // says nothing of the item, the network gone or the server refusing the
    // device, is an error, so a queue doesn't run through all it has left.
    // One no longer waited for tells no one.
    void plexNextItemFailingIsNotAnUnplayableOne() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QSignalSpy next(&backend, &PlexBackend::nextEpisodeReady);
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        const QByteArray playing = plexContainer({ { "Metadata", QJsonArray{ QJsonObject{
            { "ratingKey", "1" }, { "type", "episode" }, { "index", 1 }, { "parentIndex", 1 },
            { "parentRatingKey", "season" }, { "grandparentRatingKey", "show" } } } } });
        const QByteArray season = plexContainer({ { "Metadata", QJsonArray{ QJsonObject{
            { "ratingKey", "2" }, { "type", "episode" }, { "index", 2 } } } } });
        const QByteArray last = plexContainer({ { "Metadata", QJsonArray() } });
        // Each request on the way to the next video, up to the one that fails.
        const QList<std::function<void()>> askers = {
            [&] { backend.load_queue_item(QStringLiteral("7")); },
            [&] {
                backend.m_shuffleScope = QStringLiteral("show");
                backend.m_shuffleBag = QStringList{ QStringLiteral("7") };
                backend.load_random_episode(QStringLiteral("show"));
            },
            [&] { backend.load_next_episode(QStringLiteral("1")); },
            [&] { backend.load_next_episode(QStringLiteral("1")); network->last()->complete(playing); },
            [&] {
                backend.load_next_episode(QStringLiteral("1"));
                network->last()->complete(playing);
                network->last()->complete(season);
            },
            [&] {
                backend.load_next_episode(QStringLiteral("1"));
                network->last()->complete(playing);
                network->last()->complete(last);
            },
        };
        for (const auto &ask : askers) {
            for (const int status : { 0, 401, 408, 429, 500, 503 }) {
                next.clear();
                errors.clear();
                ask();
                if (status)
                    network->last()->fail(status);
                else
                    network->last()->drop();
                QCOMPARE(next.count(), 0);
                QCOMPARE(errors.count(), 1);
                QVERIFY(errors.first().first().toString().startsWith(QLatin1String("LOAD NEXT VIDEO FAILED: ")));
            }
            for (const int status : { 400, 403, 404 }) {
                next.clear();
                errors.clear();
                ask();
                network->last()->fail(status);
                QCOMPARE(next.count(), 1);
                QVERIFY(next.first().first().toMap().isEmpty());
                QCOMPARE(errors.count(), 0);
            }
            next.clear();
            ask();
            Reply *left = network->last();
            backend.cancel_stream();
            left->drop();
            QCOMPARE(next.count() + errors.count(), 0);
        }
    }

    // A live channel left while it tuned (back, then another channel): its
    // answer, coming late, starts no transcode and reaches no player, and
    // the tuner it took is let go of; the channel asked for after it plays.
    // One left as its transcode starts has the transcode stopped again.
    void plexChannelTunedForAPlayerLeftIsDropped() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        backend.m_liveDvrId = QStringLiteral("dvr");
        QSignalSpy ready(&backend, &PlexBackend::streamUrlReady);
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        const auto tuned = [](const QString &key) {
            const QJsonObject grab{ { "Metadata", QJsonObject{ { "key", key }, { "ratingKey", "airing" },
                                                               { "duration", 1800000 } } } };
            return plexContainer({ { "MediaSubscription",
                                     QJsonArray{ QJsonObject{ { "MediaGrabOperation", QJsonArray{ grab } } } } } });
        };
        const auto asked = [](const Reply *reply, const char *name) {
            return QUrlQuery(reply->url()).queryItemValue(QString::fromLatin1(name), QUrl::FullyDecoded);
        };
        backend.tune_channel(QStringLiteral("A"), QStringLiteral("sessionA"));
        Reply *a = network->last();
        QVERIFY(a->url().path().endsWith(QLatin1String("/channels/A/tune")));
        // Back while it tunes, as LivePlayer's teardown has it.
        backend.cancel_stream();
        backend.stop_live_session(QStringLiteral("sessionA"));
        backend.tune_channel(QStringLiteral("B"), QStringLiteral("sessionB"));
        Reply *b = network->last();
        QVERIFY(b->url().path().endsWith(QLatin1String("/channels/B/tune")));
        const qsizetype before = network->replies.size();
        a->complete(tuned(QStringLiteral("/livetv/sessions/a")));
        // Only its timeline, stopped: no transcode started for it.
        QCOMPARE(network->replies.size(), before + 1);
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/:/timeline")));
        QCOMPARE(asked(network->last(), "state"), QStringLiteral("stopped"));
        QCOMPARE(asked(network->last(), "key"), QStringLiteral("/livetv/sessions/a"));
        QCOMPARE(asked(network->last(), "X-Plex-Session-Identifier"), QStringLiteral("sessionA"));
        QVERIFY(backend.m_liveTimelineKey.isEmpty());
        QCOMPARE(ready.count(), 0);
        // The channel asked for after it: tuned, transcoded and played.
        b->complete(tuned(QStringLiteral("/livetv/sessions/b")));
        Reply *start = network->last();
        QVERIFY(start->url().path().endsWith(QLatin1String("/transcode/universal/start.m3u8")));
        QCOMPARE(asked(start, "session"), QStringLiteral("sessionB"));
        QCOMPARE(asked(start, "path"), QStringLiteral("/livetv/sessions/b"));
        start->complete("#EXTM3U\nsession/b/base/index.m3u8\n");
        QCOMPARE(ready.count(), 1);
        QVERIFY(ready.first().at(0).toString().endsWith(QLatin1String("session/b/base/index.m3u8")));
        QCOMPARE(backend.m_liveSessionId, QStringLiteral("sessionB"));

        // Left as its transcode starts: the stop went before the transcode
        // had begun, so it is stopped again as the server answers.
        backend.cancel_stream();
        backend.stop_live_session(QStringLiteral("sessionB"));
        backend.tune_channel(QStringLiteral("C"), QStringLiteral("sessionC"));
        network->last()->complete(tuned(QStringLiteral("/livetv/sessions/c")));
        Reply *late = network->last();
        QCOMPARE(asked(late, "session"), QStringLiteral("sessionC"));
        backend.cancel_stream();
        backend.stop_live_session(QStringLiteral("sessionC"));
        const qsizetype stopped = network->replies.size();
        late->complete("#EXTM3U\nsession/c/base/index.m3u8\n");
        QCOMPARE(network->replies.size(), stopped + 1);
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/transcode/universal/stop")));
        QCOMPARE(asked(network->last(), "session"), QStringLiteral("sessionC"));
        QCOMPARE(ready.count(), 1);
        // A tune that fails for a player that has gone throws no other back.
        backend.tune_channel(QStringLiteral("D"), QStringLiteral("sessionD"));
        Reply *failing = network->last();
        backend.cancel_stream();
        failing->fail(500);
        QCOMPARE(errors.count(), 0);
    }

    // A server that no longer answers at the address kept for it since the
    // sign-in (the router gave it another over a power cut): its connections
    // are asked of plex.tv again and probed, the one that answers is kept,
    // and the libraries come from there. With none answering the failure is
    // said and the address stays; a refusal (an HTTP status) probes nothing.
    void plexServerThatMovedIsFoundAgain() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QJsonObject auth = backend.loadAuth();
        auth["active_server_machine_id"] = QStringLiteral("machine");
        auth["servers"] = QJsonArray{
            QJsonObject{ { "machineId", "other" }, { "name", "AWAY" }, { "uri", "http://other" } },
            QJsonObject{ { "machineId", "machine" }, { "name", "HOME" }, { "uri", "http://server" } } };
        backend.saveAuth(auth);
        QSignalSpy libraries(&backend, &PlexBackend::librariesLoaded);
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        const auto resources = [](const QJsonArray &connections) {
            return QJsonDocument(QJsonArray{
                QJsonObject{ { "clientIdentifier", "other" }, { "provides", "server" },
                             { "connections", QJsonArray{ QJsonObject{ { "uri", "http://elsewhere" }, { "local", true } } } } },
                QJsonObject{ { "clientIdentifier", "machine" }, { "provides", "server" },
                             { "connections", connections } } }).toJson();
        };
        const auto uris = [&backend]() {
            QStringList list;
            for (const auto &v : backend.loadAuth()["servers"].toArray())
                list << v.toObject()["uri"].toString();
            return list;
        };

        backend.load_libraries_impl(++backend.m_librariesRequest);
        network->last()->drop();    // Continue Watching
        Reply *sections = network->last();
        QVERIFY(sections->url().path().endsWith(QLatin1String("/library/sections")));
        sections->drop();
        Reply *asked = network->last();
        QCOMPARE(asked->url().host(), QStringLiteral("plex.tv"));
        QVERIFY(asked->url().path().endsWith(QLatin1String("/api/v2/resources")));
        QCOMPARE(errors.count(), 0);
        // Its local connections first, then the relay: the first doesn't
        // answer, the second does.
        asked->complete(resources({ QJsonObject{ { "uri", "http://relay" }, { "relay", true } },
                                    QJsonObject{ { "uri", "http://old" }, { "local", true } },
                                    QJsonObject{ { "uri", "http://moved" }, { "local", true } } }));
        QCOMPARE(network->last()->url().host(), QStringLiteral("old"));
        network->last()->drop();
        QCOMPARE(network->last()->url().host(), QStringLiteral("moved"));
        network->last()->complete(QByteArray());
        QCOMPARE(backend.loadAuth()["active_server_uri"].toString(), QStringLiteral("http://moved"));
        QCOMPARE(uris(), QStringList({ QStringLiteral("http://other"), QStringLiteral("http://moved") }));
        // The libraries, asked for again there.
        QCOMPARE(network->last()->url().host(), QStringLiteral("moved"));
        network->last()->complete(plexContainer({}));    // Continue Watching
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/library/sections")));
        QCOMPARE(network->last()->url().host(), QStringLiteral("moved"));
        network->last()->complete(plexContainer({ { "Directory", QJsonArray{ QJsonObject{
            { "key", "1" }, { "title", "Films" }, { "type", "movie" } } } } }));
        network->last()->complete(plexContainer({}));    // /livetv/dvrs
        QCOMPARE(libraries.count(), 1);
        QCOMPARE(errors.count(), 0);

        // Nothing answers where plex.tv says it is: said once, the address kept.
        backend.load_libraries_impl(++backend.m_librariesRequest);
        network->last()->drop();
        network->last()->drop();
        network->last()->complete(resources({ QJsonObject{ { "uri", "http://gone" }, { "local", true } } }));
        QCOMPARE(network->last()->url().host(), QStringLiteral("gone"));
        network->last()->drop();
        QCOMPARE(errors.count(), 1);
        QVERIFY(errors.first().at(0).toString().startsWith(QLatin1String("LOAD LIBRARIES FAILED")));
        QCOMPARE(backend.loadAuth()["active_server_uri"].toString(), QStringLiteral("http://moved"));

        // The server's own refusal: nothing probed.
        backend.load_libraries_impl(++backend.m_librariesRequest);
        network->last()->drop();
        Reply *refused = network->last();
        refused->fail(500);
        QCOMPARE(network->last(), refused);
        QCOMPARE(errors.count(), 2);

        // Probed once for each failure: the address it found failing too is
        // said, not probed for again without end.
        backend.load_libraries_impl(++backend.m_librariesRequest);
        network->last()->drop();
        network->last()->drop();
        network->last()->complete(resources({ QJsonObject{ { "uri", "http://moved" }, { "local", true } } }));
        network->last()->complete(QByteArray());    // the probe
        network->last()->drop();                    // Continue Watching
        Reply *again = network->last();
        again->drop();                              // the libraries
        QCOMPARE(network->last(), again);
        QCOMPARE(errors.count(), 3);
    }

    // A slow server's libraries, left for another server's (or the profile
    // for another's): whichever answer the first was waiting for, its list,
    // or its failure, never comes in the second's place, nothing more is
    // asked of it, and it isn't tried again in any of the ways a load is.
    void plexLibrariesOfAServerLeftAreDropped() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QVERIFY(plexHome(backend, QStringLiteral("1")));
        QVERIFY(keyed(backend, QDateTime::currentSecsSinceEpoch() + 5 * 86400));
        backend.m_deviceVerified = true;    // asked of plex.tv once a session
        QSignalSpy shown(&backend, &PlexBackend::librariesLoaded);
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        const auto sections = [](const char *title) {
            return plexContainer({ { "Directory", QJsonArray{ QJsonObject{
                { "key", "1" }, { "title", title }, { "type", "movie" } } } } });
        };
        // The libraries asked of server a, as far as answer `step`.
        const auto askA = [&](int step) {
            backend.setActiveServer(QStringLiteral("http://a"), QStringLiteral("a"));
            backend.load_libraries();
            if (step > 0) network->last()->complete(plexContainer({}));    // Continue Watching
            if (step > 1) network->last()->complete(sections("OF A"));     // /livetv/dvrs left
            return network->last();
        };
        for (int step = 0; step < 3; ++step) {
            for (const int status : { 200, 401, 498, 500, 0 }) {
                Reply *a = askA(step);
                QCOMPARE(a->url().host(), QStringLiteral("a"));
                shown.clear();
                backend.setActiveServer(QStringLiteral("http://b"), QStringLiteral("b"));
                backend.load_libraries();
                network->last()->complete(plexContainer({}));
                network->last()->complete(sections("OF B"));
                network->last()->complete(plexContainer({}));
                QCOMPARE(titles(shown, 0), QStringList{ QStringLiteral("OF B") });
                const qsizetype asked = network->replies.size();
                if (status == 200) a->complete(step == 1 ? sections("OF A") : plexContainer({}));
                else if (status == 0) a->drop();
                else a->fail(status);
                QCOMPARE(shown.count(), 1);
                QCOMPARE(errors.count(), 0);
                QCOMPARE(network->replies.size(), asked);
            }
        }

        // Left for the profiles, and another chosen there.
        for (int step = 0; step < 3; ++step) {
            Reply *a = askA(step);
            shown.clear();
            backend.select_user(QStringLiteral("3"));
            a->fail(401);
            QCOMPARE(shown.count() + errors.count(), 0);
            backend.cancel_user_switch();
        }
    }

    // The profile changed in Settings, and Plex opened before plex.tv has
    // answered: the libraries asked for meanwhile are the profile's before,
    // so they are asked for again once it is the one in use.
    void plexOpenedDuringASettingsSwitchShowsTheNewProfile() {
        QTemporaryDir tmp;
        AppCore core(tmp.path(), tmp.path());
        PlexBackend backend(tmp.path(), tmp.path(), &core);
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QVERIFY(plexHome(backend, QStringLiteral("1")));
        QVERIFY(keyed(backend, QDateTime::currentSecsSinceEpoch() + 5 * 86400));
        backend.m_deviceVerified = true;
        const auto switchTo = [&](const char *user, bool opened) {
            backend.savePlexSetting(QStringLiteral("current_user_id"), QString::fromLatin1(user));
            backend.applyCurrentUserSetting();
            Reply *home = network->last();
            if (opened) backend.load_libraries();
            home->complete(plexHomeUsers());
            network->last()->complete(plexSwitched(QStringLiteral("ann")));
            network->last()->complete(plexServersOf(QStringLiteral("ann")));
        };
        switchTo("2", true);
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/hubs/continueWatching")));
        QCOMPARE(network->last()->request().rawHeader("X-Plex-Token"), QByteArray("ann-a"));
        // From Settings alone, no libraries are asked for.
        switchTo("3", false);
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/resources")));
    }

    // Emby Connect lists a server with its LAN address and the one it has
    // from outside. The LAN one is tried first; when it gives no exchange (a
    // server in another house, or in a container that names an address of
    // its own) the other is, and the sign-in is with that one. The failure
    // is said only when both fail, and at once for a server with one address.
    void embyConnectTriesTheRemoteAddress() {
        QTemporaryDir tmp;
        EmbyBackend backend(tmp.path());
        delete backend.m_nam;
        auto *network = new Network(&backend);
        backend.m_nam = network;
        backend.m_connectUserId = QStringLiteral("exampleplayer");
        backend.m_connectAccessToken = QStringLiteral("Tok123exampleABC");
        QSignalSpy failed(&backend, &EmbyBackend::connectFailed);
        QSignalSpy changed(&backend, &EmbyBackend::authStateChanged);
        QSignalSpy picker(&backend, &EmbyBackend::connectServersReady);
        const auto server = [](const char *name, const char *local, const char *remote, const char *key) {
            return QJsonObject{ { "Name", name }, { "LocalAddress", local }, { "Url", remote },
                                { "AccessKey", key }, { "SystemId", name } };
        };

        // One server: exchanged at once, at its LAN address.
        backend.fetchConnectServers();
        network->last()->complete(QJsonDocument(QJsonArray{
            server("Away", "http://172.17.0.2:8096/", "https://away.example:8920", "KeyAway123") }).toJson());
        Reply *local = network->last();
        QCOMPARE(local->url().host(), QStringLiteral("172.17.0.2"));
        QVERIFY(local->url().path().endsWith(QLatin1String("/Connect/Exchange")));
        local->drop();
        Reply *remote = network->last();
        QVERIFY(remote != local);
        QCOMPARE(remote->url().host(), QStringLiteral("away.example"));
        QVERIFY(remote->url().path().endsWith(QLatin1String("/Connect/Exchange")));
        QCOMPARE(remote->request().rawHeader("X-Emby-Token"), QByteArray("KeyAway123"));
        QCOMPARE(failed.count(), 0);
        remote->complete(QJsonDocument(QJsonObject{ { "LocalUserId", "user" },
                                                    { "AccessToken", "Tok456exampleDEF" } }).toJson());
        QCOMPARE(backend.m_serverUrl, QStringLiteral("https://away.example:8920"));
        QCOMPARE(backend.m_accessToken, QStringLiteral("Tok456exampleDEF"));
        QCOMPARE(changed.count(), 1);
        QCOMPARE(failed.count(), 0);

        // Two servers, picked from as the picker does (by address and key):
        // both addresses failing is said once, after the second.
        backend.fetchConnectServers();
        network->last()->complete(QJsonDocument(QJsonArray{
            server("Home", "http://192.168.1.50:8096", "https://home.example", "KeyHome123"),
            server("Cabin", "", "https://cabin.example", "KeyCabin123") }).toJson());
        QCOMPARE(picker.count(), 1);
        const QVariantList listed = picker.first().at(0).toList();
        QCOMPARE(listed.size(), 2);
        const QVariantMap home = listed.at(0).toMap(), cabin = listed.at(1).toMap();
        backend.connect_select_server(home.value(QStringLiteral("address")).toString(),
                                      home.value(QStringLiteral("accessKey")).toString());
        QCOMPARE(network->last()->url().host(), QStringLiteral("192.168.1.50"));
        network->last()->fail(404);    // something else answers there
        QCOMPARE(failed.count(), 0);
        QCOMPARE(network->last()->url().host(), QStringLiteral("home.example"));
        network->last()->fail(502);
        QCOMPARE(failed.count(), 1);
        QCOMPARE(failed.first().at(0).toString(), QStringLiteral("SERVER EXCHANGE FAILED (HTTP 502)"));
        // One address only: its failure at once, nothing else tried.
        backend.connect_select_server(cabin.value(QStringLiteral("address")).toString(),
                                      cabin.value(QStringLiteral("accessKey")).toString());
        Reply *only = network->last();
        QCOMPARE(only->url().host(), QStringLiteral("cabin.example"));
        only->drop();
        QCOMPARE(network->last(), only);
        QCOMPARE(failed.count(), 2);
        // No answer has no status to say: the network's own word.
        QCOMPARE(failed.last().at(0).toString(), QStringLiteral("SERVER EXCHANGE FAILED: Connection refused"));
        // None of the failed exchanges took the place of the server signed in to.
        QCOMPARE(backend.m_serverUrl, QStringLiteral("https://away.example:8920"));
    }

    // A sign-in whose account didn't come once the code was claimed (plex.tv
    // a moment away) leaves a token and no one to choose: the users are asked
    // for again as their page opens, not shown as none for ever. Their
    // servers not coming is said, rather than answered with users nothing
    // was kept of; once both have come they are kept, and asked for no more.
    void plexSignInWithoutItsAccountAsksForItAgain() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        backend.saveAuth(QJsonObject{ { "auth_token", "token" } });
        QCOMPARE(backend.get_auth_state(), QStringLiteral("needs_user"));
        QSignalSpy users(&backend, &PlexBackend::usersLoaded);
        QSignalSpy errors(&backend, &PlexBackend::errorOccurred);
        const QByteArray home = QJsonDocument(QJsonObject{ { "users", QJsonArray{
            QJsonObject{ { "id", 1 }, { "uuid", "owner" }, { "title", "Owner" } } } } }).toJson();

        backend.load_users_from_cache();
        QCOMPARE(network->replies.size(), 1);
        QCOMPARE(network->last()->url().host(), QStringLiteral("plex.tv"));
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/api/v2/home/users")));
        QCOMPARE(users.count(), 0);
        network->last()->drop();
        QCOMPARE(errors.count(), 1);
        QCOMPARE(errors.last().at(0).toString(), QStringLiteral("FAILED TO LOAD ACCOUNT: Connection refused"));
        QCOMPARE(users.count(), 0);

        // The users come, their servers don't.
        backend.load_users_from_cache();
        network->last()->complete(home);
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/api/v2/resources")));
        network->last()->fail(500);
        QCOMPARE(errors.count(), 2);
        QCOMPARE(errors.last().at(0).toString(), QStringLiteral("FAILED TO LOAD SERVERS: HTTP 500"));
        QCOMPARE(users.count(), 0);
        QVERIFY(backend.loadAuth()["users"].toArray().isEmpty());

        // Both come: kept, the server at the address that answers.
        backend.load_users_from_cache();
        network->last()->complete(home);
        network->last()->complete(QJsonDocument(QJsonArray{ QJsonObject{
            { "clientIdentifier", "machine" }, { "name", "Home" }, { "provides", "server" },
            { "accessToken", "server-token" },
            { "connections", QJsonArray{ QJsonObject{ { "uri", "http://server" }, { "local", true } } } } } }).toJson());
        QCOMPARE(network->last()->url().host(), QStringLiteral("server"));
        network->last()->complete(QByteArray());
        QCOMPARE(users.count(), 1);
        QCOMPARE(users.last().at(0).toList().size(), 1);
        QCOMPARE(backend.loadAuth()["users"].toArray().size(), 1);
        QCOMPARE(backend.loadAuth()["servers"].toArray().size(), 1);
        QCOMPARE(errors.count(), 2);
        const qsizetype asked = network->replies.size();
        backend.load_users_from_cache();
        QCOMPARE(network->replies.size(), asked);
        QCOMPARE(users.count(), 2);
        QCOMPARE(users.last().at(0).toList().size(), 1);
    }

    // An NFC card's item looked for, and the card given up (back) or another
    // tapped before it came: the first's answer, coming late, plays in no
    // player and fails none, at whichever step it had got to, and nothing
    // more is asked for it; the card asked for last is the one told. A
    // set's rows the same.
    void plexCardLeftAnswersNoOne() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QSignalSpy item(&backend, &PlexBackend::cardItemReady);
        QSignalSpy rows(&backend, &PlexBackend::cardQueueReady);
        QSignalSpy errors(&backend, &PlexBackend::cardError);
        const auto found = [](const QString &key) { return plexContainer({ { "Metadata", plexFilms({ key }) } }); };

        // Given up as its guid is looked for: its item is not asked for.
        backend.resolve_card(QStringLiteral("plex://movie/a"), QString());
        Reply *a = network->last();
        backend.cancel_stream();
        backend.resolve_card(QStringLiteral("plex://movie/b"), QString());
        Reply *b = network->last();
        QVERIFY(a != b);
        const qsizetype asked = network->replies.size();
        a->complete(found(QStringLiteral("1")));
        QCOMPARE(network->replies.size(), asked);
        b->complete(found(QStringLiteral("2")));
        // Another card tapped as the item itself is fetched.
        Reply *second = network->last();
        QVERIFY(second->url().path().endsWith(QLatin1String("/library/metadata/2")));
        backend.resolve_card(QStringLiteral("plex://movie/c"), QString());
        Reply *c = network->last();
        second->complete(found(QStringLiteral("2")));
        QCOMPARE(item.count(), 0);
        c->complete(found(QStringLiteral("3")));
        network->last()->complete(found(QStringLiteral("3")));
        QCOMPARE(item.count(), 1);
        QCOMPARE(item.first().at(0).toMap().value(QStringLiteral("ratingKey")).toString(), QStringLiteral("3"));

        // A card left that fails says nothing in the next one's place, and a
        // set left answers with no rows.
        backend.resolve_card(QStringLiteral("plex://movie/d"), QString());
        Reply *d = network->last();
        backend.resolve_card_queue(QStringLiteral("plex://collection/7"));
        Reply *set = network->last();
        d->fail(500);
        QCOMPARE(errors.count(), 0);
        backend.cancel_stream();
        set->complete(plexContainer({ { "Metadata", plexFilms({ "8", "9" }) } }));
        QCOMPARE(rows.count(), 0);
        backend.resolve_card_queue(QStringLiteral("plex://collection/7"));
        network->last()->complete(plexContainer({ { "Metadata", plexFilms({ "8", "9" }) } }));
        QCOMPARE(rows.count(), 1);
        QCOMPARE(rows.first().at(0).toList().size(), 2);
        // The card asked for last failing is said.
        backend.resolve_card(QStringLiteral("plex://movie/e"), QString());
        network->last()->fail(500);
        QCOMPARE(errors.count(), 1);
        QCOMPARE(item.count(), 1);
    }

    // A show shuffled: its episodes are asked for once, every season's in one
    // request (allLeaves), and the bag made of them is kept, so the next
    // draw asks for the episode drawn and nothing else; only a bag run out
    // asks for the episodes again. The episodes of a queue given up before
    // their turn aren't asked for.
    void plexShuffleDrawsFromTheBagItKept() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QSignalSpy next(&backend, &PlexBackend::nextEpisodeReady);
        // An episode drawn for the show, every request it makes answered:
        // how many there were.
        const auto draw = [&]() {
            const qsizetype before = network->replies.size();
            backend.load_random_episode(QStringLiteral("show"));
            for (qsizetype i = before; i < network->replies.size(); ++i) {
                Reply *reply = network->replies.at(i);
                const QString path = reply->url().path();
                QVERIFY2(!path.endsWith(QLatin1String("/children")), qPrintable(path));
                if (path.endsWith(QLatin1String("/show/allLeaves")))
                    reply->complete(plexContainer({ { "Metadata", plexFilms({ "101", "102", "201" }) } }));
                else
                    reply->complete(plexContainer({ { "Metadata", plexFilms({ path.section(QLatin1Char('/'), -1) }) } }));
                settle();
            }
        };
        const auto drawn = [&]() { return network->replies.size(); };
        qsizetype before = drawn();
        draw();
        QCOMPARE(drawn() - before, 2);    // the show's episodes, the episode drawn
        QCOMPARE(next.count(), 1);
        before = drawn();
        draw();
        draw();
        QCOMPARE(drawn() - before, 2);
        QCOMPARE(next.count(), 3);
        QStringList keys;
        for (const QList<QVariant> &told : next)
            keys << told.at(0).toMap().value(QStringLiteral("ratingKey")).toString();
        keys.sort();
        QCOMPARE(keys, QStringList({ QStringLiteral("101"), QStringLiteral("102"), QStringLiteral("201") }));
        // The bag run out: made again of the show's episodes as they are now.
        before = drawn();
        draw();
        QCOMPARE(drawn() - before, 2);
        QCOMPARE(next.count(), 4);

        // A PLAY ALL of six shows given up before the last two's turn: they
        // aren't asked for.
        QSignalSpy queue(&backend, &PlexBackend::queueReady);
        QVariantList shows;
        for (int i = 0; i < 6; ++i)
            shows << QVariantMap{ { "ratingKey", QStringLiteral("show%1").arg(i) }, { "type", "show" } };
        before = drawn();
        backend.expand_queue(shows);
        QCOMPARE(drawn() - before, 4);
        backend.cancel_stream();
        for (qsizetype i = before; i < before + 4; ++i)
            network->replies.at(i)->complete(plexContainer({ { "Metadata", plexFilms({ "1" }) } }));
        QCOMPARE(drawn() - before, 4);
        QCOMPARE(queue.count(), 0);
    }

    // A collection of two seasons whose second's episodes can't be had (a
    // server error): shown short of them, but not kept, so going back to it
    // asks again; whole, it is kept. A season turned away with a 498 is
    // asked for again once the token is refreshed, and the list shown whole.
    // A card for a show, or for a set, with a season that can't be had fails
    // rather than playing an episode picked without it.
    void plexListShortOfASeasonIsNotKept() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QVERIFY(keyed(backend));
        QSignalSpy items(&backend, &PlexBackend::itemsLoaded);
        const QByteArray seasons = plexContainer({ { "Metadata", QJsonArray{
            QJsonObject{ { "ratingKey", "s1" }, { "title", "s1" }, { "type", "season" } },
            QJsonObject{ { "ratingKey", "s2" }, { "title", "s2" }, { "type", "season" } } } } });
        const QByteArray firstEpisodes = plexContainer({ { "Metadata", plexFilms({ "101", "102" }) } });

        backend.load_collection_items(QStringLiteral("c"));
        qsizetype asked = network->replies.size();
        network->last()->complete(seasons);
        QTRY_COMPARE(network->replies.size(), asked + 2);
        QVERIFY(network->replies.at(asked)->url().path().endsWith(QLatin1String("/s1/children")));
        QVERIFY(network->replies.at(asked + 1)->url().path().endsWith(QLatin1String("/s2/children")));
        network->replies.at(asked)->complete(firstEpisodes);
        network->replies.at(asked + 1)->fail(500);
        QCOMPARE(items.count(), 1);
        QCOMPARE(titles(items, 0), QStringList({ "101", "102" }));

        // Not kept: asked for again, and whole this time, kept.
        backend.load_collection_items(QStringLiteral("c"));
        QCOMPARE(network->replies.size(), asked + 3);
        asked = network->replies.size();
        network->last()->complete(seasons);
        QTRY_COMPARE(network->replies.size(), asked + 2);
        network->replies.at(asked)->complete(firstEpisodes);
        network->replies.at(asked + 1)->complete(plexContainer({ { "Metadata", plexFilms({ "201" }) } }));
        QCOMPARE(items.count(), 2);
        QCOMPARE(titles(items, 1), QStringList({ "101", "102", "201" }));
        const qsizetype whole = network->replies.size();
        backend.load_collection_items(QStringLiteral("c"));
        QTRY_COMPARE(items.count(), 3);
        QCOMPARE(network->replies.size(), whole);

        // Another collection, its second season turned away with a 498:
        // nothing shown until the token is refreshed and the season asked
        // for again.
        backend.load_collection_items(QStringLiteral("d"));
        asked = network->replies.size();
        network->last()->complete(seasons);
        QTRY_COMPARE(network->replies.size(), asked + 2);
        network->replies.at(asked)->complete(firstEpisodes);
        network->replies.at(asked + 1)->fail(498);
        QCOMPARE(items.count(), 3);
        Reply *nonce = network->last();
        QVERIFY(nonce->url().path().endsWith(QLatin1String("/api/v2/auth/nonce")));
        nonce->complete(QJsonDocument(QJsonObject{ { "nonce", "n" } }).toJson());
        network->last()->complete(QJsonDocument(QJsonObject{ { "auth_token", "jwt2" } }).toJson());
        Reply *again = network->last();
        QVERIFY(again->url().path().endsWith(QLatin1String("/s2/children")));
        again->complete(plexContainer({ { "Metadata", plexFilms({ "201" }) } }));
        QCOMPARE(items.count(), 4);
        QCOMPARE(titles(items, 3), QStringList({ "101", "102", "201" }));

        // The show's card, on deck: its episodes, every season's in one
        // request, can't be had, so none is played.
        QSignalSpy cardItem(&backend, &PlexBackend::cardItemReady);
        QSignalSpy cardRows(&backend, &PlexBackend::cardQueueReady);
        QSignalSpy cardErrors(&backend, &PlexBackend::cardError);
        backend.resolve_card(QStringLiteral("plex://show/x"), QString());
        network->last()->complete(plexContainer({ { "Metadata", QJsonArray{
            QJsonObject{ { "ratingKey", "show" }, { "type", "show" } } } } }));
        QVERIFY(network->last()->url().path().endsWith(QLatin1String("/show/allLeaves")));
        asked = network->replies.size();
        network->last()->fail(500);
        QCOMPARE(network->replies.size(), asked);
        QCOMPARE(cardItem.count(), 0);
        QCOMPARE(cardErrors.count(), 1);

        // The set's card the same: no rows short of a season.
        backend.resolve_card_queue(QStringLiteral("plex://collection/c"));
        asked = network->replies.size();
        network->last()->complete(seasons);
        QCOMPARE(network->replies.size(), asked + 2);
        network->replies.at(asked)->complete(firstEpisodes);
        network->replies.at(asked + 1)->fail(500);
        QCOMPARE(cardRows.count(), 0);
        QCOMPARE(cardErrors.count(), 2);
        QCOMPARE(cardErrors.last().at(0).toString(), QStringLiteral("PLEX SERVER UNREACHABLE"));
    }

    // A hub or a collection of many seasons left while their episodes came,
    // or a set's card given up: the seasons not asked for yet aren't, and the
    // next list's are asked for at once. The list left is told to no one.
    void plexSeasonsOfAListLeftAreNotAskedFor() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);
        QVERIFY(keyed(backend));
        QSignalSpy items(&backend, &PlexBackend::itemsLoaded);
        QSignalSpy cardRows(&backend, &PlexBackend::cardQueueReady);
        QSignalSpy cardErrors(&backend, &PlexBackend::cardError);
        const auto seasons = [](const QString &of, int count) {
            QJsonArray list;
            for (int i = 0; i < count; ++i)
                list.append(QJsonObject{ { "ratingKey", QString(of + QString::number(i)) }, { "type", "season" } });
            return plexContainer({ { "Metadata", list } });
        };
        const auto askedOf = [network](const QString &of) {
            return std::count_if(network->replies.cbegin(), network->replies.cend(), [&of](const Reply *r) {
                return r->url().path().contains(QString(QStringLiteral("/metadata/") + of))
                    && r->url().path().endsWith(QLatin1String("/children"));
            });
        };

        // A list is read off the thread, and the wait for it deletes the
        // replies that finished: they are taken off the network's list first.
        backend.load_collection_items(QStringLiteral("c"));
        Reply *collection = network->last();
        network->replies.clear();
        collection->complete(seasons(QStringLiteral("old"), 20));
        QTRY_COMPARE(network->replies.size(), 4);
        QCOMPARE(askedOf(QStringLiteral("old")), 4);

        backend.load_collection_items(QStringLiteral("d"));
        const QList<Reply *> old = network->replies.first(4);
        Reply *next = network->last();
        network->replies.clear();
        for (Reply *season : old)
            season->complete(plexContainer({ { "Metadata", plexFilms({ "1" }) } }));
        QCOMPARE(network->replies.size(), 0);
        QCOMPARE(items.count(), 0);
        next->complete(seasons(QStringLiteral("new"), 2));
        QTRY_COMPARE(network->replies.size(), 2);
        QCOMPARE(askedOf(QStringLiteral("new")), 2);
        network->replies.at(0)->complete(plexContainer({ { "Metadata", plexFilms({ "2" }) } }));
        network->replies.at(1)->complete(plexContainer({ { "Metadata", plexFilms({ "3" }) } }));
        QCOMPARE(items.count(), 1);
        QCOMPARE(titles(items, 0), QStringList({ "2", "3" }));

        backend.resolve_card_queue(QStringLiteral("plex://collection/c"));
        Reply *card = network->last();
        network->replies.clear();
        card->complete(seasons(QStringLiteral("card"), 20));
        QCOMPARE(askedOf(QStringLiteral("card")), 4);
        backend.cancel_stream();
        for (int i = 0; i < 4; ++i)
            network->replies.at(i)->complete(plexContainer({ { "Metadata", plexFilms({ "4" }) } }));
        QCOMPARE(network->replies.size(), 4);
        QCOMPARE(cardRows.count(), 0);
        QCOMPARE(cardErrors.count(), 0);
    }

    // A show's page left for one of its seasons before its extras came: the
    // show's, answering last, are not told to the season's page (which would
    // offer VIEW EXTRAS for none of its own), nor is their failure. A
    // library's menu left for another library's, and a show's episode in
    // progress asked for by PLAY and then another show's, the same way: the
    // one asked for last is the one told.
    void plexExtrasMenuAndOnDeckLeftAreDropped() {
        QTemporaryDir tmp;
        PlexBackend backend(tmp.path(), tmp.path());
        Network *network = signInPlex(backend, tmp.path());
        QVERIFY(network);

        QSignalSpy extras(&backend, &PlexBackend::extrasLoaded);
        backend.load_extras(QStringLiteral("show"));
        Reply *show = network->last();
        backend.load_extras(QStringLiteral("season"));
        Reply *season = network->last();
        season->complete(plexContainer({ { "size", 0 } }));
        QCOMPARE(extras.count(), 1);
        show->complete(plexContainer({ { "Metadata", plexFilms({ "30" }) } }));
        QCOMPARE(extras.count(), 1);
        QVERIFY(extras.first().at(0).toList().isEmpty());
        backend.load_extras(QStringLiteral("show"));
        show = network->last();
        backend.load_extras(QStringLiteral("season"));
        season = network->last();
        show->fail(500);
        QCOMPARE(extras.count(), 1);
        season->complete(plexContainer({ { "Metadata", plexFilms({ "31" }) } }));
        QCOMPARE(extras.count(), 2);
        QCOMPARE(extras.last().at(0).toList().size(), 1);

        // Each library's menu is asked of the server in one request.
        QSignalSpy menu(&backend, &PlexBackend::capabilitiesLoaded);
        backend.check_section_capabilities(QStringLiteral("1"));
        Reply *first = network->last();
        backend.check_section_capabilities(QStringLiteral("2"));
        Reply *second = network->last();
        second->complete(plexContainer({}));
        QCOMPARE(menu.count(), 1);
        QVERIFY(!menu.first().at(0).toMap().value(QStringLiteral("recommended")).toBool());
        first->complete(plexContainer({ { "Hub", QJsonArray{ QJsonObject{ { "title", "Recent" } } } } }));
        QCOMPARE(menu.count(), 1);

        QSignalSpy onDeck(&backend, &PlexBackend::inProgressEpisodeLoaded);
        const auto inProgress = [](const char *key) {
            return plexContainer({ { "Metadata", QJsonArray{ QJsonObject{ { "ratingKey", key },
                                                                          { "viewOffset", 5000 } } } } });
        };
        backend.load_on_deck_for(QStringLiteral("showA"));
        Reply *a = network->last();
        backend.load_on_deck_for(QStringLiteral("showB"));
        Reply *b = network->last();
        a->complete(inProgress("a1"));
        QCOMPARE(onDeck.count(), 0);
        b->complete(inProgress("b1"));
        QCOMPARE(onDeck.count(), 1);
        QCOMPARE(onDeck.first().at(0).toMap().value(QStringLiteral("ratingKey")).toString(), QStringLiteral("b1"));
        // The episode on deck not started yet is the one to play next too.
        backend.load_on_deck_for(QStringLiteral("showC"));
        network->last()->complete(plexContainer({ { "Metadata", QJsonArray{
            QJsonObject{ { "ratingKey", "c2" }, { "type", "episode" } } } } }));
        QCOMPARE(onDeck.count(), 2);
        QCOMPARE(onDeck.last().at(0).toMap().value(QStringLiteral("ratingKey")).toString(), QStringLiteral("c2"));
    }

    // The audio and subtitle languages chosen last are the user's who chose
    // them: signing out forgets them, so the next user signed in gets the
    // languages the server keeps for them, not the last one's (Jellyfin,
    // then Emby).
    void signOutForgetsTheTracksChosen() {
        QTemporaryDir tmp;
        JellyfinBackend jellyfin(tmp.path());
        EmbyBackend emby(tmp.path());
        for (EmbyApiBackend *backend : { static_cast<EmbyApiBackend *>(&jellyfin),
                                         static_cast<EmbyApiBackend *>(&emby) }) {
            Network *network = signIn(*backend);
            QSignalSpy languages(backend, &EmbyApiBackend::serverLanguagePreferencesReady);
            const auto streams = [](const QStringList &codes) {
                QVariantList list;
                for (const QString &code : codes)
                    list << QVariantMap{ { "language", code } };
                return list;
            };
            // The second of the French tracks, and the English subtitles: the
            // languages told from then on, with which of each it was. One
            // chosen alone leaves the other as it was; Off is no language.
            backend->remember_audio(streams({ "eng", "fra", "fra" }), 2);
            QCOMPARE(backend->get_last_audio_lang_idx(), 1);
            QCOMPARE(backend->get_last_sub_lang_idx(), -1);
            backend->remember_subtitle(streams({ "spa", "eng" }), 1);
            QCOMPARE(backend->get_last_audio_lang_idx(), 1);
            QCOMPARE(backend->get_last_sub_lang_idx(), 0);
            const QByteArray preferences = QJsonDocument(QJsonObject{ { "Configuration", QJsonObject{
                { "AudioLanguagePreference", "jpn" }, { "SubtitleLanguagePreference", "ita" } } } }).toJson();
            const auto told = [&] {
                backend->load_server_preferences();
                network->last()->complete(preferences);
                const QList<QVariant> last = languages.takeLast();
                return QStringList{ last.at(0).toString(), last.at(1).toString() };
            };
            QCOMPARE(told(), QStringList({ "fra", "eng" }));
            backend->remember_subtitle(streams({ "spa", "eng" }), -1);
            QCOMPARE(backend->get_last_sub_lang_idx(), -1);
            QCOMPARE(told(), QStringList({ "fra", "ita" }));
            backend->remember_subtitle(streams({ "spa", "eng" }), 1);
            backend->logout();
            QVERIFY(!backend->has_auth());
            QCOMPARE(backend->get_last_audio_lang_idx(), -1);
            QCOMPARE(backend->get_last_sub_lang_idx(), -1);
            // The next user, signed in to the same server.
            backend->m_serverUrl = QStringLiteral("http://server");
            backend->m_accessToken = QStringLiteral("token2");
            backend->m_userId = QStringLiteral("user2");
            backend->load_server_preferences();
            network->last()->complete(QJsonDocument(QJsonObject{ { "Configuration", QJsonObject{
                { "AudioLanguagePreference", "deu" }, { "SubtitleLanguagePreference", "spa" },
                { "SubtitleMode", "Always" } } } }).toJson());
            QCOMPARE(languages.count(), 1);
            QCOMPARE(languages.first().at(0).toString(), QStringLiteral("deu"));
            QCOMPARE(languages.first().at(1).toString(), QStringLiteral("spa"));
            QCOMPARE(languages.first().at(2).toString(), QStringLiteral("Always"));
        }
    }

    // An Emby sign-in becomes the server signed in to only once it succeeds.
    void embySignInTakesTheServerOnceItSucceeds() {
        QTemporaryDir tmp;
        EmbyBackend backend(tmp.path());
        Network *network = signIn(backend);
        backend.authenticate(QStringLiteral("http://other"), QStringLiteral("name"), QStringLiteral("pw"));
        QCOMPARE(network->last()->url().host(), QStringLiteral("other"));
        network->last()->fail(401);
        QCOMPARE(backend.m_serverUrl, QStringLiteral("http://server"));
        QCOMPARE(backend.m_accessToken, QStringLiteral("token"));
        backend.authenticate(QStringLiteral("http://other"), QStringLiteral("name"), QStringLiteral("pw"));
        network->last()->complete(QJsonDocument(QJsonObject{
            { "AccessToken", "token2" }, { "User", QJsonObject{ { "Id", "user2" }, { "Name", "name" } } } }).toJson());
        QCOMPARE(backend.m_serverUrl, QStringLiteral("http://other"));
        QCOMPARE(backend.m_accessToken, QStringLiteral("token2"));
    }
};

QTEST_GUILESS_MAIN(MediaServersTest)
#include "media_servers_test.moc"
