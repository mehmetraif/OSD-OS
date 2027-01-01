#include "GzFile.h"
#include "DurableFile.h"
#include <algorithm>
#ifdef OSDOS_MINIZIP
#include <zlib.h>
#else
struct z_stream_s {};
#endif

namespace gzfile {

#ifdef OSDOS_MINIZIP

namespace {

constexpr qint64 kPiece = 1 << 20;
constexpr int kGzip = 15 + 16;   // inflateInit2()'s and deflateInit2()'s window: gzip's own header and end

// to.part in to's place, on the disk first where `sync`; "" or why not, the
// .part gone.
QString inPlace(QFile &part, const QString &to, bool sync) {
    const QString name = part.fileName();
    QString why;
    if (!part.flush() || part.error() != QFileDevice::NoError)
        why = part.errorString();
    part.close();
    if (why.isEmpty() && sync)
        why = syncPath(name);
    if (why.isEmpty()) {
        QFile::remove(to);
        if (!QFile::rename(name, to))
            why = QStringLiteral("it could not be put in place");
    }
    if (!why.isEmpty())
        QFile::remove(name);
    return why.isEmpty() ? QString() : QStringLiteral("%1 could not be written: %2").arg(to, why);
}

} // namespace

Writer::Writer(const QString &path)
    : m_file(path), m_steady(m_file, true), m_stream(std::make_unique<z_stream>()), m_out(1 << 18, '\0') {
    *m_stream = z_stream{};
    if (deflateInit2(m_stream.get(), Z_BEST_SPEED, Z_DEFLATED, kGzip, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        m_stream.reset();
        m_error = QStringLiteral("zlib could not start");
    } else if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        m_error = m_file.errorString();
    }
}

Writer::~Writer() {
    if (m_stream)
        deflateEnd(m_stream.get());
}

bool Writer::put(const char *data, qint64 size, int flush) {
    if (!m_error.isEmpty())
        return false;
    m_stream->next_in = reinterpret_cast<Bytef *>(const_cast<char *>(data));
    m_stream->avail_in = uInt(size);
    int result = Z_OK;
    do {
        m_stream->next_out = reinterpret_cast<Bytef *>(m_out.data());
        m_stream->avail_out = uInt(m_out.size());
        result = deflate(m_stream.get(), flush);
        const qint64 made = m_out.size() - qint64(m_stream->avail_out);
        if (result == Z_STREAM_ERROR) {
            m_error = QStringLiteral("zlib could not go on");
            return false;
        }
        if (made > 0 && (m_file.write(m_out.constData(), made) != made || !m_steady.wrote())) {
            m_error = m_file.errorString();
            return false;
        }
    } while (m_stream->avail_out == 0 || (flush == Z_FINISH && result != Z_STREAM_END));
    return true;
}

bool Writer::write(const char *data, qint64 size) {
    for (qint64 at = 0; at < size; at += kPiece) {
        if (!put(data + at, std::min(kPiece, size - at), Z_NO_FLUSH))
            return false;
    }
    return m_error.isEmpty();
}

bool Writer::finish() {
    if (!put(nullptr, 0, Z_FINISH))
        return false;
    m_file.close();
    if (m_file.error() != QFileDevice::NoError)
        m_error = m_file.errorString();
    return m_error.isEmpty();
}

QString pack(const QString &from, const QString &to, const std::function<bool()> &go) {
    QFile in(from);
    if (!in.open(QIODevice::ReadOnly))
        return QStringLiteral("%1 could not be read: %2").arg(from, in.errorString());
    const QString part = to + QStringLiteral(".part");
    QString why;
    {
        Writer out(part);
        QByteArray piece;
        while (out.error().isEmpty() && why.isEmpty() && !(piece = in.read(kPiece)).isEmpty()) {
            out.write(piece.constData(), piece.size());
            if (go && !go())
                why = QStringLiteral("Stopped");
        }
        if (why.isEmpty() && in.error() != QFileDevice::NoError)
            why = in.errorString();
        if (why.isEmpty() && !out.finish())
            why = out.error();
    }
    if (!why.isEmpty()) {
        QFile::remove(part);
        return QStringLiteral("%1 could not be packed: %2").arg(from, why);
    }
    QFile made(part);
    if (!made.open(QIODevice::ReadWrite | QIODevice::ExistingOnly)) {
        QFile::remove(part);
        return QStringLiteral("%1 could not be packed: %2").arg(from, made.errorString());
    }
    return inPlace(made, to, true);
}

QString unpack(const QString &from, const QString &to, bool executable) {
    QFile in(from);
    if (!in.open(QIODevice::ReadOnly))
        return QStringLiteral("%1 could not be read: %2").arg(from, in.errorString());
    QFile out(to + QStringLiteral(".part"));
    if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return QStringLiteral("%1 could not be written: %2").arg(to, out.errorString());
    z_stream stream{};
    QString why;
    if (inflateInit2(&stream, kGzip) != Z_OK)
        why = QStringLiteral("zlib could not start");
    QByteArray piece, buffer(int(kPiece), '\0');
    int result = Z_OK;
    while (why.isEmpty() && result != Z_STREAM_END) {
        if (stream.avail_in == 0) {
            piece = in.read(kPiece);
            if (piece.isEmpty()) {
                why = QStringLiteral("%1 ends early").arg(from);
                break;
            }
            stream.next_in = reinterpret_cast<Bytef *>(piece.data());
            stream.avail_in = uInt(piece.size());
        }
        stream.next_out = reinterpret_cast<Bytef *>(buffer.data());
        stream.avail_out = uInt(buffer.size());
        result = inflate(&stream, Z_NO_FLUSH);
        const qint64 made = buffer.size() - qint64(stream.avail_out);
        if (result != Z_OK && result != Z_STREAM_END && result != Z_BUF_ERROR)
            why = QStringLiteral("%1 is damaged").arg(from);
        else if (made > 0 && out.write(buffer.constData(), made) != made)
            why = QStringLiteral("%1 could not be written: %2").arg(to, out.errorString());
    }
    inflateEnd(&stream);
    if (!why.isEmpty()) {
        out.close();
        out.remove();
        return why;
    }
    if (executable)
        out.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner
                           | QFileDevice::ReadGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther
                           | QFileDevice::ExeOther);
    return inPlace(out, to, false);
}

#else

Writer::Writer(const QString &path) : m_file(path), m_steady(m_file), m_error(QStringLiteral("This build of OSD/OS has no zlib")) {}
Writer::~Writer() = default;
bool Writer::put(const char *, qint64, int) { return false; }
bool Writer::write(const char *, qint64) { return false; }
bool Writer::finish() { return false; }
QString pack(const QString &, const QString &, const std::function<bool()> &) { return QStringLiteral("This build of OSD/OS has no zlib"); }
QString unpack(const QString &, const QString &, bool) { return QStringLiteral("This build of OSD/OS has no zlib"); }

#endif

} // namespace gzfile
