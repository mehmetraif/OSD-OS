#include "UpdateManager.h"
#include "util/LegacyNames.h"
#include "util/AtomicFile.h"
#include "util/ChildEnvironment.h"
#include "util/DurableFile.h"
#include "util/ExitCodes.h"
#include "util/FileText.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QStorageInfo>
#include <QSysInfo>
#include <QTimer>
#include <QtConcurrent/QtConcurrentRun>
#include <algorithm>
#include <cstdio>

namespace {

const QString kDefaultFeedUrl =
    QStringLiteral("https://api.github.com/repos/mehmetraif/OSD-OS/releases/latest");

// The same release's record as the website keeps it (scripts/build-site.py),
// asked when GitHub's API doesn't answer: the API takes 60 requests an hour
// from an address without an account, which everything behind it shares (a
// home, or a provider's customers behind one address), and the website any
// number.
const QString kReleaseCopyUrl = QStringLiteral("https://osdos.tv/release.json");

// Where a release's files are, each under its tag: the only place the
// website's record may send a download to.
const QString kReleaseFilesUrl =
    QStringLiteral("https://github.com/mehmetraif/OSD-OS/releases/download/");

// How many times its download's size an update takes unpacked. A release's
// tarball comes out at some three and a half times its size (0.0.60's: arm64's
// 82 MB as 281, x86_64's 67 as 247), beside the release running, while the
// tarball stays until the new one is in place; an AppImage and a Mac's disk
// image are copied beside the app they replace.
constexpr qint64 kTarballUnpackedTimes = 4;
constexpr qint64 kImageUnpackedTimes = 2;

// Release asset this build looks for. On Linux each arch has a tarball the
// launcher swaps into /opt (scripts/install.sh's install: a Raspberry Pi's, a
// PC's), and x86_64 a self-contained AppImage besides (Steam Deck, a desktop),
// which an AppImage running takes (its runtime exports APPIMAGE). Computed at
// runtime because a single Linux binary could run on either arch. Windows'
// is the app's one folder zipped, and a BSD's a package of the system's, for
// amd64 alone, which are named rather than put in place. None (empty) for a
// machine the release has nothing for.
QString assetSuffix() {
#if defined(Q_OS_MAC)
    // Apple Silicon's alone: a build made on an Intel Mac couldn't run it.
    if (QSysInfo::currentCpuArchitecture() != QStringLiteral("arm64"))
        return QString();
    return QStringLiteral("-macOS-arm64.dmg");
#elif defined(Q_OS_WIN)
    return QStringLiteral("-windows-x64.zip");
#elif defined(Q_OS_LINUX)
    if (QSysInfo::currentCpuArchitecture() == QStringLiteral("arm64"))
        return QStringLiteral("-linux-arm64.tar.gz");
    return qEnvironmentVariableIsSet("APPIMAGE") ? QStringLiteral("-linux-x86_64.AppImage")
                                                 : QStringLiteral("-linux-x86_64.tar.gz");
#elif defined(Q_OS_FREEBSD) || defined(Q_OS_OPENBSD)
    if (QSysInfo::currentCpuArchitecture() != QStringLiteral("x86_64"))
        return QString();
#if defined(Q_OS_FREEBSD)
    return QStringLiteral("-freebsd-amd64.pkg");
#else
    return QStringLiteral("-openbsd-amd64.tgz");
#endif
#else
    return QString();
#endif
}

#if defined(Q_OS_WIN) || (defined(Q_OS_BSD4) && !defined(Q_OS_DARWIN))
// What to do with a newer release's file the app doesn't put in place
// itself: Windows' osdos folder takes this one's place by hand, and a BSD's
// package is installed with the system's own tool, as root. The settings are
// apart, and stay.
QString installByHand(const QString &tag, const QString &file) {
    const QString releases = QStringLiteral("github.com/mehmetraif/OSD-OS/releases");
#if defined(Q_OS_WIN)
    return QStringLiteral("%1 is out: download %2 from %3 and put its osdos folder in place of this one. "
                          "Your settings stay as they are.")
        .arg(tag, file, releases);
#elif defined(Q_OS_OPENBSD)
    return QStringLiteral("%1 is out: install %2 from %3 with pkg_add -D unsigned, as root.").arg(tag, file, releases);
#else
    return QStringLiteral("%1 is out: install %2 from %3 with pkg add, as root.").arg(tag, file, releases);
#endif
}
#endif

// The records of the latest release, in the order they are asked for. One
// named in the environment is the only one.
QStringList feedUrls() {
    const QString env = legacy::env("UPDATE_FEED_URL");
    return env.isEmpty() ? QStringList{kDefaultFeedUrl, kReleaseCopyUrl} : QStringList{env};
}

QNetworkRequest githubRequest(const QUrl &url) {
    QNetworkRequest req(url);
    // GitHub's API rejects requests without a User-Agent.
    req.setRawHeader("User-Agent",
                     QStringLiteral("OSD-OS/%1").arg(QCoreApplication::applicationVersion()).toUtf8());
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setRawHeader("X-GitHub-Api-Version", "2022-11-28");
    return req;
}

// Steam Gaming Mode / Big Picture runs the app under gamescope and owns the
// process; a detached self-relaunch would escape that session (wrong compositor,
// no Steam Input controller config), so after an AppImage swap we quit and let
// Steam relaunch rather than relaunching ourselves. Desktop Mode has neither
// signal set, so it self-relaunches normally.
bool isGamingMode() {
    return qEnvironmentVariableIsSet("SteamGamepadUI")
        || qEnvironmentVariableIsSet("GAMESCOPE_WAYLAND_DISPLAY");
}

#ifdef Q_OS_MAC
// Bundle root ("/Applications/osdos.app") when running from a bundle, else empty.
QString macBundlePath() {
    const QString binDir = QCoreApplication::applicationDirPath();
    if (!binDir.endsWith(QStringLiteral(".app/Contents/MacOS")))
        return QString();
    return QFileInfo(binDir + QStringLiteral("/../..")).canonicalFilePath();
}
#endif

} // namespace

UpdateManager::UpdateManager(const QString &appRoot, const QString &dataRoot, QObject *parent)
    : QObject(parent), m_feeds(feedUrls()), m_appRoot(appRoot), m_dataRoot(dataRoot) {
    // GitHub stopping halfway (a captive portal holding the socket) fails
    // the check or the download after this long without a byte, instead of
    // leaving Settings on CHECKING... A download that goes on, however long,
    // goes on.
    m_nam.setTransferTimeout(30000);
    // What a self-update left beside the AppImage, before it is asked whether
    // the image can be replaced.
    if (qEnvironmentVariableIsSet("APPIMAGE"))
        settleAppImage(qEnvironmentVariable("APPIMAGE"));
    evaluateApplyCapability();
    reconcileStagingDir();
}

// Beside the AppImage at `image` as the app starts: the copy of a new image
// that an update was cut short on (a power cut as it was made) goes. So does
// the .bak of a self-update before: if we are running as an AppImage, reaching
// this point means the current image launched successfully, so the .bak is the
// old version and can be swept (cheap local rollback insurance, spent). With
// the image itself gone, the .bak is all there is of it, and is put back under
// its name.
void UpdateManager::settleAppImage(const QString &image) {
    QFile::remove(image + QStringLiteral(".new"));
    const QString backup = image + QStringLiteral(".bak");
    if (!QFileInfo::exists(backup))
        return;
    if (QFileInfo::exists(image))
        QFile::remove(backup);
    else if (QFile::rename(backup, image))
        qWarning("[UpdateManager] %s was gone: put back from its backup", qPrintable(image));
    else
        qWarning("[UpdateManager] %s is gone, and its backup could not be put back", qPrintable(image));
}

QString UpdateManager::currentVersion() const {
    return QCoreApplication::applicationVersion();
}

// A version as the tags write it ("v0.1.2", "v0.2.0-rc.1"): its numbers, and
// what follows a "-", a prerelease's name. False for one that isn't (a build
// from source's "dev").
static bool parseVersion(const QString &text, QList<int> *numbers, QString *prerelease) {
    QString v = text.trimmed();
    if (v.startsWith(QLatin1Char('v')) || v.startsWith(QLatin1Char('V')))
        v.remove(0, 1);
    const qsizetype dash = v.indexOf(QLatin1Char('-'));
    *prerelease = dash < 0 ? QString() : v.mid(dash + 1);
    const QStringList parts = (dash < 0 ? v : v.left(dash)).split(QLatin1Char('.'));
    numbers->clear();
    for (const QString &part : parts) {
        bool ok = false;
        const int n = part.toInt(&ok);
        if (!ok || n < 0)
            return false;
        numbers->append(n);
    }
    return !numbers->isEmpty();
}

// A prerelease's word letter by letter, a run of digits in both by its
// number: rc9 before rc10, as a tag without a dot (v1.0.0-rc10) writes it.
static int compareWord(const QString &a, const QString &b) {
    qsizetype i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (a.at(i).isDigit() && b.at(j).isDigit()) {
            qsizetype iEnd = i, jEnd = j;
            while (iEnd < a.size() && a.at(iEnd).isDigit())
                ++iEnd;
            while (jEnd < b.size() && b.at(jEnd).isDigit())
                ++jEnd;
            const qulonglong x = a.mid(i, iEnd - i).toULongLong(), y = b.mid(j, jEnd - j).toULongLong();
            if (x != y)
                return x < y ? -1 : 1;
            i = iEnd;
            j = jEnd;
        } else if (a.at(i) != b.at(j)) {
            return a.at(i) < b.at(j) ? -1 : 1;
        } else {
            ++i;
            ++j;
        }
    }
    const qsizetype aLeft = a.size() - i, bLeft = b.size() - j;
    return aLeft == bLeft ? 0 : (aLeft < bLeft ? -1 : 1);
}

// Its dot-separated names one by one, a number below a word, numbers by size:
// rc.2 before rc.10, beta before rc.
static int comparePrerelease(const QString &a, const QString &b) {
    const QStringList x = a.split(QLatin1Char('.')), y = b.split(QLatin1Char('.'));
    for (qsizetype i = 0; i < qMin(x.size(), y.size()); ++i) {
        bool xNum = false, yNum = false;
        const int xn = x.at(i).toInt(&xNum), yn = y.at(i).toInt(&yNum);
        if (xNum && yNum && xn != yn)
            return xn < yn ? -1 : 1;
        if (xNum != yNum)
            return xNum ? -1 : 1;
        if (!xNum) {
            if (const int word = compareWord(x.at(i), y.at(i)))
                return word;
        }
    }
    return x.size() == y.size() ? 0 : (x.size() < y.size() ? -1 : 1);
}

// Whether release is newer than running: by their numbers, and at the same
// numbers a release ahead of a prerelease of it (v0.2.0 after v0.2.0-rc.1).
// A running version that isn't one, a build from source's, takes any release
// but its own name; a release that isn't one is never newer. One running a
// build of commits after a tag, as git describe names it (v0.0.43-12-g1a2b3c4,
// a locally built AppImage's), is after that tag's release, not a prerelease
// of it.
bool UpdateManager::isNewer(const QString &release, const QString &running) {
    static const QRegularExpression described(QStringLiteral("^(.+)-[0-9]+-g[0-9a-f]+$"));
    const QRegularExpressionMatch after = described.match(running.trimmed());
    if (after.hasMatch())
        return isNewer(release, after.captured(1));
    QList<int> r, c;
    QString rPre, cPre;
    if (!parseVersion(running, &c, &cPre))
        return release != running;
    if (!parseVersion(release, &r, &rPre))
        return false;
    for (qsizetype i = 0; i < qMax(r.size(), c.size()); ++i) {
        const int a = i < r.size() ? r.at(i) : 0, b = i < c.size() ? c.at(i) : 0;
        if (a != b)
            return a > b;
    }
    if (rPre.isEmpty() || cPre.isEmpty())
        return rPre.isEmpty() && !cPre.isEmpty();
    return comparePrerelease(rPre, cPre) > 0;
}

QString UpdateManager::updatesDir() const { return m_dataRoot + QStringLiteral("/updates"); }
QString UpdateManager::stagedJsonPath() const { return updatesDir() + QStringLiteral("/staged.json"); }
QString UpdateManager::stagedSha256Path() const { return updatesDir() + QStringLiteral("/staged.sha256"); }

void UpdateManager::setState(const QString &state, const QString &error) {
    m_state = state;
    m_errorMessage = error;
    emit stateChanged();
}

void UpdateManager::evaluateApplyCapability() {
#ifdef Q_OS_MAC
    const QString bundle = macBundlePath();
    if (bundle.startsWith(QStringLiteral("/Applications/"))
        && QFileInfo(bundle).isWritable()
        && QFileInfo(QFileInfo(bundle).absolutePath()).isWritable()) {
        m_canApply = true;
    } else {
        m_canApply = false;
        m_applyHint = QStringLiteral("This copy of OSD/OS is not in /Applications — "
                                     "OSD/OS will quit and open the disk image for manual install.");
    }
#else
    // AppImage (x86_64 / SteamDeck): the AppImage runtime exports APPIMAGE with the
    // path of the running image — a plain file in the user's home (not the
    // immutable rootfs); our AppRun execs through and preserves it.
    // Apply swaps the new image over it (see applyAppImage). Only offer that when
    // the file and its directory are writable; otherwise degrade to the manual
    // Releases-page path.
    if (qEnvironmentVariableIsSet("APPIMAGE")) {
        const QFileInfo image(qEnvironmentVariable("APPIMAGE"));
        if (image.exists() && image.isWritable()
            && QFileInfo(image.absolutePath()).isWritable()) {
            m_canApply = true;
        } else {
            m_canApply = false;
            m_applyHint = QStringLiteral("Running as an AppImage from a read-only "
                                         "location — download the latest .AppImage "
                                         "from the Releases page to update:\n"
                                         "github.com/mehmetraif/OSD-OS/releases/latest");
        }
        return;
    }

    // The launcher exports OSDOS_LAUNCHER_API when it knows how to apply staged
    // updates (see scripts/install.sh). Older installs must re-run the installer
    // once, and so must one from 240-MP's days (/opt/240mp): its launcher looks
    // for bin/240mp in a release, which OSD/OS's don't have. Non-standard
    // installs (dev builds, custom prefixes) are not managed.
    const QString appDir = QCoreApplication::applicationDirPath();
    const bool from240mp = appDir == QStringLiteral("/opt/240mp/bin");
    if (!from240mp && appDir != QStringLiteral("/opt/osdos/bin")) {
        m_canApply = false;
        m_applyHint = QStringLiteral("Not a standard install — update manually.");
    } else if (from240mp || !legacy::envIsSet("LAUNCHER_API")) {
        m_canApply = false;
        m_applyHint = (from240mp ? QStringLiteral("This install is 240-MP's. ")
                                 : QStringLiteral("This install predates in-app updates. "))
                      + QStringLiteral("Re-run the installer once:\nbash <(curl -fsSL "
                                       "https://github.com/mehmetraif/OSD-OS/releases/latest/"
                                       "download/install.sh)");
    } else {
        m_canApply = true;
    }
#endif
}

// Startup pass over DATA_ROOT/updates: drop half-finished downloads that can't be
// gone on with, or are of a release no newer than this one, and restore
// readyToApply if a verified staged update is still pending from a previous run.
void UpdateManager::reconcileStagingDir() {
    QDir dir(updatesDir());
    dir.mkpath(QStringLiteral("."));
    const QStringList parts = dir.entryList({QStringLiteral("*.part"), QStringLiteral("*.part.from")}, QDir::Files);
    for (const QString &p : parts) {
        QString part = dir.filePath(p);
        if (part.endsWith(QStringLiteral(".from")))
            part.chop(5);
        // ".../releases/download/v0.1.0/<asset>"
        const QString release = partial::noted(part).url.path().section(QLatin1Char('/'), -2, -2);
        if (release.isEmpty() || !isNewer(release, currentVersion()))
            partial::remove(part);
    }

    // A stage the launcher couldn't put in place: what it wrote of why, said
    // once, the stage's files gone with it (the launcher took the stage's
    // markers already). The update is offered again from a check.
    // One it had no room for it leaves as it was: kept, and installed without
    // another download once there is room (handleReleaseInfo()).
    QFile failed(dir.filePath(QStringLiteral("staged.sha256.failed")));
    if (failed.exists()) {
        const QString why = failed.open(QIODevice::ReadOnly)
                                ? QString::fromUtf8(failed.readLine(512)).trimmed() : QString();
        failed.close();
        failed.remove();
        if (!stageWhole(readStaged()))
            clearStagingFiles();
        setState(QStringLiteral("error"), why.isEmpty()
                     ? QStringLiteral("The update could not be put in place.")
                     : QStringLiteral("The update could not be put in place: %1.").arg(why));
        return;
    }

    const QJsonObject staged = readStaged();
    if (staged.isEmpty()) {
        clearStagingFiles();   // sweep payloads orphaned by a discarded stage
        return;
    }

    if (!stageWhole(staged)) {
        clearStagingFiles();
        return;
    }

    m_latestVersion = staged.value(QStringLiteral("version")).toString();
    m_assetName = staged.value(QStringLiteral("asset")).toString();
    emit infoChanged();
    setState(QStringLiteral("readyToApply"));
}

// Version matching the running app means the update was already applied (or
// installed another way); one older, that a newer one has been installed
// another way since, and the launcher would put the older back; a size
// mismatch means a corrupt stage. The sha is not recomputed here — the RPi
// launcher re-verifies it before swapping, and hashing a full tarball on
// every boot is wasted Pi CPU.
bool UpdateManager::stageWhole(const QJsonObject &staged) const {
    const QString version = staged.value(QStringLiteral("version")).toString();
    const QString asset   = staged.value(QStringLiteral("asset")).toString();
    const qint64 size     = staged.value(QStringLiteral("size")).toVariant().toLongLong();
    const QFileInfo payload(updatesDir() + QLatin1Char('/') + asset);
    return !version.isEmpty() && !asset.isEmpty() && isNewer(version, currentVersion())
        && payload.isFile() && payload.size() == size;
}

void UpdateManager::checkForUpdates() {
    if (m_state == QStringLiteral("checking") || m_state == QStringLiteral("downloading")
        || m_state == QStringLiteral("applying"))
        return;
    setState(QStringLiteral("checking"));
    askFeed(0, QString());
}

// Asks the record at `index` for the latest release, and the next one when it
// doesn't answer. `firstError` is what the first one said, GitHub's own, which
// is what the user is told when none answers.
void UpdateManager::askFeed(int index, const QString &firstError) {
    QNetworkReply *reply = m_nam.get(githubRequest(QUrl(m_feeds.at(index))));
    connect(reply, &QNetworkReply::finished, this, [this, reply, index, firstError]() {
        reply->deleteLater();
        const int status =
            reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (status == 404 && index == 0) {
            // An answer: the next record could only be of a release taken down.
            setState(QStringLiteral("error"), QStringLiteral("No releases found."));
            return;
        }
        QString error;
        if (status == 403 || status == 429)
            error = QStringLiteral("GitHub rate limit reached — try again later.");
        else if (reply->error() != QNetworkReply::NoError)
            error = QStringLiteral("Update check failed: %1").arg(reply->errorString());
        if (error.isEmpty()) {
            handleReleaseInfo(reply->readAll(), index > 0);
            return;
        }
        qWarning("[UpdateManager] %s: %s", qPrintable(m_feeds.at(index)), qPrintable(error));
        const QString told = index == 0 ? error : firstError;
        if (index + 1 < m_feeds.size())
            askFeed(index + 1, told);
        else
            setState(QStringLiteral("error"), told);
    });
}

void UpdateManager::handleReleaseInfo(const QByteArray &json, bool copy) {
    const QJsonObject release = QJsonDocument::fromJson(json).object();
    const QString tag = release.value(QStringLiteral("tag_name")).toString();
    // A release's name as they go (v1.2.3, v1.2.3-rc.1) and nothing else: it
    // becomes part of a file's name and of an address, where "../" in one
    // would lead to another repository's.
    static const QRegularExpression kTag(
        QRegularExpression::anchoredPattern(QStringLiteral("v?[0-9]+(\\.[0-9]+)*(-[0-9A-Za-z]+([.-][0-9A-Za-z]+)*)?")));
    if (!kTag.match(tag).hasMatch()) {
        setState(QStringLiteral("error"), QStringLiteral("Unexpected response from GitHub."));
        return;
    }

    m_latestVersion = tag;
    m_releaseNotes = release.value(QStringLiteral("body")).toString();
    emit infoChanged();

    // Not one older than this, whatever "latest" says: the release before
    // the one running, for a Pi on a prerelease (which "latest" passes over),
    // or a newest release taken down.
    if (!isNewer(tag, currentVersion())) {
        setState(QStringLiteral("upToDate"));
        return;
    }

    const QString suffix = assetSuffix();
#if defined(Q_OS_BSD4) && !defined(Q_OS_DARWIN)
    // The BSDs' packages are amd64's: another machine builds the app from
    // its source.
    if (suffix.isEmpty()) {
        setState(QStringLiteral("error"),
                 QStringLiteral("%1 is out: build it from its source, github.com/mehmetraif/OSD-OS/releases.")
                     .arg(tag));
        return;
    }
#elif defined(Q_OS_MAC)
    if (suffix.isEmpty()) {
        setState(QStringLiteral("error"),
                 QStringLiteral("%1 is for Macs with Apple silicon: for this one, build it from its source,"
                                " github.com/mehmetraif/OSD-OS/releases.").arg(tag));
        return;
    }
#elif !defined(Q_OS_WIN)
    const QString arch = QSysInfo::currentCpuArchitecture();
    if (arch != QStringLiteral("arm64") && arch != QStringLiteral("x86_64")) {
        setState(QStringLiteral("error"),
                 QStringLiteral("No update package for this architecture (%1).").arg(arch));
        return;
    }
#endif

    m_assetName.clear();
    m_assetUrl.clear();
    m_assetSize = 0;
    m_expectedSha256.clear();
    const QJsonArray assets = release.value(QStringLiteral("assets")).toArray();
    for (const QJsonValue &v : assets) {
        const QJsonObject asset = v.toObject();
        const QString name = asset.value(QStringLiteral("name")).toString();
        static const QRegularExpression kPlainName(
            QRegularExpression::anchoredPattern(QStringLiteral("[0-9A-Za-z_+-][0-9A-Za-z._+-]*")));
        if (!isAsset(name, suffix) || !kPlainName.match(name).hasMatch())
            continue;
        const QString url = asset.value(QStringLiteral("browser_download_url")).toString();
        const QString sha256 = assetDigest(asset.value(QStringLiteral("digest")).toString());
        // The website's record names GitHub's own file of that release, with
        // its SHA-256, or none.
        if (copy && (sha256.isEmpty() || url != kReleaseFilesUrl + tag + QLatin1Char('/') + name))
            continue;
        m_assetName = name;
        m_assetUrl = url;
        m_assetSize = asset.value(QStringLiteral("size")).toVariant().toLongLong();
        // The file's SHA-256 as GitHub keeps it with the release
        // ("sha256:<hex>"), for every file since June 2025.
        m_expectedSha256 = sha256;
    }
    if (m_assetUrl.isEmpty()) {
        setState(QStringLiteral("error"),
                 QStringLiteral("Release %1 has no package for this platform.").arg(tag));
        return;
    }
    // Never installed unchecked.
    if (m_expectedSha256.isEmpty()) {
        m_assetName.clear();
        m_assetUrl.clear();
        m_assetSize = 0;
        setState(QStringLiteral("error"),
                 QStringLiteral("Release %1 can't be checked: GitHub keeps no SHA-256 for its package.").arg(tag));
        return;
    }
#if defined(Q_OS_WIN) || (defined(Q_OS_BSD4) && !defined(Q_OS_DARWIN))
    // Windows' and a BSD's packages are not put in place here: the file is
    // named, with what to do with it (installByHand()). The settings are
    // apart, in the data folder, and stay.
    const QString file = m_assetName;
    m_assetName.clear();
    m_assetUrl.clear();
    m_assetSize = 0;
    m_expectedSha256.clear();
    setState(QStringLiteral("error"), installByHand(tag, file));
    return;
#endif
    // Downloaded before, and not put in place for want of room: not
    // downloaded again.
    const QJsonObject staged = readStaged();
    if (stageWhole(staged) && staged.value(QStringLiteral("version")).toString() == tag
        && staged.value(QStringLiteral("asset")).toString() == m_assetName
        && staged.value(QStringLiteral("sha256")).toString() == m_expectedSha256) {
        setState(QStringLiteral("readyToApply"));
        return;
    }
    setState(QStringLiteral("updateAvailable"));
}

QString UpdateManager::assetDigest(const QString &digest) {
    const QString hex = digest.startsWith(QStringLiteral("sha256:")) ? digest.mid(7).trimmed().toLower() : QString();
    const bool sha256 = hex.size() == 64 && std::all_of(hex.cbegin(), hex.cend(), [](QChar c) {
        return (c >= QLatin1Char('0') && c <= QLatin1Char('9')) || (c >= QLatin1Char('a') && c <= QLatin1Char('f'));
    });
    return sha256 ? hex : QString();
}

// The SHA-256 of a file, in hex; empty when it can't be read.
static QString sha256Of(const QString &path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&f))
        return {};
    return QString::fromLatin1(hash.result().toHex());
}

std::function<qint64(const QString &)> UpdateManager::freeSpace = [](const QString &folder) {
    return QStorageInfo(folder).bytesAvailable();
};

QString UpdateManager::noRoom(const QString &asset, qint64 size, qint64 here) const {
    // The launcher unpacks a tarball beside the release running, which may be
    // on another disk than the updates folder.
    const bool tarball = asset.endsWith(QStringLiteral(".tar.gz"));
    const QString updates = updatesDir();
    const QString place = tarball ? QCoreApplication::applicationDirPath() : updates;
    const bool oneDisk = QStorageInfo(place).rootPath() == QStorageInfo(updates).rootPath();
    const qint64 unpacked = size * (tarball ? kTarballUnpackedTimes : kImageUnpackedTimes);
    const auto shortOf = [](const QString &folder, qint64 needed) {
        const qint64 free = freeSpace(folder);
        if (free < 0 || free >= needed)
            return QString();
        return QStringLiteral("Not enough room for the update: it needs %1 MB free, and %2 MB are.")
            .arg((needed + 999999) / 1000000).arg(free / 1000000);
    };
    const QString why = shortOf(place, oneDisk ? unpacked + size - here : unpacked);
    return why.isEmpty() && !oneDisk ? shortOf(updates, size - here) : why;
}

void UpdateManager::download() {
    if (m_state != QStringLiteral("updateAvailable"))
        return;
    if (currentVersion() == QStringLiteral("dev")) {
        setState(QStringLiteral("error"),
                 QStringLiteral("Dev build — self-update is disabled."));
        return;
    }
    // An update downloaded before, which this one replaces, goes first, and
    // so does what came of another's.
    clearStagingFiles();
    const QString part = updatesDir() + QStringLiteral("/") + m_assetName + QStringLiteral(".part");
    const QDir dir(updatesDir());
    for (const QString &p : dir.entryList({QStringLiteral("*.part")}, QDir::Files)) {
        if (dir.filePath(p) != part)
            partial::remove(dir.filePath(p));
    }
    const QUrl url(m_assetUrl);
    const QString why = noRoom(m_assetName, m_assetSize, partial::kept(part, url) ? QFileInfo(part).size() : 0);
    if (!why.isEmpty()) {
        setState(QStringLiteral("error"), why);
        return;
    }
    startAssetDownload();
}

// The asset downloaded into its .part, what a download cut short left of it
// gone on with.
void UpdateManager::startAssetDownload() {
    const QUrl url(m_assetUrl);
    m_downloadFile.setFileName(updatesDir() + QStringLiteral("/") + m_assetName
                               + QStringLiteral(".part"));
    QNetworkRequest request = githubRequest(url);
    m_downloadedBefore = partial::ask(&request, m_downloadFile.fileName());
    if (!m_downloadFile.open(m_downloadedBefore > 0 ? QIODevice::OpenMode(QIODevice::ReadWrite)
                                                    : QIODevice::WriteOnly | QIODevice::Truncate)) {
        setState(QStringLiteral("error"), QStringLiteral("Could not write to the updates folder."));
        return;
    }
    m_downloadProgress = 0.0;
    m_downloadError.clear();
    m_downloadCancelled = false;
    m_downloadAnswer = partial::Answer::Other;
    emit progressChanged();
    setState(QStringLiteral("downloading"));

    m_downloadReply = m_nam.get(request);
    connect(m_downloadReply, &QNetworkReply::metaDataChanged, this, [this, url]() {
        const int status = m_downloadReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (m_downloadAnswer != partial::Answer::Other || (status >= 300 && status < 400))
            return;
        qint64 size = 0;
        m_downloadAnswer = partial::answered(m_downloadReply, &m_downloadFile, url, m_downloadedBefore, &size);
        if (m_downloadAnswer == partial::Answer::Whole)
            m_downloadedBefore = 0;
        else if (m_downloadAnswer == partial::Answer::StartOver && status == 206)
            m_downloadReply->abort();
    });
    connect(m_downloadReply, &QNetworkReply::readyRead, this, [this]() {
        const QByteArray chunk = m_downloadReply->readAll();
        // A server's error is no part of the file.
        if (m_downloadAnswer != partial::Answer::Whole && m_downloadAnswer != partial::Answer::Rest)
            return;
        // A chunk the card couldn't take (full) ends the download as a
        // failure of its own, not as the cancel the abort looks like.
        if (m_downloadFile.write(chunk) != chunk.size()) {
            m_downloadError = QStringLiteral("Could not write to the updates folder.");
            m_downloadReply->abort();
        }
    });
    connect(m_downloadReply, &QNetworkReply::downloadProgress, this,
            [this](qint64 received, qint64 total) {
        m_downloadProgress = total > 0 ? qreal(m_downloadedBefore + received) / qreal(m_downloadedBefore + total) : 0.0;
        emit progressChanged();
    });
    connect(m_downloadReply, &QNetworkReply::finished, this, &UpdateManager::finishDownload);
}

void UpdateManager::cancelDownload() {
    if (m_downloadReply) {
        m_downloadCancelled = true;
        m_downloadReply->abort();   // finishDownload restores the state
    }
}

void UpdateManager::finishDownload() {
    QNetworkReply *reply = m_downloadReply;
    m_downloadReply = nullptr;
    reply->deleteLater();
    // The last of it written, or not (the card full), before it closes.
    const bool written = !m_downloadFile.isOpen() || m_downloadFile.flush();
    m_downloadFile.close();
    const QString part = m_downloadFile.fileName();

    // What came of it stays where the next try can go on from there.
    auto fail = [this, &part](const QString &msg, bool keep) {
        if (keep)
            partial::sweep(part);
        else
            partial::remove(part);
        const qint64 size = partial::noted(part).size;
        // A user cancel is not an error — return to the offer.
        if (msg.isEmpty())
            setState(QStringLiteral("updateAvailable"));
        else
            setState(QStringLiteral("error"), size > 0
                     ? QStringLiteral("%1 The next try goes on from %2%.").arg(msg).arg(QFileInfo(part).size() * 100 / size)
                     : msg);
    };

    if (!m_downloadError.isEmpty())
        return fail(std::exchange(m_downloadError, QString()), false);
    // Cancelled by the user, not by the transfer's own timeout, which ends
    // a download the network dropped with the same error.
    if (std::exchange(m_downloadCancelled, false))
        return fail(QString(), true);
    // The server has nothing to go on with: from the start.
    if (m_downloadAnswer == partial::Answer::StartOver) {
        partial::remove(part);
        startAssetDownload();
        return;
    }
    if (reply->error() == QNetworkReply::OperationCanceledError)
        return fail(QStringLiteral("Download stalled: the network stopped answering."), true);
    if (reply->error() != QNetworkReply::NoError) {
        partial::settle(part, reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt());
        return fail(QStringLiteral("Download failed: %1.").arg(reply->errorString()), true);
    }
    if (!written)
        return fail(QStringLiteral("Could not write to the updates folder."), false);
    if (m_assetSize > 0 && QFileInfo(part).size() != m_assetSize)
        return fail(QStringLiteral("Download incomplete — please try again."), true);

    // Whole: read back off the GUI thread, the card's own bytes, what a
    // download before this one left with them.
    partial::forget(part);
    auto *watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher]() {
        watcher->deleteLater();
        finishVerification(watcher->result());
    });
    watcher->setFuture(QtConcurrent::run(&sha256Of, part));
}

void UpdateManager::finishVerification(const QString &sha256) {
    const auto fail = [this](const QString &msg) {
        m_downloadFile.remove();
        setState(QStringLiteral("error"), msg);
    };
    if (sha256.isEmpty())
        return fail(QStringLiteral("Could not read the downloaded update."));
    if (sha256 != m_expectedSha256)
        return fail(QStringLiteral("Downloaded file failed verification — please try again."));

    const QString finalPath = updatesDir() + QStringLiteral("/") + m_assetName;
    QFile::remove(finalPath);
    if (!m_downloadFile.rename(finalPath))
        return fail(QStringLiteral("Could not save the downloaded update."));

    if (!writeStagedMarkers(sha256))
        return fail(QStringLiteral("Could not save update metadata — please try again."));
    setState(QStringLiteral("readyToApply"));
}

// Download-time marker only. The launcher-facing staged.sha256 is deliberately
// NOT written here — the launcher applies any stage that file blesses, so it is
// only created at the commitment point in applyLinux(). Until then a downloaded
// update is inert: backing out and rebooting runs the old version, and the page
// just re-offers Install.
bool UpdateManager::writeStagedMarkers(const QString &sha256Hex) {
    QJsonObject staged{
        {QStringLiteral("version"), m_latestVersion},
        {QStringLiteral("asset"), m_assetName},
        {QStringLiteral("sha256"), sha256Hex},
        {QStringLiteral("size"), QFileInfo(updatesDir() + QStringLiteral("/") + m_assetName).size()},
    };
    return writeFileAtomically(stagedJsonPath(), QJsonDocument(staged).toJson());
}

// staged.json as written above; empty when there is none or it can't be read
// (why in the log).
QJsonObject UpdateManager::readStaged() const {
    QJsonObject staged;
    QString why;
    if (!filetext::readJsonObject(stagedJsonPath(), &staged, &why) && !why.isEmpty())
        qWarning("[UpdateManager] %s: %s", qPrintable(stagedJsonPath()), qPrintable(why));
    return staged;
}

void UpdateManager::clearStagingFiles() {
    QDir dir(updatesDir());
    if (!m_assetName.isEmpty())
        dir.remove(m_assetName);
    QFile::remove(stagedJsonPath());
    QFile::remove(stagedSha256Path());
    // Plus whatever payload an older run left behind
    const QStringList leftovers =
        dir.entryList({QStringLiteral("*.tar.gz"), QStringLiteral("*.dmg"),
                       QStringLiteral("*.AppImage")}, QDir::Files);
    for (const QString &f : leftovers)
        dir.remove(f);
}

void UpdateManager::discardStagedUpdate() {
    if (m_state != QStringLiteral("readyToApply"))
        return;
    clearStagingFiles();
    setState(m_assetUrl.isEmpty() ? QStringLiteral("idle") : QStringLiteral("updateAvailable"));
}

void UpdateManager::applyAndRestart() {
    if (m_state != QStringLiteral("readyToApply"))
        return;
#ifdef Q_OS_MAC
    applyMacos();
#else
    if (qEnvironmentVariableIsSet("APPIMAGE"))
        applyAppImage();
    else
        applyLinux();
#endif
}

void UpdateManager::applyLinux() {
    // Commitment point: writing staged.sha256 (coreutils format, verified by
    // the launcher with `sha256sum -c`) is what arms the stage — the launcher
    // swaps it in on its next run. The sha comes from staged.json so this works
    // both right after a download and after an app restart. Under autostart,
    // exitcode::kUpdateRestart (11) makes systemd relaunch immediately through
    // the launcher, osdos-stop doing nothing for it (util/ExitCodes.h); a
    // manual session just quits and the update applies on the next launch.
    const QJsonObject staged = readStaged();
    if (staged.isEmpty()) {
        setState(QStringLiteral("error"), QStringLiteral("Staged update is missing — please download again."));
        return;
    }
    const QString sha256 = staged.value(QStringLiteral("sha256")).toString();
    const QString asset  = staged.value(QStringLiteral("asset")).toString();
    if (sha256.isEmpty() || asset.isEmpty()) {
        clearStagingFiles();
        setState(QStringLiteral("error"), QStringLiteral("Staged update is invalid — please download again."));
        return;
    }
    // The room may have gone since the download: said here rather than left
    // to the launcher, which an update in the app doesn't bring up to date:
    // an older one unpacks what it can, and throws the download away.
    const qint64 size = staged.value(QStringLiteral("size")).toVariant().toLongLong();
    const QString why = noRoom(asset, size, size);
    if (!why.isEmpty()) {
        setState(QStringLiteral("error"), why);
        return;
    }
    if (!writeFileAtomically(stagedSha256Path(),
                            QStringLiteral("%1  %2\n").arg(sha256, asset).toUtf8())) {
        setState(QStringLiteral("error"), QStringLiteral("Could not write to the updates folder."));
        return;
    }

    if (legacy::envIsSet("AUTOSTART"))
        QTimer::singleShot(0, qApp, []() { QCoreApplication::exit(exitcode::kUpdateRestart); });
    else
        QTimer::singleShot(0, qApp, &QCoreApplication::quit);
}

// A file copied whole into a new one with these permissions, and on the disk
// before this returns. Every write is checked as it is made (unbuffered): one
// that fails only as a buffered file closes, on a full disk, would pass for
// written. False, with nothing left at `to`, when it couldn't be.
static bool copyToDisk(const QString &from, const QString &to, QFile::Permissions permissions) {
    QFile in(from);
    QFile out(to);
    bool ok = in.open(QIODevice::ReadOnly)
              && out.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Unbuffered);
    QByteArray block(1 << 20, Qt::Uninitialized);
    qint64 copied = 0;
    while (ok) {
        const qint64 got = in.read(block.data(), block.size());
        if (got == 0)
            break;
        ok = got > 0 && out.write(block.constData(), got) == got;
        copied += qMax<qint64>(got, 0);
    }
    ok = ok && copied == in.size() && out.setPermissions(permissions);
    out.close();
    ok = ok && out.error() == QFile::NoError && syncPath(to).isEmpty();
    if (!ok)
        QFile::remove(to);
    return ok;
}

// The AppImage at `target` replaced by the one at `staged`, whole or not at
// all: "" when it is, else what to tell the user, with `target` as it was.
// The new image is copied to a name of its own beside the target (the same
// filesystem, wherever updates/ is) and put on the disk first, then renamed
// over the target in one step, so that through a power cut or a kill the name
// holds the old image or the whole new one, never nothing and never a part of
// one. The old image stays beside it as .bak, a second name for the same file
// made before the rename (a copy where the filesystem has no links), for cheap
// local recovery; settleAppImage() sweeps it on the next successful start.
QString UpdateManager::replaceAppImage(const QString &staged, const QString &target) {
    const QFile::Permissions exec = QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                                  | QFile::ReadGroup | QFile::ExeGroup
                                  | QFile::ReadOther | QFile::ExeOther;
    const QString incoming = target + QStringLiteral(".new");
    QFile::remove(incoming);
    if (!copyToDisk(staged, incoming, exec))
        return QStringLiteral("Could not copy the update beside the AppImage — is there room for it?");

    const QString backup = target + QStringLiteral(".bak");
    QFile::remove(backup);
    bool kept = false;
#ifdef Q_OS_UNIX
    kept = ::link(QFile::encodeName(target).constData(), QFile::encodeName(backup).constData()) == 0;
#endif
    if (!kept && !QFile::copy(target, backup))
        qWarning("[UpdateManager] No backup of %s could be kept", qPrintable(target));

    // POSIX's rename, which replaces the target in one step; QFile::rename
    // refuses a name that is taken.
    if (std::rename(QFile::encodeName(incoming).constData(), QFile::encodeName(target).constData()) != 0) {
        QFile::remove(incoming);
        QFile::remove(backup);
        return QStringLiteral("Could not replace the AppImage — is it writable?");
    }
    // The rename itself on the disk. The image is in place either way.
    const QString unsynced = syncPath(QFileInfo(target).absolutePath(), true);
    if (!unsynced.isEmpty())
        qWarning("[UpdateManager] The AppImage's folder could not be synced: %s", qPrintable(unsynced));
    return QString();
}

// A helper script written anew to the updates folder, able to run, and started
// apart from the app (it outlives it), with args. The app quits only once it
// has started: without it, nothing would follow the quit.
bool UpdateManager::launchHelper(const QString &name, const char *script, const QStringList &args,
                                 const QString &failure) {
    const QString scriptPath = updatesDir() + QStringLiteral("/") + name;
    const bool written = writeFileAnew(scriptPath, QByteArray(script),
                                       QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                                           | QFile::ReadGroup | QFile::ExeGroup);
    // The host's environment, not the app's: an AppImage started again from
    // it sets itself up as it did the first time (childenv::forProgram()).
    QProcess helper;
    helper.setProgram(QStringLiteral("/bin/bash"));
    helper.setArguments(QStringList{ scriptPath } + args);
    helper.setProcessEnvironment(childenv::forProgram(helper.program()));
    if (!written || !helper.startDetached()) {
        if (written)
            qWarning("[UpdateManager] Could not start %s", qPrintable(scriptPath));
        setState(QStringLiteral("error"), failure);
        return false;
    }
    return true;
}

namespace {

// What putting a staged AppImage in place came to, off the app's thread.
struct AppImageApplied {
    bool verified = false;   // the staged image still had the hash it was downloaded with
    QString failed;          // replaceAppImage()'s answer: "" when it is in place
};

} // namespace

// In-place AppImage self-update. The staged image was SHA-256-verified at
// download, and is checked against that hash again here: what is on the card
// since is what gets swapped in. Swapping it over the running $APPIMAGE is safe
// even while executing — the process keeps the old inode (FUSE mount / already
// extracted) until it exits. The swap runs in-process (not a fire-and-forget
// helper) so a failure — permissions, disk full — can be reported to the UI
// without quitting, the image in use and the staged one both as they were
// (replaceAppImage()). A .bak is kept for cheap local recovery (swept on the
// next successful start; see settleAppImage()). Hashing the whole image and
// copying it, synced to the disk, takes seconds: both run on a worker (state
// applying), so the menus aren't held, and the rest on the app's thread once
// they are done.
void UpdateManager::applyAppImage() {
    const QJsonObject staged = readStaged();
    if (staged.isEmpty()) {
        setState(QStringLiteral("error"), QStringLiteral("Staged update is missing — please download again."));
        return;
    }
    const QString asset = staged.value(QStringLiteral("asset")).toString();
    const QString stagedPath = updatesDir() + QStringLiteral("/") + asset;
    if (asset.isEmpty() || !QFileInfo::exists(stagedPath)) {
        clearStagingFiles();
        setState(QStringLiteral("error"), QStringLiteral("Staged update is missing — please download again."));
        return;
    }
    const QString sha256 = staged.value(QStringLiteral("sha256")).toString();
    if (sha256.isEmpty()) {
        clearStagingFiles();
        setState(QStringLiteral("error"), QStringLiteral("Staged update is invalid — please download again."));
        return;
    }

    const QString target = qEnvironmentVariable("APPIMAGE");
    if (target.isEmpty()) {   // canApply gates this, but be defensive
        setState(QStringLiteral("error"), QStringLiteral("Could not locate the running AppImage."));
        return;
    }

    setState(QStringLiteral("applying"));
    auto *watcher = new QFutureWatcher<AppImageApplied>(this);
    connect(watcher, &QFutureWatcher<AppImageApplied>::finished, this, [this, watcher, stagedPath, target]() {
        watcher->deleteLater();
        const AppImageApplied applied = watcher->result();
        if (!applied.verified) {
            clearStagingFiles();
            setState(QStringLiteral("error"), QStringLiteral("Staged update is invalid — please download again."));
            return;
        }
        if (!applied.failed.isEmpty()) {
            setState(QStringLiteral("error"), applied.failed);
            return;
        }

        // Committed — drop the staged image and its markers so it is not
        // re-applied on next launch.
        QFile::remove(stagedPath);
        QFile::remove(stagedJsonPath());
        QFile::remove(stagedSha256Path());

        // Desktop Mode: relaunch ourselves once we have exited. Gaming Mode:
        // just quit (Steam relaunches; the file path is unchanged so its
        // shortcut still works). The new image is in place either way, so a
        // helper that can't be had leaves the app open, saying to start it
        // again by hand.
        static const char kHelper[] = R"HELPER(#!/bin/bash
# apply-appimage.sh <pid> <appimage> — spawned detached by OSD/OS before it quits.
exec >>"$(dirname "$0")/apply.log" 2>&1
echo "=== $(date) relaunch $2"
PID="$1"; APP="$2"
for i in $(seq 1 150); do kill -0 "$PID" 2>/dev/null || break; sleep 0.2; done
exec "$APP"
)HELPER";
        if (!isGamingMode()
            && !launchHelper(QStringLiteral("apply-appimage.sh"), kHelper,
                             { QString::number(QCoreApplication::applicationPid()), target },
                             QStringLiteral("The update is installed, but OSD/OS could not restart itself — "
                                            "quit and open it again.")))
            return;
        // Give any detached helper a beat to start before the app exits.
        QTimer::singleShot(200, qApp, &QCoreApplication::quit);
    });
    watcher->setFuture(QtConcurrent::run([stagedPath, sha256, target]() {
        AppImageApplied applied;
        applied.verified = sha256Of(stagedPath) == sha256;
        if (applied.verified)
            applied.failed = replaceAppImage(stagedPath, target);
        return applied;
    }));
}

void UpdateManager::applyMacos() {
#ifdef Q_OS_MAC
    const QString dmgPath = updatesDir() + QStringLiteral("/") + m_assetName;
    if (!m_canApply) {
        // Manual fallback: hand the DMG to Finder and quit — the fullscreen
        // window otherwise sits over/behind Finder looking frozen. The user
        // drags the app into place and reopens it; the stage is cleaned up by
        // startup reconciliation once the running version matches. Finder not
        // told: the app stays open, saying where the disk image is.
        if (!QProcess::startDetached(QStringLiteral("/usr/bin/open"), {dmgPath})) {
            setState(QStringLiteral("error"),
                     QStringLiteral("Could not open the disk image — it is in %1.").arg(updatesDir()));
            return;
        }
        QTimer::singleShot(200, qApp, &QCoreApplication::quit);
        return;
    }

    // No "/*" in the script, even inside this raw string: MSVC's preprocessor
    // takes it for a comment's start while skipping this block, and reads to
    // the end of the file for its close.
    static const char kHelper[] = R"HELPER(#!/bin/bash
# apply-macos.sh <pid> <dmg> <bundle> — spawned detached by OSD/OS before it quits.
exec >>"$(dirname "$0")/apply.log" 2>&1
echo "=== $(date) apply $2 -> $3"
PID="$1"; DMG="$2"; BUNDLE="$3"
for i in $(seq 1 150); do kill -0 "$PID" 2>/dev/null || break; sleep 0.2; done
MOUNT=$(hdiutil attach -nobrowse -readonly "$DMG" | awk -F'\t' '/\/Volumes\//{print $NF; exit}')
[ -d "$MOUNT" ] || { echo "mount failed"; open "$DMG"; exit 1; }
SRC=$(/bin/ls -d "$MOUNT/"*.app 2>/dev/null | head -1)
OK=0
if [ -d "$SRC" ]; then
    rm -rf "$BUNDLE.new"
    if ditto "$SRC" "$BUNDLE.new"; then
        rm -rf "$BUNDLE.old"
        mv "$BUNDLE" "$BUNDLE.old" && mv "$BUNDLE.new" "$BUNDLE" && rm -rf "$BUNDLE.old" && OK=1
    fi
fi
hdiutil detach "$MOUNT" -quiet
if [ "$OK" = "1" ]; then
    xattr -dr com.apple.quarantine "$BUNDLE" 2>/dev/null || true
    rm -f "$DMG" "$(dirname "$0")/staged.json"
    echo "swap ok, relaunching"
    open -n "$BUNDLE"
else
    echo "swap failed, opening DMG for manual install"
    open "$DMG"
fi
)HELPER";

    // Nothing is applied but by the helper: without it the app stays open.
    if (!launchHelper(QStringLiteral("apply-macos.sh"), kHelper,
                      { QString::number(QCoreApplication::applicationPid()), dmgPath, macBundlePath() },
                      QStringLiteral("Could not start the update helper — nothing was changed.")))
        return;
    // Give the detached helper a beat to start before the app exits.
    QTimer::singleShot(200, qApp, &QCoreApplication::quit);
#endif
}
