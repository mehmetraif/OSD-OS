#pragma once
#include <QString>
#include <QStringList>
#include <functional>

// A .tar.gz archive's files, read with zlib's inflate as they come, nothing
// held whole: what the recomp engines' Linux releases come as (ProgramInstaller).
// It reads POSIX ustar archives and GNU tar's (a long name in a ././@LongLink
// entry before the file's own, a pax header's path), regular files and
// folders, each file's mode's executable bits kept; a link of either kind, a
// device, a FIFO and a sparse file are skipped, as is an entry whose name
// sevenzip::safeRelativePath() refuses. Needs zlib (OSDOS_MINIZIP, which
// brings it); without, each says the build can't read one.
namespace targz {

// The entries' names as the archive gives them, a folder's with "/" after
// it; empty, with why in error where given, for a file that isn't a whole
// .tar.gz.
QStringList list(const QString &archive, QString *error = nullptr);

// Every file and folder of the archive under folder (made where it isn't
// there), a file already there written over. "" once all are written, else
// why not, what was written left where it is. The archive is refused before
// a file goes beyond mostTotalBytes unpacked. progress, where given, is
// called as the archive is read, with the bytes of it read so far and its
// size; false from it stops the extraction ("Stopped").
QString extract(const QString &archive, const QString &folder, qint64 mostTotalBytes,
                const std::function<bool(qint64 read, qint64 total)> &progress = {});

} // namespace targz
