#pragma once
#include "../util/MpvSocket.h"
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QSet>
#include <QString>
#include <QTimer>

// Settings → Sound → Menu Music, or a theme's: a tune looping under the menus. Main.qml
// says what plays (`source`, a sound file, "" for none), how loud (`volume`,
// 0 to 100) and when it is wanted: in the menus, and never while a video
// plays or loads. An mpv process plays it, on Settings → Sound → Audio Output's card.
//
// A recording (OGG, Opus, MP3, FLAC, WAV, M4A, AAC) and a tracker's module
// (XM, MOD, S3M, IT, through ffmpeg's libopenmpt) play as they are. A MIDI
// file is played by FluidSynth into a WAV first, with a SoundFont: the file's
// own (beside it, of its name), the first in the data folder's `soundfonts`,
// or the system's General MIDI one. So is a module mpv can't play, by
// openmpt123, where it is installed. What they make is kept in the cache
// folder (the newest only), so it is made once for a file.
//
// Anything about to play sound of its own (a video, a module's music, a script
// or a web player) holds it off first: hold() stops it there and then, so the
// sound card is free before the other starts, and it plays again once nothing
// holds it and it is still wanted, from the start. A file mpv can't play isn't
// tried again until the source changes, or the sound card does (restart()).
// With no sound card to play through (AudioOutput::hasPlaybackCard(): a USB
// card unplugged, or not up yet), mpv ends just as fast: the file isn't
// blamed then, and plays once a card is there. A file that isn't there (a USB
// drive not mounted yet as the Pi starts, or pulled out) is looked for now and
// again, off the screen's thread, and plays once it is.
//
// An app that crashes takes its mpv with it (util/TiedProcess.h).
class MenuMusic : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(int volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(bool wanted READ wanted WRITE setWanted NOTIFY wantedChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
public:
    // dataRoot: the data folder, for the user's SoundFonts.
    explicit MenuMusic(const QString &dataRoot = QString(), QObject *parent = nullptr);
    ~MenuMusic() override;

    QString source() const { return m_source; }
    void setSource(const QString &source);
    int volume() const { return m_volume; }
    void setVolume(int volume);
    bool wanted() const { return m_wanted; }
    void setWanted(bool wanted);
    bool playing() const { return m_process && m_process->state() != QProcess::NotRunning; }

    // `who` (any name, the same for its release) is about to play sound of
    // its own: the music stops now. No-ops without menu music.
    static void hold(const QString &who);
    static void release(const QString &who);

    // Why `file` (a path) can't be played here, "" when nothing says so: a
    // MIDI file without FluidSynth or a SoundFont, a module mpv gave up on
    // with no openmpt123 to make it a WAV. Settings → Sound → Music File's
    // help line opens with it.
    Q_INVOKABLE QString missingFor(const QString &file) const;

public slots:
    // On another sound card (Settings → Sound → Audio Output): from the start
    // there, a tune the card before couldn't play too.
    void restart();

signals:
    void sourceChanged();
    void volumeChanged();
    void wantedChanged();
    void playingChanged();

private:
    friend class MenuMusicTest;
    // What a file is: a recording or a module mpv plays as it is, or a MIDI
    // file FluidSynth plays into a recording first.
    enum class Kind { Recording, Module, Midi };
    static Kind kindOf(const QString &file);

    // Plays or stops as things now are, after a moment for a start, so that a
    // hold and release in quick turns doesn't start it between them.
    void reconsider();
    // Looks for the source's file, then plays it (begin()).
    void start();
    void begin(const QString &file);
    // Ends the mpvs of runs that crashed, reached by the control sockets they
    // left: where nothing ends them with the app (macOS, OpenBSD).
    static void endLeftOver();
    bool wantedNow() const;
    // The volume to mpv, once its socket is there.
    void sendVolume();
    // mpv playing `file`, looping.
    void play(const QString &file);
    // The source made into a WAV in the cache, then played.
    void render(const QString &file);
    QString renderedPath(const QString &file) const;
    QString soundFont(const QString &midi) const;
    void stopNow();
    QString path() const;
    bool rendering() const { return m_render && m_render->state() != QProcess::NotRunning; }

    static MenuMusic *s_instance;

    QString m_dataRoot;
    QString m_source;
    int m_volume = 60;
    bool m_wanted = false;
    QSet<QString> m_holds;
    // A source mpv gave up on, not tried again until it changes.
    QString m_failed;
    QPointer<QProcess> m_process;
    // FluidSynth or openmpt123 making the WAV, while it does.
    QPointer<QProcess> m_render;
    // A module mpv couldn't play: openmpt123 makes it into a WAV instead.
    bool m_renderModule = false;
    // WAVs begun, each made under a name of its own.
    int m_renders = 0;
    MpvSocket m_ipc;
    QString m_socketPath;
    QTimer m_startDelay;
    // Runs while the music waits for a sound card to play through.
    QTimer m_cardWait;
    // Runs until a file that wasn't there is looked for again.
    QTimer m_fileWait;
    bool m_looking = false;
    // The source said to be missing in the log, once for each time it goes.
    QString m_missing;
};
