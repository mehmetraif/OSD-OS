#include "WidevineCdm.h"
#include "../arcade/Http.h"
#include "../../util/AtomicFile.h"
#include "../../util/FileText.h"
#include "../../util/ZipFiles.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSysInfo>
#include <QVersionNumber>
#include <QtConcurrent/QtConcurrentRun>

namespace {

// What Chromium looks for in a folder it is told of.
constexpr const char *kLibrary = "/_platform_specific/linux_x64/libwidevinecdm.so";
constexpr const char *kManifest = "/manifest.json";
constexpr const char *kHint = "/WidevineCdm/latest-component-updated-widevine-cdm";
// Some 22 MB, packed and unpacked.
constexpr qint64 kMostBytes = 64 * 1024 * 1024;
constexpr int kTimeoutMs = 30000;
constexpr const char *kNotTheOne = "The download isn't the one Google published";

bool whole(const QString &folder) {
    return QFileInfo::exists(folder + QLatin1String(kManifest)) && QFileInfo::exists(folder + QLatin1String(kLibrary));
}

// The folder a browser profile names, "" where it names none.
QString folderIn(const QString &profile) {
    QJsonObject hint;
    return filetext::readJsonObject(profile + QLatin1String(kHint), &hint)
               ? hint.value(QLatin1String("Path")).toString() : QString();
}

// The download checked and unpacked beside its place, then moved there whole.
QString unpackInto(const QString &archive, const QByteArray &sha512, const QString &folder) {
    QFile file(archive);
    QCryptographicHash hash(QCryptographicHash::Sha512);
    if (!file.open(QIODevice::ReadOnly) || !hash.addData(&file))
        return QStringLiteral("The download can't be read: ") + file.errorString();
    file.close();
    if (hash.result().toHex() != sha512)
        return QLatin1String(kNotTheOne);
    const QString unpacked = folder + QStringLiteral(".unpacked");
    QDir(unpacked).removeRecursively();
    // A Chrome component is a zip with a header of its own before it.
    QString why = zipfiles::extract(archive, unpacked, kMostBytes);
    if (why.isEmpty() && !whole(unpacked))
        why = QStringLiteral("The download has no Widevine in it");
    if (why.isEmpty()) {
        QDir(folder).removeRecursively();
        if (!QDir().rename(unpacked, folder))
            why = QStringLiteral("%1 can't be written").arg(folder);
    }
    QDir(unpacked).removeRecursively();
    return why;
}

} // namespace

WidevineCdm::Source WidevineCdm::source() {
    // Linux_x86_64-gcc3 in Mozilla's list, which Firefox downloads it by:
    // toolkit/content/gmp-sources/widevinecdm.json in its source, whose
    // fileUrl and mirrorUrls are these two, one file on both.
    const QString file = QStringLiteral("release2/chrome_component/acqexsh26ysyu3zxeotqtsp63idq_4.10.3112.0/"
                                        "oimompecagnajdejgnnjijobebaeigek_4.10.3112.0_linux64_ad7kyx4q7wx7xknykmkbonbbmnwq.crx3");
    return { QStringLiteral("4.10.3112.0"),
             { QUrl(QStringLiteral("https://www.google.com/dl/") + file),
               QUrl(QStringLiteral("https://edgedl.me.gvt1.com/edgedl/") + file) },
             QByteArrayLiteral("4bc44f7e2010ff1dec995ab496702467ec02f45db2f4d977822be89e40043ee0"
                               "dd75f3d777539ecf243617029bbe5b41a1171d293b2fa615ffeacf5cd7112f29") };
}

bool WidevineCdm::wantedBy(const QString &browser) {
#if defined(Q_OS_LINUX) && defined(OSDOS_MINIZIP)
    if (QSysInfo::currentCpuArchitecture() != QLatin1String("x86_64"))
        return false;
    const QFileInfo program(browser);
    if (program.fileName() != QLatin1String("chromium") && program.fileName() != QLatin1String("chromium-browser"))
        return false;
    // A snap's or Flathub's sees no folder but its own; both exports are
    // links or scripts of the names above.
    if (browser.startsWith(QLatin1String("/snap/")) || program.canonicalFilePath().endsWith(QLatin1String("/snap"))
        || browser.contains(QLatin1String("/flatpak/")))
        return false;
    for (const char *beside : { "/usr/lib/chromium", "/usr/lib/chromium-browser", "/opt" }) {
        if (QFileInfo::exists(QLatin1String(beside) + QStringLiteral("/WidevineCdm")))
            return false;
    }
    return true;
#else
    Q_UNUSED(browser)
    return false;
#endif
}

bool WidevineCdm::isIn(const QString &profile) {
    const QString folder = folderIn(profile);
    return !folder.isEmpty() && whole(folder);
}

bool WidevineCdm::isCurrentIn(const QString &profile) const {
    if (!isIn(profile))
        return false;
    // Its folder is named for its version, Chromium's own too.
    const QVersionNumber there = QVersionNumber::fromString(QFileInfo(folderIn(profile)).fileName());
    return m_olderKept || there.isNull() || there >= QVersionNumber::fromString(m_source.version);
}

WidevineCdm::WidevineCdm(const QString &dataRoot, const Source &source, QObject *parent)
    : QObject(parent), m_dataRoot(dataRoot), m_source(source), m_nam(new QNetworkAccessManager(this))
{
    connect(&m_unpacking, &QFutureWatcher<QString>::finished, this, [this] {
        QFile::remove(part());
        if (!m_running)
            return;
        // Another file at an address: a network's own page in its place.
        if (m_unpacking.result() == QLatin1String(kNotTheOne))
            tryNext(m_unpacking.result());
        else
            finish(m_unpacking.result());
    });
}

QString WidevineCdm::folder() const {
    return m_dataRoot + QStringLiteral("/widevine/") + m_source.version;
}

QString WidevineCdm::part() const {
    return folder() + QStringLiteral(".part");
}

void WidevineCdm::install(const QString &profile) {
    if (m_running)
        return;
    m_running = true;
    m_profile = profile;
    // One given up on is still being unpacked: this one takes it.
    if (m_unpacking.isRunning())
        return;
    if (whole(folder())) {
        QMetaObject::invokeMethod(this, [this] { if (m_running) finish(QString()); }, Qt::QueuedConnection);
        return;
    }
    QDir().mkpath(m_dataRoot + QStringLiteral("/widevine"));
    // On the next turn: a file that can't be written ends it there and then.
    QMetaObject::invokeMethod(this, [this] {
        if (m_running && !(m_reply && m_reply->isRunning()))
            fetch(0);
    }, Qt::QueuedConnection);
}

void WidevineCdm::fetch(int index) {
    m_address = index;
    m_reply = arcadehttp::downloadToFile(
        m_nam, m_source.urls.at(index), part(), kTimeoutMs, kMostBytes, QStringLiteral("Widevine"), this,
        [this](qint64 received, qint64 total) {
            if (m_running && total > 0)
                emit progress(int(received * 100 / total));
        },
        [this](const QString &error) {
            if (!m_running || !error.isEmpty()) {
                // A few megabytes: asked for whole the next time.
                partial::remove(part());
                if (m_running)
                    tryNext(error);
                return;
            }
            m_unpacking.setFuture(QtConcurrent::run(unpackInto, part(), m_source.sha512, folder()));
        });
}

void WidevineCdm::tryNext(const QString &why) {
    if (m_address == 0)
        m_firstWhy = why;
    if (m_address + 1 >= m_source.urls.size()) {
        finish(m_firstWhy);
        return;
    }
    qWarning("[WebPlayer] Widevine from %s: %s; asking the next address",
             qPrintable(m_source.urls.at(m_address).host()), qPrintable(why));
    fetch(m_address + 1);
}

void WidevineCdm::cancel() {
    m_running = false;
    if (m_reply)
        m_reply->abort();
}

void WidevineCdm::finish(const QString &why) {
    m_running = false;
    QString error = why;
    if (error.isEmpty()) {
        const QString hint = m_profile + QLatin1String(kHint);
        QDir().mkpath(QFileInfo(hint).absolutePath());
        const QJsonObject path{ { QStringLiteral("Path"), folder() } };
        if (!writeFileAtomically(hint, QJsonDocument(path).toJson(QJsonDocument::Compact)))
            error = QStringLiteral("%1 can't be written").arg(hint);
    }
    if (!error.isEmpty())
        qWarning("[WebPlayer] Widevine: %s", qPrintable(error));
    if (error.isEmpty()) {
        removeOlder();
    } else if (isIn(m_profile)) {
        m_olderKept = true;
        error.clear();
    }
    emit finished(error);
}

// What of the versions before is in <data>/widevine and no service's profile
// names any more: each names this one only once it has opened with it.
void WidevineCdm::removeOlder() const {
    const QDir versions(m_dataRoot + QStringLiteral("/widevine"));
    QFileInfoList older = versions.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot);
    older.removeIf([this](const QFileInfo &entry) {
        return entry.fileName() == m_source.version || entry.fileName().startsWith(m_source.version + QLatin1Char('.'));
    });
    if (older.isEmpty())
        return;
    QStringList named;
    const QFileInfoList services = QDir(m_dataRoot).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QFileInfo &service : services)
        named << folderIn(service.filePath() + QStringLiteral("/browser"));
    for (const QFileInfo &entry : std::as_const(older)) {
        if (!named.contains(entry.filePath()))
            entry.isDir() ? QDir(entry.filePath()).removeRecursively() : QFile::remove(entry.filePath());
    }
}
