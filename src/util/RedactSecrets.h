#pragma once
#include <QRegularExpression>
#include <QString>

// Text for the log, or for a notice on the screen, with every secret an
// address or a header can hold blanked out: a media server's token in a
// URL's query (Jellyfin's ApiKey, Emby's api_key, RetroAchievements' t),
// Plex's in a query or a header, as mpv's option (X-Plex-Token:value), a
// header line (X-Plex-Token: value) or JSON ("X-Plex-Token": "value"),
// Jellyfin's in its Authorization header, and the sign-in of an address,
// before its host (scheme://user:password@host) or in its query
// (?username=...&password=..., as a television provider's addresses have
// it), which a card's tag file, an .m3u or a playlist may hold and mpv
// prints as it was given; and a game's netplay password as RetroArch's
// config writes it (netplay_password = "value", and
// netplay_spectate_password), or as JSON or an option has it. The host and
// the rest of the query stay: they are what a log is read for. Header
// only: what mpv says goes
// through it wherever it is logged, a process's output (MpvController) and
// libmpv's messages (EmbeddedMpv) alike.
// scripts/save-logs.sh does the same to the logs it copies (hide()): the
// two lists are kept level, pattern for pattern.
inline QString redactSecrets(QString text) {
    static const QRegularExpression kApiKey(QStringLiteral("Api[_-]?Key=[^&\\s]+"),
                                            QRegularExpression::CaseInsensitiveOption);
    // Up to a "&", a space or a quote; the name, the separator and the
    // spaces or quotes around it, on the same line, kept as written.
    static const QRegularExpression kPlexToken(QStringLiteral("(X-Plex-Token\"?\\h*[=:]\\h*\"?)[^&\\s\"]+"));
    static const QRegularExpression kQuotedToken(QStringLiteral("Token=\"[^\"]+\""));
    // The sign-in, name and all, in one of two shapes:
    //  - with a password (a name, a colon, and what follows is no port
    //    number): up to the word's last "@". A password written with its
    //    own "/", "?" or "#" makes an address no player can open, which is
    //    when mpv prints it, and a sign-in taken to end at the first of
    //    those, or at an "@" of the password's before one, would leave the
    //    password's tail. An address that has a password and another "@"
    //    further on loses its host for that.
    //  - without one (a name alone, which may be a token; a password of
    //    digits): up to the last "@" before the path, as FFmpeg reads it.
    // An "@" in a path or a query alone is no sign-in (a channel's address,
    // a search), and "host:8096" and "[fe80::1]:8096" are a host and its port.
    static const QRegularExpression kSignIn(QStringLiteral(
        "://(?:[^/?#\\s:@\\[\"]*:[0-9]*[^0-9/?#\\s]\\S*|[^/?#\\s]*)@"));
    // The sign-in in a query: the value of a key that is, or ends in,
    // "password", "passwd", "pwd" or "token" (stream_password, access_token),
    // or is "pass", "pw", "username", "user", "login" or "t" (a
    // RetroAchievements token), written in any case. The name goes with
    // the password, as it does before a host. Up
    // to the next "&", so that a password's own "#" or ";" leaves no tail;
    // an empty value stays, which says that none was given. A key that only
    // holds one of the words (bypass, userid, password_hint) is no sign-in.
    static const QRegularExpression kQuerySignIn(
        QStringLiteral("([?&;](?:[\\w.-]*(?:password|passwd|pwd|token)|pass|pw|username|user|login|t)=)[^&\\s]+"),
        QRegularExpression::CaseInsensitiveOption);
    // RetroArch's netplay passwords: in quotes, up to the closing one;
    // without, to the line's end. The key, the separator and the spaces or
    // quote around it kept as written, and an empty value too, which says
    // that none was given.
    static const QRegularExpression kQuotedNetplayPassword(
        QStringLiteral("(netplay_(?:spectate_)?password\"?\\h*[=:]\\h*\")[^\"\\r\\n]+"));
    static const QRegularExpression kNetplayPassword(
        QStringLiteral("(netplay_(?:spectate_)?password\"?\\h*[=:]\\h*)[^\"\\s][^\"\\r\\n]*"));
    text.replace(kApiKey, QStringLiteral("ApiKey=REDACTED"));
    text.replace(kPlexToken, QStringLiteral("\\1REDACTED"));
    text.replace(kQuotedToken, QStringLiteral("Token=\"REDACTED\""));
    text.replace(kSignIn, QStringLiteral("://REDACTED@"));
    text.replace(kQuerySignIn, QStringLiteral("\\1REDACTED"));
    text.replace(kQuotedNetplayPassword, QStringLiteral("\\1REDACTED"));
    text.replace(kNetplayPassword, QStringLiteral("\\1REDACTED"));
    return text;
}
