// The environment a program OSD/OS starts is given (util/ChildEnvironment.h):
// LD_PRELOAD without the libraries of the other word size that Steam's
// sessions preload, whose loader error read as the program's own; the host's
// values of what the AppImage's AppRun changed, but for the bundle's own
// programs; and what the app sets for itself alone kept from them.
#include "util/ChildEnvironment.h"

#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

class ChildEnvironmentTest : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    QString m_other;   // a library of the other word size, as Steam's ubuntu12_32/ copy is to a 64-bit app
    QString m_own;     // one of this process's word size

    // A file that starts as an ELF library of `elfClass` (1 or 2) does.
    QString library(const QString &name, char elfClass) {
        const QString path = m_dir.filePath(name);
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return {};
        QByteArray header("\x7f" "ELF", 4);
        header.append(elfClass).append('\x01').append('\x01').append(QByteArray(57, '\0'));
        file.write(header);
        return path;
    }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        const char own = sizeof(void *) == 8 ? 2 : 1;
        m_other = library(QStringLiteral("gameoverlayrenderer-other.so"), own == 2 ? 1 : 2);
        m_own = library(QStringLiteral("gameoverlayrenderer-own.so"), own);
        QVERIFY(!m_other.isEmpty() && !m_own.isEmpty());
    }

    // Only a library known to be of the other word size goes: one that can't
    // be read, a name the loader looks up itself, one with a token only the
    // loader expands, a file that isn't a library, and one of this size stay,
    // in their order, however they were separated.
    void onlyTheOtherWordSizeGoes() {
        const QString text = m_dir.filePath(QStringLiteral("notes.txt"));
        {
            QFile file(text);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("not a library\n");
        }
        const QString missing = m_dir.filePath(QStringLiteral("missing.so"));
        const QString token = QStringLiteral("/opt/steam/$LIB/gameoverlayrenderer.so");
        const QString value = m_other + QStringLiteral(":") + m_own + QStringLiteral(" ") + missing
                              + QStringLiteral(":libdl.so.2  ") + token + QStringLiteral(":") + text;
        QCOMPARE(childenv::sanitizedLdPreload(value),
                 QStringList({ m_own, missing, QStringLiteral("libdl.so.2"), token, text }).join(QLatin1Char(':')));
        QCOMPARE(childenv::sanitizedLdPreload(m_other), QString());
        QCOMPARE(childenv::sanitizedLdPreload(QString()), QString());
    }

    // In an environment: cleaned, and taken out where nothing is left. A
    // program started gets the app's environment cleaned so.
    void anEnvironmentIsCleaned() {
#ifdef Q_OS_LINUX
        QProcessEnvironment env;
        env.insert(QStringLiteral("LD_PRELOAD"), m_other + QLatin1Char(':') + m_own);
        childenv::cleanPreload(env);
        QCOMPARE(env.value(QStringLiteral("LD_PRELOAD")), m_own);
        env.insert(QStringLiteral("LD_PRELOAD"), m_other);
        childenv::cleanPreload(env);
        QVERIFY(!env.contains(QStringLiteral("LD_PRELOAD")));

        const QByteArray before = qgetenv("LD_PRELOAD");
        const bool wasSet = qEnvironmentVariableIsSet("LD_PRELOAD");
        const auto restore = qScopeGuard([before, wasSet] {
            if (wasSet)
                qputenv("LD_PRELOAD", before);
            else
                qunsetenv("LD_PRELOAD");
        });
        qputenv("LD_PRELOAD", (m_other + QLatin1Char(':') + m_own).toUtf8());
        QCOMPARE(childenv::forProgram(QStringLiteral("/usr/bin/mpv")).value(QStringLiteral("LD_PRELOAD")), m_own);
#else
        QSKIP("LD_PRELOAD is cleaned on Linux alone");
#endif
    }

    // The app's environment as the AppImage's AppRun leaves it: the bundle's
    // libraries and Qt settings, the host's values kept beside them.
    QProcessEnvironment appImageEnvironment(const QString &bundle) const {
        QProcessEnvironment env;
        env.insert(QStringLiteral("PATH"), QStringLiteral("/usr/bin:/bin"));
        env.insert(QStringLiteral("HOME"), QStringLiteral("/home/deck"));
        env.insert(QStringLiteral("LD_LIBRARY_PATH"),
                   bundle + QStringLiteral("/usr/lib/fallback:") + bundle + QStringLiteral("/usr/lib:/host/lib"));
        env.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("xcb"));
        env.insert(QStringLiteral("QT_QUICK_CONTROLS_STYLE"), QStringLiteral("Basic"));
        env.insert(QStringLiteral("QT_QUICK_CONTROLS_FALLBACK_STYLE"), QStringLiteral("Basic"));
        env.insert(QStringLiteral("APPDIR"), bundle);
        env.insert(QStringLiteral("APPIMAGE"), QStringLiteral("/home/deck/Applications/OSD-OS.AppImage"));
        env.insert(QStringLiteral("ARGV0"), QStringLiteral("OSD-OS.AppImage"));
        env.insert(QStringLiteral("OWD"), QStringLiteral("/home/deck"));
        env.insert(QStringLiteral("OSDOS_BUNDLE"), bundle);
        env.insert(QStringLiteral("OSDOS_HOST_SAVED"), QStringLiteral("1"));
        env.insert(QStringLiteral("OSDOS_HOST_LD_LIBRARY_PATH"), QStringLiteral("/host/lib"));
        env.insert(QStringLiteral("OSDOS_HOST_QT_QUICK_CONTROLS_STYLE"), QStringLiteral("org.kde.desktop"));
        env.insert(QStringLiteral("OSDOS_HOST_QT_PLUGIN_PATH"), QStringLiteral("/usr/lib/qt6/plugins"));
        env.insert(QStringLiteral("OSDOS_HOST_QT_QPA_PLATFORMTHEME"), QString());
        env.insert(QStringLiteral("OSDOS_HOST_UNSET"),
                   QStringLiteral(" QT_QPA_PLATFORM QT_QUICK_CONTROLS_FALLBACK_STYLE QT_STYLE_OVERRIDE"));
        return env;
    }

    static QStringList sorted(const QProcessEnvironment &env) {
        QStringList lines = env.toStringList();
        lines.sort();
        return lines;
    }

    // The host's values back, the record and the AppImage's own variables
    // gone, a value the host had set empty kept so, and everything else as
    // it was.
    void theHostsEnvironmentComesBack() {
        const QString bundle = QStringLiteral("/tmp/.mount_OSD-OSa1b2c3");
        QProcessEnvironment env = appImageEnvironment(bundle);
        childenv::restoreHost(env);
        QCOMPARE(sorted(env), QStringList({
                     QStringLiteral("HOME=/home/deck"),
                     QStringLiteral("LD_LIBRARY_PATH=/host/lib"),
                     QStringLiteral("PATH=/usr/bin:/bin"),
                     QStringLiteral("QT_PLUGIN_PATH=/usr/lib/qt6/plugins"),
                     QStringLiteral("QT_QPA_PLATFORMTHEME="),
                     QStringLiteral("QT_QUICK_CONTROLS_STYLE=org.kde.desktop") }));

        // A host without LD_LIBRARY_PATH, and a bundle's folder added to it
        // since by one of its own programs: none of the bundle is left.
        env = appImageEnvironment(bundle);
        env.remove(QStringLiteral("OSDOS_HOST_LD_LIBRARY_PATH"));
        env.insert(QStringLiteral("OSDOS_HOST_UNSET"), QStringLiteral("LD_LIBRARY_PATH"));
        childenv::restoreHost(env);
        QVERIFY(!env.contains(QStringLiteral("LD_LIBRARY_PATH")));
        env = appImageEnvironment(bundle);
        env.insert(QStringLiteral("OSDOS_HOST_LD_LIBRARY_PATH"), bundle + QStringLiteral("/usr/lib:/host/lib"));
        childenv::restoreHost(env);
        QCOMPARE(env.value(QStringLiteral("LD_LIBRARY_PATH")), QStringLiteral("/host/lib"));

        // Not an AppImage (the OSD/OS image, a package): nothing of it to do.
        QProcessEnvironment plain;
        plain.insert(QStringLiteral("LD_LIBRARY_PATH"), QStringLiteral("/opt/lib"));
        plain.insert(QStringLiteral("QT_QPA_PLATFORM"), QStringLiteral("eglfs"));
        plain.insert(QStringLiteral("APPIMAGE"), QStringLiteral("/somewhere/else.AppImage"));
        const QStringList before = sorted(plain);
        childenv::restoreHost(plain);
        QCOMPARE(sorted(plain), before);
    }

    // A program of the bundle's own (an ELF file in it, its mpv) keeps the
    // app's environment, its libraries with it, found by the bundle's name or
    // the one its links lead to; a script in the bundle and a program of the
    // host's get the host's.
    void theBundlesProgramsKeepTheApps() {
        const QString bundle = m_dir.filePath(QStringLiteral("mount"));
        QVERIFY(QDir().mkpath(bundle + QStringLiteral("/usr/bin")));
        QVERIFY(QDir().mkpath(bundle + QStringLiteral("/usr/share/osdos/scripts")));
        const QString mpv = bundle + QStringLiteral("/usr/bin/mpv");
        QVERIFY(QFile::copy(m_own, mpv));
        const QString script = bundle + QStringLiteral("/usr/share/osdos/scripts/web-player.sh");
        {
            QFile file(script);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("#!/bin/sh\nexec chromium \"$@\"\n");
        }
        const QProcessEnvironment app = appImageEnvironment(bundle);

        QCOMPARE(sorted(childenv::forProgram(mpv, app)), sorted(app));
        const QString link = m_dir.filePath(QStringLiteral("link"));
        QVERIFY(QFile::link(bundle, link));
        QCOMPARE(sorted(childenv::forProgram(link + QStringLiteral("/usr/bin/mpv"), app)), sorted(app));
        QProcessEnvironment linked = app;
        linked.insert(QStringLiteral("OSDOS_BUNDLE"), link);
        QCOMPARE(sorted(childenv::forProgram(mpv, linked)), sorted(linked));

        QProcessEnvironment host = app;
        childenv::restoreHost(host);
        QCOMPARE(sorted(childenv::forProgram(script, app)), sorted(host));
        QCOMPARE(sorted(childenv::forProgram(QStringLiteral("/usr/bin/mame"), app)), sorted(host));
        QCOMPARE(sorted(childenv::forProgram(QStringLiteral("netstat"), app)), sorted(host));
        // A folder beside the bundle's whose name starts as it does isn't it.
        QVERIFY(!childenv::isWithin(bundle + QStringLiteral("-other/usr/bin/mpv"), bundle));
    }

    // What the app sets for itself alone stays its own: a program it starts,
    // its own or the host's, gets what was there before, or nothing.
    void theAppsOwnVariablesStayItsOwn() {
        const auto restore = qScopeGuard([] {
            qunsetenv("OSDOS_TEST_OWN_NEW");
            qunsetenv("OSDOS_TEST_OWN_SET");
        });
        qunsetenv("OSDOS_TEST_OWN_NEW");
        qputenv("OSDOS_TEST_OWN_SET", "host");
        childenv::setForAppAlone("OSDOS_TEST_OWN_NEW", "app");
        childenv::setForAppAlone("OSDOS_TEST_OWN_SET", "app");
        childenv::setForAppAlone("OSDOS_TEST_OWN_SET", "app again");
        QCOMPARE(qgetenv("OSDOS_TEST_OWN_NEW"), QByteArray("app"));
        QCOMPARE(qgetenv("OSDOS_TEST_OWN_SET"), QByteArray("app again"));

        const QProcessEnvironment child = childenv::forProgram(QStringLiteral("/usr/bin/mame"));
        QVERIFY(!child.contains(QStringLiteral("OSDOS_TEST_OWN_NEW")));
        QCOMPARE(child.value(QStringLiteral("OSDOS_TEST_OWN_SET")), QStringLiteral("host"));

        const QString bundle = m_dir.filePath(QStringLiteral("mount"));
        QVERIFY(QDir().mkpath(bundle + QStringLiteral("/usr/bin")));
        const QString mpv = bundle + QStringLiteral("/usr/bin/mpv");
        QVERIFY(QFile::exists(mpv) || QFile::copy(m_own, mpv));
        QProcessEnvironment app = appImageEnvironment(bundle);
        app.insert(QStringLiteral("OSDOS_TEST_OWN_NEW"), QStringLiteral("app"));
        app.insert(QStringLiteral("OSDOS_TEST_OWN_SET"), QStringLiteral("app"));
        const QProcessEnvironment own = childenv::forProgram(mpv, app);
        QVERIFY(!own.contains(QStringLiteral("OSDOS_TEST_OWN_NEW")));
        QCOMPARE(own.value(QStringLiteral("OSDOS_TEST_OWN_SET")), QStringLiteral("host"));
        QCOMPARE(own.value(QStringLiteral("QT_QPA_PLATFORM")), QStringLiteral("xcb"));
    }
};

QTEST_GUILESS_MAIN(ChildEnvironmentTest)
#include "child_environment_test.moc"
