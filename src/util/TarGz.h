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

// The archive's size unpacked (its .tar's): the gzip file's own end says it
// modulo 4 GiB, and it is taken for no less than the archive's. -1 for a
// file that can't be read.
qint64 unpackedSize(const QString &archive);

struct Options {
    // The part of the archive read given back to the disk as it goes, where
    // the system can (consumes()), the file kept at its size: the disk then
    // needs room for little more than what comes out, and the archive can't
    // be read again.
    bool consume = false;
    // Whether a file (its path under folder, its size, whether it is
    // executable) is written gzipped (gzfile::unpack() reads it back), as
    // <name>.gz. None where unset.
    std::function<bool(const QString &relative, qint64 size, bool executable)> pack;
};
// Whether Options::consume gives anything back here: on Linux.
bool consumes();

// Every file and folder of the archive under folder (made where it isn't
// there), a file already there written over. "" once all are written, else
// why not, what was written left where it is. The archive is refused before
// a file goes beyond mostTotalBytes unpacked. progress, where given, is
// called as the archive is read, with the bytes of it read so far and its
// size; false from it stops the extraction ("Stopped").
QString extract(const QString &archive, const QString &folder, qint64 mostTotalBytes,
                const std::function<bool(qint64 read, qint64 total)> &progress = {}, const Options &options = {});

} // namespace targz
