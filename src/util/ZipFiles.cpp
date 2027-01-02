#include "ZipFiles.h"
#include "SevenZip.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <limits>

namespace zipfiles {

#ifdef OSDOS_MINIZIP

namespace {

// minizip's file calls over a QFile, the path handed through as UTF-8.
voidpf ZCALLBACK openFile(voidpf, const void *path, int mode) {
    QIODevice::OpenMode how = QIODevice::ReadOnly;
    if ((mode & ZLIB_FILEFUNC_MODE_READWRITEFILTER) != ZLIB_FILEFUNC_MODE_READ)
        how = (mode & ZLIB_FILEFUNC_MODE_EXISTING) ? QIODevice::ReadWrite : QIODevice::WriteOnly | QIODevice::Truncate;
    auto *file = new QFile(QString::fromUtf8(static_cast<const char *>(path)));
    if (!file->open(how)) {
        delete file;
        return nullptr;
    }
    return file;
}

uLong ZCALLBACK readFile(voidpf, voidpf stream, void *buffer, uLong size) {
    const qint64 read = static_cast<QFile *>(stream)->read(static_cast<char *>(buffer), qint64(size));
    return read < 0 ? 0 : uLong(read);
}

uLong ZCALLBACK writeFile(voidpf, voidpf stream, const void *buffer, uLong size) {
    const qint64 written = static_cast<QFile *>(stream)->write(static_cast<const char *>(buffer), qint64(size));
    return written < 0 ? 0 : uLong(written);
}

ZPOS64_T ZCALLBACK tellFile(voidpf, voidpf stream) {
    return ZPOS64_T(static_cast<QFile *>(stream)->pos());
}

long ZCALLBACK seekFile(voidpf, voidpf stream, ZPOS64_T offset, int origin) {
    auto *file = static_cast<QFile *>(stream);
    qint64 to = qint64(offset);
    if (origin == ZLIB_FILEFUNC_SEEK_CUR)
        to += file->pos();
    else if (origin == ZLIB_FILEFUNC_SEEK_END)
        to += file->size();
    else if (origin != ZLIB_FILEFUNC_SEEK_SET)
        return -1;
    return to >= 0 && file->seek(to) ? 0 : -1;
}

int ZCALLBACK closeFile(voidpf, voidpf stream) {
    delete static_cast<QFile *>(stream);
    return 0;
}

int ZCALLBACK fileError(voidpf, voidpf stream) {
    return static_cast<QFile *>(stream)->error() == QFileDevice::NoError ? 0 : 1;
}

// What the archive says of its current entry: its name, sizes, and its Unix
// mode where it was made on Unix (0 otherwise).
struct Info {
    QString name;
    qint64 size = 0;
    quint32 crc = 0;
    unsigned mode = 0;
    unsigned method = 0;    // 0 stored, 8 deflated
    bool folder = false;
};

bool currentInfo(unzFile zip, Info *info) {
    unz_file_info64 raw{};
    char name[4096];
    if (unzGetCurrentFileInfo64(zip, &raw, name, sizeof name, nullptr, 0, nullptr, 0) != UNZ_OK)
        return false;
    // A name longer than any path, or a size no file has: a damaged table.
    if (raw.size_filename > sizeof name || raw.uncompressed_size > quint64(std::numeric_limits<qint64>::max()))
        return false;
    const QByteArray bytes(name, qsizetype(raw.size_filename));
    // Bit 11: the name in UTF-8; else (an older Windows zip's) taken as
    // Latin-1, which keeps ASCII names as they are.
    info->name = (raw.flag & (1 << 11)) ? QString::fromUtf8(bytes) : QString::fromLatin1(bytes);
    info->size = qint64(raw.uncompressed_size);
    info->crc = quint32(raw.crc);
    info->method = unsigned(raw.compression_method);
    // Made on Unix (version made by's high byte 3): the mode in the top half
    // of the external attributes.
    info->mode = (raw.version >> 8) == 3 ? unsigned(raw.external_fa >> 16) : 0;
    info->folder = info->name.endsWith(QLatin1Char('/')) || info->name.endsWith(QLatin1Char('\\'))
                   || (info->mode & 0170000) == 0040000;
    return true;
}

// The archive's entries one after another, fn for each; false where the
// table couldn't be read whole (why in error).
bool each(const QString &archive, QString *error, const std::function<bool(unzFile, const Info &)> &fn) {
    unzFile zip = open(archive);
    if (!zip) {
        if (error)
            *error = QStringLiteral("%1 is not a zip").arg(QFileInfo(archive).fileName());
        return false;
    }
    int result = unzGoToFirstFile(zip);
    bool stopped = false;
    while (result == UNZ_OK) {
        Info info;
        if (!currentInfo(zip, &info)) {
            result = UNZ_ERRNO;
            break;
        }
        if (!fn(zip, info)) {
            stopped = true;
            break;
        }
        result = unzGoToNextFile(zip);
    }
    unzClose(zip);
    if (stopped)
        return false;
    if (result != UNZ_END_OF_LIST_OF_FILE) {
        if (error)
            *error = QStringLiteral("%1 is damaged").arg(QFileInfo(archive).fileName());
        return false;
    }
    return true;
}

} // namespace

unzFile open(const QString &archive) {
    zlib_filefunc64_def calls{};
    calls.zopen64_file = openFile;
    calls.zread_file = readFile;
    calls.zwrite_file = writeFile;
    calls.ztell64_file = tellFile;
    calls.zseek64_file = seekFile;
    calls.zclose_file = closeFile;
    calls.zerror_file = fileError;
    return unzOpen2_64(archive.toUtf8().constData(), &calls);
}

QStringList list(const QString &archive, QString *error) {
    QStringList names;
    if (!each(archive, error, [&names](unzFile, const Info &info) {
            names << (info.folder && !info.name.endsWith(QLatin1Char('/')) ? info.name + QLatin1Char('/') : info.name);
            return true;
        }))
        return {};
    return names;
}

QList<Entry> entries(const QString &archive, QString *error) {
    QList<Entry> out;
    if (!each(archive, error, [&out](unzFile, const Info &info) {
            if (!info.folder)
                out.append({ info.name, info.size, info.crc });
            return true;
        }))
        return {};
    return out;
}

void read(const QString &archive, const QStringList &names, qint64 mostBytes,
          const std::function<void(const QString &name, const QByteArray &data)> &take) {
    each(archive, nullptr, [&](unzFile zip, const Info &info) {
        if (info.folder || info.size > mostBytes || !names.contains(info.name) || unzOpenCurrentFile(zip) != UNZ_OK)
            return true;
        QByteArray data(info.size, Qt::Uninitialized);
        qint64 at = 0;
        int got = 0;
        while (at < info.size
               && (got = unzReadCurrentFile(zip, data.data() + at, unsigned(qMin(info.size - at, qint64(1) << 20)))) > 0)
            at += got;
        // A wrong CRC-32: unzCloseCurrentFile() says so.
        if (unzCloseCurrentFile(zip) == UNZ_OK && at == info.size)
            take(info.name, data);
        return true;
    });
}

QString check(const QString &archive, qint64 mostTotalBytes) {
    QString error;
    QString why;
    qint64 total = 0;
    QByteArray buffer(1 << 18, '\0');
    const bool listed = each(archive, &error, [&](unzFile zip, const Info &info) {
        if (info.folder)
            return true;
        if (info.size > mostTotalBytes - total) {
            why = QStringLiteral("The archive is bigger unpacked than it can be");
            return false;
        }
        total += info.size;
        if (info.method != 0 && info.method != Z_DEFLATED)
            return true;
        bool whole = unzOpenCurrentFile(zip) == UNZ_OK;
        if (whole) {
            qint64 at = 0;
            int got = 0;
            while (at <= info.size && (got = unzReadCurrentFile(zip, buffer.data(), unsigned(buffer.size()))) > 0)
                at += got;
            // A wrong CRC-32: unzCloseCurrentFile() says so.
            whole = unzCloseCurrentFile(zip) == UNZ_OK && got == 0 && at == info.size;
        }
        if (!whole)
            why = QStringLiteral("The archive is damaged: %1").arg(info.name);
        return whole;
    });
    return listed ? QString() : why.isEmpty() ? error : why;
}

QString extract(const QString &archive, const QString &folder, qint64 mostTotalBytes,
                const std::function<bool(qint64 written, qint64 total)> &progress) {
    // Its size as the table says first: nothing written for one too big.
    QString error;
    qint64 total = 0;
    bool tooBig = false;
    const bool listed = each(archive, &error, [&](unzFile, const Info &info) {
        if (info.folder)
            return true;
        if (info.size > mostTotalBytes - total) {
            tooBig = true;
            return false;
        }
        total += info.size;
        return true;
    });
    if (tooBig)
        return QStringLiteral("The archive is bigger unpacked than it can be");
    if (!listed)
        return error;
    qint64 written = 0;
    QString why;
    QByteArray buffer(1 << 20, '\0');
    each(archive, &error, [&](unzFile zip, const Info &info) {
        const QString relative = sevenzip::safeRelativePath(QString(info.name).replace(QLatin1Char('\\'), QLatin1Char('/')));
        // A symbolic link, and a name that would leave the folder: passed over.
        if (relative.isEmpty() || (info.mode & 0170000) == 0120000)
            return true;
        const QString path = folder + QLatin1Char('/') + relative;
        if (info.folder) {
            if (!QDir().mkpath(path)) {
                why = QStringLiteral("%1 could not be made").arg(path);
                return false;
            }
            return true;
        }
        if (!QDir().mkpath(QFileInfo(path).absolutePath())) {
            why = QStringLiteral("%1 could not be made").arg(QFileInfo(path).absolutePath());
            return false;
        }
        if (unzOpenCurrentFile(zip) != UNZ_OK) {
            why = QStringLiteral("%1 could not be read from the archive").arg(info.name);
            return false;
        }
        QFile out(path);
        if (!out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            unzCloseCurrentFile(zip);
            why = QStringLiteral("%1 could not be written: %2").arg(path, out.errorString());
            return false;
        }
        qint64 mine = 0;
        int read = 0;
        while ((read = unzReadCurrentFile(zip, buffer.data(), buffer.size())) > 0) {
            mine += read;
            written += read;
            if (mine > info.size || out.write(buffer.constData(), read) != read) {
                unzCloseCurrentFile(zip);
                why = mine > info.size ? QStringLiteral("The archive is damaged: %1 is bigger than it says").arg(info.name)
                                       : QStringLiteral("%1 could not be written: %2").arg(path, out.errorString());
                return false;
            }
            if (progress && !progress(written, total)) {
                unzCloseCurrentFile(zip);
                why = QStringLiteral("Stopped");
                return false;
            }
        }
        // A short read or a wrong CRC: unzCloseCurrentFile() says so.
        if (read < 0 || unzCloseCurrentFile(zip) != UNZ_OK) {
            why = QStringLiteral("The archive is damaged: %1").arg(info.name);
            return false;
        }
        // close() writes out what is left; error() says if that, or closing, failed.
        out.close();
        if (out.error() != QFileDevice::NoError) {
            why = QStringLiteral("%1 could not be written: %2").arg(path, out.errorString());
            return false;
        }
        if (info.mode & 0111)
            out.setPermissions(out.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeOther);
        return true;
    });
    if (!why.isEmpty())
        return why;
    return error;
}

#else

QStringList list(const QString &, QString *error) {
    if (error)
        *error = QStringLiteral("This build of OSD/OS can't unpack a zip (no minizip)");
    return {};
}

QList<Entry> entries(const QString &, QString *error) {
    if (error)
        *error = QStringLiteral("This build of OSD/OS can't read a zip (no minizip)");
    return {};
}

void read(const QString &, const QStringList &, qint64, const std::function<void(const QString &, const QByteArray &)> &) {}

QString check(const QString &, qint64) {
    return QStringLiteral("This build of OSD/OS can't read a zip (no minizip)");
}

QString extract(const QString &, const QString &, qint64, const std::function<bool(qint64, qint64)> &) {
    return QStringLiteral("This build of OSD/OS can't unpack a zip (no minizip)");
}

#endif

} // namespace zipfiles
