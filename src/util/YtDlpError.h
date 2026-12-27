#pragma once
#include <QRegularExpression>
#include <QString>

// What yt-dlp says went wrong, for the TV: Playlists' downloads and the
// YouTube module's searches and lists show it.
namespace ytdlp {

// The reason in a line of yt-dlp's output, "" where it is no error's:
// "ERROR: [youtube] aBcD3fGh1jK: Private video. Sign in if you've been
// granted access to this video. Use --cookies …" is "Private video. Sign in
// if you've been granted access to this video." Its extractor and the
// video's id, or a search's words and page, and what it adds for a terminal (its options, the exception
// under it, where to report it), are left out.
inline QString errorIn(const QString &line) {
    static const QRegularExpression kError(
        QStringLiteral("^ERROR:\\s*(?:\\[[A-Za-z][^\\]]*\\]\\s+(?:(?:query \".*\" page \\d+|\\S+):\\s+)?)?(.*)$"));
    static const QRegularExpression kForATerminal(
        QStringLiteral("(?:;\\s+please report this issue|\\s+\\(caused by|\\s+(?:Use|Pass|Try) --|\\s+See\\s+https?://).*$"),
        QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = kError.match(line.trimmed());
    if (!m.hasMatch())
        return {};
    QString said = m.captured(1).simplified();
    said.remove(kForATerminal);
    return said;
}

// Whether what it says stays so whatever the network does and however often
// it is asked: the video private or gone, not for this account or country,
// or its file larger than the filesystem takes (FAT32's 4 GB). YouTube says
// "video unavailable" too where it only wants to be asked less, and to be
// asked again later.
inline bool lasting(const QString &reason) {
    static const QRegularExpression kLasting(
        QStringLiteral("private video|video is private|video unavailable|no longer available|has been removed"
                       "|account .*terminated|confirm your age|members-only|in your country|file too large"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression kLater(QStringLiteral("try again later|rate-?\\s?limit"),
                                           QRegularExpression::CaseInsensitiveOption);
    return kLasting.match(reason).hasMatch() && !kLater.match(reason).hasMatch();
}

} // namespace ytdlp
