#pragma once
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVariantList>

// Settings → System → Install to Disk (views/DiskInstall.qml): OSD/OS, run
// from a USB stick or the ISO on a PC, put on one of the PC's own disks.
//
// The PC image alone has it (os/pc/files/disk-install), behind
// osdos-disk.socket, a root helper's as Settings' others are (RootRequest.h),
// and only while it runs from the stick or the ISO: installed on a disk, the
// socket isn't there and the row isn't shown. The helper lists the disks and
// starts the installation, a service of its own that goes on whatever the app
// does and writes where it has got to in /run/osdos-disk/status, which is read
// here twice a second while it runs.
class DiskInstall : public QObject {
    Q_OBJECT
    // Whether this system can be installed to a disk from here.
    Q_PROPERTY(bool available READ available CONSTANT)
    // Whether it runs from the ISO (os/pc/iso.sh): in memory, with nothing of
    // what is set kept, so that installing it is offered as it starts
    // (views/DiscWelcome.qml).
    Q_PROPERTY(bool live READ live CONSTANT)
    // "idle"; "listing" (the disks asked for); "ready" (disks, or message
    // why they couldn't be listed); "running" (step, percent); "done" (films
    // says what became of the stick's films); "failed" (message says why).
    Q_PROPERTY(QString state READ state NOTIFY changed)
    // { name, id, model, size (bytes), bus, holds, why }: name and id go to
    // install(); holds is what is on it now; why says why it can't be used,
    // where it can't.
    Q_PROPERTY(QVariantList disks READ disks NOTIFY changed)
    Q_PROPERTY(QString step READ step NOTIFY changed)
    Q_PROPERTY(int percent READ percent NOTIFY changed)
    // "copied", "left" (on the stick: no room for them) or "none".
    Q_PROPERTY(QString films READ films NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)

public:
    explicit DiskInstall(QObject *parent = nullptr);

    bool available() const { return m_available; }
    bool live() const { return m_live; }
    QString state() const { return m_state; }
    QVariantList disks() const { return m_disks; }
    QString step() const { return m_step; }
    int percent() const { return m_percent; }
    QString films() const { return m_films; }
    QString message() const { return m_message; }

    // The disks as the PC has them now. Nothing while an installation runs.
    Q_INVOKABLE void refresh();
    // Everything on the disk listed as name and id erased, and OSD/OS put on
    // it. False when it isn't sent: not available, one running, or a disk
    // that isn't listed or can't be used.
    Q_INVOKABLE bool install(const QString &name, const QString &id);

signals:
    void changed();

private:
    void readStatus();
    void setState(const QString &state, const QString &message = QString());

    bool m_available = false;
    bool m_live = false;
    // A request on its way to the helper.
    bool m_asking = false;
    QString m_state = QStringLiteral("idle");
    QVariantList m_disks;
    QString m_step;
    int m_percent = 0;
    QString m_films;
    QString m_message;
    QTimer m_poll;
};
