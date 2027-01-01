#include "TarGz.h"
#include "BackgroundWork.h"
#include "GzFile.h"
#include "SevenZip.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QtEndian>
#include <algorithm>
#include <cstring>
#ifdef Q_OS_LINUX
#include <fcntl.h>
#include <linux/falloc.h>
#endif
#ifdef OSDOS_MINIZIP
#include <zlib.h>
#endif

namespace targz {

bool consumes() {
#ifdef Q_OS_LINUX
    return true;
#else
    return false;
#endif
}

#ifdef OSDOS_MINIZIP

namespace {

constexpr qint64 kBlock = 512;
// A long name (GNU's ././@LongLink, a pax header) beyond this is not one.
constexpr qint64 kMostNameBytes = 64 * 1024;

// The archive's bytes as zlib inflates them, a gzip stream (or several one
// after another, as gzip -c a b makes), read from the file a piece at a time.
class Gunzip {
public:
    explicit Gunzip(const QString &path) : m_file(path) {
        m_stream.zalloc = Z_NULL;
        m_stream.zfree = Z_NULL;
        m_stream.opaque = Z_NULL;
        m_ok = m_file.open(QIODevice::ReadOnly) && inflateInit2(&m_stream, 15 + 32) == Z_OK;
        m_inited = m_ok;
        if (!m_ok)
            m_error = m_file.isOpen() ? QStringLiteral("zlib could not start") : m_file.errorString();
    }
    ~Gunzip() {
        if (m_inited)
            inflateEnd(&m_stream);
    }
    bool ok() const { return m_ok; }
    QString error() const { return m_error; }
    qint64 size() const { return m_file.size(); }
    qint64 position() const { return m_file.pos(); }

    // Exactly n bytes into out (nullptr: skipped); false at the stream's
    // end before them, or for a broken one (error()).
    bool read(char *out, qint64 n) {
        char scratch[16384];
        while (n > 0) {
            if (m_stream.avail_in == 0 && !fill())
                return fail(QStringLiteral("The archive ends early"));
            const qint64 want = std::min<qint64>(n, out ? n : qint64(sizeof scratch));
            m_stream.next_out = reinterpret_cast<Bytef *>(out ? out : scratch);
            m_stream.avail_out = uInt(std::min<qint64>(want, 1 << 30));
            const uInt before = m_stream.avail_out;
            const int result = inflate(&m_stream, Z_NO_FLUSH);
            const qint64 made = before - m_stream.avail_out;
            if (result == Z_STREAM_END) {
                // Another gzip stream may follow this one.
                if (inflateReset(&m_stream) != Z_OK)
                    return fail(QStringLiteral("zlib could not go on"));
            } else if (result != Z_OK && result != Z_BUF_ERROR) {
                return fail(QStringLiteral("The archive is damaged (%1)")
                                .arg(QString::fromLatin1(m_stream.msg ? m_stream.msg : "zlib")));
            } else if (result == Z_BUF_ERROR && made == 0 && m_stream.avail_in != 0) {
                return fail(QStringLiteral("The archive is damaged"));
            }
            if (out)
                out += made;
            n -= made;
        }
        return true;
    }

private:
    bool fill() {
        const qint64 got = m_file.read(m_in, sizeof m_in);
        if (got <= 0)
            return false;
        m_stream.next_in = reinterpret_cast<Bytef *>(m_in);
        m_stream.avail_in = uInt(got);
        return true;
    }
    bool fail(const QString &why) {
        if (m_error.isEmpty())
            m_error = why;
        m_ok = false;
        return false;
    }

    QFile m_file;
    z_stream m_stream{};
    char m_in[65536];
    bool m_ok = false;
    bool m_inited = false;
    QString m_error;
};

// A header's octal number (or GNU's base-256 one, its first byte's top bit
// set); -1 for one that isn't.
qint64 number(const char *field, int size) {
    if (static_cast<unsigned char>(field[0]) & 0x80) {
        qint64 value = 0;
        for (int i = 1; i < size; ++i)
            value = (value << 8) | static_cast<unsigned char>(field[i]);
        return value;
    }
    qint64 value = 0;
    bool any = false;
    for (int i = 0; i < size; ++i) {
        const char c = field[i];
        if (c == ' ' && !any)
            continue;
        if (c == '\0' || c == ' ')
            break;
        if (c < '0' || c > '7')
            return -1;
        value = value * 8 + (c - '0');
        any = true;
    }
    return value;
}

QString text(const char *field, int size) {
    return QString::fromUtf8(field, int(qstrnlen(field, size)));
}

// Its header's checksum, the sum of its bytes with the checksum's own as
// spaces.
bool checksummed(const char *header) {
    const qint64 stored = number(header + 148, 8);
    qint64 sum = 0;
    for (int i = 0; i < kBlock; ++i)
        sum += (i >= 148 && i < 156) ? ' ' : static_cast<unsigned char>(header[i]);
    return stored == sum;
}

// A pax header's path ("<length> path=<value>\n" among its records).
QString paxPath(const QByteArray &records) {
    QString path;
    for (qsizetype at = 0; at < records.size();) {
        const qsizetype space = records.indexOf(' ', at);
        if (space < 0)
            break;
        bool ok = false;
        const qsizetype length = records.mid(at, space - at).toLongLong(&ok);
        // At least "<length> " and the "\n" after the record, and no further
        // than the records go.
        if (!ok || length < space - at + 2 || length > records.size() - at)
            break;
        const QByteArray record = records.mid(space + 1, length - (space - at) - 2);
        if (record.startsWith("path="))
            path = QString::fromUtf8(record.mid(5));
        at += length;
    }
    return path;
}

struct Entry {
    QString name;
    char type = '0';
    qint64 size = 0;
    int mode = 0644;
};

// The archive's entries one after another: next() fills the entry, and the
// caller reads or skips its data (body()) before the next.
class Reader {
public:
    explicit Reader(const QString &path) : m_gz(path) {}
    bool ok() const { return m_gz.ok(); }
    QString error() const { return m_error.isEmpty() ? m_gz.error() : m_error; }
    Gunzip &gz() { return m_gz; }

    // false at the archive's end (two empty blocks) or on an error (error()).
    bool next(Entry *entry) {
        QString longName;
        QString pax;
        for (;;) {
            char header[kBlock];
            if (!m_gz.read(header, kBlock))
                return false;
            if (std::all_of(header, header + kBlock, [](char c) { return c == 0; })) {
                m_ended = true;
                return false;
            }
            if (!checksummed(header)) {
                m_error = QStringLiteral("The archive is not a tar archive");
                return false;
            }
            const char type = header[156] ? header[156] : '0';
            const qint64 size = number(header + 124, 12);
            if (size < 0) {
                m_error = QStringLiteral("The archive is damaged");
                return false;
            }
            if (type == 'L' || type == 'x') {
                // A name for the entry after it: GNU's, or a pax header's.
                if (size > kMostNameBytes) {
                    m_error = QStringLiteral("The archive is damaged");
                    return false;
                }
                QByteArray data(size, '\0');
                if (!m_gz.read(data.data(), size) || !skip(padding(size)))
                    return false;
                if (type == 'L')
                    longName = QString::fromUtf8(data.constData(), int(qstrnlen(data.constData(), data.size())));
                else
                    pax = paxPath(data);
                continue;
            }
            if (type == 'K' || type == 'g') {
                if (!skip(size + padding(size)))
                    return false;
                continue;
            }
            QString name = text(header, 100);
            // ustar's prefix, the folders before a name too long for its field.
            if (std::memcmp(header + 257, "ustar", 5) == 0 && header[345])
                name = text(header + 345, 155) + QLatin1Char('/') + name;
            if (!pax.isEmpty())
                name = pax;
            if (!longName.isEmpty())
                name = longName;
            entry->name = name;
            entry->type = type;
            entry->size = size;
            const qint64 mode = number(header + 100, 8);
            entry->mode = mode < 0 ? 0644 : int(mode & 07777);
            m_body = size;
            return true;
        }
    }
    bool ended() const { return m_ended; }
    // The entry's data into out, n bytes at a time (nullptr: skipped).
    bool body(char *out, qint64 n) {
        if (n > m_body)
            return false;
        if (!m_gz.read(out, n))
            return false;
        m_body -= n;
        return true;
    }
    // What is left of the entry's data skipped, and its padding.
    bool finish(qint64 size) {
        return skip(m_body + padding(size));
    }

private:
    static qint64 padding(qint64 size) { return (kBlock - size % kBlock) % kBlock; }
    bool skip(qint64 n) { return n <= 0 || m_gz.read(nullptr, n); }

    Gunzip m_gz;
    qint64 m_body = 0;
    bool m_ended = false;
    QString m_error;
};

} // namespace

QStringList list(const QString &archive, QString *error) {
    Reader reader(archive);
    QStringList names;
    if (!reader.ok()) {
        if (error)
            *error = reader.error();
        return {};
    }
    Entry entry;
    while (reader.next(&entry)) {
        names << (entry.type == '5' && !entry.name.endsWith(QLatin1Char('/')) ? entry.name + QLatin1Char('/')
                                                                                : entry.name);
        if (!reader.finish(entry.size))
            break;
    }
    if (!reader.ended()) {
        if (error)
            *error = reader.error().isEmpty() ? QStringLiteral("The archive is damaged") : reader.error();
        return {};
    }
    return names;
}

namespace {

// The archive given back to the disk as it is read (Options::consume): holes
// made in it a few megabytes at a time. Where the filesystem makes none, it
// stays whole.
class Consumer {
public:
    explicit Consumer(const QString &archive) : m_file(archive) {
        m_on = consumes() && !archive.isEmpty() && m_file.open(QIODevice::ReadWrite | QIODevice::ExistingOnly);
    }
    // What came before `position` won't be read again.
    void readTo(qint64 position) {
        const qint64 to = position - position % kStep;
        if (!m_on || to <= m_gone)
            return;
#ifdef Q_OS_LINUX
        m_on = ::fallocate(m_file.handle(), FALLOC_FL_PUNCH_HOLE | FALLOC_FL_KEEP_SIZE, m_gone, to - m_gone) == 0;
#endif
        m_gone = to;
    }

private:
    static constexpr qint64 kStep = 8 * 1024 * 1024;
    QFile  m_file;
    qint64 m_gone = 0;
    bool   m_on = false;
};

} // namespace

qint64 unpackedSize(const QString &archive) {
    QFile file(archive);
    uchar end[4];
    if (!file.open(QIODevice::ReadOnly) || file.size() < 18 || !file.seek(file.size() - 4)
        || file.read(reinterpret_cast<char *>(end), 4) != 4)
        return -1;
    qint64 size = qFromLittleEndian<quint32>(end);
    // (programs come out at some three times the archive)
    while (size < file.size())
        size += qint64(1) << 32;
    return size;
}

QString extract(const QString &archive, const QString &folder, qint64 mostTotalBytes,
                const std::function<bool(qint64 read, qint64 total)> &progress, const Options &options) {
    Reader reader(archive);
    if (!reader.ok())
        return reader.error();
    Consumer consumer(options.consume ? archive : QString());
    const qint64 total = reader.gz().size();
    qint64 written = 0;
    Entry entry;
    QByteArray buffer(1 << 20, '\0');
    while (reader.next(&entry)) {
        const QString relative = sevenzip::safeRelativePath(entry.name);
        const bool file = entry.type == '0' || entry.type == '7';
        if (relative.isEmpty() || (!file && entry.type != '5')) {
            // Not the archive's to place, or a link, a device or a sparse
            // file: passed over.
            if (!reader.finish(entry.size))
                break;
            continue;
        }
        const QString path = folder + QLatin1Char('/') + relative;
        if (entry.type == '5') {
            if (!QDir().mkpath(path))
                return QStringLiteral("%1 could not be made").arg(path);
            if (!reader.finish(entry.size))
                break;
            continue;
        }
        written += entry.size;
        if (written > mostTotalBytes)
            return QStringLiteral("The archive is bigger unpacked than it can be");
        if (!QDir().mkpath(QFileInfo(path).absolutePath()))
            return QStringLiteral("%1 could not be made").arg(QFileInfo(path).absolutePath());
        const auto readOn = [&](qint64 *left, qint64 n) {
            *left -= n;
            consumer.readTo(reader.gz().position());
            return !progress || progress(reader.gz().position(), total);
        };
        const auto endsEarly = [&] {
            return reader.error().isEmpty() ? QStringLiteral("The archive ends early") : reader.error();
        };
        if (options.pack && options.pack(relative, entry.size, entry.mode & 0111)) {
            const QString packed = path + QStringLiteral(".gz");
            gzfile::Writer out(packed);
            for (qint64 left = entry.size; left > 0;) {
                const qint64 n = std::min<qint64>(left, buffer.size());
                if (!reader.body(buffer.data(), n))
                    return endsEarly();
                if (!out.write(buffer.constData(), n))
                    break;
                if (!readOn(&left, n))
                    return QStringLiteral("Stopped");
            }
            if (!out.finish())
                return QStringLiteral("%1 could not be written: %2").arg(packed, out.error());
            if (!reader.finish(entry.size))
                break;
            continue;
        }
        QFile out(path);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate))
            return QStringLiteral("%1 could not be written: %2").arg(path, out.errorString());
        background::SteadyWrites steady(out, true);
        for (qint64 left = entry.size; left > 0;) {
            const qint64 n = std::min<qint64>(left, buffer.size());
            if (!reader.body(buffer.data(), n))
                return endsEarly();
            if (out.write(buffer.constData(), n) != n || !steady.wrote())
                return QStringLiteral("%1 could not be written: %2").arg(path, out.errorString());
            if (!readOn(&left, n))
                return QStringLiteral("Stopped");
        }
        // close() writes out what is left; error() says if that, or closing, failed.
        out.close();
        if (out.error() != QFileDevice::NoError)
            return QStringLiteral("%1 could not be written: %2").arg(path, out.errorString());
        // The owner's executable bit, for a program and a library, on the
        // systems that keep one.
        QFileDevice::Permissions permissions = QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                               | QFileDevice::ReadGroup | QFileDevice::ReadOther;
        if (entry.mode & 0111)
            permissions |= QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther;
        out.setPermissions(permissions);
        if (!reader.finish(entry.size))
            break;
    }
    if (!reader.ended())
        return reader.error().isEmpty() ? QStringLiteral("The archive is damaged") : reader.error();
    return QString();
}

#else

QStringList list(const QString &, QString *error) {
    if (error)
        *error = QStringLiteral("This build of OSD/OS can't unpack a .tar.gz (no zlib)");
    return {};
}

qint64 unpackedSize(const QString &) {
    return -1;
}

QString extract(const QString &, const QString &, qint64, const std::function<bool(qint64, qint64)> &, const Options &) {
    return QStringLiteral("This build of OSD/OS can't unpack a .tar.gz (no zlib)");
}

#endif

} // namespace targz
