#pragma once
#include <QByteArray>
#include <QString>
#include <QStringList>
#include <functional>

// A 7z archive's files, taken out with the LZMA SDK's decoder
// (thirdparty/lzma, built in by cmake/lzma.cmake): what RetroArch's and
// MAME's builds for Windows come as (ProgramInstaller), MAME's as a
// self-extracting one, a program with the archive appended, which is read
// from where the archive begins. It decodes what 7-Zip makes by default,
// LZMA, LZMA2 and PPMd behind the BCJ, BCJ2 and other filters, not an
// encrypted archive, nor one in a method the SDK's 7z decoder leaves out
// (Deflate, BZip2, Zstandard).
namespace sevenzip {

// Where an entry of that name goes under the folder the archive is unpacked
// into: its parts with "/" between them, whichever way the archive wrote
// them. "" for a name that would leave the folder (an absolute path, a
// drive, a part that is empty, "." or ".."), or is empty: the extractor
// skips such an entry, which isn't the archive's to place.
QString safeRelativePath(const QString &entryName);

// The entries' names as the archive gives them, a folder's with "/" after
// it; empty, with why in error where given, for a file that can't be read
// as a 7z archive.
QStringList list(const QString &archive, QString *error = nullptr);

// A file of an archive as its table gives it: its name, size and CRC-32
// (hasCrc false where the table holds none).
struct Entry {
    QString name;
    qint64 size = 0;
    quint32 crc = 0;
    bool hasCrc = false;
};
// The archive's files, not its folders, as its table gives them, nothing
// decoded: what an arcade set's ROMs are checked against (RomCheck). Empty,
// with why in error where given, for a file that can't be read as a 7z
// archive.
QList<Entry> entries(const QString &archive, QString *error = nullptr);

// The archive's files of those names (as entries() gives them), each decoded
// whole into memory and handed to take; one in a solid block bigger than
// mostBlockBytes, or that can't be read, passed over.
void read(const QString &archive, const QStringList &names, qint64 mostBlockBytes,
          const std::function<void(const QString &name, const QByteArray &data)> &take);

// "" for an archive that is whole: every file of it decoded, nothing written,
// to the size and CRC-32 its table gives it. Else why not, one whose files
// come to more than mostTotalBytes too. What can't be told here is passed
// over: a file in a method the SDK's decoder leaves out, or in a solid block
// bigger than mostBlockBytes, which it would take in memory.
QString check(const QString &archive, qint64 mostTotalBytes, qint64 mostBlockBytes);

// Every file of the archive at that path, under folder (made where it isn't
// there, as the files' own are), a file already there written over; an
// entry whose name safeRelativePath() refuses is skipped. "" once all are
// written, else why not, what was written left where it is. The SDK decodes
// a solid block whole into memory before its files are written, so an
// archive is refused, before anything is written, when a block of it is
// bigger than mostBlockBytes, and when its files together are more than
// mostTotalBytes. progress, where given, is called as each file is written,
// with the bytes written so far and the whole; false from it stops the
// extraction ("Stopped").
QString extract(const QString &archive, const QString &folder, qint64 mostTotalBytes, qint64 mostBlockBytes,
                const std::function<bool(qint64 written, qint64 total)> &progress = {});

} // namespace sevenzip
