#pragma once
#include <QByteArray>
#include <QList>
#include <QString>
#include <QStringList>
#include <functional>
#ifdef OSDOS_MINIZIP
#include <minizip/unzip.h>
#endif

// A zip archive's files, with minizip (OSDOS_MINIZIP, as the High Scores
// module and FinalBurn Neo's download have it): what the recomp engines' Windows
// and macOS releases come as (ProgramInstaller), and the table of an arcade
// set's zip read for its files' names and CRC-32s (recomp::checkSet()).
// Regular files and folders; a symbolic link is skipped, as is an entry
// whose name sevenzip::safeRelativePath() refuses. A file's executable bits
// are kept where the archive was made on a Unix system (a Mac's ditto, zip
// on Linux), whose mode it carries. Without minizip, each says the build
// can't read one.
namespace zipfiles {

#ifdef OSDOS_MINIZIP
// The archive opened for minizip's unz* calls, read through QFile, so a path
// Windows' code page can't spell (a name in another script) opens as any
// other; nullptr for a file that can't be opened or isn't a zip. unzClose()
// closes it.
unzFile open(const QString &archive);
#endif

// The entries' names as the archive gives them, a folder's with "/" after
// it; empty, with why in error where given, for a file that isn't a zip.
QStringList list(const QString &archive, QString *error = nullptr);

// A file of the archive as its table gives it: its name, size and CRC-32.
struct Entry {
    QString name;
    qint64 size = 0;
    quint32 crc = 0;
};
// The archive's files, not its folders, as its table gives them, nothing
// inflated. Empty, with why in error where given, for one that can't be read.
QList<Entry> entries(const QString &archive, QString *error = nullptr);

// The archive's files of those names (as entries() gives them), each read
// whole into memory and handed to take; one bigger than mostBytes, or that
// can't be read, passed over.
void read(const QString &archive, const QStringList &names, qint64 mostBytes,
          const std::function<void(const QString &name, const QByteArray &data)> &take);

// "" for an archive that is whole: every file of it inflated, nothing
// written, to the size and CRC-32 its table gives it. Else why not, one whose
// files come to more than mostTotalBytes too. A file in a method minizip
// hasn't (Zstandard, LZMA) is passed over.
QString check(const QString &archive, qint64 mostTotalBytes);

// Every file and folder of the archive under folder (made where it isn't
// there), a file already there written over. "" once all are written, else
// why not, what was written left where it is. The archive is refused before
// anything is written when its files together are more than mostTotalBytes,
// as its table says, and a file that turns out bigger than its table said
// stops it. progress, where given, is called as each file is written, with
// the bytes written so far and the whole; false from it stops the
// extraction ("Stopped").
QString extract(const QString &archive, const QString &folder, qint64 mostTotalBytes,
                const std::function<bool(qint64 written, qint64 total)> &progress = {});

} // namespace zipfiles
