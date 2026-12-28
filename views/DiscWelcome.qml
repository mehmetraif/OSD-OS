import QtQuick
import Components

// The first thing on screen where OSD/OS runs from the ISO (os/pc/iso.sh): it
// is in the PC's memory, so what is set or downloaded is gone once the PC is
// off, unless it is put on a disk. Installing it is offered first; tried
// first, it is in Settings → System → Install to Disk.
//
// Main.qml loads it once the boot screen and the windows before the menus are
// done (root.discWelcoming), holds the startup module back until it is
// answered (root.leaveDiscWelcome()), and shows it once.
FocusScope {
    id: welcomeRoot

    ChoiceOverlay {
        id: question
        objectName: "discQuestion"
        anchors.fill: parent
        promptText: "Welcome to OSD/OS"
        subtitleText: "It runs from the disc now: what you set or download is gone once the PC is off. "
                      + "Install it to a disk to keep it."
        choices: [{ label: "Install to Disk", action: "install" },
                  { label: "Try It First",    action: "try"     }]
        onActivated: function(act) { root.leaveDiscWelcome(act === "install") }
        onCanceled: root.leaveDiscWelcome(false)
        Component.onCompleted: open()
    }
}
