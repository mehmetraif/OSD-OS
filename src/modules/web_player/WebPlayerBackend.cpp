#include "WebPlayerBackend.h"
#include "CageKeys.h"
#include "WidevineCdm.h"
#include "../scripts/ScriptLauncher.h"
#include "../../AppCore.h"
#include "../../util/DisplayHandoff.h"
#include "../../system/SystemLocale.h"
#include "../../util/LegacyNames.h"
#ifdef Q_OS_LINUX
#include "../../util/Flatpak.h"
#endif
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QLocale>
#include <QTimeZone>
#include <QProcess>
#include <QProcessEnvironment>
#include <QStandardPaths>
#include <QTimer>
#include <QDebug>
#include <QtConcurrent/QtConcurrentRun>

namespace {

// The browsers web-player.sh looks for, in its order. Keep the two in step.
// `chrome` is FreeBSD's and OpenBSD's Chromium (www/chromium).
const char *const kBrowsers[] = { "chromium", "chromium-browser",
                                  "google-chrome-stable", "google-chrome", "chrome" };

#ifdef Q_OS_LINUX
// Then Flathub's, Google Chrome's first, which brings Widevine.
const char *const kFlathubBrowsers[] = { "com.google.Chrome", "org.chromium.Chromium" };
#endif

#ifdef Q_OS_MACOS
// A Mac's, by the name of the app and of its program.
const char *const kMacBrowsers[] = { "Google Chrome", "Chromium" };
#endif

// How long close() gives the browser to close before stopping it: a page may
// ask to stay, and nothing here can answer.
constexpr int kCloseGraceMs = 5000;

bool haveBrowser() {
#ifdef Q_OS_MACOS
    // web-player.sh falls back to Safari, which every Mac has.
    return true;
#else
    return !WebPlayerBackend::browserProgram().isEmpty();
#endif
}

} // namespace

QString WebPlayerBackend::browserProgram() {
#ifdef Q_OS_MACOS
    for (const char *name : kMacBrowsers) {
        for (const QString &folder : { QStringLiteral("/Applications"), QDir::homePath() + QStringLiteral("/Applications") }) {
            const QFileInfo program(folder + QLatin1Char('/') + QLatin1String(name) + QStringLiteral(".app/Contents/MacOS/")
                                    + QLatin1String(name));
            if (program.isFile() && program.isExecutable())
                return program.absoluteFilePath();
        }
    }
    return QString();
#elif defined(Q_OS_WIN)
    // web-player.sh is a shell script, which Windows can't run: none, and
    // its install hint says these players aren't there.
    return QString();
#else
    for (const char *name : kBrowsers) {
        const QString program = QStandardPaths::findExecutable(QLatin1String(name));
        if (!program.isEmpty())
            return program;
    }
#ifdef Q_OS_LINUX
    for (const char *app : kFlathubBrowsers) {
        const QString launcher = flatpak::launcher(QLatin1String(app));
        if (!launcher.isEmpty())
            return launcher;
    }
#endif
    return QString();
#endif
}

WebPlayerBackend::WebPlayerBackend(const Service &service,
                                   const QString &appRoot, const QString &dataRoot, AppCore *appCore,
                                   DisplayHandoff *handoff, QObject *parent)
    : QObject(parent), m_service(service.id), m_url(service.homeUrl),
      m_signInUrl(service.signInUrl), m_needsChromium(service.needsChromium),
      m_appRoot(appRoot), m_dataRoot(dataRoot), m_appCore(appCore)
{
    if (!service.catalog.providerName.isEmpty())
        m_catalog = new TmdbCatalog(m_dataRoot, m_appCore, service.catalog, this);
    // The catalogue's settings as they stand.
    if (m_catalog && m_appCore) {
        for (const QString &key : { QStringLiteral("region"), QStringLiteral("catalog_language") })
            applySetting(key, m_appCore->get_setting(moduleId(), key));
    }

    if (service.needsWidevine) {
        m_widevine = new WidevineCdm(m_dataRoot, WidevineCdm::source(), this);
        connect(m_widevine, &WidevineCdm::progress, this, [this](int percent) {
            if (percent == m_prepareProgress)
                return;
            m_prepareProgress = percent;
            emit prepareProgressChanged();
        });
        connect(m_widevine, &WidevineCdm::finished, this, &WebPlayerBackend::prepared);
    }

    m_launcher = new ScriptLauncher(m_appRoot, m_dataRoot, handoff, this);
    m_launcher->setHandoffOwner(m_service);
    connect(m_launcher, &ScriptLauncher::runningChanged,
            this, &WebPlayerBackend::runningChanged);
    connect(m_launcher, &ScriptLauncher::finished,
            this, &WebPlayerBackend::finished);
    connect(m_launcher, &ScriptLauncher::finished,
            this, &WebPlayerBackend::authStateChanged);

    // Where web-player.sh writes cage's socket, as its --close reads it.
    m_keys = new CageKeys(m_dataRoot + QLatin1Char('/') + m_service + QStringLiteral("/wayland"), this);
    connect(m_launcher, &ScriptLauncher::finished, m_keys, &CageKeys::close);
    m_attachTimer = new QTimer(this);
    m_attachTimer->setInterval(500);
    connect(m_attachTimer, &QTimer::timeout, this, [this] {
        if (m_keys->attach())
            m_attachTimer->stop();
    });
    connect(m_launcher, &ScriptLauncher::finished, m_attachTimer, &QTimer::stop);

    m_closeTimer = new QTimer(this);
    m_closeTimer->setSingleShot(true);
    m_closeTimer->setInterval(kCloseGraceMs);
    connect(m_closeTimer, &QTimer::timeout, this, &WebPlayerBackend::stop);
    connect(m_launcher, &ScriptLauncher::finished, m_closeTimer, &QTimer::stop);
}

QString WebPlayerBackend::script() const {
    return m_appRoot + QStringLiteral("/scripts/web-player.sh");
}

bool WebPlayerBackend::running() const {
    return m_launcher->isBusy();
}

QString WebPlayerBackend::browserProfile() const {
    // web-player.sh's PROFILE: keep the two in step.
#ifdef Q_OS_OPENBSD
    // OpenBSD's Chromium opens only the folders its unveil(2) list names
    // (/etc/chromium/unveil.main), and of the home folder only its own and
    // Downloads: a profile in the data folder couldn't be opened.
    return QDir::homePath() + QStringLiteral("/.config/chromium/osdos-") + m_service;
#else
    return m_dataRoot + QLatin1Char('/') + m_service + QStringLiteral("/browser");
#endif
}

void WebPlayerBackend::onSettingChanged(const QString &moduleId, const QString &key,
                                        const QVariant &value) {
    if (moduleId == this->moduleId())
        applySetting(key, value);
}

namespace {
// The catalogue's countries, by the names the row shows, in that order.
const std::pair<const char *, const char *> kRegions[] = {
    { "AU", "Australia" }, { "CA", "Canada" }, { "FR", "France" }, { "DE", "Germany" },
    { "IT", "Italy" }, { "NL", "Netherlands" }, { "ES", "Spain" }, { "TR", "Turkey" },
    { "GB", "UK" }, { "US", "USA" },
};
} // namespace

QString WebPlayerBackend::defaultRegion(const QString &zone) {
    QString name = zone.isEmpty() ? systemlocale::timeZone(legacy::env("SYSTEM_ROOT")) : zone;
    const QTimeZone tz = name.isEmpty() ? QTimeZone::systemTimeZone() : QTimeZone(name.toUtf8());
    const QString country = tz.isValid() ? QLocale::territoryToCode(tz.territory()) : QString();
    for (const auto &[code, label] : kRegions) {
        if (country == QLatin1String(code))
            return country;
    }
    return QStringLiteral("US");
}

void WebPlayerBackend::get_regions() {
    const QString start = defaultRegion();
    QVariantList options;
    for (const auto &[code, label] : kRegions) {
        QVariantMap option{ { QStringLiteral("id"), QLatin1String(code) },
                            { QStringLiteral("label"), QLatin1String(label) } };
        if (start == QLatin1String(code))
            option[QStringLiteral("default")] = true;
        options << option;
    }
    emit dynamicOptionsReady(QStringLiteral("region"), options);
}

void WebPlayerBackend::applySetting(const QString &key, const QVariant &value) {
    if (!m_catalog)
        return;
    if (key == QLatin1String("region")) {
        // Never chosen: the time zone's country, else US.
        const QString region = value.toString();
        m_catalog->setRegion(region.isEmpty() ? defaultRegion() : region);
    } else if (key == QLatin1String("catalog_language")) {
        const QString language = value.toString();
        if (!language.isEmpty())
            m_catalog->setLanguage(language == QLatin1String("Turkish") ? QStringLiteral("tr-TR")
                                                                        : QStringLiteral("en-US"));
    }
}

bool WebPlayerBackend::prepare() {
    if (!m_widevine || !WidevineCdm::wantedBy(browserProgram()) || m_widevine->isCurrentIn(browserProfile()))
        return true;
    if (!m_widevine->running()) {
        m_prepareProgress = 0;
        emit prepareProgressChanged();
        m_widevine->install(browserProfile());
    }
    return false;
}

void WebPlayerBackend::cancelPrepare() {
    if (m_widevine)
        m_widevine->cancel();
}

bool WebPlayerBackend::launch(const QString &url, const QString &keyboardColors) {
    m_lastError.clear();
#ifdef Q_OS_WIN
    // web-player.sh is a shell script, and Windows has no shell to run it
    // (ScriptLauncher's /bin/sh): said so, rather than a browser that seems
    // to be missing.
    Q_UNUSED(url)
    Q_UNUSED(keyboardColors)
    m_lastError = QStringLiteral("The web player does not run on Windows");
    return false;
#endif

    const QString script = this->script();
    if (!QFileInfo::exists(script)) {
        m_lastError = QStringLiteral("web-player.sh is missing from the app");
        return false;
    }
    if (!haveBrowser()) {
        m_lastError = QStringLiteral("Chromium is not installed");
        return false;
    }
#ifdef Q_OS_MACOS
    // web-player.sh's Safari fallback keeps its sign-in where nothing reads it.
    if (m_needsChromium && browserProgram().isEmpty()) {
        m_lastError = QStringLiteral("Google Chrome is not installed");
        return false;
    }
#endif
    // Without a desktop there is nothing for a browser to open a window on;
    // cage gives it a screen of its own.
    if (DisplayHandoff::isHeadless()
        && QStandardPaths::findExecutable(QStringLiteral("cage")).isEmpty()) {
        m_lastError = QStringLiteral("cage is not installed");
        return false;
    }

    ScriptEntry entry;
    entry.path        = script;
    entry.basename    = QStringLiteral("web-player.sh");
    entry.meta.name   = m_service;
    entry.meta.mode   = QStringLiteral("takeover");
    // The browser is a family of processes; the screen comes back once all
    // of them have gone.
    entry.meta.wait   = QStringLiteral("pgroup");
    // As a list, not a line of quoted words split again: a quote in an
    // address would end its word, and what followed would be words of its own.
    entry.argv        = { m_service, url.isEmpty() ? m_url : url, scaling() };
    if (!keyboardColors.isEmpty())
        entry.environment = { { QStringLiteral("OSDOS_KEYBOARD_COLORS"), keyboardColors } };

    QString error;
    if (!m_launcher->start(entry, &error)) {
        m_lastError = error;
        return false;
    }
    if (DisplayHandoff::isHeadless())
        m_attachTimer->start();
    if (!m_opened) {
        m_opened = true;
        emit openedChanged();
    }
    return true;
}

void WebPlayerBackend::typeAction(const QString &action) {
    if (m_launcher->isBusy() && DisplayHandoff::isHeadless())
        m_keys->type(action);
}

QString WebPlayerBackend::scaling() const {
    // Read as the player opens: the app's settings never reach a module
    // backend's onSettingChanged.
    const auto setting = [this](const QString &moduleId, const QString &key) {
        return m_appCore ? m_appCore->get_setting(moduleId, key).toString() : QString();
    };
    QString value = setting(moduleId(), QStringLiteral("video_scaling"));
    if (value.isEmpty() || value == QLatin1String("Default")) {
        value = setting(QString(), QStringLiteral("video_scaling"));
        if (value.isEmpty() && setting(QString(), QStringLiteral("auto_crop")) == QLatin1String("On"))
            value = QStringLiteral("Pan & Scan");
    }
    if (value == QLatin1String("14:9"))
        return QStringLiteral("14:9");
    if (value == QLatin1String("Pan & Scan"))
        return QStringLiteral("panscan");
    if (value == QLatin1String("Anamorphic"))
        return QStringLiteral("anamorphic");
    return QStringLiteral("letterbox");
}

QString WebPlayerBackend::output() const {
    return m_launcher->outputText();
}

void WebPlayerBackend::close() {
    if (!m_launcher->isBusy() || m_closeTimer->isActive())
        return;
    // The way Ctrl+W closes it, the browser saves what it holds first:
    // Chromium writes new cookies, a sign-in among them, only every half
    // minute, and stopping it outright loses them. web-player.sh --close
    // asks it (Ctrl+W typed into cage; on a Mac, the browser alone asked to
    // quit), and fails where it can't (no wtype, a cage too old, another
    // desktop, Safari).
    m_closeTimer->start();
    auto *closer = new QProcess(this);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("DATA_ROOT"), m_dataRoot);
    closer->setProcessEnvironment(env);
    connect(closer, &QProcess::finished, this,
            [this, closer](int exitCode, QProcess::ExitStatus status) {
                closer->deleteLater();
                if (status != QProcess::NormalExit || exitCode != 0)
                    stop();
            });
    connect(closer, &QProcess::errorOccurred, this,
            [this, closer](QProcess::ProcessError error) {
                if (error != QProcess::FailedToStart)
                    return;
                closer->deleteLater();
                stop();
            });
    closer->start(QStringLiteral("/bin/sh"), { script(), QStringLiteral("--close"), m_service });
}

void WebPlayerBackend::stop() {
    m_closeTimer->stop();
    if (m_launcher->isBusy())
        m_launcher->requestStop();
}

void WebPlayerBackend::signOut() {
    if (m_launcher->isBusy()) {
        qWarning("[WebPlayer] Not signing out of %s while the browser is open",
                 qPrintable(m_service));
        return;
    }
    const QString profile = browserProfile();
    // Moved aside at once and removed off the app's thread: the profile is
    // the browser's whole cache too, hundreds of megabytes on a card, and
    // the menus would wait for every file of it. One left aside by a sign
    // out cut short goes with it.
    const QString aside = profile + QStringLiteral(".removed-")
                          + QString::number(QDateTime::currentMSecsSinceEpoch());
    const bool moved = QFileInfo(profile).isDir() && QDir().rename(profile, aside);
    auto *watcher = new QFutureWatcher<bool>(this);
    connect(watcher, &QFutureWatcher<bool>::finished, this, [this, watcher, moved]() {
        watcher->deleteLater();
        if (watcher->result())
            qInfo("[WebPlayer] Signed out of %s: browser profile removed", qPrintable(m_service));
        if (!moved)
            emit authStateChanged();
    });
    watcher->setFuture(QtConcurrent::run([doomed = moved ? aside : profile, profile]() {
        bool removed = QDir(doomed).removeRecursively();
        const QFileInfo info(profile);
        const QStringList left = info.dir().entryList({ info.fileName() + QStringLiteral(".removed-*") },
                                                     QDir::Dirs | QDir::NoDotAndDotDot);
        for (const QString &name : left)
            removed = QDir(info.dir().filePath(name)).removeRecursively() && removed;
        return removed;
    }));
    // Signed out as soon as the profile is out of the browser's way.
    if (moved)
        emit authStateChanged();
}

QString WebPlayerBackend::get_auth_state() const {
    return QFileInfo(browserProfile()).isDir() ? QStringLiteral("authed") : QStringLiteral("none");
}
