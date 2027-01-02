#include "AppCore.h"
#include "audio/AudioOutput.h"
#include "modules/playlists/ServerDownload.h"
#include <QStorageInfo>
#include "modules/weather/WeatherBackend.h"
#include "range_server.h"
#include "update/QmlWarmUp.h"
#include "update/UpdateManager.h"
#include "util/AtomicFile.h"
#include "util/CachedJsonFile.h"
#include "util/DurableFile.h"
#include "util/EndProcess.h"
#include "util/AsyncDirectoryCache.h"
#include "util/LogFile.h"
#include "util/RuntimeFiles.h"
#include "util/SetupFile.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QDir>
#include <QSemaphore>
#include <QThreadPool>
#include <QUrlQuery>
#include <QtTest>
#include <cstring>
#ifdef Q_OS_UNIX
#include <sys/resource.h>
#include <csignal>
#endif

class Reply : public QNetworkReply {
public:
    explicit Reply(const QNetworkRequest &request, QObject *parent) : QNetworkReply(parent) {
        setRequest(request); setUrl(request.url()); open(ReadOnly);
    }
    void abort() override {}
    void complete(QByteArray body) { m_body = body; setFinished(true); emit readyRead(); emit finished(); }
    void fail(NetworkError code) { setError(code, QStringLiteral("failed")); setFinished(true); emit finished(); }
    qint64 bytesAvailable() const override { return m_body.size() + QNetworkReply::bytesAvailable(); }
protected:
    qint64 readData(char *data, qint64 max) override {
        const qint64 size = qMin(max, qint64(m_body.size()));
        if (!size) return -1;
        std::memcpy(data, m_body.constData(), size); m_body.remove(0, size); return size;
    }
private:
    QByteArray m_body;
};
// A reply ended as a cancelled one is: by abort(), or by the transfer's own
// timeout when the network stops answering.
class EndedReply : public Reply {
public:
    using Reply::Reply;
    void end() { setError(OperationCanceledError, QStringLiteral("Operation canceled")); setFinished(true); }
};
class Network : public QNetworkAccessManager {
public:
    using QNetworkAccessManager::QNetworkAccessManager;
    QList<Reply *> replies;
protected:
    QNetworkReply *createRequest(Operation, const QNetworkRequest &request, QIODevice *) override {
        auto *reply = new Reply(request, this); replies << reply; return reply;
    }
};

// A module's backend with one slot, for AppCore::invoke_module_action().
class ActionBackend : public QObject {
    Q_OBJECT
public:
    int runs = 0;
public slots:
    void rescan() { ++runs; }
};

class ReliabilityTest : public QObject {
    Q_OBJECT
    static QByteArray contents(const QString &path) { QFile file(path); file.open(QIODevice::ReadOnly); return file.readAll(); }
    // A request's header, as a server reads it.
    static QByteArray headerOf(const QByteArray &request, const QByteArray &name) {
        for (const QByteArray &line : request.split('\n'))
            if (line.toLower().startsWith(name.toLower() + ':'))
                return line.mid(name.size() + 1).trimmed();
        return {};
    }
private slots:
    void staleGeocodesCannotTouchReplacementList() {
        QTemporaryDir tmp;
        WeatherBackend backend(tmp.path(), tmp.path());
        delete backend.m_nam;
        auto *network = new Network(&backend); backend.m_nam = network;
        backend.resolveOthers({"old one", "old two"});
        Reply *first = network->replies.at(0), *second = network->replies.at(1);
        backend.resolveOthers({"new"});
        Reply *current = network->replies.at(2);
        const QByteArray body = R"({"results":[{"name":"Newest","latitude":1,"longitude":2}]})";
        second->complete(body); // old index 1 does not exist in the new list
        first->complete("{\"results\":[]}");
        QCOMPARE(backend.m_pendingOthers, 1);
        QVERIFY(backend.m_otherPoints.at(0).toMap().isEmpty());
        current->complete(body);
        QCOMPARE(backend.m_pendingOthers, 0);
        QCOMPARE(backend.m_otherPoints.size(), 1);
        QCOMPARE(backend.m_otherPoints.first().toMap().value("name").toString(), QString("NEWEST"));
    }

    // Weather's place is Settings' Location where it is set: no file is
    // asked for then, the file's first line is passed over and its other
    // lines are the other places; changed, it is looked up again at once.
    void weatherLocationFromItsSetting() {
        QTemporaryDir tmp;
        // The setting saved as Settings saves it, through AppCore.
        AppCore core(tmp.path(), tmp.path());
        const auto config = [&core](const QString &location) {
            QVERIFY(core.save_setting("com.osdos.weather", "location", location));
        };
        WeatherBackend backend(tmp.path(), tmp.path(), &core);
        delete backend.m_nam;
        auto *network = new Network(&backend); backend.m_nam = network;
        QSignalSpy errors(&backend, &WeatherBackend::locationError);

        // Neither: the file is asked for, as before.
        backend.resolveLocation();
        QTRY_COMPARE(errors.size(), 1);
        QCOMPARE(errors.first().first().toString(), QString("missing"));

        // The setting alone, with coordinates and a name: no file, no lookup.
        config("41.01, 28.98, Istanbul");
        errors.clear();
        backend.resolveLocation();
        QVERIFY(backend.m_resolved);
        QCOMPARE(backend.m_locationName, QString("ISTANBUL"));
        QTest::qWait(20);
        QCOMPARE(errors.size(), 0);

        // With a file too: its first line passed over.
        {
            QFile file(backend.location_file_path());
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("60.0, 10.0, Oslo\n");
        }
        backend.m_resolved = false;
        backend.resolveLocation();
        QCOMPARE(backend.m_locationName, QString("ISTANBUL"));

        // Changed in Settings: the new place at once.
        config("48.85, 2.35, Paris");
        backend.onSettingChanged("com.osdos.weather", "location", "48.85, 2.35, Paris");
        QCOMPARE(backend.m_locationName, QString("PARIS"));
    }

    // Weather's two lists typed in Settings (lists of lines): the other
    // places before the file's, each once, looked up again as they change;
    // the music in place of the file's and the built-in tracks.
    void weatherListsFromTheirSettings() {
        QTemporaryDir tmp;
        // The settings saved as Settings saves them, through AppCore.
        AppCore core(tmp.path(), tmp.path());
        const auto config = [&core](const char *key, const QVariant &value) {
            QVERIFY(core.save_setting("com.osdos.weather", key, value));
        };
        const auto others = [](const WeatherBackend &backend) {
            QStringList names;
            for (const QVariant &point : backend.m_otherPoints)
                names << point.toMap().value("name").toString();
            return names;
        };
        WeatherBackend backend(tmp.path(), tmp.path(), &core);
        delete backend.m_nam;
        auto *network = new Network(&backend); backend.m_nam = network;
        {
            QFile file(backend.location_file_path());
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("0.0, 0.0, Passed Over\n52.52, 13.40, Berlin\n60.0, 10.0, Oslo\n");
        }
        config("location", "41.01, 28.98, Istanbul");
        backend.resolveLocation();
        QCOMPARE(others(backend), QStringList({ "BERLIN", "OSLO" }));

        config("other_places", QStringList({ "48.85, 2.35, Paris", " ", "60.0, 10.0, Oslo" }));
        backend.onSettingChanged("com.osdos.weather", "other_places", QVariant());
        QCOMPARE(others(backend), QStringList({ "PARIS", "OSLO", "BERLIN" }));

        // Music: the built-in tracks, then the file's, then Settings'.
        const QStringList builtIn = backend.musicPlaylist();
        QVERIFY(!builtIn.isEmpty());
        {
            QFile file(backend.music_file_path());
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("filed.ogg\n");
        }
        QCOMPARE(backend.musicPlaylist(), QStringList({ tmp.path() + "/filed.ogg" }));
        config("music_list", QStringList({ "http://music.example/a b.mp3", "typed.ogg" }));
        QCOMPARE(backend.musicPlaylist(),
                 QStringList({ "http://music.example/a%20b.mp3", tmp.path() + "/typed.ogg" }));
    }

    // Weather's observed weather is its place's: as Location changes, the
    // stations found near the place before and what they last observed go,
    // the refresh asks them nothing more, an answer for the place before
    // that comes after is dropped, and the new place's own stations are
    // looked up. An Other Place's stations and observation likewise land on
    // no row once the list has changed since they were asked for.
    void weatherObservationsFollowTheLocation() {
        QTemporaryDir tmp;
        // The setting saved as Settings saves it, through AppCore.
        AppCore core(tmp.path(), tmp.path());
        const auto config = [&core](const QString &location) {
            QVERIFY(core.save_setting("com.osdos.weather", "location", location));
        };
        WeatherBackend backend(tmp.path(), tmp.path(), &core);
        delete backend.m_nam;
        auto *network = new Network(&backend); backend.m_nam = network;
        // The newest request whose address has `part` in it.
        const auto request = [network](const QString &part) -> Reply * {
            for (qsizetype i = network->replies.size() - 1; i >= 0; --i) {
                if (network->replies.at(i)->url().toString().contains(part))
                    return network->replies.at(i);
            }
            return nullptr;
        };
        const auto asked = [network](const QString &part) {
            int times = 0;
            for (const Reply *reply : network->replies)
                times += reply->url().toString().contains(part);
            return times;
        };
        // The answers as Open-Meteo and the NWS give them, cut down.
        const auto json = [](const QJsonObject &object) { return QJsonDocument(object).toJson(); };
        const auto forecast = [&json](int celsius) {
            return json({ { "utc_offset_seconds", 0 },
                          { "current", QJsonObject{ { "temperature_2m", celsius }, { "weather_code", 0 },
                                                    { "is_day", 1 } } },
                          { "daily", QJsonObject() } });
        };
        const auto points = [&json](const QString &office) {
            return json({ { "properties", QJsonObject{ { "observationStations",
                "https://api.weather.gov/gridpoints/" + office + "/1,1/stations" } } } });
        };
        const auto stations = [&json](const QString &id, double lon, double lat) {
            const QJsonObject station{ { "geometry", QJsonObject{ { "coordinates", QJsonArray{ lon, lat } } } },
                                       { "properties", QJsonObject{ { "stationIdentifier", id } } } };
            return json({ { "features", QJsonArray{ station } } });
        };
        const auto observation = [&json](int celsius) {
            return json({ { "properties", QJsonObject{
                { "timestamp", QDateTime::currentDateTimeUtc().toString(Qt::ISODate) },
                { "temperature", QJsonObject{ { "value", celsius } } } } } });
        };
        const auto temperature = [&backend]() { return backend.current().value("temperature").toString(); };

        // Chicago, its station's observation over the model's.
        config("41.88, -87.63, Chicago");
        backend.resolveLocation();
        QVERIFY(request("/points/41.8800,-87.6300"));
        request("/points/41.8800,-87.6300")->complete(points("LOT"));
        QVERIFY(request("gridpoints/LOT"));
        request("gridpoints/LOT")->complete(stations("KMDW", -87.75, 41.79));
        QVERIFY(request("stations/KMDW/observations"));
        request("stations/KMDW/observations")->complete(observation(30));
        request("api.open-meteo.com")->complete(forecast(10));
        QCOMPARE(temperature(), QString("30°"));

        // A refresh's observation for Chicago still on its way as the place
        // changes to Denver: dropped as it comes.
        backend.fetchObservation();
        Reply *late = request("stations/KMDW/observations");
        config("39.74, -104.99, Denver");
        backend.onSettingChanged("com.osdos.weather", "location", "39.74, -104.99, Denver");
        late->complete(observation(30));
        QVERIFY(backend.m_obs.isEmpty());
        request("api.open-meteo.com")->complete(forecast(5));
        QCOMPARE(temperature(), QString("5°"));
        // The refresh asks Chicago's station nothing more.
        const int kmdw = asked("stations/KMDW");
        backend.fetchObservation();
        QCOMPARE(asked("stations/KMDW"), kmdw);
        // Denver's own station, and its observation.
        QVERIFY(request("/points/39.7400,-104.9900"));
        request("/points/39.7400,-104.9900")->complete(points("BOU"));
        QVERIFY(request("gridpoints/BOU"));
        request("gridpoints/BOU")->complete(stations("KBKF", -104.75, 39.70));
        QVERIFY(request("stations/KBKF/observations"));
        request("stations/KBKF/observations")->complete(observation(20));
        QCOMPARE(backend.m_stations, QStringList({ "KBKF" }));
        QCOMPARE(temperature(), QString("20°"));

        // Other Places: Chicago's station and observation, then a refresh's
        // on its way as the list changes to London alone.
        backend.resolveOthers({ "41.88, -87.63, Chicago" });
        request("/points/41.8800,-87.6300")->complete(points("LOT"));
        request("gridpoints/LOT")->complete(stations("KMDW", -87.75, 41.79));
        request("stations/KMDW/observations")->complete(observation(30));
        QCOMPARE(backend.m_otherObs.size(), 1);
        backend.fetchOtherObservations();
        late = request("stations/KMDW/observations");
        backend.resolveOthers({ "51.50, -0.12, London" });
        late->complete(observation(30));
        QVERIFY(backend.m_otherObs.isEmpty());
        // And Chicago's station looked up, the list changed before it came.
        backend.resolveOthers({ "41.88, -87.63, Chicago" });
        Reply *lookup = request("/points/41.8800,-87.6300");
        backend.resolveOthers({ "51.50, -0.12, London" });
        lookup->complete(points("LOT"));
        request("gridpoints/LOT")->complete(stations("KMDW", -87.75, 41.79));
        QVERIFY(backend.m_otherStations.isEmpty());
        QVERIFY(backend.m_otherObs.isEmpty());
    }

    // A station lookup the NWS couldn't answer (no network yet, its server
    // failing) is asked again at the next refresh, for the place and for an
    // Other Place; one it answered with no coverage (404) is not. A station
    // that reports neither weather nor sky leaves the model's condition.
    void weatherStationsAskedAgainAfterAFailure() {
        QTemporaryDir tmp;
        AppCore core(tmp.path(), tmp.path());
        QVERIFY(core.save_setting("com.osdos.weather", "location", "41.88, -87.63, Chicago"));
        WeatherBackend backend(tmp.path(), tmp.path(), &core);
        delete backend.m_nam;
        auto *network = new Network(&backend); backend.m_nam = network;
        const auto request = [network](const QString &part) -> Reply * {
            for (qsizetype i = network->replies.size() - 1; i >= 0; --i) {
                if (network->replies.at(i)->url().toString().contains(part))
                    return network->replies.at(i);
            }
            return nullptr;
        };
        const auto asked = [network](const QString &part) {
            int times = 0;
            for (const Reply *reply : network->replies)
                times += reply->url().toString().contains(part);
            return times;
        };
        const auto json = [](const QJsonObject &object) { return QJsonDocument(object).toJson(); };
        const QByteArray points = json({ { "properties", QJsonObject{ { "observationStations",
            "https://api.weather.gov/gridpoints/LOT/1,1/stations" } } } });
        const QJsonObject station{ { "geometry", QJsonObject{ { "coordinates", QJsonArray{ -87.75, 41.79 } } } },
                                   { "properties", QJsonObject{ { "stationIdentifier", "KMDW" } } } };
        const QByteArray stations = json({ { "features", QJsonArray{ station } } });
        const auto observation = [&json](const QJsonArray &layers) {
            return json({ { "properties", QJsonObject{
                { "timestamp", QDateTime::currentDateTimeUtc().toString(Qt::ISODate) },
                { "temperature", QJsonObject{ { "value", 30 } } }, { "cloudLayers", layers } } } });
        };

        backend.resolveLocation();
        QVERIFY(request("/points/41.8800,-87.6300"));
        request("/points/41.8800,-87.6300")->fail(QNetworkReply::ServiceUnavailableError);
        QVERIFY(backend.m_stations.isEmpty());
        backend.fetchObservation();
        QCOMPARE(asked("/points/41.8800,-87.6300"), 2);
        request("/points/41.8800,-87.6300")->complete(points);
        request("gridpoints/LOT")->complete(stations);
        QCOMPARE(backend.m_stations, QStringList({ "KMDW" }));
        // Rain in the model; the station reports no sky: rain it stays.
        request("api.open-meteo.com")->complete(json({ { "utc_offset_seconds", 0 },
            { "current", QJsonObject{ { "temperature_2m", 10 }, { "weather_code", 61 }, { "is_day", 1 } } },
            { "daily", QJsonObject() } }));
        const QString rain = backend.current().value("condition").toString();
        QVERIFY(!rain.isEmpty());
        request("stations/KMDW/observations")->complete(observation({}));
        QCOMPARE(backend.current().value("temperature").toString(), QString("30°"));
        QCOMPARE(backend.current().value("condition").toString(), rain);
        // A clear sky reported is the station's.
        backend.fetchObservation();
        request("stations/KMDW/observations")->complete(observation({ QJsonObject{ { "amount", "CLR" } } }));
        QVERIFY(backend.current().value("condition").toString() != rain);

        // An Other Place: asked again after a failure, not after a 404.
        backend.resolveOthers({ "51.50, -0.12, London", "41.88, -87.63, Chicago" });
        request("/points/51.5000,-0.1200")->fail(QNetworkReply::ContentNotFoundError);
        request("/points/41.8800,-87.6300")->fail(QNetworkReply::TimeoutError);
        const int london = asked("/points/51.5000,-0.1200");
        const int chicago = asked("/points/41.8800,-87.6300");
        backend.fetchOtherObservations();
        QCOMPARE(asked("/points/51.5000,-0.1200"), london);
        QCOMPARE(asked("/points/41.8800,-87.6300"), chicago + 1);
        request("/points/41.8800,-87.6300")->complete(points);
        request("gridpoints/LOT")->complete(stations);
        QCOMPARE(backend.m_otherStations.value(1), QStringList({ "KMDW" }));
    }

    // An Other Place whose lookup didn't reach the geocoder (no network yet
    // as the app starts) is looked up again at the next refresh, and comes
    // into the table in its own place. Those found before aren't asked for
    // again, and once the geocoder has answered for each, none is.
    void weatherPlaceNotReachedIsLookedUpAgain() {
        QTemporaryDir tmp;
        AppCore core(tmp.path(), tmp.path());
        QVERIFY(core.save_setting("com.osdos.weather", "location", "41.01, 28.98, Istanbul"));
        QVERIFY(core.save_setting("com.osdos.weather", "other_places",
                                  QStringList({ "Paris, FR", "Oslo", "35.67, 139.65, Tokyo", "Nowhere" })));
        WeatherBackend backend(tmp.path(), tmp.path(), &core);
        delete backend.m_nam;
        auto *network = new Network(&backend); backend.m_nam = network;
        const auto lookup = [network](const QString &name) -> Reply * {
            for (qsizetype i = network->replies.size() - 1; i >= 0; --i) {
                const QUrl url = network->replies.at(i)->url();
                if (url.host().startsWith("geocoding-api") && QUrlQuery(url).queryItemValue("name") == name)
                    return network->replies.at(i);
            }
            return nullptr;
        };
        const auto lookups = [network] {
            QStringList names;
            for (const Reply *reply : network->replies) {
                if (reply->url().host().startsWith("geocoding-api"))
                    names << QUrlQuery(reply->url()).queryItemValue("name");
            }
            return names;
        };
        const auto others = [&backend] {
            QStringList names;
            for (const QVariant &point : backend.m_otherPoints)
                names << point.toMap().value("name").toString();
            return names;
        };
        const auto found = [](const char *name, double lat, double lon) {
            return QJsonDocument(QJsonObject{ { "results", QJsonArray{ QJsonObject{
                { "name", name }, { "latitude", lat }, { "longitude", lon }, { "country_code", "FR" } } } } }).toJson();
        };

        backend.start();
        QCOMPARE(lookups(), QStringList({ "Paris", "Oslo", "Nowhere" }));
        lookup("Paris")->fail(QNetworkReply::HostNotFoundError);
        lookup("Oslo")->complete(found("Oslo", 59.91, 10.75));
        lookup("Nowhere")->complete("{\"results\":[]}");
        QCOMPARE(others(), QStringList({ "OSLO", "TOKYO" }));

        // The refresh looks the one not reached up again, and no found one.
        QVERIFY(QMetaObject::invokeMethod(backend.m_refresh, "timeout"));
        QCOMPARE(lookups().mid(3), QStringList({ "Paris", "Nowhere" }));
        lookup("Paris")->fail(QNetworkReply::HostNotFoundError);
        lookup("Nowhere")->complete("{\"results\":[]}");
        QCOMPARE(others(), QStringList({ "OSLO", "TOKYO" }));
        QVERIFY(QMetaObject::invokeMethod(backend.m_refresh, "timeout"));
        lookup("Paris")->complete(found("Paris", 48.85, 2.35));
        lookup("Nowhere")->complete("{\"results\":[]}");
        QCOMPARE(others(), QStringList({ "PARIS", "OSLO", "TOKYO" }));
        // Every place answered for: nothing more is looked up.
        const qsizetype asked = lookups().size();
        QVERIFY(QMetaObject::invokeMethod(backend.m_refresh, "timeout"));
        QCOMPARE(lookups().size(), asked);
        QCOMPARE(others(), QStringList({ "PARIS", "OSLO", "TOKYO" }));
    }

    // Weather asks again every ten minutes while it is open, and only then:
    // a Location or an Other Place changed in Settings, the module closed,
    // is looked up and fetched once and starts no refresh, and neither does
    // a place whose lookup answers after the module was left.
    void weatherRefreshesOnlyWhileOpen() {
        QTemporaryDir tmp;
        // The settings saved as Settings saves them, through AppCore.
        AppCore core(tmp.path(), tmp.path());
        const auto config = [&core](const char *key, const QVariant &value) {
            QVERIFY(core.save_setting("com.osdos.weather", key, value));
        };
        WeatherBackend backend(tmp.path(), tmp.path(), &core);
        delete backend.m_nam;
        auto *network = new Network(&backend); backend.m_nam = network;
        const QByteArray found = R"({"results":[{"name":"Paris","latitude":48.85,"longitude":2.35}]})";

        // Closed, and its place set in Settings: by coordinates, then by a
        // name that is looked up.
        config("location", "41.01, 28.98, Istanbul");
        backend.onSettingChanged("com.osdos.weather", "location", "41.01, 28.98, Istanbul");
        QVERIFY(backend.m_resolved);
        QVERIFY(!backend.m_refresh->isActive());
        config("other_places", QStringList({ "60.0, 10.0, Oslo" }));
        backend.onSettingChanged("com.osdos.weather", "other_places", QVariant());
        QVERIFY(!backend.m_refresh->isActive());
        config("location", "Paris, France");
        backend.onSettingChanged("com.osdos.weather", "location", "Paris, France");
        network->replies.last()->complete(found);
        QCOMPARE(backend.m_locationName, QString("PARIS"));
        QVERIFY(!backend.m_refresh->isActive());

        // Opened, it refreshes; left, it stops.
        backend.start();
        QVERIFY(backend.m_refresh->isActive());
        backend.stop();
        QVERIFY(!backend.m_refresh->isActive());

        // Opened on a place still to look up, and left before the answer.
        backend.m_resolved = false;
        backend.start();
        QVERIFY(backend.m_refresh->isActive());
        Reply *lookup = network->replies.last();
        QVERIFY(lookup->url().toString().contains("geocoding-api"));
        backend.stop();
        lookup->complete(found);
        QVERIFY(backend.m_resolved);
        QVERIFY(!backend.m_refresh->isActive());
    }

    // The forecast Weather holds is its place's: a Location changed to
    // another place takes the place before's forecast away with it, so the
    // new place's name is never over it, and a forecast that then can't be
    // fetched is told as one that never came. The same place under another
    // name, or its Other Places changed, keeps the forecast it has.
    void weatherForecastGoesWithItsPlace() {
        QTemporaryDir tmp;
        // The setting saved as Settings saves it, through AppCore.
        AppCore core(tmp.path(), tmp.path());
        const auto config = [&core](const char *key, const QVariant &value) {
            QVERIFY(core.save_setting("com.osdos.weather", key, value));
        };
        WeatherBackend backend(tmp.path(), tmp.path(), &core);
        delete backend.m_nam;
        auto *network = new Network(&backend);
        backend.m_nam = network;
        // The newest request for the place's forecast (one place's, where the
        // Other Places' asks for several at once).
        const auto request = [network](const QString &latitude) -> Reply * {
            for (qsizetype i = network->replies.size() - 1; i >= 0; --i) {
                if (network->replies.at(i)->url().toString().contains("latitude=" + latitude + "&"))
                    return network->replies.at(i);
            }
            return nullptr;
        };
        const QByteArray forecast = QJsonDocument(QJsonObject{
            { "utc_offset_seconds", 0 },
            { "current", QJsonObject{ { "temperature_2m", 10 }, { "weather_code", 0 }, { "is_day", 1 } } },
            { "daily", QJsonObject{ { "time", QJsonArray{ "2026-01-01" } },
                                    { "temperature_2m_min", QJsonArray{ 1 } },
                                    { "temperature_2m_max", QJsonArray{ 9 } },
                                    { "weather_code", QJsonArray{ 0 } } } } }).toJson();
        QSignalSpy errors(&backend, &WeatherBackend::locationError);
        QSignalSpy changes(&backend, &WeatherBackend::dataChanged);

        // Chicago and its forecast.
        config("location", "41.88, -87.63, Chicago");
        backend.resolveLocation();
        QVERIFY(request("41.8800"));
        request("41.8800")->complete(forecast);
        QVERIFY(backend.hasData());
        QCOMPARE(backend.current().value("temperature").toString(), QString("10°"));
        QCOMPARE(backend.forecast().size(), 1);

        // The same place under another name, and its Other Places changed:
        // the forecast is still its own.
        config("location", "41.88, -87.63, Home");
        backend.onSettingChanged("com.osdos.weather", "location", "41.88, -87.63, Home");
        QCOMPARE(backend.locationName(), QString("HOME"));
        QVERIFY(backend.hasData());
        config("other_places", QStringList({ "60.0, 10.0, Oslo" }));
        backend.onSettingChanged("com.osdos.weather", "other_places", QVariant());
        QVERIFY(backend.hasData());
        QCOMPARE(backend.forecast().size(), 1);

        // Denver: Chicago's forecast goes as the place does.
        changes.clear();
        config("location", "39.74, -104.99, Denver");
        backend.onSettingChanged("com.osdos.weather", "location", "39.74, -104.99, Denver");
        QCOMPARE(backend.locationName(), QString("DENVER"));
        QVERIFY(!backend.hasData());
        QVERIFY(backend.current().isEmpty());
        QVERIFY(backend.forecast().isEmpty());
        QVERIFY(backend.almanac().isEmpty());
        QVERIFY(changes.size() >= 1);
        // Denver's can't be fetched: said, as with nothing to show.
        Reply *failing = request("39.7400");
        QVERIFY(failing);
        failing->complete("{}");
        QTRY_COMPARE(errors.size(), 1);
        QCOMPARE(errors.first().first().toString(), QString("network"));
        QVERIFY(!backend.hasData());
        // And once it comes, it is Denver's.
        backend.fetchWeather();
        request("39.7400")->complete(forecast);
        QVERIFY(backend.hasData());
        QCOMPARE(backend.locationName(), QString("DENVER"));

        // A place by name: the forecast before stays under its own name
        // until the lookup says where the new one is.
        config("location", "Paris, France");
        backend.onSettingChanged("com.osdos.weather", "location", "Paris, France");
        QCOMPARE(backend.locationName(), QString("DENVER"));
        QVERIFY(backend.hasData());
        Reply *lookup = network->replies.last();
        QVERIFY(lookup->url().toString().contains("geocoding-api"));
        lookup->complete(R"({"results":[{"name":"Paris","latitude":48.85,"longitude":2.35}]})");
        QCOMPARE(backend.locationName(), QString("PARIS"));
        QVERIFY(!backend.hasData());
    }

    // What Open-Meteo has no value for comes as a null, and is "--", never a
    // 0 that passes for a reading; a place the sun doesn't rise or set in
    // that day comes with midnights, and has NONE. A place is looked for
    // among every one of its name, and as the Other Places change, what the
    // new list's stations observe lands on no row of the old one's.
    void weatherWithoutAValue() {
        QTemporaryDir tmp;
        AppCore core(tmp.path(), tmp.path());
        QVERIFY(core.save_setting("com.osdos.weather", "location", "Springfield, MA"));
        QVERIFY(core.save_setting("com.osdos.weather", "other_places", QStringList({ "60.0, 10.0, Oslo" })));
        WeatherBackend backend(tmp.path(), tmp.path(), &core);
        delete backend.m_nam;
        auto *network = new Network(&backend);
        backend.m_nam = network;
        const auto request = [network](const QString &part) -> Reply * {
            for (qsizetype i = network->replies.size() - 1; i >= 0; --i) {
                if (network->replies.at(i)->url().toString().contains(part))
                    return network->replies.at(i);
            }
            return nullptr;
        };
        backend.resolveLocation();
        QVERIFY(request("name=Springfield"));
        QVERIFY(request("name=Springfield")->url().toString().contains("count=100"));
        const auto springfield = [](const char *state, double lat, double lon) {
            return QJsonObject{ { "name", "Springfield" }, { "admin1", state }, { "latitude", lat }, { "longitude", lon } };
        };
        const QByteArray places = QJsonDocument(QJsonObject{ { "results", QJsonArray{
            springfield("Missouri", 37.2, -93.3), springfield("Massachusetts", 42.1, -72.6) } } }).toJson();
        request("name=Springfield")->complete(places);
        const QJsonValue none(QJsonValue::Null);
        const QJsonObject daily{
            { "time", QJsonArray{ "2026-06-21", "2026-06-22", "2026-06-23" } },
            { "temperature_2m_min", QJsonArray{ 0, none, -4 } }, { "temperature_2m_max", QJsonArray{ none, 3, 0 } },
            { "weather_code", QJsonArray{ 0, none, 3 } },
            // The first with a midnight sun, as the service says it.
            { "sunrise", QJsonArray{ "2026-06-21T00:00", "2026-06-22T00:00", none } },
            { "sunset", QJsonArray{ "2026-06-22T00:00", "2026-06-22T23:41", none } } };
        QVERIFY(request("latitude=42.1000&"));
        request("latitude=42.1000&")->complete(QJsonDocument(QJsonObject{
            { "current", QJsonObject{ { "temperature_2m", 0 }, { "relative_humidity_2m", none }, { "dew_point_2m", none },
                                      { "wind_speed_10m", 5 }, { "wind_direction_10m", none }, { "weather_code", none },
                                      { "is_day", 1 } } },
            { "daily", daily } }).toJson());
        const QVariantMap now = backend.current();
        QCOMPARE(now.value("temperature").toString(), QString("0°"));
        QCOMPARE(now.value("condition").toString(), QString("UNKNOWN"));
        QCOMPARE(now.value("iconName").toString(), QString());
        for (const char *key : { "humidity", "dewPoint", "pressure", "visibility" })
            QCOMPARE(now.value(QLatin1String(key)).toString(), QString("--"));
        QCOMPARE(now.value("wind").toString(), QString("5"));
        QStringList days;
        for (const QVariant &day : backend.forecast())
            days << day.toMap().value("lo").toString() + '/' + day.toMap().value("hi").toString() + ' '
                        + day.toMap().value("condition").toString();
        QCOMPARE(days, QStringList({ "0/-- SUNNY", "--/3 UNKNOWN", "-4/0 CLOUDY" }));
        QStringList sun;
        for (const QVariant &day : backend.almanac().value("days").toList())
            sun << day.toMap().value("sunrise").toString() + '-' + day.toMap().value("sunset").toString();
        QCOMPARE(sun, QStringList({ "NONE-NONE", "00:00-23:41" }));

        // Oslo's row, its temperature not known.
        QVERIFY(request("latitude=60.0000&"));
        request("latitude=60.0000&")->complete(R"({"current":{"temperature_2m":null,"weather_code":3,"is_day":1}})");
        const auto row = [&backend] {
            const QVariantMap place = backend.otherLocations().value(0).toMap();
            return place.value("name").toString() + ' ' + place.value("temp").toString();
        };
        QCOMPARE(row(), QString("OSLO --"));
        // Boston in its place: until its weather is in, Oslo's row stays as
        // it is, whatever Boston's station says.
        QVERIFY(core.save_setting("com.osdos.weather", "other_places", QStringList({ "42.36, -71.06, Boston" })));
        backend.onSettingChanged("com.osdos.weather", "other_places", QVariant());
        request("name=Springfield")->complete(places);
        QVERIFY(request("/points/42.3600,-71.0600"));
        request("/points/42.3600,-71.0600")->complete(QJsonDocument(QJsonObject{ { "properties", QJsonObject{
            { "observationStations", "https://api.weather.gov/gridpoints/BOX/1,1/stations" } } } }).toJson());
        request("gridpoints/BOX")->complete(QJsonDocument(QJsonObject{ { "features", QJsonArray{ QJsonObject{
            { "geometry", QJsonObject{ { "coordinates", QJsonArray{ -71.01, 42.36 } } } },
            { "properties", QJsonObject{ { "stationIdentifier", "KBOS" } } } } } } }).toJson());
        request("stations/KBOS")->complete(QJsonDocument(QJsonObject{ { "properties", QJsonObject{
            { "timestamp", QDateTime::currentDateTimeUtc().toString(Qt::ISODate) },
            { "temperature", QJsonObject{ { "value", 21 } } } } } }).toJson());
        QCOMPARE(row(), QString("OSLO --"));
        request("latitude=42.3600&")->complete(R"({"current":{"temperature_2m":15,"weather_code":3,"is_day":1}})");
        QCOMPARE(row(), QString("BOSTON 21"));
    }

    void markerFailureDoesNotArmUpdate() {
        QTemporaryDir tmp;
        UpdateManager manager(tmp.path(), tmp.path());
        QDir().mkpath(tmp.path() + "/updates/staged.json"); // deterministic open failure
        QVERIFY(!manager.writeStagedMarkers("abcd"));
        QVERIFY(QDir().rmdir(tmp.path() + "/updates/staged.json"));
        QVERIFY(manager.writeStagedMarkers("abcd"));
        manager.m_assetName = "update.tar.gz";
        QVERIFY(manager.writeStagedMarkers("abcd"));
        QDir().mkpath(tmp.path() + "/updates/staged.sha256");
        manager.applyLinux();
        QCOMPARE(manager.state(), QString("error"));
    }

    // A stage the launcher couldn't put in place (scripts/install.sh writes
    // staged.sha256.failed with why): told as the app starts, once, with
    // the stage's files gone.
    void failedStageIsReported() {
        QTemporaryDir tmp;
        const QString updates = tmp.path() + "/updates";
        QVERIFY(QDir().mkpath(updates));
        const auto write = [](const QString &path, const QByteArray &bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QVERIFY(write(updates + "/staged.sha256.failed", "the download didn't match its checksum\n"));
        QVERIFY(write(updates + "/OSD-OS-v9.9.9-linux-arm64.tar.gz", "payload"));
        {
            UpdateManager manager(tmp.path(), tmp.path());
            QCOMPARE(manager.state(), QString("error"));
            QCOMPARE(manager.errorMessage(),
                     QString("The update could not be put in place: the download didn't match its checksum."));
        }
        QVERIFY(!QFile::exists(updates + "/staged.sha256.failed"));
        QVERIFY(!QFile::exists(updates + "/OSD-OS-v9.9.9-linux-arm64.tar.gz"));
        UpdateManager again(tmp.path(), tmp.path());
        QCOMPARE(again.state(), QString("idle"));
    }

    // The room an update takes: its download and four times as much for what
    // it unpacks to, asked before it downloads and before it is handed to the
    // launcher, and told in MB. One downloaded that there is no room for
    // stays, whether the app or the launcher found that out, and is offered to
    // install again, not to download.
    void updateAsksForItsRoom() {
#if defined(Q_OS_LINUX)
        const QString running = QCoreApplication::applicationVersion();
        const auto freeSpace = UpdateManager::freeSpace;
        const QByteArray appImage = qgetenv("APPIMAGE");
        const auto restore = qScopeGuard([&] {
            QCoreApplication::setApplicationVersion(running);
            UpdateManager::freeSpace = freeSpace;
            if (!appImage.isNull())
                qputenv("APPIMAGE", appImage);
        });
        QCoreApplication::setApplicationVersion("v0.0.9");
        qunsetenv("APPIMAGE");
        qint64 free = 0;
        UpdateManager::freeSpace = [&free](const QString &) { return free; };
        // On the disk the app is on, as its data folder is on a Pi: on another
        // (a container's /tmp), each is asked for its own part alone.
        QTemporaryDir tmp(QCoreApplication::applicationDirPath() + "/room-XXXXXX");
        QVERIFY(tmp.isValid());
        const QString updates = tmp.path() + "/updates";
        const QString name = QSysInfo::currentCpuArchitecture() == QLatin1String("arm64")
                                 ? "OSD-OS-v0.1.0-linux-arm64.tar.gz" : "OSD-OS-v0.1.0-linux-x86_64.tar.gz";
        const auto release = [&name](qint64 size, const QByteArray &sha256) {
            return QJsonDocument(QJsonObject{ { "tag_name", "v0.1.0" }, { "assets", QJsonArray{ QJsonObject{
                { "name", name }, { "browser_download_url", "http://127.0.0.1:9/" + name }, { "size", size },
                { "digest", QString("sha256:" + sha256) } } } } }).toJson();
        };
        {
            UpdateManager manager(tmp.path(), tmp.path());
            manager.handleReleaseInfo(release(82000000, QByteArray(64, 'b')));
            QCOMPARE(manager.state(), QString("updateAvailable"));
            free = 409999999;
            manager.download();
            QCOMPARE(manager.state(), QString("error"));
            QCOMPARE(manager.errorMessage(),
                     QString("Not enough room for the update: it needs 410 MB free, and 409 MB are."));
            free = 410000000;
            QCOMPARE(manager.noRoom(name, 82000000, 0), QString());
            // Downloaded, it takes what it unpacks to alone.
            free = 328000000;
            QCOMPARE(manager.noRoom(name, 82000000, 82000000), QString());
            QVERIFY(!manager.noRoom(name, 82000000, 0).isEmpty());
            // An AppImage's copy beside the one running.
            free = 246000000;
            QCOMPARE(manager.noRoom("OSD-OS-linux-x86_64.AppImage", 82000000, 0), QString());
            // A disk that doesn't say is taken as it is.
            free = -1;
            QCOMPARE(manager.noRoom(name, 82000000, 0), QString());
        }
        // Downloaded and whole, the disk filled since.
        const QByteArray payload(2000000, 'p');
        const QByteArray sha256 = QCryptographicHash::hash(payload, QCryptographicHash::Sha256).toHex();
        const auto write = [](const QString &path, const QByteArray &bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QVERIFY(write(updates + "/" + name, payload));
        const auto stage = [&](UpdateManager &manager) {
            manager.m_latestVersion = "v0.1.0";
            manager.m_assetName = name;
            return manager.writeStagedMarkers(QString::fromLatin1(sha256));
        };
        {
            UpdateManager manager(tmp.path(), tmp.path());   // sweeps a tarball without its staged.json
            QVERIFY(!QFile::exists(updates + "/" + name));
            QVERIFY(write(updates + "/" + name, payload));
            QVERIFY(stage(manager));
        }
        {
            UpdateManager manager(tmp.path(), tmp.path());
            QCOMPARE(manager.state(), QString("readyToApply"));
            free = 7000000;
            manager.applyLinux();
            QCOMPARE(manager.state(), QString("error"));
            QCOMPARE(manager.errorMessage(),
                     QString("Not enough room for the update: it needs 8 MB free, and 7 MB are."));
            QVERIFY(!QFile::exists(updates + "/staged.sha256"));
            // The same release found again: ready to install, not to download.
            manager.handleReleaseInfo(release(payload.size(), sha256));
            QCOMPARE(manager.state(), QString("readyToApply"));
            // One made again under its name is another.
            manager.handleReleaseInfo(release(payload.size(), QByteArray(64, 'b')));
            QCOMPARE(manager.state(), QString("updateAvailable"));
        }
        // The launcher's word for it (scripts/install.sh), which leaves the
        // download and its staged.json.
        QVERIFY(write(updates + "/staged.sha256.failed", "not enough room (9 MB needed, 7 MB free)\n"));
        {
            UpdateManager manager(tmp.path(), tmp.path());
            QCOMPARE(manager.state(), QString("error"));
            QCOMPARE(manager.errorMessage(),
                     QString("The update could not be put in place: not enough room (9 MB needed, 7 MB free)."));
            QVERIFY(QFile::exists(updates + "/" + name));
            manager.handleReleaseInfo(release(payload.size(), sha256));
            QCOMPARE(manager.state(), QString("readyToApply"));
        }
        UpdateManager again(tmp.path(), tmp.path());
        QCOMPARE(again.state(), QString("readyToApply"));
#else
        QSKIP("The tarball is Linux's");
#endif
    }

    // Only a newer release is offered: not the release before a prerelease
    // running (which GitHub's "latest" passes over), nor the same one.
    void updateOffersOnlyNewerReleases() {
        // This build's file of a release; none for a machine it has none for.
        QVERIFY(UpdateManager::isAsset("OSD-OS-0.1.0-linux-arm64.tar.gz", "-linux-arm64.tar.gz"));
        QVERIFY(!UpdateManager::isAsset("OSD-OS-0.1.0-linux-x86_64.tar.gz", "-linux-arm64.tar.gz"));
        QVERIFY(!UpdateManager::isAsset("OSD-OS-0.1.0-macOS-arm64.dmg", QString()));
        QVERIFY(UpdateManager::isNewer("v0.1.0", "v0.0.9"));
        QVERIFY(UpdateManager::isNewer("v0.0.10", "v0.0.9"));
        QVERIFY(UpdateManager::isNewer("v0.1.0", "v0.1.0-rc.1"));
        QVERIFY(UpdateManager::isNewer("v0.1.0-rc.2", "v0.1.0-rc.1"));
        QVERIFY(UpdateManager::isNewer("v0.1.0-rc.10", "v0.1.0-rc.2"));
        QVERIFY(UpdateManager::isNewer("v0.1.0-rc.1", "v0.1.0-beta.3"));
        // Tags without a dot (v1.0.0-rc1), as BUILDING.md writes them.
        QVERIFY(UpdateManager::isNewer("v1.0.0-rc10", "v1.0.0-rc9"));
        QVERIFY(!UpdateManager::isNewer("v1.0.0-rc9", "v1.0.0-rc10"));
        QVERIFY(UpdateManager::isNewer("v1.0.0-rc1", "v1.0.0-beta12"));
        QVERIFY(!UpdateManager::isNewer("v1.0.0-rc2", "v1.0.0-rc2"));
        QVERIFY(!UpdateManager::isNewer("v0.0.9", "v0.1.0-rc.1"));
        QVERIFY(!UpdateManager::isNewer("v0.1.0-rc.1", "v0.1.0"));
        QVERIFY(!UpdateManager::isNewer("v0.0.9", "v0.0.9"));
        QVERIFY(!UpdateManager::isNewer("nightly", "v0.0.9"));
        QVERIFY(UpdateManager::isNewer("v0.0.9", "dev"));
        // A build of commits after a tag, as git describe names it (a
        // locally built AppImage's): after that release, before the next.
        QVERIFY(!UpdateManager::isNewer("v0.0.43", "v0.0.43-12-g1a2b3c4"));
        QVERIFY(!UpdateManager::isNewer("v0.0.42", "v0.0.43-12-g1a2b3c4"));
        QVERIFY(UpdateManager::isNewer("v0.0.44", "v0.0.43-12-g1a2b3c4"));
        QVERIFY(!UpdateManager::isNewer("v0.1.0-rc.1", "v0.1.0-rc.1-3-gabcdef0"));
        QVERIFY(UpdateManager::isNewer("v0.1.0-rc.2", "v0.1.0-rc.1-3-gabcdef0"));
        QVERIFY(UpdateManager::isNewer("v0.1.0", "v0.1.0-rc.1-3-gabcdef0"));
        QTemporaryDir tmp;
        UpdateManager manager(tmp.path(), tmp.path());
        const QString running = QCoreApplication::applicationVersion();
        QCoreApplication::setApplicationVersion("v0.1.0-rc.1");
        manager.handleReleaseInfo(R"({"tag_name": "v0.0.9", "assets": []})");
        QCOMPARE(manager.state(), QString("upToDate"));
        QCoreApplication::setApplicationVersion(running);
    }

    // GitHub's API refusing (its hourly limit, shared by everything behind an
    // address) or not answering: the website's copy of the record is asked,
    // whose files are GitHub's own of that release or none. When neither
    // answers, what GitHub said is told; one that has no release isn't asked
    // about elsewhere.
    void updateAsksTheWebsiteWhenGitHubRefuses() {
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
        const auto record = [](const QString &files) {
            QJsonArray assets;
            for (const QString name : { "OSD-OS-v0.1.0-linux-arm64.tar.gz", "OSD-OS-v0.1.0-linux-x86_64.tar.gz",
                                        "OSD-OS-v0.1.0-macOS-arm64.dmg", "OSD-OS-linux-x86_64.AppImage" })
                assets.append(QJsonObject{ { "name", name }, { "browser_download_url", files + name }, { "size", 20 },
                                           { "digest", "sha256:" + QString(64, 'b') } });
            return QJsonDocument(QJsonObject{ { "tag_name", "v0.1.0" }, { "body", "Notes" }, { "assets", assets } }).toJson();
        };
        const QString files = QStringLiteral("https://github.com/mehmetraif/OSD-OS/releases/download/v0.1.0/");
        const QHash<QByteArray, QPair<QByteArray, QByteArray>> pages{
            { "/limit", { "403 Forbidden", R"({"message": "API rate limit exceeded"})" } },
            { "/busy", { "429 Too Many Requests", "" } },
            { "/broken", { "502 Bad Gateway", "" } },
            { "/github", { "200 OK", record(QStringLiteral("https://x/")) } },
            { "/copy", { "200 OK", record(files) } },
            { "/elsewhere", { "200 OK", record(QStringLiteral("https://x/")) } },
            { "/other-release", { "200 OK", record(QString(files).replace("v0.1.0", "v0.0.1")) } } };
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        QByteArrayList asked;
        connect(&server, &QTcpServer::newConnection, &server, [&] {
            QTcpSocket *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket] {
                const QByteArray path = socket->readAll().split(' ').value(1);
                asked << path;
                const auto [status, body] = pages.value(path, { "404 Not Found", "" });
                socket->write("HTTP/1.1 " + status + "\r\nContent-Length: " + QByteArray::number(body.size())
                              + "\r\nConnection: close\r\n\r\n" + body);
                socket->disconnectFromHost();
            });
        });
        const QString base = QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort());
        const QString running = QCoreApplication::applicationVersion();
        const auto restore = qScopeGuard([&running] { QCoreApplication::setApplicationVersion(running); });
        QCoreApplication::setApplicationVersion("v0.0.9");

        const QString available = "updateAvailable", error = "error";
        const QString limit = "GitHub rate limit reached — try again later.";
        const struct { QByteArrayList feeds; QByteArrayList asks; QString state; QString message; } cases[] = {
            { { "/github", "/copy" }, { "/github" }, available, "" },
            { { "/limit", "/copy" }, { "/limit", "/copy" }, available, "" },
            { { "/busy", "/copy" }, { "/busy", "/copy" }, available, "" },
            { { "/broken", "/copy" }, { "/broken", "/copy" }, available, "" },
            { { "/limit", "/none" }, { "/limit", "/none" }, error, limit },
            { { "/limit", "/broken" }, { "/limit", "/broken" }, error, limit },
            { { "/none", "/copy" }, { "/none" }, error, "No releases found." },
            { { "/limit" }, { "/limit" }, error, limit },
            { { "/limit", "/elsewhere" }, { "/limit", "/elsewhere" }, error, "Release v0.1.0 has no package for this platform." },
            { { "/limit", "/other-release" }, { "/limit", "/other-release" }, error,
              "Release v0.1.0 has no package for this platform." },
        };
        for (const auto &c : cases) {
            QTemporaryDir tmp;
            UpdateManager manager(tmp.path(), tmp.path());
            QCOMPARE(manager.m_feeds.size(), 2);   // GitHub's, then the website's
            QVERIFY(manager.m_feeds.at(0).startsWith("https://api.github.com/"));
            QCOMPARE(manager.m_feeds.at(1), QString("https://osdos.tv/release.json"));
            manager.m_feeds.clear();
            for (const QByteArray &path : c.feeds)
                manager.m_feeds << base + path;
            asked.clear();
            manager.checkForUpdates();
            QCOMPARE(manager.state(), QString("checking"));
            QTRY_VERIFY(manager.state() != "checking");
            QCOMPARE(asked, c.asks);
            QCOMPARE(manager.state(), c.state);
            QCOMPARE(manager.errorMessage(), c.message);
            if (c.state == available) {
                QCOMPARE(manager.latestVersion(), QString("v0.1.0"));
                QCOMPARE(manager.releaseNotes(), QString("Notes"));
                QCOMPARE(manager.m_expectedSha256, QString(64, 'b'));
            }
        }
#else
        QSKIP("This system's packages are named rather than downloaded");
#endif
    }

    // A release's name becomes part of a file's name and of an address: one
    // that isn't a version's is no release, a package with a path in its name
    // isn't taken, nor one GitHub's record or the website's has no SHA-256 for.
    void updateTakesAReleaseByItsName() {
#if defined(Q_OS_LINUX) || defined(Q_OS_MACOS)
        const QString running = QCoreApplication::applicationVersion();
        const auto restore = qScopeGuard([&running] { QCoreApplication::setApplicationVersion(running); });
        QCoreApplication::setApplicationVersion("v0.0.9");
        const auto state = [](const QString &tag, const QString &prefix, const QString &digest, bool copy) {
            QTemporaryDir tmp;
            UpdateManager manager(tmp.path(), tmp.path());
            QJsonArray assets;
            for (const QString name : { "-linux-arm64.tar.gz", "-linux-x86_64.tar.gz", "-macOS-arm64.dmg" })
                assets.append(QJsonObject{ { "name", prefix + name }, { "size", 20 }, { "digest", digest },
                                           { "browser_download_url",
                                             "https://github.com/mehmetraif/OSD-OS/releases/download/" + tag + '/' + prefix + name } });
            manager.handleReleaseInfo(
                QJsonDocument(QJsonObject{ { "tag_name", tag }, { "assets", assets } }).toJson(), copy);
            return manager.state();
        };
        const QString available = "updateAvailable", error = "error", digest = "sha256:" + QString(64, 'b');
        for (const char *tag : { "v0.1.0", "0.1.0", "v1.2", "v0.1.0-rc.1", "v0.1.0-beta-2" })
            QCOMPARE(state(tag, "OSD-OS", digest, true), available);
        for (const char *tag : { "", "latest", "v0.1.0/../../../../evil/OSD-OS/releases/download/v9", "v0.1.0/x", "../v0.1.0",
                                 "v0.1.0 ", "v0.1.0?x", "v0.1.0#x", "v0.1.0%2f..", "v0.1.0-", "v0.1.0\n" })
            QCOMPARE(state(tag, "OSD-OS", digest, true), error);
        for (const char *prefix : { "../OSD-OS", "a/OSD-OS", "a\\OSD-OS", ".OSD-OS", "OSD OS" })
            QCOMPARE(state("v0.1.0", prefix, digest, false), error);
        for (const bool copy : { false, true })
            QCOMPARE(state("v0.1.0", "OSD-OS", QString(), copy), error);
#else
        QSKIP("This system's packages are named rather than downloaded");
#endif
    }

    // The package for this platform is picked by its name's ending, with
    // the SHA-256 GitHub keeps for it; a release without one isn't taken.
    void updateTakesTheAssetsDigest() {
        QCOMPARE(UpdateManager::assetDigest("sha256:" + QString(64, 'a')), QString(64, 'a'));
        QCOMPARE(UpdateManager::assetDigest("sha256:" + QString(64, 'A')), QString(64, 'a'));
        QCOMPARE(UpdateManager::assetDigest("sha256:" + QString(63, 'a')), QString());
        QCOMPARE(UpdateManager::assetDigest("sha256:" + QString(64, 'g')), QString());
        QCOMPARE(UpdateManager::assetDigest("sha512:" + QString(64, 'a')), QString());
        QCOMPARE(UpdateManager::assetDigest(QString(64, 'a')), QString());
        QCOMPARE(UpdateManager::assetDigest(QString()), QString());
        QTemporaryDir tmp;
        UpdateManager manager(tmp.path(), tmp.path());
        const QString running = QCoreApplication::applicationVersion();
        QCoreApplication::setApplicationVersion("v0.0.9");
        const QString sha = QString(64, 'b');
        // A release as GitHub's API gives it: each package with its digest,
        // or without one.
        const auto release = [](const QString &digest) {
            QJsonArray assets;
            const auto asset = [&assets, &digest](const QString &name, int size, bool digested) {
                QJsonObject file{ { "name", name }, { "browser_download_url", "https://x/" + name }, { "size", size } };
                if (digested)
                    file.insert("digest", digest);
                assets.append(file);
            };
            asset("install.sh", 10, true);
            asset("OSD-OS-v0.1.0-linux-arm64.tar.gz", 20, !digest.isEmpty());
            asset("OSD-OS-v0.1.0-linux-x86_64.tar.gz", 25, !digest.isEmpty());
            asset("OSD-OS-v0.1.0-macOS-arm64.dmg", 30, !digest.isEmpty());
            asset("OSD-OS-linux-x86_64.AppImage", 40, !digest.isEmpty());
            asset("OSD-OS-v0.1.0-windows-x64.zip", 50, !digest.isEmpty());
            return QJsonDocument(QJsonObject{ { "tag_name", "v0.1.0" }, { "assets", assets } }).toJson();
        };
        manager.handleReleaseInfo(release("sha256:" + sha));
#if defined(Q_OS_WIN) || (defined(Q_OS_BSD4) && !defined(Q_OS_DARWIN))
        // Windows' zip is named for a download by hand, not taken; the BSDs
        // have no package among a release's files, and the newer version is
        // named.
        QCOMPARE(manager.state(), QString("error"));
        QVERIFY2(manager.errorMessage().contains("v0.1.0"), qPrintable(manager.errorMessage()));
#if defined(Q_OS_WIN)
        QVERIFY2(manager.errorMessage().contains("OSD-OS-v0.1.0-windows-x64.zip"), qPrintable(manager.errorMessage()));
#endif
        QVERIFY(manager.m_assetName.isEmpty());
#else
        QCOMPARE(manager.state(), QString("updateAvailable"));
        QVERIFY2(manager.m_assetName.startsWith("OSD-OS-"), qPrintable(manager.m_assetName));
        QCOMPARE(manager.m_expectedSha256, sha);
#endif
        // One that can't be checked is never offered.
        manager.handleReleaseInfo(release(QString()));
        QCOMPARE(manager.state(), QString("error"));
#if !defined(Q_OS_BSD4) || defined(Q_OS_DARWIN)
        QVERIFY2(manager.errorMessage().contains("can't be checked"), qPrintable(manager.errorMessage()));
#endif
        QVERIFY(manager.m_assetUrl.isEmpty());
#if defined(Q_OS_LINUX)
        // Each arch's tarball, for an install of install.sh's (a Pi's, a
        // PC's); x86_64's AppImage only for an AppImage running.
        const QByteArray appImage = qgetenv("APPIMAGE");
        qunsetenv("APPIMAGE");
        manager.handleReleaseInfo(release("sha256:" + sha));
        const bool arm = QSysInfo::currentCpuArchitecture() == QLatin1String("arm64");
        QCOMPARE(manager.m_assetName, arm ? QString("OSD-OS-v0.1.0-linux-arm64.tar.gz")
                                          : QString("OSD-OS-v0.1.0-linux-x86_64.tar.gz"));
        qputenv("APPIMAGE", QFile::encodeName(tmp.filePath("OSD-OS-linux-x86_64.AppImage")));
        manager.handleReleaseInfo(release("sha256:" + sha));
        QCOMPARE(manager.m_assetName, arm ? QString("OSD-OS-v0.1.0-linux-arm64.tar.gz")
                                          : QString("OSD-OS-linux-x86_64.AppImage"));
        if (appImage.isNull())
            qunsetenv("APPIMAGE");
        else
            qputenv("APPIMAGE", appImage);
#endif
        QCoreApplication::setApplicationVersion(running);
    }

#ifdef Q_OS_UNIX
    // A helper process (Weather's or Ambient's audio) is ended without the
    // app's thread waiting for it: asked to end, killed after the grace if it
    // won't, and the caller told once it has gone, when the card is free.
    void processEndedWithoutWaiting() {
        QObject context;
        int gone = 0;
        auto *stubborn = new QProcess(&context);
        stubborn->start(QStringLiteral("/bin/sh"), { QStringLiteral("-c"), QStringLiteral("trap '' TERM; sleep 5") });
        QVERIFY(stubborn->waitForStarted());
        QTest::qWait(150);      // the trap is set
        QElapsedTimer timer;
        timer.start();
        endProcessLater(stubborn, &context, [&gone]() { ++gone; }, 300);
        QVERIFY2(timer.elapsed() < 100, "the call returned at once");
        QCOMPARE(gone, 0);
        QTRY_COMPARE_WITH_TIMEOUT(gone, 1, 3000);
        QVERIFY2(timer.elapsed() >= 250, "killed after the grace, not before");

        auto *willing = new QProcess(&context);
        willing->start(QStringLiteral("/bin/sleep"), { QStringLiteral("5") });
        QVERIFY(willing->waitForStarted());
        timer.restart();
        endProcessLater(willing, &context, [&gone]() { ++gone; }, 2000);
        QTRY_COMPARE_WITH_TIMEOUT(gone, 2, 1500);
        QVERIFY2(timer.elapsed() < 1500, "gone as asked, without the kill");
    }

    // An AppImage's update put in place (UpdateManager::replaceAppImage): the
    // new image whole under the name of the one in use, able to run, that
    // one kept beside it as .bak, and nothing else left there; a new image
    // that can't be copied beside it leaves the one in use as it was. And as
    // the app starts (settleAppImage): the backup of an image that launched
    // is swept, with the copy an update was cut short on, and the backup of
    // an image that is gone is put back under its name, before the app says
    // whether it can update itself.
    void appImageReplacedWholeOrNotAtAll() {
        QTemporaryDir tmp;
        const QString image = tmp.path() + "/OSD-OS.AppImage", staged = tmp.path() + "/staged.AppImage";
        const auto write = [](const QString &path, const QByteArray &data) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        // Longer than one block of the copy, and no multiple of it.
        const QByteArray newer(3 * 1024 * 1024 + 17, 'n');
        QVERIFY(write(image, "old") && write(staged, newer));
        // Left by an update before, and by one cut short.
        QVERIFY(write(image + ".bak", "older") && write(image + ".new", "half"));
        QCOMPARE(UpdateManager::replaceAppImage(staged, image), QString());
        QCOMPARE(contents(image), newer);
        QVERIFY(QFileInfo(image).isExecutable());
        QCOMPARE(contents(image + ".bak"), QByteArray("old"));
        QVERIFY(!QFileInfo::exists(image + ".new"));
        QCOMPARE(contents(staged), newer);

        QVERIFY(write(image + ".new", "half"));
        UpdateManager::settleAppImage(image);
        QCOMPARE(contents(image), newer);
        QVERIFY(!QFileInfo::exists(image + ".bak"));
        QVERIFY(!QFileInfo::exists(image + ".new"));

        // No room for the copy's name (a folder that isn't empty has it), or
        // no staged image to copy.
        QVERIFY(QDir().mkpath(image + ".new/held"));
        QVERIFY(write(staged, "newest"));
        QVERIFY(!UpdateManager::replaceAppImage(staged, image).isEmpty());
        QCOMPARE(contents(image), newer);
        QVERIFY(!QFileInfo::exists(image + ".bak"));
        QVERIFY(QDir(image + ".new").removeRecursively());
        QVERIFY(!UpdateManager::replaceAppImage(tmp.path() + "/missing", image).isEmpty());
        QCOMPARE(contents(image), newer);
        QVERIFY(!QFileInfo::exists(image + ".bak"));
        QVERIFY(!QFileInfo::exists(image + ".new"));

        // The image gone, its backup all there is of it, as the app starts.
        QVERIFY(QFile::rename(image, image + ".bak"));
        const QByteArray appImage = qgetenv("APPIMAGE");
        const bool appImageSet = qEnvironmentVariableIsSet("APPIMAGE");
        qputenv("APPIMAGE", image.toUtf8());
        const auto restore = qScopeGuard([appImage, appImageSet] {
            if (appImageSet) qputenv("APPIMAGE", appImage); else qunsetenv("APPIMAGE");
        });
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("OSD-OS\\.AppImage was gone: put back from its backup"));
        UpdateManager manager(tmp.path(), tmp.path() + "/data");
        QCOMPARE(contents(image), newer);
        QVERIFY(QFileInfo(image).isExecutable());
        QVERIFY(!QFileInfo::exists(image + ".bak"));
#ifndef Q_OS_MAC
        QVERIFY(manager.canApply());
#endif
    }

    // An AppImage's update applied (Apply & Restart): the staged image
    // checked against its hash and put in place off the app's thread, the
    // page on applying meanwhile. One changed since its download is dropped,
    // the image in use as it was. Where the helper that starts the app again
    // can't be written (the updates folder full or read-only), the app stays
    // open on an error that says so, the new image in place, rather than
    // quitting with nothing to start it again.
    void appImageAppliedOffTheAppsThread() {
#ifdef Q_OS_MAC
        QSKIP("macOS updates through its disk image");
#else
        QTemporaryDir tmp;
        const QString image = tmp.path() + "/OSD-OS.AppImage", data = tmp.path() + "/data";
        const auto write = [](const QString &path, const QByteArray &bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QVERIFY(write(image, "old"));
        // Desktop Mode, where the app starts itself again.
        const QByteArray appImage = qgetenv("APPIMAGE"), steam = qgetenv("SteamGamepadUI"),
                         gamescope = qgetenv("GAMESCOPE_WAYLAND_DISPLAY");
        const bool appImageSet = qEnvironmentVariableIsSet("APPIMAGE"), steamSet = qEnvironmentVariableIsSet("SteamGamepadUI"),
                   gamescopeSet = qEnvironmentVariableIsSet("GAMESCOPE_WAYLAND_DISPLAY");
        const auto restore = qScopeGuard([=] {
            if (appImageSet) qputenv("APPIMAGE", appImage); else qunsetenv("APPIMAGE");
            if (steamSet) qputenv("SteamGamepadUI", steam); else qunsetenv("SteamGamepadUI");
            if (gamescopeSet) qputenv("GAMESCOPE_WAYLAND_DISPLAY", gamescope); else qunsetenv("GAMESCOPE_WAYLAND_DISPLAY");
        });
        qputenv("APPIMAGE", image.toUtf8());
        qunsetenv("SteamGamepadUI");
        qunsetenv("GAMESCOPE_WAYLAND_DISPLAY");
        UpdateManager manager(tmp.path(), data);
        QVERIFY(manager.canApply());
        // Longer than one block of the copy.
        const QByteArray newer(3 * 1024 * 1024 + 17, 'n');
        const QString staged = data + "/updates/OSD-OS-linux-x86_64.AppImage";
        const auto stage = [&](const QByteArray &hashed) {
            manager.m_latestVersion = "v9.9.9";
            manager.m_assetName = QFileInfo(staged).fileName();
            QVERIFY(write(staged, newer));
            QVERIFY(manager.writeStagedMarkers(QCryptographicHash::hash(hashed, QCryptographicHash::Sha256).toHex()));
            manager.setState("readyToApply");
        };

        stage("something else");
        manager.applyAndRestart();
        QCOMPARE(manager.state(), QString("applying"));
        QTRY_COMPARE(manager.state(), QString("error"));
        QVERIFY2(manager.errorMessage().contains("invalid"), qPrintable(manager.errorMessage()));
        QCOMPARE(contents(image), QByteArray("old"));
        QVERIFY(!QFileInfo::exists(staged));
        QVERIFY(!QFileInfo::exists(data + "/updates/staged.json"));

        // The helper's name taken (a folder that isn't empty has it), which
        // refuses it as a full or read-only folder would, root or not.
        stage(newer);
        QVERIFY(QDir().mkpath(data + "/updates/apply-appimage.sh/held"));
        manager.applyAndRestart();
        QCOMPARE(manager.state(), QString("applying"));
        QTRY_COMPARE(manager.state(), QString("error"));
        QVERIFY2(manager.errorMessage().contains("open it again"), qPrintable(manager.errorMessage()));
        QCOMPARE(contents(image), newer);
        QVERIFY(QFileInfo(image).isExecutable());
        QVERIFY(!QFileInfo::exists(staged));
        QVERIFY(!QFileInfo::exists(data + "/updates/staged.json"));
#endif
    }

    // The helper an update starts as the app quits (launchHelper()): written
    // whole to the updates folder, able to run, and started apart with its
    // arguments; one that can't be written leaves the error state with what
    // to tell the user, and starts nothing.
    void updateHelperWrittenAndStarted() {
        // The helpers are for the systems an update is put in place on, the
        // AppImage's Linux and macOS, which both have /bin/bash; FreeBSD and
        // OpenBSD update through their packages, and have no /bin/bash.
        if (!QFileInfo::exists(QStringLiteral("/bin/bash")))
            QSKIP("An update's helpers run on Linux and macOS, where /bin/bash is");
        QTemporaryDir tmp;
        UpdateManager manager(tmp.path(), tmp.path());
        const QString ran = tmp.path() + "/ran";
        const char script[] = "#!/bin/bash\necho \"$1 $2\" > \"$3\"\n";
        QVERIFY(manager.launchHelper("helper.sh", script, { "one", "two", ran }, "Not started."));
        QTRY_COMPARE(contents(ran), QByteArray("one two\n"));
        QVERIFY(QFileInfo(tmp.path() + "/updates/helper.sh").isExecutable());
        QCOMPARE(manager.state(), QString("idle"));

        QVERIFY(QFile::remove(ran));
        QVERIFY(QFile::remove(tmp.path() + "/updates/helper.sh"));
        QVERIFY(QDir().mkpath(tmp.path() + "/updates/helper.sh/held"));
        QVERIFY(!manager.launchHelper("helper.sh", script, { "one", "two", ran }, "Not started."));
        QCOMPARE(manager.state(), QString("error"));
        QCOMPARE(manager.errorMessage(), QString("Not started."));
        QTest::qWait(200);
        QVERIFY(!QFileInfo::exists(ran));
    }
#endif

    // A new build's QML compiled ahead once the menus are idle (QmlWarmUp),
    // by a stand-in for `osdos --compile-qml` that notes each start, its
    // niceness, and its end: started once for a build, at the lowest
    // priority, and the build kept as compiled, so that the next run starts
    // nothing; a build changed since (its Main.qml) compiled again. While
    // something is busy nothing starts, and one under way is stopped and
    // started again once it isn't. One that fails or takes too long is given
    // up on for the run, the build not kept: the next run tries again.
    void qmlOfANewBuildCompiledAheadOnce() {
#ifndef Q_OS_UNIX
        QSKIP("The stand-in for the compile is a shell script");
#else
        QTemporaryDir tmp;
        QVERIFY(tmp.isValid());
        const QString log = tmp.path() + "/log";
        const QString compile = tmp.path() + "/compile";
        writeFileAtomically(compile, QStringLiteral(
            "#!/bin/sh\n"
            "echo \"start $1 $(cut -d' ' -f19 /proc/$$/stat 2>/dev/null)\" >> '%1'\n"
            "[ -n \"$SLOW\" ] && sleep \"$SLOW\"\n"
            "echo end >> '%1'\n"
            "echo 'osdos: 3 QML file(s) compiled'\n"
            "exit ${CODE:-0}\n").arg(log).toUtf8());
        QVERIFY(QFile::setPermissions(compile, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        const QString app = tmp.path() + "/app";
        QVERIFY(QDir().mkpath(app));
        writeFileAtomically(app + "/Main.qml", "import QtQuick\nItem {}\n");
        const QString marker = tmp.path() + "/cache/qmlcache-built.json";
        const auto lines = [&log](const char *word) {
            const QList<QByteArray> all = contents(log).split('\n');
            return int(std::count_if(all.cbegin(), all.cend(), [word](const QByteArray &l) { return l.startsWith(word); }));
        };
        const auto warmUp = [&](QmlWarmUp &w) {
            w.setPollMs(50);
            w.setTimeoutMs(10000);
        };
        const QString stamp = QmlWarmUp::stamp(compile, app);

        {
            QmlWarmUp w(compile, { "--compile-qml" }, marker, stamp);
            warmUp(w);
            QSignalSpy finished(&w, &QmlWarmUp::finished);
            w.start(0);
            QTRY_COMPARE(finished.count(), 1);
            QCOMPARE(finished.first().first().toBool(), true);
            QCOMPARE(lines("start"), 1);
            QCOMPARE(lines("end"), 1);
            QVERIFY2(contents(log).startsWith("start --compile-qml"), contents(log).constData());
#ifdef Q_OS_LINUX
            QVERIFY2(contents(log).startsWith("start --compile-qml 19\n"), contents(log).constData());
#endif
            QVERIFY(QmlWarmUp::built(marker, stamp));
        }
        // The next run: nothing.
        {
            QmlWarmUp w(compile, { "--compile-qml" }, marker, stamp);
            warmUp(w);
            QSignalSpy finished(&w, &QmlWarmUp::finished);
            w.start(0);
            QTest::qWait(300);
            QCOMPARE(lines("start"), 1);
            QCOMPARE(finished.count(), 0);
        }
        // Main.qml changed (an update's files): compiled again.
        {
            QFile main(app + "/Main.qml");
            QVERIFY(main.open(QIODevice::ReadWrite));
            QVERIFY(main.setFileTime(QDateTime::currentDateTime().addSecs(60), QFileDevice::FileModificationTime));
        }
        const QString changed = QmlWarmUp::stamp(compile, app);
        QVERIFY(changed != stamp);
        QVERIFY(!QmlWarmUp::built(marker, changed));

        // Busy: nothing; then a start, stopped when busy again, started
        // again once idle, compiled.
        bool busy = true;
        qputenv("SLOW", "1");
        {
            QmlWarmUp w(compile, { "--compile-qml" }, marker, changed);
            warmUp(w);
            w.setBusy([&busy] { return busy; });
            QSignalSpy finished(&w, &QmlWarmUp::finished);
            w.start(0);
            QTest::qWait(300);
            QCOMPARE(lines("start"), 1);
            busy = false;
            QTRY_COMPARE(lines("start"), 2);
            busy = true;
            QTRY_VERIFY(!w.running());
            QTest::qWait(1500);
            QCOMPARE(lines("end"), 1);  // stopped before its end
            QCOMPARE(finished.count(), 0);
            QVERIFY(!QmlWarmUp::built(marker, changed));
            busy = false;
            QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 5000);
            QCOMPARE(finished.first().first().toBool(), true);
            QCOMPARE(lines("start"), 3);
            QCOMPARE(lines("end"), 2);
            QVERIFY(QmlWarmUp::built(marker, changed));
        }
        qunsetenv("SLOW");

        // Failed, or too long: given up on for the run, nothing kept.
        QVERIFY(QFile::remove(marker));
        qputenv("CODE", "1");
        {
            QmlWarmUp w(compile, { "--compile-qml" }, marker, changed);
            warmUp(w);
            QSignalSpy finished(&w, &QmlWarmUp::finished);
            w.start(0);
            QTRY_COMPARE(finished.count(), 1);
            QCOMPARE(finished.first().first().toBool(), false);
            QVERIFY(!QFileInfo::exists(marker));
            QTest::qWait(200);
            QCOMPARE(lines("start"), 4);
        }
        qunsetenv("CODE");
        qputenv("SLOW", "5");
        {
            QmlWarmUp w(compile, { "--compile-qml" }, marker, changed);
            warmUp(w);
            w.setTimeoutMs(300);
            QSignalSpy finished(&w, &QmlWarmUp::finished);
            w.start(0);
            QTRY_COMPARE(finished.count(), 1);
            QCOMPARE(finished.first().first().toBool(), false);
            QVERIFY(!w.running());
            QVERIFY(!QFileInfo::exists(marker));
        }
        qunsetenv("SLOW");
        // A program that isn't there: given up on, nothing else.
        {
            QmlWarmUp w(tmp.path() + "/none", { "--compile-qml" }, marker, changed);
            warmUp(w);
            QSignalSpy finished(&w, &QmlWarmUp::finished);
            w.start(0);
            QTRY_COMPARE(finished.count(), 1);
            QCOMPARE(finished.first().first().toBool(), false);
        }
#endif
    }

    // The files made for a run and handed to mpv (util/RuntimeFiles.h) go in
    // a folder of the user's own: the session's run-time folder; where that
    // one isn't theirs alone, Qt's stand-in for it under the temp folder,
    // made again when it is taken away; and where that can't be had either,
    // a folder made for this run, kept for the rest of it.
    void runFilesGoInAFolderOfTheUsersOwn() {
#if defined(Q_OS_UNIX) && !defined(Q_OS_DARWIN)
        const QByteArray xdg = qgetenv("XDG_RUNTIME_DIR"), tmpdir = qgetenv("TMPDIR");
        const bool xdgSet = qEnvironmentVariableIsSet("XDG_RUNTIME_DIR"), tmpSet = qEnvironmentVariableIsSet("TMPDIR");
        const auto restore = qScopeGuard([xdg, tmpdir, xdgSet, tmpSet] {
            if (xdgSet) qputenv("XDG_RUNTIME_DIR", xdg); else qunsetenv("XDG_RUNTIME_DIR");
            if (tmpSet) qputenv("TMPDIR", tmpdir); else qunsetenv("TMPDIR");
        });
        // Each its owner's alone, as they are made.
        QTemporaryDir session, temp, shared;
        QVERIFY(session.isValid() && temp.isValid() && shared.isValid());
        const QString tempPath = QFileInfo(temp.path()).canonicalFilePath();
        qputenv("TMPDIR", tempPath.toUtf8());
        qputenv("XDG_RUNTIME_DIR", session.path().toUtf8());
        QCOMPARE(runtimefiles::dir(), session.path());
        QCOMPARE(runtimefiles::path("osdos-mpv.log"), session.path() + "/osdos-mpv.log");

        // A session's folder that others can open isn't taken.
        QVERIFY(QFile::setPermissions(shared.path(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                                                   | QFile::ReadGroup | QFile::ExeGroup | QFile::ReadOther | QFile::ExeOther));
        qputenv("XDG_RUNTIME_DIR", shared.path().toUtf8());
        const QString standIn = runtimefiles::dir();
        QVERIFY2(standIn.startsWith(tempPath + "/runtime-"), qPrintable(standIn));
        QVERIFY(runtimefiles::ownAlone(standIn));
        // Taken away, as a temp cleaner does: made again.
        QVERIFY(QDir().rmdir(standIn));
        QCOMPARE(runtimefiles::dir(), standIn);
        QVERIFY(runtimefiles::ownAlone(standIn));

        // Its name taken by something else.
        QVERIFY(QDir().rmdir(standIn));
        QFile taken(standIn);
        QVERIFY(taken.open(QIODevice::WriteOnly));
        taken.close();
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("^\\[RuntimeFiles\\] No run-time folder of the user's own"));
        const QString thisRun = runtimefiles::dir();
        QVERIFY2(thisRun.startsWith(tempPath + "/osdos-"), qPrintable(thisRun));
        QVERIFY(runtimefiles::ownAlone(thisRun));
        QCOMPARE(runtimefiles::dir(), thisRun);
#else
        QSKIP("The temp folder is the user's own here, and the files stay in it.");
#endif
    }

    // A download the network dropped ends with the error a cancel has (the
    // transfer's timeout): it is a failure, with its reason, and only the
    // user's own cancel goes back to the offer in silence.
    void updateDownloadStalledIsNotACancel() {
        QTemporaryDir tmp;
        UpdateManager manager(tmp.path(), tmp.path());
        const auto ended = [&manager](bool byUser) {
            auto *reply = new EndedReply(QNetworkRequest(QUrl("https://x/package")), &manager);
            manager.m_downloadReply = reply;
            manager.m_downloadCancelled = false;
            if (byUser)
                manager.cancelDownload();
            reply->end();
            manager.finishDownload();
        };
        ended(false);
        QCOMPARE(manager.state(), QString("error"));
        QVERIFY2(manager.errorMessage().contains("stalled"), qPrintable(manager.errorMessage()));
        ended(true);
        QCOMPARE(manager.state(), QString("updateAvailable"));
    }

    // An update's download cut short goes on from where it was, by the same
    // app and by one started again, with the whole checked at the end; what
    // came of one for another release, or can't be gone on with, goes as the
    // app starts, and one that isn't the file GitHub has goes at once.
    void updateDownloadGoesOn() {
        const QString running = QCoreApplication::applicationVersion();
        const auto restore = qScopeGuard([&running] { QCoreApplication::setApplicationVersion(running); });
        QCoreApplication::setApplicationVersion("v0.0.9");
        QTemporaryDir tmp;
        const QString updates = tmp.path() + "/updates";
        RangeServer server;
        for (int i = 0; server.body.size() < 1024 * 1024; ++i)
            server.body += QByteArray::number(i) + '\n';
        const qint64 half = server.body.size() / 2;
        const QByteArray rest = "bytes=" + QByteArray::number(half) + '-';
        const QString name = "OSD-OS-v0.1.0-linux-arm64.tar.gz";
        const QString part = updates + "/" + name + ".part";
        const auto offered = [&](UpdateManager &manager, const QByteArray &sha256) {
            manager.m_latestVersion = "v0.1.0";
            manager.m_assetName = name;
            manager.m_assetUrl = server.url("/releases/download/v0.1.0/" + name).toString();
            manager.m_assetSize = server.body.size();
            manager.m_expectedSha256 = QString::fromLatin1(sha256);
            manager.m_state = "updateAvailable";
            manager.download();
        };
        const QByteArray sha256 = QCryptographicHash::hash(server.body, QCryptographicHash::Sha256).toHex();
        {
            UpdateManager manager(tmp.path(), tmp.path());
            server.breaksOff = half;
            offered(manager, sha256);
            QTRY_COMPARE(manager.state(), QString("error"));
            QVERIFY2(manager.errorMessage().endsWith(" The next try goes on from 50%."), qPrintable(manager.errorMessage()));
            QCOMPARE(QFileInfo(part).size(), half);
            // Another's: gone once this one downloads, and as the app starts.
            QFile other(updates + "/OSD-OS-v0.0.8-linux-arm64.tar.gz.part");
            QVERIFY(other.open(QIODevice::WriteOnly) && other.write("half") == 4);
        }
        {
            UpdateManager manager(tmp.path(), tmp.path());
            QCOMPARE(QDir(updates).entryList(QDir::Files), QStringList({ name + ".part", name + ".part.from" }));
            server.breaksOff = -1;
            server.asked.clear();
            QList<qreal> progress;
            connect(&manager, &UpdateManager::progressChanged, this, [&] { progress << manager.downloadProgress(); });
            offered(manager, sha256);
            QTRY_COMPARE(manager.state(), QString("readyToApply"));
            QCOMPARE(server.asked, QList<QByteArray>{ rest });
            QVERIFY(progress.size() >= 2 && progress.at(1) >= 0.5);
            QCOMPARE(QDir(updates).entryList(QDir::Files), QStringList({ name, "staged.json" }));
            QFile whole(updates + "/" + name);
            QVERIFY(whole.open(QIODevice::ReadOnly));
            QCOMPARE(whole.readAll(), server.body);
            QCOMPARE(manager.readStaged().value("sha256").toString(), QString::fromLatin1(sha256));
        }
        {
            // What came is not of the release's file: from the start the next
            // time, not on from there.
            UpdateManager manager(tmp.path(), tmp.path());
            server.breaksOff = half;
            offered(manager, QByteArray(64, 'b'));
            QTRY_COMPARE(manager.state(), QString("error"));
            server.breaksOff = -1;
            offered(manager, QByteArray(64, 'b'));
            QTRY_COMPARE(manager.state(), QString("error"));
            QCOMPARE(manager.errorMessage(), QString("Downloaded file failed verification — please try again."));
            QCOMPARE(QDir(updates).entryList(QDir::Files), QStringList());
            // A server that can't go on is asked for the whole.
            server.breaksOff = half;
            offered(manager, sha256);
            QTRY_COMPARE(manager.state(), QString("error"));
            server.breaksOff = -1;
            server.asked.clear();
            server.ranges = RangeServer::Ranges::Refused;
            offered(manager, sha256);
            QTRY_COMPARE(manager.state(), QString("readyToApply"));
            QCOMPARE(server.asked, (QList<QByteArray>{ rest, "" }));
            manager.discardStagedUpdate();
            server.breaksOff = half;
            offered(manager, sha256);
            QTRY_COMPARE(manager.state(), QString("error"));
        }
        // The app is that release by now: nothing to go on with.
        QCoreApplication::setApplicationVersion("v0.1.0");
        UpdateManager manager(tmp.path(), tmp.path());
        QCOMPARE(QDir(updates).entryList(QDir::Files), QStringList());
    }

    // The log the Windows build keeps in the data folder (util/LogFile): what
    // was logged before the folder was known, then the rest, each line on
    // disk as it comes; the run before's kept beside it.
    void logFileKeepsTheRunBefore() {
        QTemporaryDir tmp;
        const auto read = [&tmp](const QString &name) {
            QFile file(tmp.path() + QLatin1Char('/') + name);
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        };
        logfile::begin();
        qInfo("[test] before the folder was known");
        logfile::open(tmp.path());
        qInfo("[test] the first run");
        const QByteArray first = read(QStringLiteral("osdos.log"));
        QVERIFY2(first.contains("[test] before the folder was known"), first.constData());
        QVERIFY2(first.contains("[test] the first run"), first.constData());
        QVERIFY(first.indexOf("before the folder") < first.indexOf("the first run"));
        logfile::end();

        logfile::begin();
        logfile::open(tmp.path());
        qInfo("[test] the second run");
        logfile::end();
        const QByteArray second = read(QStringLiteral("osdos.log"));
        QVERIFY2(second.contains("[test] the second run"), second.constData());
        QVERIFY(!second.contains("[test] the first run"));
        QVERIFY(read(QStringLiteral("osdos-previous.log")).contains("[test] the first run"));

        // After end(), the test's own handler again: nothing more written.
        qInfo("[test] after the end");
        QVERIFY(!read(QStringLiteral("osdos.log")).contains("after the end"));
    }

    void durableWriteErrorsAreReported() {
#ifdef Q_OS_UNIX
        QTemporaryDir tmp;
        QVERIFY(!syncPath(tmp.path() + "/missing").isEmpty());
#ifdef Q_OS_LINUX
        // Linux's fsync refuses a device node (EINVAL); FreeBSD's and
        // OpenBSD's take one as synced.
        QVERIFY(!syncPath("/dev/null").isEmpty());
#endif
        const QString path = tmp.path() + "/ok";
        QVERIFY(writeFileAtomically(path, "ok"));
        QVERIFY(syncPath(path).isEmpty());
        QVERIFY(syncPath(tmp.path(), true).isEmpty());
#endif
    }

    void directoryReadDoesNotBlockAndIgnoresStaleResult() {
        AsyncDirectoryCache cache(this);
        QSemaphore started, release;
        QStringList ready;
        cache.ready = [&](const QString &key) { ready << key; };
        QVERIFY(!cache.fetch("old", [&]() { started.release(); release.acquire(); return QVariantList{"old"}; }).isValid());
        // A main-loop callback releases the worker; synchronous I/O would deadlock.
        QVERIFY(started.tryAcquire(1, 3000));
        cache.clear();
        QVERIFY(!cache.fetch("new", []() { return QVariantList{"new"}; }).isValid());
        release.release();
        QTRY_COMPARE(ready, QStringList{"new"});
        QCOMPARE(cache.fetch("new", []() { return QVariantList(); }).toList(), QVariantList{"new"});
        QThreadPool::globalInstance()->waitForDone();
    }

    // Two reads that never end (a share gone dead) give their places up
    // after the time limit, so the next folder is read; theirs are taken if
    // they come in after all.
    void stuckDirectoryReadsGiveTheirPlacesUp() {
        AsyncDirectoryCache cache(this);
        cache.giveUpMs = 300;
        QSemaphore release;
        QStringList ready;
        cache.ready = [&](const QString &key) { ready << key; };
        for (const QString &key : { QStringLiteral("dead1"), QStringLiteral("dead2") })
            cache.fetch(key, [&release, key]() { release.acquire(); return QVariantList{ key }; });
        QElapsedTimer clock;
        clock.start();
        QVERIFY(!cache.fetch("alive", []() { return QVariantList{ "alive" }; }).isValid());
        QTRY_COMPARE(ready, QStringList{ "alive" });
        QVERIFY(clock.elapsed() >= 250);
        release.release(2);
        QTRY_COMPARE(ready.size(), 3);
        QCOMPARE(cache.fetch("dead1", []() { return QVariantList(); }).toList(), QVariantList{ "dead1" });
    }

    void serverDownload_data() {
        QTest::addColumn<bool>("failWrite");
        QTest::newRow("replace-complete-file") << false;
#ifdef Q_OS_UNIX
        QTest::newRow("failed-write-preserves-old-file") << true;
#endif
    }
    void destroyingDownloadOwnerDoesNotDestroyRunningThread() {
        QTemporaryDir tmp;
        const QString base = tmp.path() + "/movie";
        QVERIFY(writeFileAtomically(base + ".mp4", "old"));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        auto *owner = new QObject;
        ServerDownload::start(QNetworkRequest(QUrl(QString("http://127.0.0.1:%1/file").arg(server.serverPort()))), base, owner);
        QTRY_VERIFY(server.hasPendingConnections());
        QScopedPointer<QTcpSocket> socket(server.nextPendingConnection());
        socket->write("HTTP/1.1 200 OK\r\nContent-Type: video/mp4\r\nContent-Length: 1000000\r\n\r\npartial");
        socket->flush();
        QElapsedTimer elapsed; elapsed.start();
        delete owner;
        QVERIFY(elapsed.elapsed() < 300);
        QTRY_COMPARE(socket->state(), QAbstractSocket::UnconnectedState);
        QCOMPARE(contents(base + ".mp4"), QByteArray("old"));
    }
    void serverDownload() {
        QFETCH(bool, failWrite);
        QTemporaryDir tmp;
        const QString base = tmp.path() + "/movie", target = base + ".mp4";
        QVERIFY(writeFileAtomically(target, "previous-good-file"));
        const QByteArray payload(65536, 'x');
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket, payload]() {
                socket->readAll();
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: video/mp4\r\nContent-Length: "
                              + QByteArray::number(payload.size()) + "\r\nConnection: close\r\n\r\n" + payload);
                socket->disconnectFromHost();
            });
        });
#ifdef Q_OS_UNIX
        struct LimitGuard {
            rlimit previous{}; decltype(std::signal(SIGXFSZ, SIG_IGN)) handler = SIG_DFL;
            bool changed = false;
            ~LimitGuard() { if (changed) { setrlimit(RLIMIT_FSIZE, &previous); std::signal(SIGXFSZ, handler); } }
        } limit;
        if (failWrite) {
            QVERIFY(getrlimit(RLIMIT_FSIZE, &limit.previous) == 0);
            auto next = limit.previous; next.rlim_cur = 512;
            limit.handler = std::signal(SIGXFSZ, SIG_IGN);
            QVERIFY(setrlimit(RLIMIT_FSIZE, &next) == 0); limit.changed = true;
        }
#endif
        auto *download = ServerDownload::start(QNetworkRequest(QUrl(QString("http://127.0.0.1:%1/file").arg(server.serverPort()))), base, this);
        QSignalSpy finished(download, &ServerDownload::finished);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
        QCOMPARE(finished.first().at(0).toBool(), !failWrite);
        QCOMPARE(contents(target), failWrite ? QByteArray("previous-good-file") : payload);
        if (failWrite) QVERIFY(!finished.first().at(2).toString().isEmpty());
    }

    // A server's download stopped where it would fill the card: one that
    // sends more than it announced (its body framed by chunks, its
    // Content-Length a thousand bytes) fails saying so, the file before kept;
    // a body by chunks with no size said, and a compressed one larger once
    // unpacked than its Content-Length, download whole; one that would leave
    // less than the floor of free space fails before a byte is written.
    void serverDownloadLimits_data() {
        QTest::addColumn<QByteArray>("headers");
        QTest::addColumn<QByteArray>("body");
        QTest::addColumn<bool>("noRoom");
        QTest::addColumn<QString>("reason");
        const QByteArray payload(3 * 1024 * 1024, 'x');
        const auto chunked = [](const QByteArray &data) {
            QByteArray out;
            for (qsizetype at = 0; at < data.size(); at += 65536) {
                const QByteArray piece = data.mid(at, 65536);
                out += QByteArray::number(piece.size(), 16) + "\r\n" + piece + "\r\n";
            }
            return out + "0\r\n\r\n";
        };
        QTest::newRow("more-than-announced")
            << QByteArray("Content-Length: 1000\r\nTransfer-Encoding: chunked\r\n") << chunked(payload) << false
            << QString("larger than the server said it was");
        QTest::newRow("chunked-without-size") << QByteArray("Transfer-Encoding: chunked\r\n") << chunked(payload) << false
                                              << QString();
        const QByteArray packed = qCompress(payload).mid(4);
        QTest::newRow("compressed")
            << QByteArray("Content-Encoding: deflate\r\nContent-Length: " + QByteArray::number(packed.size()) + "\r\n")
            << packed << false << QString();
        QTest::newRow("no-room") << QByteArray("Content-Length: " + QByteArray::number(payload.size()) + "\r\n") << payload
                                 << true << QString("not enough free space: less than %1 MB would be left");
    }
    void serverDownloadLimits() {
        QFETCH(QByteArray, headers);
        QFETCH(QByteArray, body);
        QFETCH(bool, noRoom);
        QFETCH(QString, reason);
        QTemporaryDir tmp;
        const QString base = tmp.path() + "/movie", target = base + ".mp4";
        QVERIFY(writeFileAtomically(target, "previous-good-file"));
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [socket, headers, body]() {
                socket->readAll();
                socket->write("HTTP/1.1 200 OK\r\nContent-Type: video/mp4\r\n" + headers + "Connection: close\r\n\r\n"
                              + body);
                socket->disconnectFromHost();
            });
        });
        const auto floor = qScopeGuard([] { ServerDownload::setFreeSpaceFloor(-1); });
        // More than the volume has: no download leaves that much.
        const qint64 floorBytes = QStorageInfo(tmp.path()).bytesAvailable() + (qint64(1) << 40);
        if (noRoom) {
            ServerDownload::setFreeSpaceFloor(floorBytes);
            reason = reason.arg(floorBytes >> 20);
        }
        auto *download = ServerDownload::start(QNetworkRequest(QUrl(QString("http://127.0.0.1:%1/file").arg(server.serverPort()))), base, this);
        QSignalSpy finished(download, &ServerDownload::finished);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
        QCOMPARE(finished.first().at(0).toBool(), reason.isEmpty());
        QCOMPARE(finished.first().at(2).toString(), reason);
        if (reason.isEmpty()) {
            QCOMPARE(contents(target), QByteArray(3 * 1024 * 1024, 'x'));
        } else {
            QCOMPARE(contents(target), QByteArray("previous-good-file"));
            QVERIFY(!finished.first().at(3).toBool());
            // No part file left beside it.
            QCOMPARE(QDir(tmp.path()).entryList(QDir::Files), QStringList{"movie.mp4"});
        }
    }

    // A server's download cut short carries on from its part file. The
    // stand-in server sends some of a film and drops the connection; asked
    // again, it is asked for the rest of that same copy, from what the part
    // file's note says is on the card (what is past it, as a power cut may
    // leave, isn't trusted), and the film is whole, byte for byte. A server
    // that sends the whole file again, that has another copy by now (as it
    // should say, or in a 206 all the same), or that has no such rest (416)
    // has it all sent from the start, and one that names its copies by
    // nothing leaves no part file to carry on from.
    void serverDownloadCarriesOn_data() {
        QTest::addColumn<QByteArray>("names");      // the server's headers, the first time
        QTest::addColumn<QByteArray>("ifRange");    // what the second request asks by
        QTest::addColumn<QByteArray>("answer");     // its status line and headers, to a range
        QTest::addColumn<bool>("rest");             // what it sends is the rest of the first copy
        const QByteArray etag("ETag: \"one\"\r\n"), weak("ETag: W/\"one\"\r\n"),
            modified("Last-Modified: Wed, 21 Oct 2026 07:28:00 GMT\r\n");
        const QByteArray date("Wed, 21 Oct 2026 07:28:00 GMT");
        QTest::newRow("etag") << etag + modified << QByteArray("\"one\"") << "206 Partial Content\r\n" + etag << true;
        QTest::newRow("last-modified") << modified << date << "206 Partial Content\r\n" + modified << true;
        QTest::newRow("weak etag") << weak << QByteArray() << "206 Partial Content\r\n" + weak << true;
        QTest::newRow("no ranges") << etag << QByteArray("\"one\"") << "200 OK\r\n" + etag << false;
        QTest::newRow("another copy") << etag << QByteArray("\"one\"") << QByteArray("200 OK\r\nETag: \"two\"\r\n")
                                      << false;
        QTest::newRow("another copy's rest") << etag << QByteArray("\"one\"")
                                             << QByteArray("206 Partial Content\r\nETag: \"two\"\r\n") << false;
        QTest::newRow("weak etag gone") << weak << QByteArray() << QByteArray("206 Partial Content\r\n") << false;
        QTest::newRow("no such rest") << etag << QByteArray("\"one\"") << QByteArray("416 Range Not Satisfiable\r\n")
                                      << false;
        QTest::newRow("nothing to name it by") << QByteArray() << QByteArray() << QByteArray() << false;
    }
    void serverDownloadCarriesOn() {
        QFETCH(QByteArray, names);
        QFETCH(QByteArray, ifRange);
        QFETCH(QByteArray, answer);
        QFETCH(bool, rest);
        QTemporaryDir tmp;
        const QString base = tmp.path() + "/movie", target = base + ".mp4", part = base + ".part";
        QVERIFY(writeFileAtomically(target, "previous-good-file"));
        // Every byte in its place shows; the copy there is by the second
        // request is another one, unless it is the rest of the first.
        const auto film = [](int copy) {
            QByteArray data(3 * 1024 * 1024, 0);
            for (qsizetype i = 0; i < data.size(); ++i)
                data[i] = char((i * 7 + i / 251 + copy) & 0xff);
            return data;
        };
        const QByteArray first = film(0), second = rest ? first : film(1);
        QList<QByteArray> requests;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket]() {
                const QByteArray request = socket->readAll();
                requests << request;
                const QByteArray common = "Content-Type: video/mp4\r\nConnection: close\r\n";
                const QByteArray whole = QByteArray::number(first.size());
                if (requests.size() == 1) {
                    socket->write("HTTP/1.1 200 OK\r\n" + common + names + "Content-Length: " + whole + "\r\n\r\n"
                                  + first.left(first.size() / 2));
                    socket->flush();
                    // Some of it there, then gone.
                    QTimer::singleShot(200, socket, &QTcpSocket::disconnectFromHost);
                    return;
                }
                const qint64 from = headerOf(request, "Range").mid(6).split('-').first().toLongLong();
                if (from == 0) {
                    socket->write("HTTP/1.1 200 OK\r\n" + common + "ETag: \"two\"\r\nContent-Length: " + whole + "\r\n\r\n"
                                  + second);
                } else if (answer.startsWith("206")) {
                    socket->write("HTTP/1.1 " + answer + common + "Content-Range: bytes " + QByteArray::number(from) + '-'
                                  + QByteArray::number(first.size() - 1) + '/' + whole + "\r\nContent-Length: "
                                  + QByteArray::number(first.size() - from) + "\r\n\r\n" + second.mid(from));
                } else if (answer.startsWith("200")) {
                    socket->write("HTTP/1.1 " + answer + common + "Content-Length: " + whole + "\r\n\r\n" + second);
                } else {
                    socket->write("HTTP/1.1 " + answer + common + "Content-Length: 0\r\n\r\n");
                }
                socket->disconnectFromHost();
            });
        });
        const QNetworkRequest request(QUrl(QString("http://127.0.0.1:%1/file").arg(server.serverPort())));
        auto *cut = ServerDownload::start(request, base, this);
        QSignalSpy failed(cut, &ServerDownload::finished);
        QTRY_COMPARE_WITH_TIMEOUT(failed.count(), 1, 10000);
        QVERIFY(!failed.first().at(0).toBool());
        QVERIFY(failed.first().at(3).toBool());    // may pass
        QCOMPARE(contents(target), QByteArray("previous-good-file"));
        QCOMPARE(QFile::exists(part), !names.isEmpty());
        QCOMPARE(QFile::exists(part + ".json"), !names.isEmpty());
        const qint64 had = QFileInfo(part).size();
        if (!names.isEmpty()) {
            QVERIFY(had > 0 && had <= first.size() / 2);
            QCOMPARE(contents(part), first.left(had));
            QFile more(part);
            QVERIFY(more.open(QIODevice::Append) && more.write(QByteArray(5000, 0)) == 5000);
        }

        auto *again = ServerDownload::start(request, base, this);
        QSignalSpy finished(again, &ServerDownload::finished);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
        QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(2).toString()));
        QCOMPARE(finished.first().at(1).toString(), target);
        QVERIFY(contents(target) == second);
        QCOMPARE(QDir(tmp.path()).entryList(QDir::Files), QStringList{ "movie.mp4" });
        QCOMPARE(headerOf(requests.at(1), "Range"),
                 names.isEmpty() ? QByteArray() : "bytes=" + QByteArray::number(had) + '-');
        QCOMPARE(headerOf(requests.at(1), "If-Range"), ifRange);
        const bool asked = answer.startsWith("416") || (answer.startsWith("206") && !rest);
        QCOMPARE(requests.size(), asked ? 3 : 2);
        if (asked)
            QVERIFY(headerOf(requests.at(2), "Range").isEmpty());
    }

    // A download given up while it runs: cancelled, its part file stays,
    // and the next of the same film, started before the first has let go of
    // it, waits and carries on; discarded, nothing stays. One that came
    // whole but for its name takes it, the server not asked.
    void serverDownloadGivenUp() {
        QTemporaryDir tmp;
        const QString base = tmp.path() + "/movie", target = base + ".mp4", part = base + ".part";
        const QByteArray film = QByteArray(1024 * 1024, 'a') + QByteArray(1024 * 1024, 'b');
        QList<QByteArray> requests;
        bool holds = true;
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        connect(&server, &QTcpServer::newConnection, &server, [&]() {
            auto *socket = server.nextPendingConnection();
            connect(socket, &QTcpSocket::readyRead, socket, [&, socket]() {
                requests << socket->readAll();
                const qint64 from = headerOf(requests.last(), "Range").mid(6).split('-').first().toLongLong();
                socket->write((from ? "HTTP/1.1 206 Partial Content\r\nContent-Range: bytes " + QByteArray::number(from) + '-'
                                          + QByteArray::number(film.size() - 1) + '/' + QByteArray::number(film.size()) + "\r\n"
                                    : QByteArray("HTTP/1.1 200 OK\r\n"))
                              + "Content-Type: video/mp4\r\nETag: \"one\"\r\nContent-Length: "
                              + QByteArray::number(film.size() - from) + "\r\n\r\n"
                              + (holds ? film.mid(from, 1024 * 1024) : film.mid(from)));
            });
        });
        const QNetworkRequest request(QUrl(QString("http://127.0.0.1:%1/file").arg(server.serverPort())));
        auto *discarded = ServerDownload::start(request, base, this);
        QTRY_VERIFY(QFileInfo(part).size() > 0);
        discarded->discard();
        QTRY_VERIFY(QDir(tmp.path()).entryList(QDir::Files).isEmpty());
        QTest::qWait(100);
        QVERIFY(QDir(tmp.path()).entryList(QDir::Files).isEmpty());

        auto *cancelled = ServerDownload::start(request, base, this);
        // The half that comes, but for the last of it, which waits in the
        // file's buffer (QFile's, 16 KB) until it is closed: how much depends
        // on the pieces the network brought it in.
        const qint64 most = 1024 * 1024 - 16 * 1024;
        QTRY_VERIFY(QFileInfo(part).size() >= most);
        cancelled->cancel();
        holds = false;
        auto *next = ServerDownload::start(request, base, this);
        QSignalSpy finished(next, &ServerDownload::finished);
        QTRY_COMPARE_WITH_TIMEOUT(finished.count(), 1, 10000);
        QVERIFY2(finished.first().at(0).toBool(), qPrintable(finished.first().at(2).toString()));
        QVERIFY(contents(target) == film);
        const qint64 from = headerOf(requests.last(), "Range").mid(6).split('-').first().toLongLong();
        QVERIFY2(from >= most && from <= 1024 * 1024, requests.last().constData());
        QCOMPARE(QDir(tmp.path()).entryList(QDir::Files), QStringList{ "movie.mp4" });

        // Whole, but for its name.
        const qsizetype asked = requests.size();
        QVERIFY(QFile::rename(target, part));
        QVERIFY(writeFileAtomically(part + ".json",
                                    "{\"size\":2097152,\"synced\":2097152,\"extension\":\"mp4\",\"etag\":\"\\\"one\\\"\"}"));
        auto *whole = ServerDownload::start(request, base, this);
        QSignalSpy named(whole, &ServerDownload::finished);
        QTRY_COMPARE_WITH_TIMEOUT(named.count(), 1, 10000);
        QVERIFY(named.first().at(0).toBool());
        QVERIFY(contents(target) == film);
        QCOMPARE(QDir(tmp.path()).entryList(QDir::Files), QStringList{ "movie.mp4" });
        QCOMPARE(requests.size(), asked);
    }

    // Audio Output's note without a USB sound card to play through: nothing
    // plugged in, an adapter named for sound showing its buttons alone (HID),
    // as one does with nothing in its jack (a keyboard left out), a USB sound
    // device no driver took (by its product name, once for its two sound
    // interfaces, the keyboard left out), one the driver
    // took that ALSA made no card of, the Pi's power having dropped (the
    // firmware's flags, or the hwmon's alarm where the kernel has no such
    // file), a USB card with no output; none once ALSA has the card. A
    // remote's or a keyboard's microphone is no sound card of the note's.
    void usbSoundCardNote() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString asound = dir.path() + "/asound", usb = dir.path() + "/usb", platform = dir.path() + "/platform",
                      hwmon = dir.path() + "/hwmon";
        const auto write = [](const QString &path, const QByteArray &data) {
            QDir().mkpath(QFileInfo(path).path()); QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        QVERIFY(write(asound + "/cards", " 0 [Headphones     ]: bcm2835_headpho - bcm2835 Headphones\n"
                                         "                      bcm2835 Headphones\n"));
        QVERIFY(QDir().mkpath(asound + "/card0/pcm0p") && QDir().mkpath(usb) && QDir().mkpath(platform));
        qputenv("OSDOS_ASOUND_DIR", asound.toUtf8());
        qputenv("OSDOS_USB_DEVICES_DIR", usb.toUtf8());
        qputenv("OSDOS_PLATFORM_DIR", platform.toUtf8());
        qputenv("OSDOS_HWMON_DIR", hwmon.toUtf8());
        const auto restore = qScopeGuard([] {
            qunsetenv("OSDOS_ASOUND_DIR"); qunsetenv("OSDOS_USB_DEVICES_DIR"); qunsetenv("OSDOS_PLATFORM_DIR");
            qunsetenv("OSDOS_HWMON_DIR");
        });
        AppCore core(dir.path(), dir.path());
        AudioOutput audio(&core);
        const auto note = [](const AudioOutput &output) { return output.settingRow().value("note").toString(); };
        QCOMPARE(note(audio), QString("No USB sound card is plugged in, as far as the system can tell"));
        // A remote's receiver with a microphone for its voice key: a sound
        // interface that records, beside a boot keyboard's and a boot mouse's,
        // and ALSA's card of it an input alone. No sound card of the note's.
        QVERIFY(write(usb + "/1-1.5/product", "USB Composite Device\n"));
        QVERIFY(write(usb + "/1-1.5/idVendor", "1915\n"));
        QVERIFY(write(usb + "/1-1.5/idProduct", "1025\n"));
        QVERIFY(write(usb + "/1-1.5:1.0/bInterfaceClass", "01\n"));
        QVERIFY(write(usb + "/1-1.5:1.1/bInterfaceClass", "01\n"));
        for (const char *hid : { "/1-1.5:1.2", "/1-1.5:1.3" }) {
            QVERIFY(write(usb + hid + "/bInterfaceClass", "03\n"));
            QVERIFY(write(usb + hid + "/bInterfaceSubClass", "01\n"));
        }
        QVERIFY(write(usb + "/1-1.5:1.2/bInterfaceProtocol", "01\n"));
        QVERIFY(write(usb + "/1-1.5:1.3/bInterfaceProtocol", "02\n"));
        QCOMPARE(note(audio), QString("No USB sound card is plugged in, as far as the system can tell"));
        QVERIFY(write(asound + "/cards", " 0 [Headphones     ]: bcm2835_headpho - bcm2835 Headphones\n"
                                         "                      bcm2835 Headphones\n"
                                         " 2 [Device_1       ]: USB-Audio - USB Composite Device\n"
                                         "                      XING WEI 2.4G USB USB Composite Device at usb-0000:01:00.0-1.5, full speed\n"));
        QVERIFY(QDir().mkpath(asound + "/card2/pcm0c") && write(asound + "/card2/usbid", "1915:1025\n"));
        QCOMPARE(note(audio), QString("No USB sound card is plugged in, as far as the system can tell"));
        QVERIFY(write(asound + "/cards", " 0 [Headphones     ]: bcm2835_headpho - bcm2835 Headphones\n"
                                         "                      bcm2835 Headphones\n"));
        QVERIFY(write(usb + "/1-1.4/product", "Keyboard\n"));
        QVERIFY(write(usb + "/1-1.4:1.0/bInterfaceClass", "03\n"));
        QCOMPARE(note(audio), QString("No USB sound card is plugged in, as far as the system can tell"));
        QVERIFY(write(usb + "/1-2/product", "USB Audio\n"));
        QVERIFY(write(usb + "/1-2:1.0/bInterfaceClass", "03\n"));
        QCOMPARE(note(audio), QString("USB Audio is plugged in, but shows no sound interface: some adapters show"
                                      " one only when something is in their jack as they are plugged in"));
        QVERIFY(QDir(usb + "/1-2").removeRecursively() && QDir(usb + "/1-2:1.0").removeRecursively());

        QVERIFY(write(usb + "/1-1.3/product", "USB Audio Device\n"));
        QVERIFY(write(usb + "/1-1.3:1.0/bInterfaceClass", "01\n"));
        QVERIFY(write(usb + "/1-1.3:1.1/bInterfaceClass", "01\n"));
        const QString unmade = "USB Audio Device is plugged in, but the USB sound driver (snd-usb-audio) didn't take it";
        QCOMPARE(note(audio), unmade);
        // The driver bound to one of its sound interfaces (the kernel's link
        // to it), and still no card.
        QVERIFY(QDir().mkpath(dir.path() + "/snd-usb-audio"));
        QVERIFY(QFile::link(dir.path() + "/snd-usb-audio", usb + "/1-1.3:1.1/driver"));
        QCOMPARE(note(audio), QString("USB Audio Device is plugged in and the USB sound driver took it, "
                                      "but ALSA made no card of it to play through"));
        QVERIFY(QFile::remove(usb + "/1-1.3:1.1/driver"));
        QCOMPARE(note(audio), unmade);
        // Bit 16 of the firmware's get_throttled (hex, as the kernel writes
        // it): under-voltage since boot.
        QVERIFY(write(platform + "/soc/soc:firmware/get_throttled", "50000\n"));
        QCOMPARE(note(audio), unmade + ". The Pi's power has dropped too low since it started,"
                                           " which can keep USB devices from working");
        QVERIFY(write(platform + "/soc/soc:firmware/get_throttled", "0\n"));
        QCOMPARE(note(audio), unmade);
        // A kernel without that file (6.12 on): the hwmon's alarm, for now.
        QVERIFY(QFile::remove(platform + "/soc/soc:firmware/get_throttled"));
        QVERIFY(write(hwmon + "/hwmon0/name", "cpu_thermal\n"));
        QVERIFY(write(hwmon + "/hwmon1/name", "rpi_volt\n"));
        QVERIFY(write(hwmon + "/hwmon1/in0_lcrit_alarm", "1\n"));
        QCOMPARE(note(audio), unmade + ". The Pi's power is too low, which can keep USB devices from working");
        QVERIFY(write(hwmon + "/hwmon1/in0_lcrit_alarm", "0\n"));
        QCOMPARE(note(audio), unmade);

        // ALSA's card of it with an input alone (a microphone), then with an
        // output.
        QVERIFY(write(asound + "/cards", " 0 [Headphones     ]: bcm2835_headpho - bcm2835 Headphones\n"
                                         "                      bcm2835 Headphones\n"
                                         " 1 [Device         ]: USB-Audio - USB Audio Device\n"
                                         "                      GeneralPlus USB Audio Device at usb-xhci-hcd.0-1.3, full speed\n"));
        QVERIFY(QDir().mkpath(asound + "/card1/pcm0c"));
        QCOMPARE(note(audio), QString("USB Audio Device is plugged in, but it has no output to play through"));
        QVERIFY(QDir().mkpath(asound + "/card1/pcm0p"));
        QCOMPARE(note(audio), QString());
    }

    // Audio Output on Auto where ALSA's default card can't play now: a Pi 5
    // whose HDMI shows no picture (it goes out of a JAMMA board) plays
    // through the first card that can, a USB card, or the HDMI port with the
    // picture, given a process as ALSA's default and libmpv as its device.
    // Not while card0 plays, nor while ALSA's default is set outside OSD/OS;
    // a card chosen plays as chosen, and one unplugged as on Auto.
    void autoCardWhereTheDefaultCantPlay() {
#ifndef Q_OS_LINUX
        QSKIP("ALSA's cards are Linux's");
#else
        QTemporaryDir dir, runtime;
        QVERIFY(dir.isValid() && runtime.isValid());
        const QString asound = dir.path() + "/asound", drm = dir.path() + "/drm";
        const auto write = [](const QString &path, const QByteArray &data) {
            QDir().mkpath(QFileInfo(path).path()); QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        QVERIFY(write(asound + "/cards", " 0 [vc4hdmi0       ]: vc4-hdmi - vc4-hdmi-0\n"
                                         "                      vc4-hdmi-0\n"
                                         " 1 [vc4hdmi1       ]: vc4-hdmi - vc4-hdmi-1\n"
                                         "                      vc4-hdmi-1\n"
                                         " 2 [Device         ]: USB-Audio - USB Audio Device\n"
                                         "                      GeneralPlus USB Audio Device at usb-xhci-hcd.0-1.3, full speed\n"));
        for (const char *card : { "/card0/pcm0p", "/card1/pcm0p", "/card2/pcm0p" })
            QVERIFY(QDir().mkpath(asound + card));
        QVERIFY(write(drm + "/card1-HDMI-A-1/enabled", "disabled\n"));
        QVERIFY(write(drm + "/card1-HDMI-A-2/enabled", "disabled\n"));
        QVERIFY(write(drm + "/card1-DPI-1/enabled", "enabled\n"));
        const QByteArray pulse = qgetenv("PULSE_SERVER"), xdg = qgetenv("XDG_RUNTIME_DIR"),
                         alsaCard = qgetenv("ALSA_CARD"), alsaPcmCard = qgetenv("ALSA_PCM_CARD");
        for (const char *name : { "PULSE_SERVER", "ALSA_CARD", "ALSA_PCM_CARD" })
            qunsetenv(name);
        qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
        qputenv("OSDOS_ASOUND_DIR", asound.toUtf8());
        qputenv("OSDOS_DRM_DIR", drm.toUtf8());
        qputenv("OSDOS_ALSA_CONFIG", (dir.path() + "/asound.conf").toUtf8());
        const auto restore = qScopeGuard([&] {
            for (const char *name : { "OSDOS_ASOUND_DIR", "OSDOS_DRM_DIR", "OSDOS_ALSA_CONFIG" })
                qunsetenv(name);
            const auto put = [](const char *name, const QByteArray &value) {
                if (value.isNull()) qunsetenv(name); else qputenv(name, value);
            };
            put("PULSE_SERVER", pulse); put("XDG_RUNTIME_DIR", xdg);
            put("ALSA_CARD", alsaCard); put("ALSA_PCM_CARD", alsaPcmCard);
        });
        AppCore core(dir.path(), dir.path());
        AudioOutput audio(&core);
        QVERIFY(audio.available());
        const auto given = [] {
            QProcessEnvironment env;
            AudioOutput::applyTo(env);
            return env.value("ALSA_CARD", "-");
        };
        const auto autoLabel = [&audio] { return audio.settingRow().value("options").toStringList().value(0); };

        // Both HDMI ports dark: the USB card.
        QCOMPARE(AudioOutput::card(), QString("Device"));
        QCOMPARE(given(), QString("Device"));
        QCOMPARE(AudioOutput::mpvArgs(), QStringList());
        // Inside the app ALSA is the only output mpv is to try, and for
        // the menu music's mpv, which reads no mpv.conf either.
        QCOMPARE(AudioOutput::mpvArgs(true), QStringList({ "--ao=alsa", "--audio-device=alsa/default:CARD=Device" }));
        QCOMPARE(AudioOutput::alsaAlone(), QStringList({ "--ao=alsa" }));
        QCOMPARE(AudioOutput::mpvDevice(), QString("alsa/default:CARD=Device"));
        // A player's options and its environment's card, worked out at once.
        const AudioOutput::Player player = AudioOutput::forPlayer(true);
        QCOMPARE(player.mpvArgs, QStringList({ "--ao=alsa", "--audio-device=alsa/default:CARD=Device" }));
        QCOMPARE(player.card, QString("Device"));
        QCOMPARE(autoLabel(), QString("Auto (USB Audio Device)"));
        QCOMPARE(audio.settingRow().value("value").toString(), QString("Auto (USB Audio Device)"));
        // The picture on HDMI1: its port, ahead of the USB card.
        QVERIFY(write(drm + "/card1-HDMI-A-2/enabled", "enabled\n"));
        QCOMPARE(AudioOutput::card(), QString("vc4hdmi1"));
        QCOMPARE(autoLabel(), QString("Auto (HDMI 1)"));
        // On HDMI0, card0: ALSA's own default plays.
        QVERIFY(write(drm + "/card1-HDMI-A-1/enabled", "enabled\n"));
        QCOMPARE(AudioOutput::card(), QString());
        QCOMPARE(given(), QString("-"));
        QCOMPARE(AudioOutput::mpvArgs(true), QStringList({ "--ao=alsa" }));
        QCOMPARE(autoLabel(), QString("Auto"));
        QVERIFY(write(drm + "/card1-HDMI-A-1/enabled", "disabled\n"));
        QVERIFY(write(drm + "/card1-HDMI-A-2/enabled", "disabled\n"));

        // ALSA's default set elsewhere stands: in an ALSA configuration, or
        // OSD/OS's own environment.
        QVERIFY(write(dir.path() + "/asound.conf", "defaults.pcm.card \"vc4hdmi1\"\n"));
        QCOMPARE(AudioOutput::card(), QString());
        QCOMPARE(autoLabel(), QString("Auto"));
        QVERIFY(QFile::remove(dir.path() + "/asound.conf"));
        qputenv("ALSA_CARD", "vc4hdmi1");
        QCOMPARE(AudioOutput::card(), QString());
        qunsetenv("ALSA_CARD");
        QCOMPARE(AudioOutput::card(), QString("Device"));

        // A card chosen, on its command line too, whether it can play or
        // not; one unplugged as on Auto, which a process has as ALSA's
        // default rather than on its command line.
        QVERIFY(core.save_setting(QString(), "audio_output", QVariantMap{ { "card", "vc4hdmi0" }, { "name", "HDMI 0" } }));
        QCOMPARE(AudioOutput::card(), QString("vc4hdmi0"));
        QCOMPARE(AudioOutput::mpvArgs(), QStringList({ "--audio-device=alsa/default:CARD=vc4hdmi0" }));
        QCOMPARE(given(), QString("vc4hdmi0"));
        QVERIFY(core.save_setting(QString(), "audio_output", QVariantMap{ { "card", "Gone" }, { "name", "Gone Card" } }));
        QCOMPARE(AudioOutput::card(), QString("Device"));
        QCOMPARE(AudioOutput::mpvArgs(), QStringList());
        QCOMPARE(AudioOutput::mpvArgs(true), QStringList({ "--ao=alsa", "--audio-device=alsa/default:CARD=Device" }));
        QCOMPARE(given(), QString("Device"));
        QCOMPARE(audio.settingRow().value("value").toString(), QString("Gone Card (Unplugged)"));

        // No card that can play: none given.
        QVERIFY(QDir(asound + "/card2").removeRecursively());
        QVERIFY(core.save_setting(QString(), "audio_output", QString()));
        QCOMPARE(AudioOutput::card(), QString());
        QVERIFY(!AudioOutput::hasPlaybackCard());
#endif
    }

    // A PC's sound cards, whose outputs are devices of one card (HD Audio's
    // analog on device 0, S/PDIF on 1, HDMI on 3, 7, 8; SOF's on 3, 4, 5), or
    // a card with no device 0 (AMD's HDMI card): each device listed apart by
    // ALSA's name for it and the card's, given as the device itself
    // (hdmi:CARD=…,DEV=n for HD Audio's HDMI, plughw elsewhere) on mpv's
    // command line, in AUDIODEV and with ALSA_CARD. On Auto the HDMI whose
    // screen's ELD says it is there and takes sound, the first; else ALSA's
    // default where card0 has a device 0, or card0's first device where it
    // has none; nothing while ALSA's default is set elsewhere. A setting of
    // the card alone, as saved before devices were listed apart, is its own
    // output: device 0, else its first.
    void pcOutputsListedApart() {
#ifndef Q_OS_LINUX
        QSKIP("ALSA's cards are Linux's");
#else
        QTemporaryDir dir, runtime;
        QVERIFY(dir.isValid() && runtime.isValid());
        const QString asound = dir.path() + "/asound";
        const auto write = [](const QString &path, const QByteArray &data) {
            QDir().mkpath(QFileInfo(path).path()); QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        // A device as /proc/asound has it: its folder and its info.
        const auto device = [&write, &asound](int card, int number, const QByteArray &id) {
            return write(asound + QString("/card%1/pcm%2p/info").arg(card).arg(number),
                         "card: " + QByteArray::number(card) + "\ndevice: " + QByteArray::number(number)
                             + "\nsubdevice: 0\nstream: PLAYBACK\nid: " + id + "\nname: " + id
                             + "\nsubname: subdevice #0\nclass: 0\nsubclass: 0\nsubdevices_count: 1\n"
                               "subdevices_avail: 1\n");
        };
        // A port's ELD, as the HD Audio driver writes it.
        const auto eld = [&write, &asound](const QString &name, bool present, bool valid, int chained = 0) {
            return write(asound + "/card0/" + name,
                         "monitor_present\t\t" + QByteArray(present ? "1" : "0") + "\neld_valid\t\t"
                             + QByteArray(valid ? "1" : "0") + "\ncodec_pin_nid\t\t0x5\ncodec_dev_id\t\t0x"
                             + QByteArray::number(chained, 16) + "\ncodec_cvt_nid\t\t0x2\n"
                             + (valid ? "monitor_name\t\tTV\nconnection_type\t\tHDMI\n" : ""));
        };
        QVERIFY(write(asound + "/cards", " 0 [PCH            ]: HDA-Intel - HDA Intel PCH\n"
                                         "                      HDA Intel PCH at 0xa1220000 irq 140\n"));
        QVERIFY(device(0, 0, "ALC892 Analog") && device(0, 1, "ALC892 Digital") && device(0, 3, "HDMI 0")
                && device(0, 7, "HDMI 1") && device(0, 8, "HDMI 2"));
        QVERIFY(QDir().mkpath(asound + "/card0/pcm0c"));
        QVERIFY(eld("eld#2.0", false, false) && eld("eld#2.1", false, false) && eld("eld#2.2", false, false));
        const QByteArray pulse = qgetenv("PULSE_SERVER"), xdg = qgetenv("XDG_RUNTIME_DIR"),
                         alsaCard = qgetenv("ALSA_CARD"), alsaPcmCard = qgetenv("ALSA_PCM_CARD");
        for (const char *name : { "PULSE_SERVER", "ALSA_CARD", "ALSA_PCM_CARD" })
            qunsetenv(name);
        qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
        qputenv("OSDOS_ASOUND_DIR", asound.toUtf8());
        qputenv("OSDOS_DRM_DIR", (dir.path() + "/drm").toUtf8());
        qputenv("OSDOS_ALSA_CONFIG", (dir.path() + "/asound.conf").toUtf8());
        const auto restore = qScopeGuard([&] {
            for (const char *name : { "OSDOS_ASOUND_DIR", "OSDOS_DRM_DIR", "OSDOS_ALSA_CONFIG" })
                qunsetenv(name);
            const auto put = [](const char *name, const QByteArray &value) {
                if (value.isNull()) qunsetenv(name); else qputenv(name, value);
            };
            put("PULSE_SERVER", pulse); put("XDG_RUNTIME_DIR", xdg);
            put("ALSA_CARD", alsaCard); put("ALSA_PCM_CARD", alsaPcmCard);
        });
        AppCore core(dir.path(), dir.path());
        AudioOutput audio(&core);
        QVERIFY(audio.available());
        // What a process is given: ALSA_CARD and AUDIODEV.
        const auto given = [] {
            QProcessEnvironment env;
            AudioOutput::applyTo(env);
            return env.value("ALSA_CARD", "-") + " " + env.value("AUDIODEV", "-");
        };
        const auto row = [&audio](const char *key) { return audio.settingRow().value(key); };

        // Each device apart, the card's own (device 0) saved as the card
        // alone, as before.
        QCOMPARE(row("options").toStringList(),
                 QStringList({ "Auto", "Analog (HDA Intel PCH)", "Digital (HDA Intel PCH)", "HDMI 0 (HDA Intel PCH)",
                               "HDMI 1 (HDA Intel PCH)", "HDMI 2 (HDA Intel PCH)" }));
        const QVariantList values = row("values").toList();
        QCOMPARE(values.size(), 6);
        QCOMPARE(values.at(1).toMap(), QVariantMap({ { "card", "PCH" }, { "name", "Analog (HDA Intel PCH)" } }));
        QCOMPARE(values.at(4).toMap(),
                 QVariantMap({ { "card", "PCH" }, { "device", 7 }, { "name", "HDMI 1 (HDA Intel PCH)" } }));
        QCOMPARE(row("value").toString(), QString("Auto"));
        // No screen on HDMI: ALSA's default, card0's device 0.
        QCOMPARE(AudioOutput::card(), QString());
        QCOMPARE(AudioOutput::alsaDevice(), QString());
        QCOMPARE(AudioOutput::mpvArgs(), QStringList());
        QCOMPARE(AudioOutput::mpvArgs(true), QStringList({ "--ao=alsa" }));
        QCOMPARE(given(), QString("- -"));

        // A screen on the second port: Auto plays through its HDMI, on a
        // process's command line too, which ALSA_CARD alone doesn't reach.
        QVERIFY(eld("eld#2.1", true, true));
        QCOMPARE(row("options").toStringList().value(0), QString("Auto (HDMI 1, HDA Intel PCH)"));
        QCOMPARE(row("value").toString(), QString("Auto (HDMI 1, HDA Intel PCH)"));
        QCOMPARE(AudioOutput::card(), QString("PCH"));
        QCOMPARE(AudioOutput::alsaDevice(), QString("hdmi:CARD=PCH,DEV=1"));
        QCOMPARE(AudioOutput::mpvDevice(), QString("alsa/hdmi:CARD=PCH,DEV=1"));
        QCOMPARE(AudioOutput::mpvArgs(), QStringList({ "--audio-device=alsa/hdmi:CARD=PCH,DEV=1" }));
        QCOMPARE(AudioOutput::mpvArgs(true), QStringList({ "--ao=alsa", "--audio-device=alsa/hdmi:CARD=PCH,DEV=1" }));
        const AudioOutput::Player player = AudioOutput::forPlayer();
        QCOMPARE(player.card, QString("PCH"));
        QCOMPARE(player.device, QString("hdmi:CARD=PCH,DEV=1"));
        QCOMPARE(given(), QString("PCH hdmi:CARD=PCH,DEV=1"));
        QVERIFY(AudioOutput::hasPlaybackCard());
        // A screen that is there but hasn't said what it takes (eld_valid 0),
        // and a second screen chained on the first port: neither counts.
        QVERIFY(eld("eld#2.1", true, false));
        QVERIFY(eld("eld#2.3", true, true, 1));
        QCOMPARE(AudioOutput::card(), QString());
        QVERIFY(QFile::remove(asound + "/card0/eld#2.3"));
        // Two screens: the first port's.
        QVERIFY(eld("eld#2.1", true, true));
        QVERIFY(eld("eld#2.2", true, true));
        QCOMPARE(AudioOutput::alsaDevice(), QString("hdmi:CARD=PCH,DEV=1"));
        QVERIFY(eld("eld#2.0", true, true));
        QCOMPARE(AudioOutput::alsaDevice(), QString("hdmi:CARD=PCH,DEV=0"));
        QVERIFY(eld("eld#2.0", false, false) && eld("eld#2.2", false, false));
        // ALSA's default set elsewhere stands, a screen or not.
        QVERIFY(write(dir.path() + "/asound.conf", "defaults.pcm.card \"PCH\"\n"));
        QCOMPARE(AudioOutput::card(), QString());
        QCOMPARE(row("options").toStringList().value(0), QString("Auto"));
        QVERIFY(QFile::remove(dir.path() + "/asound.conf"));

        // A device chosen: plughw where ALSA has no device of its own for it.
        QVERIFY(core.save_setting(QString(), "audio_output", values.at(2)));
        QCOMPARE(row("value").toString(), QString("Digital (HDA Intel PCH)"));
        QCOMPARE(AudioOutput::card(), QString("PCH"));
        QCOMPARE(AudioOutput::mpvArgs(), QStringList({ "--audio-device=alsa/plughw:CARD=PCH,DEV=1" }));
        QCOMPARE(given(), QString("PCH plughw:CARD=PCH,DEV=1"));
        // The card alone, as saved before its devices were listed apart: its
        // own output, ALSA's default device on it, as then.
        QVERIFY(core.save_setting(QString(), "audio_output", QVariantMap{ { "card", "PCH" }, { "name", "HDA Intel PCH" } }));
        QCOMPARE(row("value").toString(), QString("Analog (HDA Intel PCH)"));
        QCOMPARE(AudioOutput::card(), QString("PCH"));
        QCOMPARE(AudioOutput::alsaDevice(), QString());
        QCOMPARE(AudioOutput::mpvArgs(), QStringList({ "--audio-device=alsa/default:CARD=PCH" }));
        QCOMPARE(given(), QString("PCH -"));
        // A device chosen that is gone: marked, and sound as on Auto.
        QVERIFY(core.save_setting(QString(), "audio_output",
                                  QVariantMap{ { "card", "PCH" }, { "device", 9 }, { "name", "HDMI 3 (HDA Intel PCH)" } }));
        QCOMPARE(row("value").toString(), QString("HDMI 3 (HDA Intel PCH) (Unplugged)"));
        QCOMPARE(row("values").toList().last().toMap().value("device").toInt(), 9);
        QCOMPARE(AudioOutput::alsaDevice(), QString("hdmi:CARD=PCH,DEV=1"));
        QVERIFY(core.save_setting(QString(), "audio_output", QString()));

        // An AMD mini-PC: card0 its HDMI alone, with no device 0, and its
        // analog a card of one device. Auto gives card0's first device, which
        // ALSA's default on it doesn't reach; the card alone saved is that
        // device too.
        QVERIFY(QDir(asound).removeRecursively());
        QVERIFY(write(asound + "/cards", " 0 [Generic        ]: HDA-Intel - HD-Audio Generic\n"
                                         "                      HD-Audio Generic at 0xfcd48000 irq 87\n"
                                         " 1 [Generic_1      ]: HDA-Intel - HD-Audio Generic\n"
                                         "                      HD-Audio Generic at 0xfcd40000 irq 88\n"));
        QVERIFY(device(0, 3, "HDMI 0") && device(0, 7, "HDMI 1") && device(1, 0, "ALC256 Analog"));
        QCOMPARE(row("options").toStringList(),
                 QStringList({ "Auto (HDMI 0, HD-Audio Generic)", "HDMI 0 (HD-Audio Generic)", "HDMI 1 (HD-Audio Generic)",
                               "HD-Audio Generic" }));
        QCOMPARE(AudioOutput::card(), QString("Generic"));
        QCOMPARE(given(), QString("Generic hdmi:CARD=Generic,DEV=0"));
        QVERIFY(AudioOutput::hasPlaybackCard());
        QVERIFY(core.save_setting(QString(), "audio_output", QVariantMap{ { "card", "Generic" }, { "name", "HD-Audio Generic" } }));
        QCOMPARE(row("value").toString(), QString("HDMI 0 (HD-Audio Generic)"));
        QCOMPARE(AudioOutput::alsaDevice(), QString("hdmi:CARD=Generic,DEV=0"));
        QVERIFY(core.save_setting(QString(), "audio_output", QVariantMap{ { "card", "Generic_1" }, { "name", "HD-Audio Generic" } }));
        QCOMPARE(AudioOutput::card(), QString("Generic_1"));
        QCOMPARE(AudioOutput::mpvArgs(), QStringList({ "--audio-device=alsa/default:CARD=Generic_1" }));
        QVERIFY(core.save_setting(QString(), "audio_output", QString()));

        // A laptop's SOF card: its HDMI as SOF names them ("HDMI1 (*)"), two
        // analog devices by ALSA's whole names, and plughw for each, as ALSA
        // has no hdmi: device for SOF.
        QVERIFY(QDir(asound).removeRecursively());
        QVERIFY(write(asound + "/cards", " 0 [sofhdadsp      ]: sof-hda-dsp - sof-hda-dsp\n"
                                         "                      LENOVO-20XWCTO1WW-ThinkPadX1CarbonGen9\n"));
        QVERIFY(device(0, 0, "HDA Analog (*)") && device(0, 3, "HDMI1 (*)") && device(0, 4, "HDMI2 (*)")
                && device(0, 5, "HDMI3 (*)") && device(0, 31, "HDA Analog Deep Buffer (*)"));
        QCOMPARE(row("options").toStringList(),
                 QStringList({ "Auto", "HDA Analog (sof-hda-dsp)", "HDMI 1 (sof-hda-dsp)", "HDMI 2 (sof-hda-dsp)",
                               "HDMI 3 (sof-hda-dsp)", "HDA Analog Deep Buffer (sof-hda-dsp)" }));
        QVERIFY(core.save_setting(QString(), "audio_output", row("values").toList().at(3)));
        QCOMPARE(AudioOutput::mpvArgs(), QStringList({ "--audio-device=alsa/plughw:CARD=sofhdadsp,DEV=4" }));
        QVERIFY(core.save_setting(QString(), "audio_output", QString()));
#endif
    }

    // The card given to the players at its full level, through amixer (a
    // stand-in noting what it is asked, its controls as a file says): a
    // playback control below 0 dB to 0 dB, one without dB below 100% to
    // 100%, one switched off on; never lowered (one at +4 dB, one at a top
    // below 0 dB), an input's left as they are (a microphone's, a line in's,
    // a control of both). Nothing asked of a card already full. Once for the
    // players given it together; ALSA's default card on Auto; a test's cards
    // none without the stand-in.
    void cardAtFullLevel() {
#ifndef Q_OS_LINUX
        QSKIP("ALSA's cards are Linux's");
#else
        QTemporaryDir dir, runtime;
        QVERIFY(dir.isValid() && runtime.isValid());
        const QString asound = dir.path() + "/asound", amixer = dir.path() + "/amixer", log = dir.path() + "/amixer.log";
        const auto write = [](const QString &path, const QByteArray &data) {
            QDir().mkpath(QFileInfo(path).path()); QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        QVERIFY(write(asound + "/cards", " 0 [Headphones     ]: bcm2835_headpho - bcm2835 Headphones\n"
                                         "                      bcm2835 Headphones\n"
                                         " 1 [Device         ]: USB-Audio - USB Audio Device\n"
                                         "                      GeneralPlus USB Audio Device at usb-xhci-hcd.0-1.3, full speed\n"));
        QVERIFY(QDir().mkpath(asound + "/card0/pcm0p") && QDir().mkpath(asound + "/card1/pcm0p"));
        QVERIFY(write(amixer, "#!/bin/sh\n"
                              "echo \"$*\" >> \"$(dirname \"$0\")/amixer.log\"\n"
                              "case \"$*\" in *scontents*) cat \"$(dirname \"$0\")/scontents\" ;; esac\n"));
        QVERIFY(QFile::setPermissions(amixer, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
        // As amixer lists them: a USB card's PCM at -20 dB, a control without
        // dB at 32%, a switch alone off, the AV jack's boost (+4 dB), one at
        // its top below 0 dB, and an input's three.
        const QByteArray low =
            "Simple mixer control 'PCM',0\n"
            "  Capabilities: pvolume pswitch pswitch-joined\n"
            "  Playback channels: Front Left - Front Right\n"
            "  Limits: Playback 0 - 87\n"
            "  Mono:\n"
            "  Front Left: Playback 40 [46%] [-20.00dB] [on]\n"
            "  Front Right: Playback 40 [46%] [-20.00dB] [on]\n"
            "Simple mixer control 'Headphone',0\n"
            "  Capabilities: pvolume pvolume-joined\n"
            "  Playback channels: Mono\n"
            "  Limits: Playback 0 - 31\n"
            "  Mono: Playback 10 [32%]\n"
            "Simple mixer control 'Speaker',0\n"
            "  Capabilities: pswitch pswitch-joined\n"
            "  Playback channels: Mono\n"
            "  Mono: Playback [off]\n"
            "Simple mixer control 'Master',0\n"
            "  Capabilities: pvolume pvolume-joined pswitch pswitch-joined\n"
            "  Playback channels: Mono\n"
            "  Limits: Playback -10239 - 400\n"
            "  Mono: Playback 400 [100%] [4.00dB] [on]\n"
            "Simple mixer control 'Top',0\n"
            "  Capabilities: pvolume pvolume-joined\n"
            "  Playback channels: Mono\n"
            "  Limits: Playback 0 - 100\n"
            "  Mono: Playback 100 [100%] [-0.39dB]\n"
            "Simple mixer control 'Mic',0\n"
            "  Capabilities: pvolume pvolume-joined cvolume cvolume-joined pswitch pswitch-joined cswitch cswitch-joined\n"
            "  Playback channels: Mono\n"
            "  Capture channels: Mono\n"
            "  Limits: Playback 0 - 31 Capture 0 - 16\n"
            "  Mono: Playback 0 [0%] [-23.00dB] [off] Capture 10 [62%] [10.00dB] [on]\n"
            "Simple mixer control 'Line',0\n"
            "  Capabilities: pvolume pswitch\n"
            "  Playback channels: Mono\n"
            "  Limits: Playback 0 - 31\n"
            "  Mono: Playback 0 [0%] [-34.50dB] [off]\n"
            "Simple mixer control 'Auto Gain Control',0\n"
            "  Capabilities: switch switch-joined\n"
            "  Playback channels: Mono\n"
            "  Mono: [off]\n";
        QVERIFY(write(dir.path() + "/scontents", low));
        const QByteArray pulse = qgetenv("PULSE_SERVER"), xdg = qgetenv("XDG_RUNTIME_DIR"),
                         alsaCard = qgetenv("ALSA_CARD"), alsaPcmCard = qgetenv("ALSA_PCM_CARD");
        for (const char *name : { "PULSE_SERVER", "ALSA_CARD", "ALSA_PCM_CARD" })
            qunsetenv(name);
        qputenv("XDG_RUNTIME_DIR", runtime.path().toUtf8());
        qputenv("OSDOS_ASOUND_DIR", asound.toUtf8());
        qputenv("OSDOS_DRM_DIR", (dir.path() + "/drm").toUtf8());
        qputenv("OSDOS_ALSA_CONFIG", (dir.path() + "/asound.conf").toUtf8());
        qputenv("OSDOS_AMIXER", amixer.toUtf8());
        const auto restore = qScopeGuard([&] {
            for (const char *name : { "OSDOS_ASOUND_DIR", "OSDOS_DRM_DIR", "OSDOS_ALSA_CONFIG", "OSDOS_AMIXER" })
                qunsetenv(name);
            const auto put = [](const char *name, const QByteArray &value) {
                if (value.isNull()) qunsetenv(name); else qputenv(name, value);
            };
            put("PULSE_SERVER", pulse); put("XDG_RUNTIME_DIR", xdg);
            put("ALSA_CARD", alsaCard); put("ALSA_PCM_CARD", alsaPcmCard);
        });
        // What amixer has been asked, a line each; and the same taken, for the
        // next look. amixer runs on a thread of its own, so a look waits for
        // what it expects.
        const auto lines = [&log] {
            if (!QFileInfo::exists(log))
                return QStringList();
            return QString::fromUtf8(contents(log)).split('\n', Qt::SkipEmptyParts);
        };
        const auto asked = [&log, &lines] {
            const QStringList all = lines();
            QFile::remove(log);
            return all;
        };
        AppCore core(dir.path(), dir.path());
        AudioOutput audio(&core);
        QVERIFY(audio.available());
        QTest::qWait(200);
        asked();

        // The USB card chosen, at once, the player going on meanwhile.
        const QVariantMap usb { { "card", "Device" }, { "name", "USB Audio Device" } };
        QVERIFY(core.save_setting(QString(), "audio_output", usb));
        QTRY_COMPARE_WITH_TIMEOUT(lines().size(), 4, 5000);
        QCOMPARE(asked(), QStringList({ "-c Device scontents",
                                        "-c Device -q sset 'PCM',0 0dB",
                                        "-c Device -q sset 'Headphone',0 100%",
                                        "-c Device -q sset 'Speaker',0 unmute" }));
        // An mpv process's command line and environment: nothing more.
        QProcessEnvironment env;
        AudioOutput::mpvArgs();
        AudioOutput::applyTo(env);
        QCOMPARE(env.value("ALSA_CARD"), QString("Device"));
        QTest::qWait(300);
        QCOMPARE(asked(), QStringList());
        // Auto, with card0 playing: ALSA's default card, as amixer has it.
        QVERIFY(core.save_setting(QString(), "audio_output", QString()));
        QTRY_VERIFY_WITH_TIMEOUT(!lines().isEmpty(), 5000);
        QTRY_VERIFY_WITH_TIMEOUT(lines().size() >= 4, 5000);
        QCOMPARE(asked().value(0), QString("scontents"));
        // Already full: looked at, nothing set.
        QByteArray full = low;
        full.replace("Playback 40 [46%] [-20.00dB]", "Playback 87 [100%] [0.00dB]")
            .replace("Playback 10 [32%]", "Playback 31 [100%]")
            .replace("Mono: Playback [off]", "Mono: Playback [on]");
        QVERIFY(write(dir.path() + "/scontents", full));
        QVERIFY(core.save_setting(QString(), "audio_output", usb));
        QTRY_COMPARE_WITH_TIMEOUT(lines().size(), 1, 5000);
        QTest::qWait(300);
        QCOMPARE(asked(), QStringList({ "-c Device scontents" }));
        // A test's cards without the stand-in: amixer isn't run.
        qunsetenv("OSDOS_AMIXER");
        QVERIFY(core.save_setting(QString(), "audio_output", QString()));
        QCOMPARE(AudioOutput::card(), QString());
        QTest::qWait(300);
        QVERIFY(!QFileInfo::exists(log));
#endif
    }

    // Quit's Save Logs on the image: OSDOS_MEDIA_DIR (the card's OSD-OS
    // partition) and scripts/save-logs.sh beside the app, the repository's
    // own, run in a process of its own: the reports in Logs/<date_time>/,
    // the folder told relative to the partition, one copy at a time; a
    // partition not there told as such; nothing offered without one.
    void savesLogsToTheCard() {
#ifndef Q_OS_LINUX
        QSKIP("The logs are copied on the OSD/OS image (Linux)");
#else
        QTemporaryDir app;
        QTemporaryDir data;
        QTemporaryDir card;
        QVERIFY(app.isValid() && data.isValid() && card.isValid());
        QVERIFY(QDir(app.path()).mkpath(QStringLiteral("scripts")));
        QVERIFY(QFile::copy(QStringLiteral(OSDOS_SOURCE_DIR "/scripts/save-logs.sh"),
                            app.path() + QStringLiteral("/scripts/save-logs.sh")));
        QFile report(data.path() + QStringLiteral("/stall-report.txt"));
        QVERIFY(report.open(QIODevice::WriteOnly));
        report.write("stalled\n");
        report.close();
        const QByteArray media = qgetenv("OSDOS_MEDIA_DIR");
        const auto restore = qScopeGuard([&media] {
            if (media.isNull())
                qunsetenv("OSDOS_MEDIA_DIR");
            else
                qputenv("OSDOS_MEDIA_DIR", media);
        });

        qunsetenv("OSDOS_MEDIA_DIR");
        AppCore core(app.path(), data.path());
        QVERIFY(!core.canSaveLogs());
        QVERIFY(!core.saveLogs());

        qputenv("OSDOS_MEDIA_DIR", card.path().toUtf8());
        QVERIFY(core.canSaveLogs());
        QSignalSpy saved(&core, &AppCore::logsSaved);
        QVERIFY(core.saveLogs());
        QVERIFY(!core.saveLogs());   // one copy at a time
        QVERIFY(saved.wait(20000));
        QCOMPARE(saved.size(), 1);
        QVERIFY2(saved.at(0).at(0).toBool(), qPrintable(saved.at(0).at(1).toString()));
        const QString folder = saved.at(0).at(1).toString();
        QVERIFY2(QRegularExpression(QStringLiteral("^Logs/\\d{4}-\\d\\d-\\d\\d_\\d\\d-\\d\\d-\\d\\d$")).match(folder).hasMatch(),
                 qPrintable(folder));
        QFile copied(card.path() + QLatin1Char('/') + folder + QStringLiteral("/stall-report.txt"));
        QVERIFY(copied.open(QIODevice::ReadOnly));
        QCOMPARE(copied.readAll(), QByteArray("stalled\n"));

        // The partition gone (not mounted): said so, nothing made.
        qputenv("OSDOS_MEDIA_DIR", (card.path() + QStringLiteral("/gone")).toUtf8());
        QVERIFY(core.saveLogs());
        QVERIFY(saved.wait(20000));
        QCOMPARE(saved.size(), 2);
        QVERIFY(!saved.at(1).at(0).toBool());
        QCOMPARE(saved.at(1).at(1).toString(), QStringLiteral("The card's OSD-OS partition isn't there or can't be written"));
        QVERIFY(!QFileInfo::exists(card.path() + QStringLiteral("/gone")));
#endif
    }

    // The file picker's places (filePlaces()): Home first, each a folder
    // that is there, by a name of its own, and the root last. Windows has
    // each of its drives by its letter in the root's place, which no test
    // here reaches.
    void filePickerPlaces() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        AppCore core(dir.path(), dir.path());
        const QVariantList places = core.filePlaces();
        QVERIFY(places.size() >= 2);
        QCOMPARE(places.first().toMap().value("name").toString(), QString("Home"));
        QCOMPARE(places.first().toMap().value("path").toString(), QDir::homePath());
        QCOMPARE(places.last().toMap().value("name").toString(), QString("Root"));
        QCOMPARE(places.last().toMap().value("path").toString(), QString("/"));
        QStringList names;
        for (const QVariant &place : places) {
            const QVariantMap entry = place.toMap();
            QVERIFY2(QFileInfo(entry.value("path").toString()).isDir(), qPrintable(entry.value("path").toString()));
            QVERIFY2(!names.contains(entry.value("name").toString()), qPrintable(entry.value("name").toString()));
            names << entry.value("name").toString();
        }
    }

    // The modules in the main menu's order, made once as AppCore reads the
    // manifests: by group as Camcorder's menu has them (TV / Movie, Arcade,
    // the rest), within a group by the manifest's menu_order (lower first),
    // then the modules without one (or with one that isn't a number) by
    // name, whatever their folders are called. Everything that lists the
    // modules takes them so: the main menu's rows (scan_for_modules()) and
    // Settings' (get_installed_modules()), and the Arcade page opens on the
    // arcade group's first, Arcade.
    void modulesInTheMainMenusOrder() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        const QStringList menu{ "local_files", "playlists", "plex", "jellyfin", "emby", "youtube", "netflix",
                                "prime_video", "nfc_reader", "weather", "ambient_mode", "arcade", "highscores",
                                "scripts" };
        QJsonObject on;
        for (const QString &name : menu)
            on.insert(QStringLiteral("com.osdos.") + name, QJsonObject{ { "enabled", true } });
        QFile config(data.path() + QStringLiteral("/config.json"));
        QVERIFY(config.open(QIODevice::WriteOnly));
        config.write(QJsonDocument(QJsonObject{ { "modules", on } }).toJson());
        config.close();
        const auto ids = [](const QVariantList &rows, const char *field) {
            QStringList out;
            for (const QVariant &row : rows)
                out << row.toMap().value(field).toString();
            return out;
        };
        QStringList expected;
        for (const QString &name : menu)
            expected << QStringLiteral("com.osdos.") + name;
        {
            AppCore core(QStringLiteral(OSDOS_SOURCE_DIR), data.path());
            QCOMPARE(ids(core.get_installed_modules().toList(), "id"), expected);
            QSignalSpy loaded(&core, &AppCore::modulesLoaded);
            core.scan_for_modules();
            QCOMPARE(loaded.size(), 1);
            QStringList rows;
            for (const QVariant &row : loaded.first().first().toList())
                rows << row.toMap().value("id").toString();
            QCOMPARE(rows, expected);
        }

        // Folders named against the order, groups mixed, a module without a
        // menu_order and one whose isn't a number.
        QTemporaryDir app;
        QVERIFY(app.isValid());
        const auto module = [&](const QString &folder, const QString &name, const QString &group,
                                const QJsonValue &order) {
            QJsonObject manifest{ { "id", "test." + folder }, { "name", name },
                                  { "entry_point_qml", "views/Root.qml" } };
            if (!group.isEmpty())
                manifest.insert("settings_group", group);
            if (!order.isUndefined())
                manifest.insert("menu_order", order);
            QVERIFY(QDir().mkpath(app.path() + "/modules/" + folder));
            QFile file(app.path() + "/modules/" + folder + "/manifest.json");
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QJsonDocument(manifest).toJson());
        };
        module("a_tool", "Tool", "", 5);
        module("b_zed", "Zed", "tv", QJsonValue::Undefined);
        module("c_third", "Third", "tv", 20);
        module("d_game", "Game", "arcade", 10);
        module("e_first", "First", "tv", 10);
        module("f_alpha", "alpha", "tv", QJsonValue::Undefined);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("g_mid: menu_order is not a number"));
        module("g_mid", "Mid", "tv", QStringLiteral("15"));
        module("h_radio", "Radio", "radio", 1);
        module("i_second", "Second", "tv", 15);
        AppCore core(app.path(), data.path());
        QCOMPARE(ids(core.get_installed_modules().toList(), "id"),
                 QStringList({ "test.e_first", "test.i_second", "test.c_third", "test.f_alpha", "test.g_mid",
                               "test.b_zed", "test.d_game", "test.h_radio", "test.a_tool" }));
    }

    // A module's action rows (a manifest's "type": "action", which a
    // settings page's select runs, views/ModuleSettings.qml): each of the
    // app's own modules' names its slot and says what it did ("done"), and
    // one that deletes or signs out asks first ("confirm", a question).
    // invoke_module_action() says whether there was a slot to call, which
    // the page tells the user.
    void moduleActionsAskAndSay() {
        QTemporaryDir data;
        QVERIFY(data.isValid());
        AppCore core(QStringLiteral(OSDOS_SOURCE_DIR), data.path());
        int actions = 0, asking = 0;
        QStringList wrong;
        std::function<void(const QString &, const QVariantList &)> walk =
                [&](const QString &id, const QVariantList &rows) {
            for (const QVariant &entry : rows) {
                const QVariantMap row = entry.toMap();
                if (row.value("type").toString() == QLatin1String("submenu"))
                    walk(id, row.value("settings").toList());
                if (row.value("type").toString() != QLatin1String("action"))
                    continue;
                ++actions;
                const QString name = id + QStringLiteral(": ") + row.value("label").toString();
                const QString confirm = row.value("confirm").toString();
                const QString what = (row.value("label").toString() + QLatin1Char(' ') + row.value("key").toString()
                                      + QLatin1Char(' ') + row.value("action_slot").toString()).toLower();
                bool destroys = false;
                for (const char *word : { "delete", "sign out", "sign_out", "signout", "logout", "remove",
                                          "forget", "reset", "clear", "erase" })
                    destroys = destroys || what.contains(QLatin1String(word));
                if (row.value("action_slot").toString().isEmpty())
                    wrong << name + QStringLiteral(" names no slot");
                if (row.value("done").toString().trimmed().isEmpty())
                    wrong << name + QStringLiteral(" doesn't say what it did");
                if (destroys && confirm.isEmpty())
                    wrong << name + QStringLiteral(" deletes or signs out without asking");
                if (!confirm.isEmpty() && (confirm.size() < 4 || !confirm.endsWith(QLatin1Char('?'))))
                    wrong << name + QStringLiteral(" asks no question: ") + confirm;
                asking += !confirm.isEmpty();
            }
        };
        const QVariantList modules = core.get_installed_modules().toList();
        QVERIFY(modules.size() >= 10);
        for (const QVariant &module : modules) {
            const QString id = module.toMap().value("id").toString();
            walk(id, core.get_module_settings_schema(id).toList());
        }
        QVERIFY2(wrong.isEmpty(), qPrintable(wrong.join(QStringLiteral("; "))));
        // Arcade's and Scripts' rescans, six sign-outs and YouTube's two lists.
        QVERIFY2(actions >= 10, qPrintable(QString::number(actions)));
        QVERIFY2(asking >= 8, qPrintable(QString::number(asking)));

        ActionBackend backend;
        QTest::ignoreMessage(QtWarningMsg, "[AppCore] invoke_module_action: no backend for 'com.osdos.none'");
        QVERIFY(!core.invoke_module_action("com.osdos.none", "rescan"));
        core.registerModule("com.osdos.action_test", "actionBackend", &backend, nullptr);
        QTest::ignoreMessage(QtWarningMsg, QRegularExpression("invoke_module_action: slot 'nothing' not found"));
        QVERIFY(!core.invoke_module_action("com.osdos.action_test", "nothing"));
        QVERIFY(core.invoke_module_action("com.osdos.action_test", "rescan"));
        // Queued: run once the app is back at its loop.
        QCOMPARE(backend.runs, 0);
        QTRY_COMPARE(backend.runs, 1);
    }

    // config.json is read once and kept while the file stays as it was: a
    // setting saved by OSD/OS, or the file edited by hand (its time or size
    // changed), is read afresh.
    void configReadOnceWhileUnchanged() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        AppCore core(dir.path(), dir.path());
        QVERIFY(core.save_setting(QString(), "osd_theme", "VHS"));
        QCOMPARE(core.get_setting(QString(), "osd_theme").toString(), QString("VHS"));
        // The file changed under the app with its time and size as they were
        // (a value of the same length, the time put back): kept as read.
        const QString path = dir.path() + "/config.json";
        const QByteArray saved = contents(path);
        const QDateTime modified = QFileInfo(path).lastModified();
        QByteArray edited = saved;
        edited.replace("\"VHS\"", "\"VH2\"");
        QVERIFY(edited != saved);
        QCOMPARE(edited.size(), saved.size());
        const auto writeFile = [&path, &edited](const QDateTime &time) {
            QFile file(path);
            if (!file.open(QIODevice::WriteOnly) || file.write(edited) != edited.size())
                return false;
            file.close();
            return file.open(QIODevice::ReadWrite) && file.setFileTime(time, QFileDevice::FileModificationTime);
        };
        QVERIFY(writeFile(modified));
        QCOMPARE(QFileInfo(path).lastModified(), modified);
        QCOMPARE(core.get_setting(QString(), "osd_theme").toString(), QString("VHS"));
        // Edited by hand, a second on: read again.
        QVERIFY(writeFile(modified.addSecs(2)));
        QCOMPARE(core.get_setting(QString(), "osd_theme").toString(), QString("VH2"));
        // Saved by OSD/OS: read again at once, whatever the file's time.
        QVERIFY(core.save_setting(QString(), "osd_theme", "Video 1"));
        QCOMPARE(core.get_setting(QString(), "osd_theme").toString(), QString("Video 1"));
        // Gone: the defaults, as before, not what was read.
        QVERIFY(QFile::remove(path));
        QCOMPARE(core.get_setting(QString(), "osd_theme").toString(), QString());
    }

    // A config.json that isn't JSON (a stray comma from editing it by hand):
    // the defaults, nothing saved and the file left as it is, and said on the
    // screen, as the app starts and at a change, not at every one; once it is
    // put right, saved as ever.
    void brokenConfigIsSaid() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + "/config.json";
        const QByteArray broken = R"({"app": {"osd_theme": "VHS",}})";
        const auto writeFile = [&path](const QByteArray &data) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        QVERIFY(writeFile(broken));
        AppCore core(dir.path(), dir.path());
        QCOMPARE(core.setupNotice(), QString());
        core.sayConfigBroken();
        QCOMPARE(core.setupNotice(), QString("The settings can't be read"));
        QVERIFY(core.setupNoticeDetail().contains(QString("config.json")));
        core.dismissSetupNotice();
        QVERIFY(!core.save_setting(QString(), "osd_theme", "Video 1"));
        QCOMPARE(core.setupNotice(), QString());
        QCOMPARE(contents(path), broken);
        // A change alone, nothing said yet.
        AppCore later(dir.path(), dir.path());
        QVERIFY(!later.save_setting_soon(QString(), "volume", 5));
        QCOMPARE(later.setupNotice(), QString("The settings can't be read"));
        QVERIFY(writeFile(R"({"app": {"osd_theme": "VHS"}})"));
        QVERIFY(core.save_setting(QString(), "volume", 5));
        QCOMPARE(core.get_setting(QString(), "osd_theme").toString(), QString("VHS"));
        QCOMPARE(core.setupNotice(), QString());
        // One that is fine, and none: nothing to say.
        AppCore fine(dir.path(), dir.path());
        fine.sayConfigBroken();
        QCOMPARE(fine.setupNotice(), QString());
    }

    // A JSON file as last read or written (CachedJsonFile, config.json's and
    // lists.json's): none, or one empty, is no object and nothing broken; one
    // that isn't JSON is broken and leaves the object as it was; a write is
    // kept as read, and the file read anew once its time or size changes.
    void cachedJsonFile() {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.path() + "/file.json";
        CachedJsonFile file(path);
        QJsonObject read{ { "kept", true } };
        bool broken = true;
        QVERIFY(!file.read(&read, &broken));
        QVERIFY(!broken);
        QVERIFY(QFile(path).open(QIODevice::WriteOnly));
        QVERIFY(!file.read(&read, &broken));
        QVERIFY(!broken);
        {
            QFile garbled(path);
            QVERIFY(garbled.open(QIODevice::WriteOnly));
            garbled.write("{ \"a\": 1, }");
        }
        QVERIFY(!file.read(&read, &broken));
        QVERIFY(broken);
        QCOMPARE(read, QJsonObject({ { "kept", true } }));

        // Written: the file whole, and the object kept as read.
        QVERIFY(file.write(QJsonObject{ { "a", "one" } }, QJsonDocument::Compact));
        QCOMPARE(contents(path), QByteArray("{\"a\":\"one\"}"));
        const QDateTime modified = QFileInfo(path).lastModified();
        const auto writeFile = [&path](const QByteArray &data, const QDateTime &time) {
            QFile edited(path);
            if (!edited.open(QIODevice::WriteOnly) || edited.write(data) != data.size())
                return false;
            edited.close();
            return edited.open(QIODevice::ReadWrite) && edited.setFileTime(time, QFileDevice::FileModificationTime);
        };
        QVERIFY(writeFile("{\"a\":\"two\"}", modified));
        QVERIFY(file.read(&read, &broken));
        QVERIFY(!broken);
        QCOMPARE(read.value("a").toString(), QString("one"));
        // Its time changed, or its size: read anew.
        QVERIFY(writeFile("{\"a\":\"two\"}", modified.addSecs(2)));
        QVERIFY(file.read(&read));
        QCOMPARE(read.value("a").toString(), QString("two"));
        QVERIFY(writeFile("{\"a\":\"three\"}", modified.addSecs(2)));
        QVERIFY(file.read(&read));
        QCOMPARE(read.value("a").toString(), QString("three"));
        // Made broken by hand after a good read: broken, not the old object.
        QVERIFY(writeFile("{\"a\":", modified.addSecs(4)));
        QVERIFY(!file.read(&read, &broken));
        QVERIFY(broken);
        // Gone: nothing, not what was read.
        QVERIFY(file.write(QJsonObject{ { "a", "four" } }, QJsonDocument::Indented));
        QVERIFY(QFile::remove(path));
        read = QJsonObject();
        QVERIFY(!file.read(&read, &broken));
        QVERIFY(!broken);
        QVERIFY(read.isEmpty());

        // One that can't be written: false, and nothing kept of it.
        CachedJsonFile nowhere(dir.path() + "/no/such/folder/file.json");
        QVERIFY(!nowhere.write(QJsonObject{ { "a", 1 } }, QJsonDocument::Compact));
        QVERIFY(!nowhere.read(&read));
    }

    // What of a text OSD/OS Setup's file is (setupfile::parse()), checked as
    // the card's applier checks it, and its settings merged key by key.
    void setupFileChecked() {
        setupfile::Setup setup;
        QString why;
        QVERIFY(!setupfile::parse("not json", &setup, &why));
        QCOMPARE(why, QString("not JSON"));
        QVERIFY(!setupfile::parse("[1]", &setup, &why));
        QCOMPARE(why, QString("not OSD/OS Setup's settings"));
        QVERIFY(!setupfile::parse(R"({"osdos_setup": true})", &setup, &why));
        QCOMPARE(why, QString("not OSD/OS Setup's settings"));
        QVERIFY(!setupfile::parse(R"({"osdos_setup": 2})", &setup, &why));
        QCOMPARE(why, QString("of version 2, which this OSD/OS doesn't know"));
        QVERIFY(!setupfile::parse(R"({"osdos_setup": 1, "config": {"app": {"volume": 1e400}}})", &setup, &why));
        QVERIFY2(why.startsWith("not JSON"), qPrintable(why));
        QVERIFY(!setupfile::parse(QByteArray(1024 * 1024 + 1, ' '), &setup, &why));
        QCOMPARE(why, QString("bigger than a settings file is"));
        // A user without a password and a key of more than letters and
        // digits are left out, as are config's parts that aren't objects
        // and the parts a computer has no use for.
        QVERIFY(setupfile::parse(R"({"osdos_setup": 1, "retroachievements": {"user": "a", "key": "no key!"},
                                     "config": {"app": "x", "modules": {"m": {"k": 1}}, "lists": {}},
                                     "display": {"preset": "jamma"}, "system": {"password_hash": "$6$x$y",
                                     "keyboard": "tr"}})", &setup, &why));
        QVERIFY(setup.account.isEmpty());
        QCOMPARE(setup.config.keys(), QStringList({ "modules" }));
        QCOMPARE(setup.cardOnly, QStringList({ "the display output", "the password", "the keyboard" }));
        // A device's sign-in in the password's place (Export to OSD/OS
        // Setup): the user and the token; a token not like one, nothing.
        QVERIFY(setupfile::parse(R"({"osdos_setup": 1, "retroachievements": {"user": " a ", "token": "Tok1"}})", &setup, &why));
        QCOMPARE(setup.account, QJsonDocument::fromJson(R"({"user": "a", "token": "Tok1"})").object());
        QVERIFY(setupfile::parse(R"({"osdos_setup": 1, "retroachievements": {"user": "a", "token": "../x"}})", &setup, &why));
        QVERIFY(setup.account.isEmpty());
        // The Arcade's favourites: MAME's names and TAD reComp mods' alone,
        // each once, in small letters; another module's left out.
        QVERIFY(setupfile::parse(R"({"osdos_setup": 1, "favorites": {"com.osdos.arcade": ["SF2", "1942", "sf2", "../x", 3,
                                                                       "Cabal-Hack-1.2", "cabal-a/b", "cabal-a b"],
                                                                       "com.osdos.plex": ["a"]}})", &setup, &why));
        QCOMPARE(setup.favorites, QStringList({ "sf2", "1942", "cabal-hack-1.2" }));
        QTemporaryDir favoritesData;
        QVERIFY(setupfile::writeFavorites(setup.favorites, favoritesData.path(), &why));
        QFile written(favoritesData.path() + "/arcade/favorites-setup.json");
        QVERIFY(written.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(written.readAll()).object(),
                 QJsonDocument::fromJson(R"({"favorites": ["sf2", "1942", "cabal-hack-1.2"]})").object());
        QCOMPARE(setupfile::favoritesLine(2), QString("Arcade favorites: 2, added as the games are read"));
        // Objects key by key, anything else in place of what was there.
        const QJsonObject into = QJsonDocument::fromJson(R"({"a": {"x": 1, "y": [1]}, "b": 2})").object();
        const QJsonObject update = QJsonDocument::fromJson(R"({"a": {"y": [2], "z": {"q": 1}}, "b": {"c": 3}})").object();
        QCOMPARE(setupfile::merged(into, update),
                 QJsonDocument::fromJson(R"({"a": {"x": 1, "y": [2], "z": {"q": 1}}, "b": {"c": 3}})").object());
        QCOMPARE(setupfile::count(update), 3);
    }

    // OSD/OS Setup's file in the data folder as the app starts
    // (setupfile::applyAtStart()): taken off the disk first, its settings
    // merged into config.json, the RetroAchievements account handed on,
    // owner-only, and what a card alone sets named. One that isn't such a
    // file goes all the same, with whatever passwords it had; a config.json
    // that can't be read is left as it is.
    void setupFileTakenAsTheAppStarts() {
        QTemporaryDir dir;
        const QString data = dir.path();
        const QString setupPath = data + "/osdos-setup.json";
        const auto write = [](const QString &path, const QByteArray &bytes) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size();
        };
        QVERIFY(write(data + "/config.json", R"({"app": {"color_scheme": "Video 1", "subtitles": {"lang": "en"}},
                                                 "modules": {"plex": {"server": "a"}}})"));
        // With a Windows editor's BOM.
        QVERIFY(write(setupPath, "\xEF\xBB\xBF" R"({"osdos_setup": 1,
            "device": {"name": "arcade-1", "kind": "arcade"},
            "wifi": {"country": "TR", "ssid": "home", "password": "secret"},
            "system": {"timezone": "Europe/Istanbul", "ssh": {"enabled": false}},
            "retroachievements": {"user": " player ", "password": "pw", "key": "ABC123"},
            "config": {"app": {"osd_theme": "Arcade", "subtitles": {"size": "Large"}},
                       "modules": {"arcade": {"engine": "MAME"}}, "other": {"x": 1}}})"));
        QCOMPARE(setupfile::places(data).first(), QDir::cleanPath(setupPath));
        const setupfile::Result result = setupfile::applyAtStart(data);
        QVERIFY2(result.ok, qPrintable(result.lines.join('\n')));
        QCOMPARE(result.applied, 2);
        QVERIFY(!QFile::exists(setupPath));
        QCOMPARE(result.lines.first(), QString("From osdos-setup.json in the data folder"));
        const QJsonObject config = QJsonDocument::fromJson(contents(data + "/config.json")).object();
        const QJsonObject app = config["app"].toObject();
        QCOMPARE(app["color_scheme"].toString(), QString("Video 1"));
        QCOMPARE(app["osd_theme"].toString(), QString("Arcade"));
        QCOMPARE(app["subtitles"].toObject()["lang"].toString(), QString("en"));
        QCOMPARE(app["subtitles"].toObject()["size"].toString(), QString("Large"));
        QCOMPARE(config["modules"].toObject()["plex"].toObject()["server"].toString(), QString("a"));
        QCOMPARE(config["modules"].toObject()["arcade"].toObject()["engine"].toString(), QString("MAME"));
        QVERIFY(!config.contains("other"));
        const QString accountPath = data + "/arcade/retroachievements-setup.json";
        const QJsonObject account = QJsonDocument::fromJson(contents(accountPath)).object();
        QCOMPARE(account["user"].toString(), QString("player"));
        QCOMPARE(account["password"].toString(), QString("pw"));
        QCOMPARE(account["key"].toString(), QString("ABC123"));
#ifdef Q_OS_UNIX
        QCOMPARE(QFile::permissions(accountPath) & (QFileDevice::ReadGroup | QFileDevice::ReadOther),
                 QFileDevice::Permissions());
#endif
        QCOMPARE(result.lines.mid(1), QStringList({
            "OSD/OS settings: 3 set",
            "RetroAchievements: player, signed in with the password; Web API key kept",
            "Not set here: the device's name, Wi-Fi, SSH and the time zone, which an OSD/OS card alone sets" }));
        QCOMPARE(setupfile::noticeTitle(result, setupfile::Taken::AtStart), QString("OSD/OS Setup applied"));
        // None there: nothing to say.
        QVERIFY(setupfile::applyAtStart(data).lines.isEmpty());
        QCOMPARE(setupfile::noticeTitle(setupfile::Result(), setupfile::Taken::AtStart), QString());

        QVERIFY(write(setupPath, R"({"wifi": {"password": "secret"}})"));
        setupfile::Result refused = setupfile::applyAtStart(data);
        QVERIFY(!refused.ok);
        QVERIFY(!QFile::exists(setupPath));
        QVERIFY2(refused.lines.first().endsWith("deleted, not applied: not OSD/OS Setup's settings"),
                 qPrintable(refused.lines.first()));
        QCOMPARE(setupfile::noticeTitle(refused, setupfile::Taken::AtStart), QString("OSD/OS Setup not applied"));
        // A config.json that holds nothing, as the app takes it: none.
        QVERIFY(write(data + "/config.json", " \n"));
        QVERIFY(write(setupPath, R"({"osdos_setup": 1, "config": {"app": {"osd_theme": "VHS"}}})"));
        const setupfile::Result onEmpty = setupfile::applyAtStart(data);
        QVERIFY2(onEmpty.ok, qPrintable(onEmpty.lines.join('\n')));
        QCOMPARE(QJsonDocument::fromJson(contents(data + "/config.json")).object()["app"].toObject()["osd_theme"]
                     .toString(), QString("VHS"));
        QVERIFY(write(data + "/config.json", "{\"app\": {"));
        QVERIFY(write(setupPath, R"({"osdos_setup": 1, "config": {"app": {"osd_theme": "VHS"}},
                                     "retroachievements": {"key": "K1"}})"));
        refused = setupfile::applyAtStart(data);
        QVERIFY(!refused.ok);
        QCOMPARE(refused.applied, 1);
        QCOMPARE(contents(data + "/config.json"), QByteArray("{\"app\": {"));
        QCOMPARE(setupfile::noticeTitle(refused, setupfile::Taken::AtStart), QString("OSD/OS Setup partly applied"));
    }

    // Settings → System → Paste OSD/OS Setup (AppCore::applySetupText()): the
    // settings set at once, each one that changed told as Settings tells it
    // (a value of values by its dotted keys), the account handed to the
    // Arcade module, and the notice saying so.
    void setupTextPastedAtOnce() {
        QTemporaryDir dir;
        AppCore core(dir.path(), dir.path());
        QVERIFY(core.save_setting("", "osd_theme", "VHS"));
        QVERIFY(core.save_setting("plex", "libraries.a", "On"));
        QSignalSpy app(&core, &AppCore::appSettingChanged);
        QSignalSpy module(&core, &AppCore::moduleSettingChanged);
        QSignalSpy account(&core, &AppCore::setupAccountWritten);
        QVariantMap notice = core.applySetupText(R"({"osdos_setup": 1,
            "config": {"app": {"osd_theme": "VHS", "window_mode": "On"},
                       "modules": {"plex": {"libraries": {"a": "On", "b": "Off"}}, "arcade": {"enabled": false}}},
            "retroachievements": {"key": "K1"}, "display": {"preset": "jamma"}})");
        QVERIFY(notice["ok"].toBool());
        QCOMPARE(notice["title"].toString(), QString("OSD/OS Setup pasted"));
        QCOMPARE(notice["detail"].toString(), QString("OSD/OS settings: 5 set\nRetroAchievements: Web API key kept\n"
                                                      "Not set here: the display output, which an OSD/OS card alone sets"));
        QCOMPARE(app.count(), 1);
        QCOMPARE(app.at(0), QVariantList({ "window_mode", "On" }));
        QCOMPARE(module.count(), 2);
        QCOMPARE(module.at(0), QVariantList({ "arcade", "enabled", false }));
        QCOMPARE(module.at(1), QVariantList({ "plex", "libraries.b", "Off" }));
        QCOMPARE(account.count(), 1);
        QCOMPARE(core.get_setting("plex", "libraries.a").toString(), QString("On"));
        QCOMPARE(core.get_setting("plex", "libraries.b").toString(), QString("Off"));
        QCOMPARE(QJsonDocument::fromJson(contents(dir.path() + "/arcade/retroachievements-setup.json")).object()["key"]
                     .toString(), QString("K1"));
        notice = core.applySetupText("  \n");
        QCOMPARE(notice["title"].toString(), QString("Nothing to paste"));
        notice = core.applySetupText("{\"x\": 1}");
        QVERIFY(!notice["ok"].toBool());
        QCOMPARE(notice["title"].toString(), QString("Not pasted"));
        QCOMPARE(notice["detail"].toString(), QString("What was pasted is not OSD/OS Setup's settings"));
        notice = core.applySetupText(R"({"osdos_setup": 1, "wifi": {"ssid": "home"}})");
        QCOMPARE(notice["title"].toString(), QString("Nothing set from OSD/OS Setup"));
        QCOMPARE(app.count(), 1);

        // A config.json that can't be read is left as it is: the settings
        // aren't set, the account is, and the notice says it was partly
        // pasted; with the settings alone, that it wasn't.
        QFile config(dir.path() + "/config.json");
        QVERIFY(config.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QVERIFY(config.write("{\"app\": {") > 0);
        config.close();
        notice = core.applySetupText(R"({"osdos_setup": 1, "config": {"app": {"osd_theme": "Arcade"}},
            "retroachievements": {"key": "K2"}})");
        QVERIFY(!notice["ok"].toBool());
        QCOMPARE(notice["title"].toString(), QString("OSD/OS Setup partly pasted"));
        QCOMPARE(notice["detail"].toString(), QString("OSD/OS settings: not set: config.json couldn't be read, and is "
                                                      "left as it is\nRetroAchievements: Web API key kept"));
        QCOMPARE(account.count(), 2);
        QCOMPARE(contents(dir.path() + "/config.json"), QByteArray("{\"app\": {"));
        notice = core.applySetupText(R"({"osdos_setup": 1, "config": {"app": {"osd_theme": "Arcade"}}})");
        QVERIFY(!notice["ok"].toBool());
        QCOMPARE(notice["title"].toString(), QString("Not pasted"));
        QCOMPARE(app.count(), 1);
    }
};
QTEST_GUILESS_MAIN(ReliabilityTest)
#include "reliability_test.moc"
