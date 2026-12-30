#pragma once
#ifndef APP_BUILD
#define APP_BUILD ""
#endif
#include "util/CachedJsonFile.h"
#include "util/LegacyNames.h"
#include <QObject>
#include <QStringList>
#include <QVariant>
#include <QVariantList>
#include <QJsonObject>
#include <QMap>
#include <QCoreApplication>
#include <QElapsedTimer>

class QQmlContext;
class QTimer;
class LogSaver;

struct ModuleEntry {
    QString id;
    QString name;
    QString folder;      // subdirectory under modules/
    QString entryQml;    // relative to module folder, e.g. "views/Root.qml"
    QString iconRel;     // relative to module folder, e.g. "assets/images/logo.svg"
    QVariantList settings;
    QString settingsGroup; // "tv", "arcade" or "": where Settings lists its page
    // The manifest's "menu_order": its place in its group on the main menu,
    // lower first; none (hasMenuOrder false) after those with one, by name.
    double menuOrder = 0;
    bool hasMenuOrder = false;
    // What its "enabled" toggle defaults to in the manifest (true without one).
    bool enabledByDefault = true;
};

class AsyncDirectoryCache;

class AppCore : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString appVersion READ appVersion CONSTANT)
    // The build: the commit it was made from and the day (CMake's APP_BUILD).
    Q_PROPERTY(QString appBuild READ appBuild CONSTANT)
    // The status icons the modules add (Settings → Look → Status Icons, Main.qml's
    // statusIcons): those of every enabled module whose backend has a
    // statusIcons property (a QStringList of PixelIcon's names, with a
    // notify signal), in the modules' order.
    Q_PROPERTY(QStringList statusIcons READ statusIcons NOTIFY statusIconsChanged)
    // What became of OSD/OS Setup's file as the app started (main.cpp,
    // setupfile::applyAtStart()): the notice's title and its lines, shown
    // once the app is up (views/SetupNotice.qml) until dismissed; empty
    // without a file. A config.json that can't be read is said the same way
    // (sayConfigBroken()).
    Q_PROPERTY(QString setupNotice READ setupNotice NOTIFY setupNoticeChanged)
    Q_PROPERTY(QString setupNoticeDetail READ setupNoticeDetail NOTIFY setupNoticeChanged)
public:
    explicit AppCore(const QString &appRoot, const QString &dataRoot, QObject *parent = nullptr);

    QString appVersion() const { return QCoreApplication::applicationVersion(); }
    QString appBuild() const { return QStringLiteral(APP_BUILD); }
    QStringList statusIcons() const { return m_statusIcons; }
    QString setupNotice() const { return m_setupNotice; }
    QString setupNoticeDetail() const { return m_setupNoticeDetail; }
    void setSetupNotice(const QString &title, const QString &detail);
    Q_INVOKABLE void dismissSetupNotice();
    // A config.json there but not valid JSON (a stray comma from editing it
    // by hand), said in that notice: as the app starts (main.cpp), and again
    // as a change is refused for it, a minute after the last time.
    void sayConfigBroken();
    // Settings → System → Paste OSD/OS Setup: the text copied on OSD/OS Setup's page
    // (its Copy), as its file, applied at once: the settings merged into
    // config.json, each change told as Settings tells one (appSettingChanged,
    // moduleSettingChanged), and the RetroAchievements account handed to
    // the Arcade module (setupAccountWritten). What a card alone sets is
    // named, not set. { ok, title, detail }: the notice to show.
    Q_INVOKABLE QVariantMap applySetupText(const QString &text);

    // True when launched by the autostart systemd service (which injects OSDOS_AUTOSTART=1).
    // Gates the quit overlay's "Exit to Terminal" option, which only makes sense on a
    // headless RPi running under the service. See scripts/install.sh and osdos-stop.
    Q_INVOKABLE bool isAutostartSession() const {
        return legacy::envIsSet("AUTOSTART");
    }
    // The quit overlay's "Exit to Terminal": the app ends with
    // exitcode::kTerminal (util/ExitCodes.h), for which the service's stop
    // helper (osdos-stop) puts a login prompt on the screen in its place.
    Q_INVOKABLE void exitToTerminal();
    // The quit overlay's "Restart": exitcode::kReboot, which osdos-stop takes
    // as a reboot since launcher API 2. An older install's helper would power
    // the Pi off instead, so it isn't offered there.
    Q_INVOKABLE bool canRestartSystem() const {
        return isAutostartSession() && legacy::envInt("LAUNCHER_API") >= 2;
    }
    Q_INVOKABLE void restartSystem();
    // The quit overlay's "Save Logs", on the OSD/OS image: OSDOS_MEDIA_DIR,
    // the card's OSD-OS partition, which a computer reading the card shows as
    // a drive, and scripts/save-logs.sh beside the app (Linux only).
    Q_INVOKABLE bool canSaveLogs() const;
    // The logs a bug report wants copied to that partition's Logs folder by
    // scripts/save-logs.sh, in a process of its own (util/LogSaver):
    // logsSaved() says how it went. False, and nothing done, while a copy
    // runs or where it can't.
    Q_INVOKABLE bool saveLogs();

    Q_INVOKABLE void scan_for_modules();
    Q_INVOKABLE QVariant get_settings();
    Q_INVOKABLE QVariant get_setting(const QString &moduleId, const QString &key);
    // A toggle's setting, on or off: saved as true or false, or in an older
    // config as the manifest's "ON" or "OFF" (in any case); `fallback`, its
    // manifest default, while nothing is saved, or what is saved is neither.
    Q_INVOKABLE bool setting_on(const QString &moduleId, const QString &key, bool fallback);
    // False when config.json couldn't be written (a full or read-only card):
    // nothing then changes, and no setting changed is signalled.
    Q_INVOKABLE bool save_setting(const QString &moduleId, const QString &key, const QVariant &value);
    // Several settings of one section at once, { key: value }, with one write
    // of the file, each told as save_setting() tells one. False, and none
    // saved or told, where the file couldn't be written.
    Q_INVOKABLE bool save_settings(const QString &moduleId, const QVariantMap &values);
    // A setting changed in quick steps (a slider's ◄ ►): told at once, as
    // save_setting() tells one, and get_setting() says it from then on, but
    // config.json isn't written at each step. It is written once: when the
    // steps rest (kSettleMs after the last), at flush_settings(), with the
    // next save_setting(), or as the app quits. False, and nothing told,
    // when config.json is there but can't be read.
    Q_INVOKABLE bool save_setting_soon(const QString &moduleId, const QString &key, const QVariant &value);
    // What save_setting_soon() holds back, written now: a page calls it as it
    // is left. False when it couldn't be written (a full card): the settings
    // are then as the file has them, as after a save_setting() that failed,
    // each told again with its saved value, and settingsNotSaved() for the
    // page to show its rows as saved.
    Q_INVOKABLE bool flush_settings();
    // How long after a held setting's last step config.json is written.
    static constexpr int kSettleMs = 500;
    ~AppCore() override;
    Q_INVOKABLE QVariant get_module_info(const QString &moduleId);
    Q_INVOKABLE QVariant get_module_settings_schema(const QString &moduleId);
    // The slot called on the module's backend, queued. False when it has no
    // backend, or the backend no such slot: a settings page's action row
    // then says it wasn't done (views/ModuleSettings.qml).
    Q_INVOKABLE bool invoke_module_action(const QString &moduleId, const QString &slotName);
    Q_INVOKABLE QVariant get_installed_modules();
    // Settings → Look's colour schemes, skins and themes, as util/Looks.h reads
    // them: the user's own colour scheme and their named ones; the skins and
    // the themes there are, [{ id, name }] by name; one skin (Main.qml's
    // root.skin) or theme (root.theme) read for QML, empty for none; one of
    // the effects' shaders built into the app, as a URL.
    Q_INVOKABLE QVariantMap getCustomColorScheme() const;
    Q_INVOKABLE QVariantMap getCustomColorSchemes() const;
    Q_INVOKABLE QVariantList skins() const;
    Q_INVOKABLE QVariantMap skin(const QString &id) const;
    Q_INVOKABLE QVariantList themes() const;
    Q_INVOKABLE QVariantMap theme(const QString &id) const;
    Q_INVOKABLE QString effectShader(const QString &name) const;
    // How much of a background effect the GPU is given to draw (Main.qml's
    // fxPower): board::gpuPower().
    Q_INVOKABLE int effectPower() const;
    // The file picker's (views/FilePicker.qml) places, the folders its tree
    // starts from: home, where drives and partitions are mounted (/media,
    // /run/media/<user>, /Volumes) and the root, those there are, as
    // [{ name, path }].
    Q_INVOKABLE QVariantList filePlaces() const;
    // A folder's entries for the file picker, [{ name, path, isFolder }]: its
    // folders, then its files of these types (lower case; none, no files),
    // each by name, hidden ones left out. folderEntries() reads them on the
    // app's thread, for a module's own view (the module guide's example,
    // docs/wiki/Writing-a-Module.md); the file picker asks only through
    // requestFolderEntries(), off it.
    Q_INVOKABLE QVariantList folderEntries(const QString &path, const QStringList &fileTypes) const;
    Q_INVOKABLE QVariant requestFolderEntries(const QString &path, const QStringList &fileTypes);
    Q_INVOKABLE void clearFolderCache();
    Q_INVOKABLE QString localIpAddress() const;
    // A licence's text: LICENSE next to the app (the GNU GPL v3), or a file
    // of the app's own by its path from there (assets/licenses/…, About's
    // others), its paragraphs each on one line so a view wraps them to its
    // width; "" when the file is missing or isn't the app's.
    Q_INVOKABLE QString licenseText(const QString &file = QString()) const;
    // What to do about a program OSD/OS can't find, on this system, for a
    // view to put under its "… is not installed" (util/InstallHint.h): "On
    // Raspberry Pi OS: sudo apt install mame". The program by name: "mame",
    // "retroarch", "yt-dlp", "mpv", "browser" (the web player's) or "cage"
    // (its screen without a desktop); "" where there is nothing to say.
    Q_INVOKABLE QString installHint(const QString &program) const;
    Q_INVOKABLE QString startupModuleEntryPoint() const;
    // The QML entry point of an enabled module ("modules/<folder>/<entry>"),
    // as startupModuleEntryPoint() gives the startup module's; "" for an
    // unknown or disabled one. The startup favourite opens its module with it.
    Q_INVOKABLE QString moduleEntryPoint(const QString &moduleId) const;
    Q_INVOKABLE QString get_module_auth_state(const QString &moduleId);
    // Enabled state of a module by id, resolved the same way the module list
    // resolves it (config override, else manifest default, else true). Unknown
    // ids are not enabled.
    Q_INVOKABLE bool is_module_enabled(const QString &moduleId) const;
    // APP_ROOT-relative QML entry point of a module by id ("modules/plex/views/Root.qml"),
    // or empty when the module is unknown. Lets one module route into another
    // without hardcoding a path across module boundaries.
    Q_INVOKABLE QString module_entry_point(const QString &moduleId) const;
    // The module a view's source belongs to (".../modules/<folder>/..."), or
    // "" for one of the app's own views.
    Q_INVOKABLE QString moduleIdForSource(const QString &source) const;

    // A module's own lists of entries ({ name, path, … } maps, newest first),
    // such as what was watched recently and the favourites, kept in
    // <dataRoot>/lists.json. An entry is known by its path.
    Q_INVOKABLE QVariantList get_list(const QString &moduleId, const QString &name) const;
    // Puts the entry first, in place of an earlier one with its path, and
    // keeps the newest `limit`. False, and the list as the file has it,
    // where lists.json couldn't be written (a full card) or is there but
    // can't be read.
    Q_INVOKABLE bool add_to_list(const QString &moduleId, const QString &name,
                                 const QVariantMap &entry, int limit = 50);
    // Several entries at once, each put first in turn as add_to_list() puts
    // one, with one read of the file and one write (an import of a hundred
    // favourites wrote the file a hundred times). False as add_to_list().
    bool add_all_to_list(const QString &moduleId, const QString &name,
                         const QVariantList &entries, int limit = 100);
    // False as add_to_list().
    Q_INVOKABLE bool remove_from_list(const QString &moduleId, const QString &name,
                                      const QString &path);
    Q_INVOKABLE bool list_contains(const QString &moduleId, const QString &name,
                                   const QString &path) const;

    // Registers a module backend: stores it for action routing, exposes it to QML under
    // contextProperty, and connects its optional signals/slots by introspection (only
    // those the backend actually declares), and its statusIcons property's notify
    // signal to updateStatusIcons(). The module ID is stated once, here.
    void registerModule(const QString &moduleId, const QString &contextProperty,
                        QObject *backend, QQmlContext *ctx);

signals:
    void folderEntriesReady(const QString &path);
    void modulesLoaded(const QVariantList &modules);
    void appSettingChanged(const QString &key, const QString &value);
    void moduleSettingChanged(const QString &moduleId, const QString &key, const QVariant &value);
    // What save_setting_soon() held back couldn't be written: the settings
    // are as config.json has them (flush_settings()).
    void settingsNotSaved();
    void setupNoticeChanged();
    // OSD/OS Setup's RetroAchievements account written while the app runs
    // (applySetupText()): the Arcade module takes it at once, as it does a
    // card's as it starts (ArcadeBackend::takeSetupAccount()).
    void setupAccountWritten();
    // The Arcade's favourites pasted, for it to add (favorites-setup.json).
    void setupFavoritesWritten();
    void dynamicOptionsReady(const QString &moduleId, const QString &key, const QVariant &options);
    void moduleAuthStateChanged(const QString &moduleId);
    // A module's status icons changed, or a module was turned on or off.
    void statusIconsChanged();
    // saveLogs() done: ok with the folder written, relative to the partition
    // ("Logs/2026-10-31_16-05-12"), else why not.
    void logsSaved(bool ok, const QString &detail);

private slots:
    // Receive a backend's signal and re-emit it with the module ID prepended, recovering
    // the module ID via sender() reverse-lookup. Lets registerModule connect any backend
    // generically, with no per-module forwarding lambdas.
    void onBackendDynamicOptions(const QString &key, const QVariant &options);
    void onBackendAuthStateChanged();
    // The status icons gathered again (a module's changed, or a module was
    // turned on or off): statusIconsChanged() when they differ.
    void updateStatusIcons();

private:
    AsyncDirectoryCache *m_directoryCache = nullptr;
    // The config, or the defaults for one missing or unreadable; `broken`
    // tells those apart (true: there, but not valid JSON). With what
    // save_setting_soon() holds back in it, so every reader has the newest.
    QJsonObject loadConfig(bool *broken = nullptr) const;
    // config.json as the file has it, without what is held back.
    QJsonObject storedConfig(bool *broken = nullptr) const;
    // False when it couldn't be written (the reason is in the log). Written,
    // it has what was held back in it (a config from loadConfig()): nothing
    // is held any more.
    bool saveConfig(const QJsonObject &config);
    bool saveSettings(const QString &moduleId, const QList<std::pair<QString, QVariant>> &values);
    // A setting's key as config.json nests it: one with a single dot is a
    // value of a value ("libraries.key": target["libraries"]["key"]), any
    // other a value of its own, dots and all. settingKey() is the way back.
    static QStringList settingPath(const QString &key);
    static QString settingKey(const QString &value, const QString &subkey) {
        return value + QLatin1Char('.') + subkey;
    }
    // False, with a line in the log, when config.json is there but isn't
    // valid JSON: saving a setting would write the defaults over it. Said on
    // the screen too (sayConfigBroken()).
    bool configWritable(const QString &moduleId, const QString &key);
    // A setting put in a config: an app's (moduleId empty) or a module's, by
    // its key's path (settingPath()).
    static void putSetting(QJsonObject *config, const QString &moduleId, const QString &key, const QVariant &value);
    // A setting changed, told: appSettingChanged or moduleSettingChanged,
    // and the status icons again for a module turned on or off.
    void tellSetting(const QString &moduleId, const QString &key, const QVariant &value);
    // flush_settings(), with the changes told again, or not (the app going),
    // when the file couldn't be written.
    bool writeHeld(bool tell);
    QJsonObject loadLists(bool *broken = nullptr) const;
    bool listsToChange(QJsonObject *lists) const;
    bool saveLists(const QJsonObject &lists, const QString &moduleId, const QString &name);
    // The module with this id, or null.
    const ModuleEntry *findModule(const QString &moduleId) const;
    // APP_ROOT-relative QML entry point of a module ("modules/plex/views/Root.qml").
    static QString entryPointOf(const ModuleEntry &m);
    // Whether a comes before b on the main menu: by group (TV / Movie, Arcade,
    // the rest), then by menu_order, then by name.
    static bool menuOrderBefore(const ModuleEntry &a, const ModuleEntry &b);
    QString moduleIdForBackend(QObject *backend) const;
    // Extra top-level menu rows a module's backend wants to contribute. Probed,
    // not connected — see the comment at the call site in scan_for_modules.
    QVariantList menuEntriesForModule(const QString &moduleId) const;
    // Resolve a module's enabled state: config override if present, else the
    // manifest default (an "enabled" setting whose default is "OFF"), else true.
    bool isModuleEnabled(const ModuleEntry &m, const QJsonObject &modulesConfig) const;
    // Each value of `after` that `before` didn't have, told as save_setting
    // tells a setting it saved: an app's, a module's (a value of values by
    // its dotted keys, as Settings saves those), the status icons again for
    // a module turned on or off.
    void tellChanges(const QJsonObject &before, const QJsonObject &after);

    QString m_appRoot;
    QString m_dataRoot;
    // saveLogs()'s copy.
    LogSaver *m_logSaver = nullptr;
    // config.json and lists.json as last read or written (CachedJsonFile).
    CachedJsonFile m_config;
    CachedJsonFile m_lists;
    // What save_setting_soon() holds back from the file, the newest value of
    // each setting, in the order they first changed; and the timer that
    // writes them once the steps rest. Only the changes are held, not a copy
    // of the config: a backend that writes config.json itself meanwhile
    // (Plex's token) is not written over.
    struct HeldSetting { QString moduleId; QString key; QVariant value; };
    QList<HeldSetting> m_held;
    QTimer *m_settle = nullptr;
    // Every module with a manifest, in the main menu's order (menuOrderBefore()):
    // what lists the modules takes them in this order.
    QList<ModuleEntry> m_modules;
    QMap<QString, QObject*> m_backends;
    QStringList m_statusIcons;
    QString m_setupNotice;
    QString m_setupNoticeDetail;
    QElapsedTimer m_brokenSaid;   // since sayConfigBroken() last said it
};
