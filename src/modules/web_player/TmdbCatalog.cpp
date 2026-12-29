#include "TmdbCatalog.h"
#include "AppCore.h"
#include "../arcade/Http.h"
#include "util/LegacyNames.h"
#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>
#include <QDebug>
#include <algorithm>
#include <memory>
#include <utility>

namespace {

// Wikimedia asks every client to say who it is.
const char *const kUserAgent = "OSD/OS (https://github.com/mehmetraif/OSD-OS)";
constexpr int kTimeoutMs = 12000;
// A list that failed is shown empty for this long before it is asked for again,
// so a tree refreshing on the failure can't loop on it.
constexpr qint64 kRetryAfterMs = 15000;
// TMDB's limit is on the requests of a second or so. The pause it asks for,
// or this one where its answer names none, is waited out, up to the longest
// anyone would sit through and so many times for one request.
constexpr int kPauseSeconds = 5;
constexpr qint64 kLongestPauseMs = 15000;
constexpr int kMostTurnedAway = 3;

QVariantMap folder(const QString &name, const QString &path) {
    return { { "name", name }, { "path", path }, { "isFolder", true } };
}

QVariantMap action(const QString &name, const QString &kind, const QString &path) {
    return { { "name", name }, { "path", path }, { "isFolder", false }, { "kind", kind } };
}

QString encoded(const QList<QPair<QString, QString>> &query) {
    QStringList pairs;
    for (const auto &kv : query)
        pairs << kv.first + QLatin1Char('=') + QString::fromLatin1(QUrl::toPercentEncoding(kv.second));
    return pairs.join(QLatin1Char('&'));
}

// The title for scripts/web-title.js, after the address of the service's
// search: its name as the catalogue has it and in every language TMDB knows
// one in, since the service's page is in the account's own language.
QString titleMark(const QVariantMap &title, const QVariantMap &json) {
    const bool movie = title.value(QStringLiteral("mediaType")).toString() == QLatin1String("movie");
    const QString nameKey = movie ? QStringLiteral("title") : QStringLiteral("name");
    QStringList names{ title.value(QStringLiteral("title")).toString(), json.value(nameKey).toString(),
                       json.value(QStringLiteral("original_") + nameKey).toString() };
    const QVariantList translations = json.value(QStringLiteral("translations")).toMap()
                                          .value(QStringLiteral("translations")).toList();
    for (const QVariant &translation : translations)
        names << translation.toMap().value(QStringLiteral("data")).toMap().value(nameKey).toString();
    names.removeAll(QString());
    names.removeDuplicates();
    QJsonObject mark{ { QStringLiteral("names"), QJsonArray::fromStringList(names) },
                      { QStringLiteral("type"), movie ? QStringLiteral("movie") : QStringLiteral("tv") } };
    const int year = json.value(movie ? QStringLiteral("release_date") : QStringLiteral("first_air_date"))
                         .toString().left(4).toInt();
    if (year > 0)
        mark.insert(QStringLiteral("year"), year);
    return QStringLiteral("#osdos-title=")
           + QString::fromLatin1(QUrl::toPercentEncoding(
                 QString::fromUtf8(QJsonDocument(mark).toJson(QJsonDocument::Compact))));
}

} // namespace

TmdbCatalog::TmdbCatalog(const QString &dataRoot, AppCore *appCore, const Service &service,
                         QObject *parent)
    : QObject(parent), m_dataRoot(dataRoot), m_appCore(appCore), m_service(service)
{
    // Overridable so tests can stand a local server in for TMDB and Wikidata.
    m_tmdbUrl = legacy::env("TMDB_URL", QStringLiteral("https://api.themoviedb.org/3"));
    m_wikidataUrl = legacy::env("WIKIDATA_URL",
                                         QStringLiteral("https://query.wikidata.org/sparql"));
    m_nam.setTransferTimeout(kTimeoutMs);
    m_pause.setSingleShot(true);
    connect(&m_pause, &QTimer::timeout, this, [this] {
        const QList<Request> waiting = std::exchange(m_putOff, {});
        for (const Request &asked : waiting)
            send(asked);
    });
}

void TmdbCatalog::setRegion(const QString &region) {
    if (region.isEmpty() || region == m_region) return;
    m_region = region;
    forget();
}

void TmdbCatalog::setLanguage(const QString &language) {
    if (language.isEmpty() || language == m_language) return;
    m_language = language;
    forget();
}

void TmdbCatalog::forget() {
    ++m_generation;
    m_providerId = 0;
    m_providerLookup = false;
    m_waitingForProvider.clear();
    m_genres.clear();
    m_genresLoading.clear();
    m_lists.clear();
    m_searches.clear();
    m_carried.clear();
    m_searching.clear();
    m_putOff.clear();
    m_failedAt.clear();
    m_details.clear();
}

QString TmdbCatalog::apiKey() const {
    // Settings' TMDB Key first, typed in either module that reads the
    // catalogue (one key serves both); else the file's.
    if (m_appCore) {
        for (const char *id : { "com.osdos.netflix", "com.osdos.prime_video" }) {
            const QString key = m_appCore->get_setting(QLatin1String(id), QStringLiteral("tmdb_api_key"))
                                    .toString().trimmed();
            if (!key.isEmpty())
                return key;
        }
    }
    QFile f(m_dataRoot + QStringLiteral("/tmdb_api_key.txt"));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    for (const QByteArray &line : f.readAll().split('\n')) {
        const QString key = QString::fromUtf8(line).trimmed();
        if (!key.isEmpty() && !key.startsWith(QLatin1Char('#')))
            return key;
    }
    return {};
}

void TmdbCatalog::setProblem(const QString &problem, bool keyMissing) {
    if (problem == m_problem && keyMissing == m_keyMissing) return;
    m_problem = problem;
    m_keyMissing = keyMissing;
    emit problemChanged();
}

bool TmdbCatalog::failedRecently(const QString &path) const {
    const qint64 at = m_failedAt.value(path, 0);
    return at > 0 && QDateTime::currentMSecsSinceEpoch() - at < kRetryAfterMs;
}

QVariant TmdbCatalog::listing(const QString &path, bool preview) {
    Q_UNUSED(preview)
    if (path == QLatin1String("home")) {
        // A visit starts clean: what still stands in the way says so again
        // when the entries under it are asked for.
        setProblem(QString());
        return QVariantList{
            action(QStringLiteral("Search"), QStringLiteral("search"), QStringLiteral("home/search")),
            folder(QStringLiteral("Movies"), QStringLiteral("movie")),
            folder(QStringLiteral("Series"), QStringLiteral("tv")),
            action(m_service.homeLabel, QStringLiteral("home"), QStringLiteral("home/site")),
        };
    }
    if (apiKey().isEmpty()) {
        setProblem(QStringLiteral("No TMDB API key: type one in this module's settings,"
                                  " TMDB Key (free from themoviedb.org, Settings, API)"), true);
        return QVariantList();
    }
    if (failedRecently(path)) {
        setProblem(m_failure);
        return m_searches.value(path);
    }

    const QString head = path.section(QLatin1Char('/'), 0, 0);
    if (path == QLatin1String("movie") || path == QLatin1String("tv")) {
        if (m_genres.contains(path))
            return m_genres.value(path);
        fetchGenres(path);
        return QVariant();
    }
    if (head == QLatin1String("search")) {
        if (m_searches.contains(path) && !m_failedAt.contains(path))
            return m_searches.value(path);
        search(path, path.section(QLatin1Char('/'), 1));
        return QVariant();
    }
    if ((head == QLatin1String("movie") || head == QLatin1String("tv")) && path.contains(QLatin1Char('/'))) {
        const TitleList list = m_lists.value(path);
        if (list.pages > 0) {
            QVariantList entries = list.titles;
            // While the next page is on its way, the line says so.
            if (list.pages < list.totalPages)
                entries.append(action(list.loading ? QStringLiteral("Loading…") : QStringLiteral("More…"),
                                      QStringLiteral("more"), path + QStringLiteral("#more")));
            return entries;
        }
        fetchPage(path);
        return QVariant();
    }
    return QVariantList();
}

void TmdbCatalog::loadMore(const QString &path) {
    const TitleList list = m_lists.value(path);
    if (list.pages == 0 || list.pages >= list.totalPages)
        return;
    fetchPage(path);
    // The folder again at once, its last line reading Loading….
    if (m_lists.value(path).loading)
        QTimer::singleShot(0, this, [this, path]() { emit listingReady(path); });
}

void TmdbCatalog::get(const QString &endpoint, QList<QPair<QString, QString>> query,
                      std::function<void(const QVariantMap &)> done, bool waits) {
    const QString key = apiKey();
    QNetworkRequest request;
    // A v4 read access token is a JWT; a v3 key goes in the query.
    if (key.startsWith(QLatin1String("eyJ")))
        request.setRawHeader("Authorization", "Bearer " + key.toUtf8());
    else
        query.append({ QStringLiteral("api_key"), key });
    request.setUrl(QUrl(m_tmdbUrl + endpoint + QLatin1Char('?') + encoded(query)));
    request.setRawHeader("Accept", "application/json");
    request.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(kUserAgent));

    send({ request, std::move(done), waits, m_generation, 0 });
}

void TmdbCatalog::fail(const QString &why, const std::function<void(const QVariantMap &)> &done) {
    m_failure = why;
    setProblem(m_failure);
    done({});
}

void TmdbCatalog::putOff(const Request &asked) {
    const qint64 left = m_pausedUntil - QDateTime::currentMSecsSinceEpoch();
    if (!asked.waits || left > kLongestPauseMs || asked.turnedAway >= kMostTurnedAway) {
        // On the next turn, never from inside the call that asks.
        QTimer::singleShot(0, this, [this, asked] {
            if (asked.generation == m_generation)
                fail(QStringLiteral("TMDB is busy: try again in a minute"), asked.done);
        });
        return;
    }
    m_putOff.append(asked);
    m_pause.start(int(std::max<qint64>(left, 1)));
    setProblem(QStringLiteral("TMDB is busy: waiting a few seconds"));
}

void TmdbCatalog::send(const Request &asked) {
    if (m_pausedUntil > QDateTime::currentMSecsSinceEpoch()) {
        putOff(asked);
        return;
    }
    QNetworkReply *reply = m_nam.get(asked.request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, asked]() {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // The pause is TMDB's whoever asked for what.
        if (arcadehttp::asksForAPause(status)) {
            m_pausedUntil = std::max(m_pausedUntil, QDateTime::currentMSecsSinceEpoch()
                                                        + qint64(arcadehttp::pauseAsked(reply, kPauseSeconds)) * 1000);
        }
        // Asked for another region or language than the one now set.
        if (asked.generation != m_generation)
            return;
        if (arcadehttp::asksForAPause(status)) {
            qWarning("[TMDB] %s: HTTP %d, asks for a pause", qPrintable(reply->url().path()), status);
            Request again = asked;
            ++again.turnedAway;
            putOff(again);
            return;
        }
        if (status == 401) {
            fail(QStringLiteral("TMDB turned the API key down: check the TMDB Key in Settings"), asked.done);
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            // The status and Qt's error code, not errorString(): that names
            // the whole URL, the API key in its query among it, and the log
            // goes where others read it (osdos.log, the journal, Save Logs).
            qWarning("[TMDB] %s: HTTP %d, network error %d", qPrintable(reply->url().path()), status,
                     static_cast<int>(reply->error()));
            fail(QStringLiteral("Could not reach TMDB: check the network"), asked.done);
            return;
        }
        // Not while others still wait: the line says what the page waits for.
        if (m_putOff.isEmpty())
            setProblem(QString());
        asked.done(QJsonDocument::fromJson(reply->readAll()).object().toVariantMap());
    });
}

void TmdbCatalog::withProvider(std::function<void()> then) {
    if (m_providerId > 0) {
        then();
        return;
    }
    m_waitingForProvider.append(std::move(then));
    if (m_providerLookup)
        return;
    m_providerLookup = true;
    get(QStringLiteral("/watch/providers/movie"),
        { { QStringLiteral("watch_region"), m_region }, { QStringLiteral("language"), m_language } },
        [this](const QVariantMap &json) {
            m_providerLookup = false;
            // A lookup that failed (no network yet, a key refused) settles
            // nothing: what waited goes on with the service's usual id, and
            // the next request asks again rather than keeping that id for
            // the run.
            const bool answered = !json.isEmpty();
            int id = 0;
            for (const QVariant &v : json.value(QStringLiteral("results")).toList()) {
                const QVariantMap provider = v.toMap();
                if (provider.value(QStringLiteral("provider_name")).toString()
                        .compare(m_service.providerName, Qt::CaseInsensitive) == 0) {
                    id = provider.value(QStringLiteral("provider_id")).toInt();
                    break;
                }
            }
            m_providerId = id > 0 ? id : m_service.fallbackProviderId;
            const auto waiting = std::exchange(m_waitingForProvider, {});
            for (const auto &f : waiting)
                f();
            if (!answered)
                m_providerId = 0;
        });
}

void TmdbCatalog::fetchGenres(const QString &type) {
    if (m_genresLoading.contains(type))
        return;
    m_genresLoading.append(type);
    get(QStringLiteral("/genre/%1/list").arg(type), { { QStringLiteral("language"), m_language } },
        [this, type](const QVariantMap &json) {
            m_genresLoading.removeAll(type);
            if (json.isEmpty()) {
                m_failedAt.insert(type, QDateTime::currentMSecsSinceEpoch());
            } else {
                QVariantList entries{ folder(QStringLiteral("Popular"), type + QStringLiteral("/popular")) };
                for (const QVariant &v : json.value(QStringLiteral("genres")).toList()) {
                    const QVariantMap genre = v.toMap();
                    entries.append(folder(genre.value(QStringLiteral("name")).toString(),
                                          QStringLiteral("%1/genre/%2").arg(type)
                                              .arg(genre.value(QStringLiteral("id")).toInt())));
                }
                m_genres.insert(type, entries);
            }
            emit listingReady(type);
        });
}

void TmdbCatalog::fetchPage(const QString &path) {
    if (m_lists[path].loading)
        return;
    m_lists[path].loading = true;
    withProvider([this, path]() {
        const QString type = path.section(QLatin1Char('/'), 0, 0);
        QList<QPair<QString, QString>> query{
            { QStringLiteral("language"), m_language },
            { QStringLiteral("watch_region"), m_region },
            { QStringLiteral("with_watch_providers"), QString::number(m_providerId) },
            // On the subscription, not to rent or buy.
            { QStringLiteral("with_watch_monetization_types"), QStringLiteral("flatrate") },
            { QStringLiteral("sort_by"), QStringLiteral("popularity.desc") },
            { QStringLiteral("page"), QString::number(m_lists.value(path).pages + 1) },
        };
        if (path.section(QLatin1Char('/'), 1, 1) == QLatin1String("genre"))
            query.append({ QStringLiteral("with_genres"), path.section(QLatin1Char('/'), 2, 2) });
        get(QStringLiteral("/discover/") + type, query, [this, path, type](const QVariantMap &json) {
            TitleList &list = m_lists[path];
            list.loading = false;
            if (json.isEmpty()) {
                if (list.pages == 0)
                    m_failedAt.insert(path, QDateTime::currentMSecsSinceEpoch());
            } else {
                for (const QVariant &r : json.value(QStringLiteral("results")).toList())
                    list.titles.append(titleEntry(r.toMap(), type));
                list.pages = json.value(QStringLiteral("page")).toInt();
                // TMDB serves no page past 500.
                list.totalPages = qMin(json.value(QStringLiteral("total_pages")).toInt(), 500);
            }
            emit listingReady(path);
        });
    });
}

void TmdbCatalog::search(const QString &path, const QString &words) {
    if (m_searching.contains(path))
        return;
    m_searching.append(path);
    withProvider([this, path, words]() {
        // As it is now: a lookup that failed leaves the service's usual id
        // for this search alone.
        const int provider = m_providerId;
        get(QStringLiteral("/search/multi"),
            { { QStringLiteral("query"), words }, { QStringLiteral("language"), m_language },
              { QStringLiteral("include_adult"), QStringLiteral("false") } },
            [this, path, provider](const QVariantMap &json) {
                if (json.isEmpty()) {
                    // Failed, not found nothing: asked again after a while.
                    m_searching.removeAll(path);
                    m_failedAt.insert(path, QDateTime::currentMSecsSinceEpoch());
                    emit listingReady(path);
                    return;
                }
                QVariantList candidates;
                for (const QVariant &v : json.value(QStringLiteral("results")).toList()) {
                    const QVariantMap r = v.toMap();
                    const QString type = r.value(QStringLiteral("media_type")).toString();
                    if (type == QLatin1String("movie") || type == QLatin1String("tv"))
                        candidates.append(titleEntry(r, type));
                }
                const auto finish = [this, path](const QVariantList &titles) {
                    m_searches.insert(path, titles);
                    m_searching.removeAll(path);
                    emit listingReady(path);
                };
                // The matches the service carries here, in TMDB's order, as
                // far as they are known.
                const auto known = [this, candidates] {
                    QVariantList titles;
                    for (const QVariant &c : candidates) {
                        if (m_carried.value(c.toMap().value(QStringLiteral("path")).toString()))
                            titles.append(c);
                    }
                    return titles;
                };
                m_failedAt.remove(path);
                // Those a search before was answered for aren't asked again.
                QVariantList unknown;
                for (const QVariant &c : std::as_const(candidates)) {
                    if (!m_carried.contains(c.toMap().value(QStringLiteral("path")).toString()))
                        unknown.append(c);
                }
                if (unknown.isEmpty()) {
                    finish(known());
                    return;
                }
                auto pending = std::make_shared<int>(unknown.size());
                auto failed  = std::make_shared<bool>(false);
                for (const QVariant &title : std::as_const(unknown)) {
                    const QVariantMap c = title.toMap();
                    get(QStringLiteral("/%1/%2/watch/providers")
                            .arg(c.value(QStringLiteral("mediaType")).toString())
                            .arg(c.value(QStringLiteral("tmdbId")).toInt()),
                        {},
                        [this, path, provider, pending, failed, known, finish,
                         titlePath = c.value(QStringLiteral("path")).toString()](const QVariantMap &providers) {
                            // An answer always carries the title's id: nothing
                            // at all is a request that failed, and a search
                            // short of that title is shown as far as it got
                            // and asked for again after a while.
                            if (providers.isEmpty()) {
                                *failed = true;
                            } else {
                                const QVariantMap here = providers.value(QStringLiteral("results")).toMap()
                                                             .value(m_region).toMap();
                                bool carried = false;
                                for (const QVariant &p : here.value(QStringLiteral("flatrate")).toList())
                                    carried = carried || p.toMap().value(QStringLiteral("provider_id")).toInt() == provider;
                                m_carried.insert(titlePath, carried);
                            }
                            if (--*pending > 0)
                                return;
                            if (*failed)
                                m_failedAt.insert(path, QDateTime::currentMSecsSinceEpoch());
                            finish(known());
                        });
                }
            });
    });
}

QVariantMap TmdbCatalog::titleEntry(const QVariantMap &result, const QString &type) const {
    const bool movie = type == QLatin1String("movie");
    const QString title = result.value(movie ? QStringLiteral("title") : QStringLiteral("name")).toString();
    const QString year = result.value(movie ? QStringLiteral("release_date")
                                            : QStringLiteral("first_air_date")).toString().left(4);
    const int id = result.value(QStringLiteral("id")).toInt();
    return {
        { "name", year.isEmpty() ? title : QStringLiteral("%1 (%2)").arg(title, year) },
        { "path", QStringLiteral("title/%1/%2").arg(type).arg(id) },
        { "isFolder", false },
        { "kind", QStringLiteral("title") },
        { "title", title },
        { "mediaType", type },
        { "tmdbId", id },
    };
}

void TmdbCatalog::resolveTitleUrl(const QVariantMap &title) {
    const QString path = title.value(QStringLiteral("path")).toString();
    const QString name = title.value(QStringLiteral("title")).toString();
    const QString search = m_service.searchUrl.arg(QString::fromLatin1(QUrl::toPercentEncoding(name)));
    const QString type = title.value(QStringLiteral("mediaType")).toString();
    const int id = title.value(QStringLiteral("tmdbId")).toInt();
    const bool marks = m_service.searchOpensTitle;
    if (id <= 0 || m_service.wikidataProperty.isEmpty()) {
        emit titleUrlReady(path, marks ? search + titleMark(title, {}) : search);
        return;
    }
    // Wikidata keeps the service's id for many titles, next to TMDB's id or
    // IMDb's; more of them have IMDb's, which TMDB gives. The title's names
    // too, where the search is to open it.
    QString endpoint = QStringLiteral("/%1/%2").arg(type).arg(id);
    QList<QPair<QString, QString>> query;
    if (marks)
        query.append({ QStringLiteral("append_to_response"), QStringLiteral("external_ids,translations") });
    else
        endpoint += QStringLiteral("/external_ids");
    get(endpoint, query,
        [this, title, path, search, marks, type, id](const QVariantMap &json) {
            const QString imdb = (marks ? json.value(QStringLiteral("external_ids")).toMap() : json)
                                     .value(QStringLiteral("imdb_id")).toString();
            findOnWikidata(path, marks ? search + titleMark(title, json) : search, type, id,
                           imdb.startsWith(QLatin1String("tt")) ? imdb : QString());
        },
        // Nor does the title wait to open: TMDB's id alone may find it.
        false);
}

void TmdbCatalog::findOnWikidata(const QString &path, const QString &fallback,
                                 const QString &type, int tmdbId, const QString &imdbId) {
    const QString tmdbProperty = type == QLatin1String("tv") ? QStringLiteral("P4983")
                                                             : QStringLiteral("P4947");
    QString match = QStringLiteral("?item wdt:%1 \"%2\"").arg(tmdbProperty).arg(tmdbId);
    if (!imdbId.isEmpty())
        match = QStringLiteral("{ %1 } UNION { ?item wdt:P345 \"%2\" }").arg(match, imdbId);
    const QString sparql = QStringLiteral("SELECT ?id WHERE { %1 . ?item wdt:%2 ?id } LIMIT 1")
                               .arg(match, m_service.wikidataProperty);
    QNetworkRequest request(QUrl(m_wikidataUrl + QLatin1Char('?')
                                 + encoded({ { QStringLiteral("format"), QStringLiteral("json") },
                                             { QStringLiteral("query"), sparql } })));
    request.setRawHeader("Accept", "application/sparql-results+json");
    request.setHeader(QNetworkRequest::UserAgentHeader, QString::fromLatin1(kUserAgent));
    QNetworkReply *reply = m_nam.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, path, fallback]() {
        reply->deleteLater();
        const QJsonArray rows = QJsonDocument::fromJson(reply->readAll()).object()
                                    .value(QStringLiteral("results")).toObject()
                                    .value(QStringLiteral("bindings")).toArray();
        QString serviceId = rows.isEmpty() ? QString()
            : rows.first().toObject().value(QStringLiteral("id")).toObject()
                  .value(QStringLiteral("value")).toString();
        // Anyone can edit Wikidata, and the id goes into the address the
        // browser opens: only one of the plain form a service's id takes
        // (letters, digits, . _ ~ -) is used, the search otherwise.
        static const QRegularExpression plainId(QStringLiteral("^[A-Za-z0-9._~-]+$"));
        if (!plainId.match(serviceId).hasMatch())
            serviceId.clear();
        emit titleUrlReady(path, serviceId.isEmpty() ? fallback : m_service.titleUrl.arg(serviceId));
    });
}

void TmdbCatalog::loadDetails(const QVariantMap &title) {
    const QString path = title.value(QStringLiteral("path")).toString();
    if (m_details.contains(path)) {
        const QVariantMap details = m_details.value(path);
        // Never from inside the call: the view showing them is still opening.
        QTimer::singleShot(0, this, [this, path, details]() { emit detailsReady(path, details); });
        return;
    }
    const QString type = title.value(QStringLiteral("mediaType")).toString();
    const int id = title.value(QStringLiteral("tmdbId")).toInt();
    if (id <= 0)
        return;
    const QString endpoint = QStringLiteral("/%1/%2").arg(type).arg(id);
    get(endpoint, { { QStringLiteral("language"), m_language },
                    { QStringLiteral("append_to_response"), QStringLiteral("credits") } },
        [this, path, type, endpoint](const QVariantMap &json) {
            QVariantMap details = detailsFrom(json, type);
            if (json.isEmpty()) {
                emit detailsReady(path, details);   // not kept: asked again next time
                return;
            }
            // A story TMDB has no translation of is told in English.
            if (details.value(QStringLiteral("summary")).toString().isEmpty()
                && m_language != QLatin1String("en-US")) {
                get(endpoint, { { QStringLiteral("language"), QStringLiteral("en-US") } },
                    [this, path, details](const QVariantMap &english) mutable {
                        // The English one not had (no network, the key turned
                        // down): told without it, but not kept, as a first
                        // request that fails isn't, so the next time asks
                        // again rather than keeping the story empty.
                        if (english.isEmpty()) {
                            emit detailsReady(path, details);
                            return;
                        }
                        details[QStringLiteral("summary")] = english.value(QStringLiteral("overview"));
                        m_details.insert(path, details);
                        emit detailsReady(path, details);
                    });
                return;
            }
            m_details.insert(path, details);
            emit detailsReady(path, details);
        });
}

QVariantMap TmdbCatalog::detailsFrom(const QVariantMap &json, const QString &type) const {
    const bool movie = type == QLatin1String("movie");
    QVariantMap details;
    details[QStringLiteral("title")] = json.value(movie ? QStringLiteral("title") : QStringLiteral("name"));
    // The facts line the way Plex's detail page has it: 1997 - 2HR:29MIN.
    QStringList facts;
    const QString year = json.value(movie ? QStringLiteral("release_date")
                                          : QStringLiteral("first_air_date")).toString().left(4);
    if (!year.isEmpty())
        facts << year;
    if (movie) {
        const int minutes = json.value(QStringLiteral("runtime")).toInt();
        if (minutes >= 60)
            facts << QStringLiteral("%1HR:%2MIN").arg(minutes / 60).arg(minutes % 60, 2, 10, QLatin1Char('0'));
        else if (minutes > 0)
            facts << QStringLiteral("%1MIN").arg(minutes);
    } else {
        const int seasons = json.value(QStringLiteral("number_of_seasons")).toInt();
        if (seasons > 0)
            facts << QStringLiteral("%1 %2").arg(seasons)
                         .arg(seasons == 1 ? QStringLiteral("SEASON") : QStringLiteral("SEASONS"));
    }
    details[QStringLiteral("facts")] = facts.join(QStringLiteral(" - "));
    details[QStringLiteral("summary")] = json.value(QStringLiteral("overview"));

    QVariantList rows;
    const auto row = [&rows](const QString &label, const QStringList &values) {
        if (!values.isEmpty())
            rows << QVariantMap{ { "label", label }, { "value", values.join(QStringLiteral(", ")) } };
    };
    QStringList genres;
    for (const QVariant &g : json.value(QStringLiteral("genres")).toList())
        genres << g.toMap().value(QStringLiteral("name")).toString();
    row(QStringLiteral("Genre"), genres.mid(0, 2));
    const QVariantMap credits = json.value(QStringLiteral("credits")).toMap();
    QStringList makers;
    if (movie) {
        for (const QVariant &c : credits.value(QStringLiteral("crew")).toList()) {
            const QVariantMap person = c.toMap();
            if (person.value(QStringLiteral("job")).toString() == QLatin1String("Director"))
                makers << person.value(QStringLiteral("name")).toString();
        }
    } else {
        for (const QVariant &c : json.value(QStringLiteral("created_by")).toList())
            makers << c.toMap().value(QStringLiteral("name")).toString();
    }
    row(movie ? QStringLiteral("Director") : QStringLiteral("Creator"), makers.mid(0, 2));
    QStringList cast;
    // Two names fit a line.
    for (const QVariant &c : credits.value(QStringLiteral("cast")).toList().mid(0, 2))
        cast << c.toMap().value(QStringLiteral("name")).toString();
    row(QStringLiteral("Cast"), cast);
    const double vote = json.value(QStringLiteral("vote_average")).toDouble();
    if (vote > 0)
        row(QStringLiteral("Rating"), { QString::number(vote, 'f', 1) + QStringLiteral("/10") });
    details[QStringLiteral("rows")] = rows;
    return details;
}
