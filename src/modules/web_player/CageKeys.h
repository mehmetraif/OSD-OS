#pragma once
#include <QByteArray>
#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QString>

class QSocketNotifier;
class QTimer;

// Keys typed into the browser cage shows (scripts/web-player.sh, on a system
// without a desktop): a pad's, which the browser doesn't read, and a remote's
// that are bound to something in Settings → Controls. cage takes a virtual
// keyboard from a client (zwp_virtual_keyboard_manager_v1, as wtype types
// with), and this is one such client, spoken to over its socket directly: a
// handful of messages, so no library for them, and one connection for the
// whole run, so that a held direction doesn't start a program ten times a
// second.
//
// cage's socket is where the script writes it as cage starts, in the
// service's folder: the runtime folder's path on a line, the socket's name on
// the next. The keyboard is made as soon as it is there (attach()), before
// anyone types: a browser that had no keyboard yet takes a moment to notice
// its first, and what is typed until then is lost.
//
// Nothing on macOS and Windows, which have no cage.
class CageKeys : public QObject {
    Q_OBJECT
public:
    // whereFile: the file that says where cage's socket is.
    explicit CageKeys(const QString &whereFile, QObject *parent = nullptr);
    ~CageKeys() override;

    // Makes the keyboard, if the run's cage is there: whether it is, or will
    // never have one, so that there is no need to ask again.
    bool attach();

    // One press of what an action (controllers::actionName()) is in a page:
    // the arrows, Enter for select, Space for play_pause and the browser's
    // Back key for back. False where there is no cage to type it into, or no
    // such action.
    bool type(const QString &action);

    // The run is over: the next key looks for the next run's cage.
    void close();

private:
    bool open();
    void hangUp();
    void onReadable();
    void onEvent(quint32 object, quint16 opcode, const QByteArray &body);
    void makeKeyboard();
    void sendKey(quint32 code);
    void send(quint32 object, quint16 opcode, const QByteArray &body, int fd = -1);

    QString          m_whereFile;
    int              m_fd = -1;
    QSocketNotifier *m_notifier = nullptr;
    QByteArray       m_in;              // read, up to a message not whole yet
    quint32          m_seat = 0;        // the registry's names for them
    quint32          m_manager = 0;
    bool             m_ready = false;   // the keyboard is there
    bool             m_refused = false; // this run's cage has none to give
    QList<quint32>   m_waiting;         // pressed before it was
    QTimer          *m_noticed = nullptr;   // the browser's moment to notice it
    QElapsedTimer    m_clock;
};
