#pragma once
#include <QByteArray>
#include <QFile>
#include "BackgroundWork.h"
#include <QString>
#include <functional>
#include <memory>

struct z_stream_s;

// Single files kept gzipped (RFC 1952, as gzip makes them): a recomp engine's
// programs where the disk is short (recomp::packedPath()), a third of their
// size. Written fast rather than small, zlib's level 1, which a Raspberry Pi
// does at tens of megabytes a second; read back at several times that. Needs
// zlib (OSDOS_MINIZIP, which brings it); without, each says so.
namespace gzfile {

// A gzip file written a piece at a time.
class Writer {
public:
    explicit Writer(const QString &path);
    ~Writer();
    Writer(const Writer &) = delete;
    Writer &operator=(const Writer &) = delete;
    // False once something failed (error()).
    bool write(const char *data, qint64 size);
    // The rest written and the file closed.
    bool finish();
    QString error() const { return m_error; }

private:
    bool put(const char *data, qint64 size, int flush);
    QFile m_file;
    background::SteadyWrites m_steady;
    std::unique_ptr<z_stream_s> m_stream;
    QByteArray m_out;
    QString m_error;
};

// from gzipped into to, written as <to>.part, on the disk before it takes
// its name; from stays. "" once it is there, else why not, nothing left. go,
// where given, is asked between two pieces of it: false stops it ("Stopped").
QString pack(const QString &from, const QString &to, const std::function<bool()> &go = {});
// A gzip file unpacked into to, through <to>.part too, but not waited for on
// the disk, as it can be made again: a power cut may leave it short, so it is
// for this run alone. With the executable bits where `executable`. A file cut
// short or damaged is refused by its own CRC-32.
QString unpack(const QString &from, const QString &to, bool executable);

} // namespace gzfile
