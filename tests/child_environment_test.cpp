// The environment a program OSD/OS starts is given (util/ChildEnvironment.h):
// LD_PRELOAD without the libraries of the other word size that Steam's
// sessions preload, whose loader error read as the program's own.
#include "util/ChildEnvironment.h"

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
};

QTEST_GUILESS_MAIN(ChildEnvironmentTest)
#include "child_environment_test.moc"
