#include "RecompNet.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QUrlQuery>
#include <algorithm>

namespace recompnet {

namespace {

// The letters of the services' codes: no 0, 1, I, L or O.
const QString kCodeLetters = QStringLiteral("23456789ABCDEFGHJKMNPQRSTUVWXYZ");
// The announcement's first line, and the query's.
const QByteArray kAnnounced = "OSDOS RECOMP 1";
const QByteArray kQuery = "OSDOS RECOMP?";

// An engine's id, a program's and a set's, as the projects and the lists of
// sets have them.
bool isWord(const QString &word, bool underscore) {
    static const QRegularExpression plain(QStringLiteral("^[a-z0-9]{1,32}$"));
    static const QRegularExpression withUnderscore(QStringLiteral("^[a-z0-9_]{1,32}$"));
    return (underscore ? withUnderscore : plain).match(word).hasMatch();
}

} // namespace

QUrl lobbyUrl(const QString &service, int protocol) {
    const QUrl base(service);
    if (protocol <= 0 || !base.isValid() || base.host().isEmpty()
        || (base.scheme() != QLatin1String("https") && base.scheme() != QLatin1String("http")))
        return QUrl();
    QUrl url = base;
    QString path = url.path();
    while (path.endsWith(QLatin1Char('/')))
        path.chop(1);
    url.setPath(path + QStringLiteral("/v1/lobby"));
    url.setQuery(QUrlQuery{ { QStringLiteral("protocol"), QString::number(protocol) } });
    return url;
}

QString printable(const QString &text, int most) {
    QString out;
    out.reserve(std::min<qsizetype>(text.size(), most));
    bool space = false;
    for (const QChar c : text) {
        if (out.size() >= most)
            break;
        if (c.isSpace() || !c.isPrint() || c.category() == QChar::Other_Format) {
            space = !out.isEmpty();
            continue;
        }
        if (space && out.size() + 1 < most)
            out += QLatin1Char(' ');
        space = false;
        out += c;
    }
    return out;
}

bool isCode(const QString &code) {
    return code.size() == kCodeLength
           && std::all_of(code.cbegin(), code.cend(), [](QChar c) { return kCodeLetters.contains(c); });
}

QString spacedCode(const QString &code) {
    return code.size() == kCodeLength ? code.left(3) + QLatin1Char('-') + code.mid(3) : code;
}

QString typedCode(const QString &typed) {
    QString code = typed.toUpper();
    code.remove(QLatin1Char('-'));
    code.remove(QLatin1Char(' '));
    return isCode(code) ? code : QString();
}

QUrl codeUrl(const QString &service, const QString &code) {
    const QUrl base(service);
    if (!isCode(code) || !base.isValid() || base.host().isEmpty()
        || (base.scheme() != QLatin1String("https") && base.scheme() != QLatin1String("http")))
        return QUrl();
    QUrl url = base;
    QString path = url.path();
    while (path.endsWith(QLatin1Char('/')))
        path.chop(1);
    url.setPath(path + QStringLiteral("/v1/code/") + code);
    url.setQuery(QString());
    return url;
}

std::optional<CodeMatch> readCodeAnswer(const QByteArray &json, QString *error) {
    QJsonParseError parse{};
    const QJsonDocument document = QJsonDocument::fromJson(json, &parse);
    if (parse.error != QJsonParseError::NoError || !document.isObject()) {
        if (error)
            *error = QStringLiteral("its answer isn't a match's");
        return std::nullopt;
    }
    const QJsonObject o = document.object();
    CodeMatch match;
    match.game = o.value(QLatin1String("game")).toString();
    if (!isWord(match.game, true)) {
        if (error)
            *error = QStringLiteral("its answer names no game");
        return std::nullopt;
    }
    match.title = printable(o.value(QLatin1String("title")).toString(), kMostText);
    if (match.title.isEmpty())
        match.title = match.game;
    match.version = printable(o.value(QLatin1String("version")).toString(), 32);
    match.protocol = o.value(QLatin1String("protocol")).toInt();
    match.players = std::clamp(o.value(QLatin1String("players")).toInt(), 0, 8);
    if (error)
        error->clear();
    return match;
}

QString serviceError(const QByteArray &json) {
    const QJsonDocument document = QJsonDocument::fromJson(json);
    return document.isObject() ? printable(document.object().value(QLatin1String("error")).toString(), 120) : QString();
}

bool joinsByCode(const recomp::Project &project) {
    return project.onlineCodeLookup && playsOnline(project);
}

QList<Match> readLobby(const QByteArray &json, QString *error) {
    QList<Match> matches;
    QJsonParseError parse{};
    const QJsonDocument document = QJsonDocument::fromJson(json, &parse);
    if (parse.error != QJsonParseError::NoError || !document.isObject()
        || !document.object().value(QLatin1String("matches")).isArray()) {
        if (error)
            *error = QStringLiteral("its answer isn't a lobby's");
        return matches;
    }
    for (const QJsonValue &value : document.object().value(QLatin1String("matches")).toArray()) {
        if (matches.size() >= kMostMatches)
            break;
        const QJsonObject o = value.toObject();
        Match match;
        match.game = o.value(QLatin1String("game")).toString();
        // As the programs take one: in capitals, without its dash.
        match.code = o.value(QLatin1String("code")).toString().toUpper().remove(QLatin1Char('-'));
        if (!isWord(match.game, true) || !isCode(match.code))
            continue;
        match.title = printable(o.value(QLatin1String("title")).toString(), kMostText);
        if (match.title.isEmpty())
            match.title = match.game;
        match.version = printable(o.value(QLatin1String("version")).toString(), 32);
        match.name = printable(o.value(QLatin1String("name")).toString(), 32);
        match.waiting = std::clamp(o.value(QLatin1String("waiting")).toInt(), 0, 24 * 3600);
        match.watching = o.value(QLatin1String("watching")).toBool();
        // A code once: a lobby that says one twice says one match.
        if (std::any_of(matches.cbegin(), matches.cend(), [&match](const Match &m) { return m.code == match.code; }))
            continue;
        matches << match;
    }
    if (error)
        error->clear();
    return matches;
}

bool playsOnline(const recomp::Project &project) {
    return lobbyUrl(project.online, project.onlineProtocol).isValid() && !project.onlineHost.isEmpty()
           && !project.onlineJoin.isEmpty();
}

bool playsOnLan(const recomp::Project &project) {
    return project.lanPort > 0 && project.lanPort < 65536 && !project.lanHost.isEmpty() && !project.lanJoin.isEmpty();
}

bool canWatch(const recomp::Project &project, bool lan) {
    return lan ? playsOnLan(project) && !project.lanWatch.isEmpty()
               : playsOnline(project) && !project.onlineWatch.isEmpty();
}

int peopleFor(int gamePlayers, int controllers) {
    return gamePlayers > 2 ? std::clamp(controllers, 1, 2) : 0;
}

QStringList filled(const QStringList &words, const QList<std::pair<QString, QString>> &values) {
    QStringList out;
    out.reserve(words.size());
    for (QString word : words) {
        for (const auto &[key, value] : values)
            word.replace(QLatin1Char('{') + key + QLatin1Char('}'), value);
        out << word;
    }
    return out;
}

QStringList arguments(const recomp::Project &project, const Play &play) {
    const bool lan = play.way == Way::LanHost || play.way == Way::LanJoin || play.way == Way::LanWatch;
    const bool hosting = play.way == Way::Host || play.way == Way::Unlisted || play.way == Way::LanHost;
    const bool watching = play.way == Way::Watch || play.way == Way::LanWatch;
    if (lan ? !playsOnLan(project) : !playsOnline(project))
        return {};
    const int port = play.port > 0 ? play.port : project.lanPort;
    const QList<std::pair<QString, QString>> values{
        { QStringLiteral("port"), QString::number(port) }, { QStringLiteral("address"), play.address },
        { QStringLiteral("code"), play.code }, { QStringLiteral("name"), play.name },
        { QStringLiteral("people"), QString::number(peopleFor(play.gamePlayers, play.controllers)) },
        { QStringLiteral("delay"), QString::number(play.delay) } };
    QStringList words;
    switch (play.way) {
    case Way::Host: words = project.onlineHost + project.onlineListed; break;
    case Way::Unlisted:
        if (!project.onlineUnlisted)
            return {};
        words = project.onlineHost;
        break;
    case Way::Join: words = project.onlineJoin; break;
    case Way::Watch: words = project.onlineWatch; break;
    case Way::LanHost: words = project.lanHost; break;
    case Way::LanJoin: words = project.lanJoin; break;
    case Way::LanWatch: words = project.lanWatch; break;
    }
    if (words.isEmpty())
        return {};
    QStringList out = filled(words, values);
    if (!play.name.isEmpty())
        out << filled(project.onlineName, values);
    // Viewers let in as its launcher lets them in, on the local network too.
    if (hosting)
        out << project.onlineSpectators;
    if (!watching && peopleFor(play.gamePlayers, play.controllers) > 0)
        out << filled(project.people, values);
    // (the programs take 0 to 8 frames)
    if (!watching && play.delay >= 0 && play.delay <= 8)
        out << filled(project.netDelay, values);
    return out;
}

std::optional<bool> matchUnderWay(const QString &output) {
    const qsizetype on = output.lastIndexOf(QLatin1String("online: the match is on"));
    const qsizetype waiting = output.lastIndexOf(QLatin1String("online: Waiting for"));
    if (on < 0 && waiting < 0)
        return std::nullopt;
    return on > waiting;
}

QByteArray lanQuery() {
    return kQuery;
}

bool isLanQuery(const QByteArray &packet) {
    return packet == kQuery;
}

QByteArray announcement(const Announcement &game) {
    QByteArray out = kAnnounced + '\n';
    const auto line = [&out](const char *key, const QString &value) {
        out += key;
        out += '=';
        out += value.toUtf8();
        out += '\n';
    };
    line("engine", game.engine);
    line("game", game.game);
    line("set", game.set);
    line("version", printable(game.version, 32));
    line("port", QString::number(game.port));
    line("players", QString::number(game.players));
    line("watch", game.spectators ? QStringLiteral("1") : QStringLiteral("0"));
    line("playing", game.playing ? QStringLiteral("1") : QStringLiteral("0"));
    // The name last, cut short to what is left of the packet.
    line("name", printable(game.name, 32));
    return out.left(kMostAnnouncement);
}

std::optional<Announcement> readAnnouncement(const QByteArray &packet) {
    if (packet.size() > kMostAnnouncement || !packet.startsWith(kAnnounced + '\n'))
        return std::nullopt;
    Announcement game;
    bool portSaid = false;
    const QList<QByteArray> lines = packet.mid(kAnnounced.size() + 1).split('\n');
    for (const QByteArray &line : lines) {
        const qsizetype equals = line.indexOf('=');
        if (equals <= 0)
            continue;
        const QByteArray key = line.left(equals);
        const QString value = QString::fromUtf8(line.mid(equals + 1));
        if (key == "engine") {
            game.engine = value;
        } else if (key == "game") {
            game.game = value;
        } else if (key == "set") {
            game.set = value;
        } else if (key == "version") {
            game.version = printable(value, 32);
        } else if (key == "name") {
            game.name = printable(value, 32);
        } else if (key == "port") {
            bool ok = false;
            game.port = value.toInt(&ok);
            portSaid = ok;
        } else if (key == "players") {
            game.players = std::clamp(value.toInt(), 2, 8);
        } else if (key == "watch") {
            game.spectators = value == QLatin1String("1");
        } else if (key == "playing") {
            game.playing = value == QLatin1String("1");
        }
    }
    if (!isWord(game.engine, false) || !isWord(game.game, true) || !isWord(game.set, true) || game.version.isEmpty()
        || !portSaid || game.port <= 0 || game.port > 65535)
        return std::nullopt;
    return game;
}

} // namespace recompnet
