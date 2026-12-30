#include "MenuMusic.h"
#include "AudioOutput.h"
#include "../util/ChildEnvironment.h"
#include "../util/MpvLocator.h"
#include "../util/OffThread.h"
#include "../util/ProcessOver.h"
#include "../util/RuntimeFiles.h"
#include "../util/TiedProcess.h"
#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#ifdef Q_OS_UNIX
#include <cerrno>
#include <csignal>
#endif

MenuMusic *MenuMusic::s_instance = nullptr;

namespace {
// How long the menus wait, nothing holding the music, before it starts.
constexpr int kStartDelayMs = 700;
// mpv ending sooner than this after it started couldn't play the file.
constexpr qint64 kFailedWithinMs = 3000;
// How often a sound card is looked for, once mpv has ended for want of one.
constexpr int kCardWaitMs = 2000;
// How often a file that isn't there is looked for again.
constexpr int kFileWaitMs = 3000;
// Where a system keeps its General MIDI SoundFont: Debian's and Raspberry Pi
// OS's (fluid-soundfont-gm, timgm6mb-soundfont), others', Homebrew's, and
// the BSDs' ports (FreeBSD's fluid-soundfont, under /usr/local).
const char *const kSystemSoundFonts[] = {
    "/usr/share/sounds/sf2/default-GM.sf2",
    "/usr/share/sounds/sf2/FluidR3_GM.sf2",
    "/usr/share/sounds/sf2/TimGM6mb.sf2",
    "/usr/share/soundfonts/default.sf2",
    "/usr/share/soundfonts/FluidR3_GM.sf2",
    "/opt/homebrew/share/soundfonts/default.sf2",
    "/usr/local/share/soundfonts/default.sf2",
    "/usr/local/share/sounds/sf2/default-GM.sf2",
    "/usr/local/share/sounds/sf2/FluidR3_GM.sf2",
};
} // namespace

MenuMusic::MenuMusic(const QString &dataRoot, QObject *parent) : QObject(parent), m_dataRoot(dataRoot) {
    s_instance = this;
    m_startDelay.setSingleShot(true);
    m_startDelay.setInterval(kStartDelayMs);
    connect(&m_startDelay, &QTimer::timeout, this, &MenuMusic::start);
    connect(&m_ipc, &QLocalSocket::connected, this, [this]() {
        // Set while the socket was still being made (the slider, as the
        // music came back after a video): told now, or mpv would keep the
        // volume it started with.
        sendVolume();
    });
    // No sound card to play through when mpv was last started (a USB card
    // unplugged, or not up yet as the Pi starts): played once there is one,
    // after the moment a start takes, which a card new to the system has to
    // settle in.
    m_cardWait.setInterval(kCardWaitMs);
    connect(&m_cardWait, &QTimer::timeout, this, [this]() {
        if (!AudioOutput::hasPlaybackCard())
            return;
        m_cardWait.stop();
        reconsider();
    });
    m_fileWait.setSingleShot(true);
    m_fileWait.setInterval(kFileWaitMs);
    connect(&m_fileWait, &QTimer::timeout, this, &MenuMusic::start);
    endLeftOver();
}

void MenuMusic::endLeftOver() {
#ifdef Q_OS_UNIX
    const QString folder = runtimefiles::dir();
    if (folder.isEmpty())
        return;
    static const QRegularExpression named(QStringLiteral("^osdos-menu-music-(\\d+)\\.sock$"));
    const QStringList sockets = QDir(folder).entryList({ QStringLiteral("osdos-menu-music-*.sock") },
                                                       QDir::Files | QDir::System);
    for (const QString &name : sockets) {
        const pid_t app = pid_t(named.match(name).captured(1).toInt());
        // Another OSD/OS that runs, or this one.
        if (app <= 0 || ::kill(app, 0) == 0 || errno == EPERM)
            continue;
        const QString path = folder + QLatin1Char('/') + name;
        MpvSocket mpv;
        mpv.connectToServer(path);
        if (mpv.waitForConnected(200) && mpv.command({ QStringLiteral("quit") })) {
            mpv.waitForBytesWritten(200);
            qInfo("[MenuMusic] ended the mpv that a run of OSD/OS left playing (%d)", int(app));
        }
        QFile::remove(path);
    }
#endif
}

void MenuMusic::sendVolume() {
    m_ipc.command({ "set_property", "volume", m_volume });
}

// Whether the music should be playing as things now are.
bool MenuMusic::wantedNow() const {
    return m_wanted && m_holds.isEmpty() && !m_source.isEmpty() && m_source != m_failed;
}

MenuMusic::~MenuMusic() {
    stopNow();
    if (s_instance == this)
        s_instance = nullptr;
}

void MenuMusic::setSource(const QString &source) {
    if (source == m_source)
        return;
    m_source = source;
    m_failed.clear();
    m_missing.clear();
    m_renderModule = false;
    stopNow();
    reconsider();
    emit sourceChanged();
}

void MenuMusic::setVolume(int volume) {
    volume = qBound(0, volume, 100);
    if (volume == m_volume)
        return;
    m_volume = volume;
    sendVolume();
    emit volumeChanged();
}

void MenuMusic::setWanted(bool wanted) {
    if (wanted == m_wanted)
        return;
    m_wanted = wanted;
    reconsider();
    emit wantedChanged();
}

void MenuMusic::hold(const QString &who) {
    if (!s_instance)
        return;
    s_instance->m_holds.insert(who);
    s_instance->reconsider();
}

void MenuMusic::release(const QString &who) {
    if (!s_instance || !s_instance->m_holds.remove(who))
        return;
    s_instance->reconsider();
}

void MenuMusic::restart() {
    // A tune given up on is tried once more: the card before may be what
    // couldn't play it.
    if (!playing() && m_failed.isEmpty())
        return;
    m_failed.clear();
    stopNow();
    reconsider();
}

QString MenuMusic::path() const {
    const QUrl url(m_source);
    return url.isLocalFile() ? url.toLocalFile() : m_source;
}

MenuMusic::Kind MenuMusic::kindOf(const QString &file) {
    const QString type = QFileInfo(file).suffix().toLower();
    if (type == QLatin1String("mid") || type == QLatin1String("midi"))
        return Kind::Midi;
    if (type == QLatin1String("xm") || type == QLatin1String("mod") || type == QLatin1String("s3m")
            || type == QLatin1String("it"))
        return Kind::Module;
    return Kind::Recording;
}

void MenuMusic::reconsider() {
    if (!wantedNow()) {
        m_startDelay.stop();
        // At once: whatever holds it is about to open the sound card.
        stopNow();
    } else if (!playing() && !rendering() && !m_startDelay.isActive() && !m_fileWait.isActive() && !m_looking) {
        m_startDelay.start();
    }
}

void MenuMusic::start() {
    if (playing() || rendering() || m_looking || !wantedNow())
        return;
    // Off the screen's thread: on a share whose server is gone the answer
    // takes minutes, or never comes.
    m_looking = true;
    offThread(this, [file = path()] { return QFileInfo(file).isFile(); }, [this, source = m_source](bool there) {
        m_looking = false;
        // Stopped, or another tune chosen, meanwhile: as things now are.
        if (source != m_source || !wantedNow()) {
            reconsider();
            return;
        }
        if (there) {
            m_missing.clear();
            begin(path());
            return;
        }
        if (m_missing != m_source)
            qWarning("[MenuMusic] %s: no such file: looking for it every %d s", qPrintable(path()), kFileWaitMs / 1000);
        m_missing = m_source;
        m_fileWait.start();
    }, driveReaders());
}

void MenuMusic::begin(const QString &file) {
    if (playing() || rendering())
        return;
    const Kind kind = kindOf(file);
    if (kind == Kind::Midi || (kind == Kind::Module && m_renderModule))
        render(file);
    else
        play(file);
}

QString MenuMusic::missingFor(const QString &file) const {
    if (file.isEmpty())
        return {};
    const Kind kind = kindOf(file);
    if (kind == Kind::Midi) {
        if (QStandardPaths::findExecutable(QStringLiteral("fluidsynth")).isEmpty())
            return QStringLiteral("Silent here: a MIDI file needs FluidSynth, which isn't installed");
        if (soundFont(file).isEmpty())
            return QStringLiteral("Silent here: a MIDI file needs a SoundFont, beside it, in the data folder's soundfonts or the system's");
    } else if (kind == Kind::Module && !m_failed.isEmpty() && m_failed == m_source && path() == file
               && QStandardPaths::findExecutable(QStringLiteral("openmpt123")).isEmpty()) {
        return QStringLiteral("Silent here: mpv can't play this module, and openmpt123, which can, isn't installed");
    }
    return {};
}

QString MenuMusic::soundFont(const QString &midi) const {
    const QFileInfo info(midi);
    QStringList candidates = { info.absolutePath() + QLatin1Char('/') + info.completeBaseName()
                               + QStringLiteral(".sf2") };
    if (!m_dataRoot.isEmpty()) {
        const QFileInfoList own = QDir(m_dataRoot + QStringLiteral("/soundfonts"))
                                      .entryInfoList({ QStringLiteral("*.sf2"), QStringLiteral("*.SF2") },
                                                     QDir::Files, QDir::Name);
        for (const QFileInfo &font : own)
            candidates << font.absoluteFilePath();
    }
    for (const char *font : kSystemSoundFonts)
        candidates << QString::fromLatin1(font);
    for (const QString &font : candidates) {
        if (QFileInfo(font).isFile())
            return font;
    }
    return {};
}

QString MenuMusic::renderedPath(const QString &file) const {
    // Made again when the file, or the SoundFont it is played with, changes.
    const QFileInfo info(file);
    QByteArray key = info.canonicalFilePath().toUtf8() + '|' + QByteArray::number(info.size()) + '|'
                     + QByteArray::number(info.lastModified().toMSecsSinceEpoch());
    if (kindOf(file) == Kind::Midi)
        key += '|' + soundFont(file).toUtf8();
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/menu-music/")
           + QString::fromLatin1(QCryptographicHash::hash(key, QCryptographicHash::Sha1).toHex())
           + QStringLiteral(".wav");
}

void MenuMusic::render(const QString &file) {
    const QString out = renderedPath(file);
    if (QFileInfo(out).size() > 0) {
        play(out);
        return;
    }
    // Made under another name, its own (one stopped but slow to go mustn't
    // take the next one's with it), and named once whole.
    const QString part = out.left(out.size() - 4) + QStringLiteral(".%1.part.wav").arg(++m_renders);
    QString program;
    QStringList args;
    if (kindOf(file) == Kind::Midi) {
        program = QStandardPaths::findExecutable(QStringLiteral("fluidsynth"));
        const QString font = soundFont(file);
        if (program.isEmpty() || font.isEmpty()) {
            qWarning("[MenuMusic] %s: a MIDI file needs FluidSynth and a SoundFont: %s", qPrintable(file),
                     program.isEmpty() ? "fluidsynth is not installed" : "no SoundFont found");
            m_failed = m_source;
            return;
        }
        // No MIDI input, no shell; as fast as it can, into the file.
        args << QStringLiteral("-ni") << QStringLiteral("-q") << QStringLiteral("-g") << QStringLiteral("0.8")
             << QStringLiteral("-r") << QStringLiteral("44100") << QStringLiteral("-F") << part << font << file;
    } else {
        program = QStandardPaths::findExecutable(QStringLiteral("openmpt123"));
        if (program.isEmpty()) {
            qWarning("[MenuMusic] mpv couldn't play %s, and openmpt123 is not installed", qPrintable(file));
            m_failed = m_source;
            return;
        }
        args << QStringLiteral("--batch") << QStringLiteral("--quiet") << QStringLiteral("--force")
             << QStringLiteral("--samplerate") << QStringLiteral("44100") << QStringLiteral("--repeat")
             << QStringLiteral("0") << QStringLiteral("-o") << part << QStringLiteral("--") << file;
    }
    const QString dir = QFileInfo(out).absolutePath();
    QDir().mkpath(dir);
    auto *process = new QProcess(this);
    process->setProcessChannelMode(QProcess::MergedChannels);
    process->setProcessEnvironment(childenv::forProgram(program));
    whenOver(process, this, [this, process, file, part, out, dir](const ProcessEnd &end) {
        // Its exit code, -1 if it crashed or couldn't be started at all.
        const int code = end.code;
        const QByteArray output = process->readAll().trimmed().right(300);
        const QByteArray said = output.isEmpty() && code == -1 ? process->errorString().toUtf8() : output;
        process->deleteLater();
        // Stopped (stopNow(): it is no longer m_render): what it made so far
        // goes.
        if (process != m_render) {
            QFile::remove(part);
            return;
        }
        m_render = nullptr;
        if (code != 0 || QFileInfo(part).size() <= 0) {
            qWarning("[MenuMusic] %s couldn't be made into a WAV (exit %d): %s", qPrintable(file), code,
                     said.constData());
            QFile::remove(part);
            m_failed = m_source;
            return;
        }
        // Only the newest is kept.
        const QFileInfoList made = QDir(dir).entryInfoList({ QStringLiteral("*.wav") }, QDir::Files);
        for (const QFileInfo &old : made) {
            if (old.absoluteFilePath() != part)
                QFile::remove(old.absoluteFilePath());
        }
        QFile::rename(part, out);
        start();
    });
    m_render = process;
    qInfo("[MenuMusic] making %s into a WAV with %s", qPrintable(file), qPrintable(QFileInfo(program).fileName()));
    process->start(program, args);
}

void MenuMusic::play(const QString &file) {
    const QString bin = mpvbin::locate();
    if (bin.isEmpty()) {
        qWarning("[MenuMusic] mpv not found: no menu music");
        return;
    }
    // Its control socket, in a folder of the user's own rather than the temp
    // folder every account writes in (util/RuntimeFiles.h), asked for at each
    // start: the folder may have been taken away and made again since. Where
    // there is none, mpv plays without one, at the volume it started with.
    m_socketPath = runtimefiles::path(QStringLiteral("osdos-menu-music-%1.sock")
                                          .arg(QCoreApplication::applicationPid()));
    QStringList args;
    args << QStringLiteral("--no-config")
         << QStringLiteral("--no-video")
         << QStringLiteral("--no-terminal")
         << QStringLiteral("--really-quiet")
         << QStringLiteral("--loop-file=inf")
         << QStringLiteral("--volume=%1").arg(m_volume);
    if (!m_socketPath.isEmpty())
        args << QStringLiteral("--input-ipc-server=%1").arg(m_socketPath);
    // ALSA alone where plain ALSA plays: this mpv reads no mpv.conf
    // (--no-config), and left to itself tries PipeWire first, which writes
    // to the journal at every tune that it has no config.
    const AudioOutput::Player sound = AudioOutput::forPlayer();
    args << AudioOutput::alsaAlone()
         // Settings → Sound → Audio Output's card, while it is plugged in; Auto's as
         // ALSA's default (applyTo() below), or here where it is a device apart
         // (a PC's HDMI).
         << sound.mpvArgs
         << QStringLiteral("--")
         << file;
    auto *process = new QProcess(this);
    process->setProcessChannelMode(QProcess::ForwardedErrorChannel);
    QProcessEnvironment env = childenv::forProgram(bin);
    sound.applyTo(env);
    process->setProcessEnvironment(env);
    tied::tieToApp(process);
    QElapsedTimer clock;
    clock.start();
    // Whether there is a card to play through, asked now and again as mpv
    // ends: one that came meanwhile wasn't there for it.
    const bool card = AudioOutput::hasPlaybackCard();
    whenOver(process, this, [this, process, clock, card](const ProcessEnd &end) {
        process->deleteLater();
        // Killed by stopNow(): it is no longer m_process.
        if (process != m_process)
            return;
        // Over on its own: its socket isn't waited for any more.
        m_process = nullptr;
        m_ipc.stopConnecting();
        m_ipc.abort();
        emit playingChanged();
        // Without a sound card mpv ends as fast as on a file it can't play,
        // and at any time once the card goes (a USB card pulled out): the
        // file isn't blamed, and is played once a card is there.
        if (!card || !AudioOutput::hasPlaybackCard()) {
            qWarning("[MenuMusic] no sound card to play %s through: waiting for one", qPrintable(path()));
            m_cardWait.start();
            return;
        }
        // The tune loops, so mpv over on its own after a while is something
        // else gone wrong: it is started again.
        if (clock.elapsed() >= kFailedWithinMs) {
            reconsider();
            return;
        }
        // A file it couldn't play isn't tried again until the source changes.
        if (kindOf(path()) == Kind::Module && !m_renderModule
                && !QStandardPaths::findExecutable(QStringLiteral("openmpt123")).isEmpty()) {
            // mpv's ffmpeg without libopenmpt: openmpt123 makes it a WAV.
            m_renderModule = true;
            start();
        } else {
            const QString why = end.code == -1 ? process->errorString() : QStringLiteral("exit %1").arg(end.code);
            qWarning("[MenuMusic] mpv couldn't play %s (%s)", qPrintable(path()), qPrintable(why));
            m_failed = m_source;
        }
    });
    m_process = process;
    if (!m_socketPath.isEmpty())
        QFile::remove(m_socketPath);
    qInfo("[MenuMusic] playing %s", qPrintable(file));
    process->start(bin, args);
    // Unless it couldn't even be started, and is over already.
    if (m_process == process) {
        if (!m_socketPath.isEmpty())
            m_ipc.connectTo(m_socketPath);
        emit playingChanged();
    }
}

void MenuMusic::stopNow() {
    if (QProcess *render = m_render) {
        // Its CPU is the video's now: made again from the start next time.
        m_render = nullptr;
        render->kill();
        render->waitForFinished(300);
    }
    m_cardWait.stop();
    m_fileWait.stop();
    m_ipc.stopConnecting();
    m_ipc.abort();
    QProcess *process = m_process;
    if (!process)
        return;
    m_process = nullptr;
    if (process->state() != QProcess::NotRunning) {
        // Ended and waited for: the sound card is free when this returns.
        // Asked to end first (SIGTERM), as mpv closes the card then, and
        // killed only if it hasn't in a moment. Killed at once, the card was
        // closed by the kernel as the process died, with the kill pending:
        // the Pi's own sound driver (bcm2835-audio) couldn't close its
        // connection to the firmware then, and said so in the journal
        // ("failed to close VCHI service connection") at a theme's change.
        // Windows has no such signal for a program without a window: killed.
#ifdef Q_OS_WIN
        process->kill();
#else
        process->terminate();
        if (!process->waitForFinished(300))
            process->kill();
#endif
        process->waitForFinished(300);
    }
    QFile::remove(m_socketPath);
    emit playingChanged();
}
