#pragma once

#include "AtomicFile.h"
#include <QByteArray>
#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QList>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QString>
#include <QUrl>

// A large file's download that a network which dropped, or the app closing,
// cut short: what of it came stays (its part, <name>.part), and the next try
// asks the server for the rest of it (Range). A note beside the part
// (<name>.part.from) says what it is of: the address, the file as the server
// had it (its ETag, or its date where it gives none) and its size. It is
// there only while the part is worth going on with, and goes as the file is
// whole, before anything reads it.
//
// The server says whether it goes on: 206 with the file as noted, and the
// rest is written after what is there; 200, as one does that knows no ranges
// or has another file since (If-Range), and the file is written from its
// start. A 206 is read too, not taken at its word: GitHub's file servers send
// the rest of whatever is there now, whatever If-Range says. What checks a
// whole download (its SHA-256) checks one gone on with just the same, over
// all of it, and one that fails starts from nothing the next time.
namespace partial {

// A part no one came back for in this long isn't kept any more.
constexpr qint64 kKeptSeconds = 7 * 24 * 3600;

inline QString noteOf(const QString &part) {
    return part + QStringLiteral(".from");
}

struct Note {
    QUrl url;
    QByteArray file;    // its ETag, or its Last-Modified
    qint64 size = 0;    // the whole file's; 0: there is nothing to go on with
};

// What the part is of, where it can be gone on with, for `url` alone when it
// is given.
inline Note noted(const QString &part, const QUrl &url = QUrl()) {
    const QFileInfo there(part);
    QFile file(noteOf(part));
    if (!there.isFile() || there.lastModified().secsTo(QDateTime::currentDateTime()) > kKeptSeconds
        || !file.open(QIODevice::ReadOnly))
        return Note();
    const QList<QByteArray> lines = file.read(8192).split('\n');
    if (lines.size() < 3)
        return Note();
    const Note note{ QUrl(QString::fromUtf8(lines.at(0))), lines.at(1), lines.at(2).toLongLong() };
    const bool holds = !note.file.isEmpty() && there.size() > 0 && there.size() < note.size
                       && (url.isEmpty() || note.url == url);
    return holds ? note : Note();
}

inline bool kept(const QString &part, const QUrl &url = QUrl()) {
    return noted(part, url).size > 0;
}

// The file is whole, or starts anew: nothing goes on with it from here.
inline void forget(const QString &part) {
    QFile::remove(noteOf(part));
}

inline void remove(const QString &part) {
    forget(part);
    if (QFileInfo(part).isFile())
        QFile::remove(part);
}

// A part that can't be gone on with (for `url`, when given) removed.
inline void sweep(const QString &part, const QUrl &url = QUrl()) {
    if (!kept(part, url))
        remove(part);
}

// A download that failed with this answer (0: none): its part stays where it
// can be gone on with, not where the server refused the file itself.
inline void settle(const QString &part, int status) {
    if (status >= 400 && status < 500 && status != 408 && status != 429)
        remove(part);
    else
        sweep(part);
}

// The request asks for the rest of the file where there is a part of it: how
// much is there, 0 when it asks for all of it.
inline qint64 ask(QNetworkRequest *request, const QString &part) {
    const Note note = noted(part, request->url());
    if (note.size <= 0) {
        forget(part);
        return 0;
    }
    const qint64 here = QFileInfo(part).size();
    request->setRawHeader("Range", "bytes=" + QByteArray::number(here) + '-');
    request->setRawHeader("If-Range", note.file);
    // The file's own bytes, not a compressed copy's.
    request->setRawHeader("Accept-Encoding", "identity");
    return here;
}

enum class Answer {
    Other,        // no file: a server's error
    Whole,        // the file from its start
    Rest,         // what comes after the bytes that are there
    StartOver,    // nothing the part can be gone on with: to be asked for whole
};

// The server's answer to a request for url that asked for what comes after
// `here` bytes (0: for the whole), before any of it is read: the open file is
// made ready for it, and noted where a next try could go on with it. *size:
// the whole file's, 0 when it isn't said.
inline Answer answered(QNetworkReply *reply, QFile *file, const QUrl &url, qint64 here, qint64 *size) {
    *size = 0;
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    // Its ETag, unless it is a weak one, which a range can't go by.
    const QByteArray etag = reply->rawHeader("ETag");
    const QByteArray is = etag.isEmpty() || etag.startsWith("W/") ? reply->rawHeader("Last-Modified") : etag;
    const qint64 length = reply->header(QNetworkRequest::ContentLengthHeader).toLongLong();
    if (status == 200) {
        if (here > 0 && !(file->resize(0) && file->seek(0)))
            qWarning("[Download] %s could not be emptied: %s", qPrintable(file->fileName()), qPrintable(file->errorString()));
        forget(file->fileName());
        *size = length;
        if (length > 0 && !is.isEmpty() && QFileInfo(file->fileName()).isFile())
            writeFileAtomically(noteOf(file->fileName()), url.toEncoded() + '\n' + is + '\n' + QByteArray::number(length) + '\n');
        return Answer::Whole;
    }
    if (here > 0 && status == 206) {
        static const QRegularExpression range(QStringLiteral("^bytes (\\d+)-\\d+/(\\d+)$"));
        const QRegularExpressionMatch match = range.match(QString::fromLatin1(reply->rawHeader("Content-Range").trimmed()));
        const Note note = noted(file->fileName(), url);
        if (!match.hasMatch() || match.captured(1).toLongLong() != here || match.captured(2).toLongLong() != note.size
            || is != note.file || !file->seek(here))
            return Answer::StartOver;
        *size = note.size;
        return Answer::Rest;
    }
    return here > 0 && status == 416 ? Answer::StartOver : Answer::Other;
}

} // namespace partial
