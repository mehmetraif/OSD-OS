import QtQuick
import Components

// Settings → System → Install to Disk: OSD/OS, run from a USB stick or the ISO
// on a PC, put on one of the PC's own disks (diskInstall,
// src/system/DiskInstall.h, which has the state this draws). The disks first,
// each with its size, what is on it now in the help line; select on one asks
// twice before it is erased, Cancel under the cursor both times. A disk with
// something on it is then asked about once more by the system itself, on the
// PC's console, the app stopped meanwhile (os/pc/files/disk-install), which
// starts again on this page. Then how far
// the copy is, which goes on with the page left, and at the end how to start
// from the disk.
FocusScope {
    id: diskRoot
    // In the layout's frame (Main.qml): its rows in the pane, beside the
    // column a layout keeps on the screen.
    readonly property bool inFrame: true

    signal goBack()

    property var navParams: ({})

    // Null guards: context properties resolve to null while the view Loader
    // tears down; guarded bindings stay teardown-safe (see Update.qml).
    readonly property string diskState: diskInstall ? diskInstall.state : "idle"
    readonly property var disks: diskInstall ? diskInstall.disks : []
    readonly property string message: diskInstall ? diskInstall.message : ""
    readonly property int percent: diskInstall ? diskInstall.percent : 0
    readonly property bool listed: diskState === "ready" && disks.length > 0
    readonly property var currentDisk: listed ? disks[list.currentIndex] : undefined
    readonly property bool canInstall: !!currentDisk && !currentDisk.why

    // The disk the questions are about, kept while they are asked.
    property var chosen: null
    readonly property string chosenName: chosen ? chosen.model + ", " + sizeText(chosen.size) : ""

    property bool autostartSession: false
    property bool canRestart: false

    // What OSD/OS runs from: the ISO is a disc, in a drive or written to a
    // stick.
    readonly property bool live: diskInstall ? diskInstall.live === true : false
    readonly property string medium: live ? "disc" : "USB stick"

    // As disks are sold: in thousands, not 1024s.
    function sizeText(bytes) {
        return bytes >= 1e12 ? (bytes / 1e12).toFixed(1).replace(/\.0$/, "") + " TB"
                             : Math.round(bytes / 1e9) + " GB"
    }

    Component.onCompleted: {
        autostartSession = appCore.isAutostartSession()
        canRestart = appCore.canRestartSystem()
        // One that runs, or has ended, is shown as it is.
        if (diskInstall && (diskState === "idle" || diskState === "ready"))
            diskInstall.refresh()
        askWhenDone()
    }

    // The question at the end, as it comes or as the page opens on it.
    onDiskStateChanged: askWhenDone()
    function askWhenDone() {
        if (diskState === "done" && !donePrompt.visible)
            donePrompt.open()
    }

    AppBar {
        iconSource: "../../assets/images/logo.svg"
        title: "Install to Disk"
    }

    Item {
        id: keys
        anchors.fill: parent
        focus: true
        visible: !erasePrompt.visible && !surePrompt.visible && !donePrompt.visible

        Keys.onUpPressed:   if (diskRoot.listed) list.step(-1)
        Keys.onDownPressed: if (diskRoot.listed) list.step(1)
        Keys.onReturnPressed: {
            if (diskRoot.canInstall) {
                diskRoot.chosen = diskRoot.currentDisk
                erasePrompt.open()
            } else if (diskInstall && (diskRoot.diskState === "failed"
                                       || (diskRoot.diskState === "ready" && !diskRoot.listed))) {
                diskInstall.refresh()
            } else if (diskRoot.diskState === "done") {
                donePrompt.open()
            }
        }
        Keys.onPressed: function(event) {
            if (root.isBack(event)) {
                diskRoot.goBack()
                event.accepted = true
            }
        }

        MenuList {
            id: list
            visible: diskRoot.listed
            height: root.helpedListHeight //224
            model: diskRoot.disks
            delegate: MenuRow {
                width: list.width
                height: root.menuRowHeight
                label: modelData.model
                value: diskRoot.sizeText(modelData.size)
                dimmed: !!modelData.why
                opens: !modelData.why
                selected: list.currentIndex === index
            }
        }

        // What is on the disk, or why it can't be used: said whether or not
        // Settings' Help Line is on, as it is what the choice goes by.
        HelpLine {
            always: true
            visible: diskRoot.listed
            text: {
                var disk = diskRoot.currentDisk
                if (!disk)
                    return ""
                var where = disk.bus ? disk.bus + " • " : ""
                return disk.why ? where + disk.why
                                : where + "On it now: " + disk.holds + " • Everything on it is erased"
            }
        }

        PaneMessage {
            visible: !diskRoot.listed && diskRoot.diskState !== "running"
            text: {
                switch (diskRoot.diskState) {
                case "ready":  return diskRoot.message !== "" ? diskRoot.message : "This PC has no other disk"
                case "failed": return "Not installed: " + diskRoot.message
                               + "\n\nThe " + diskRoot.medium + " starts OSD/OS as before"
                case "done":   return "OSD/OS is on the disk"
                default:       return "Looking for disks..."
                }
            }
        }

        // How far it is.
        Column {
            visible: diskRoot.diskState === "running"
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.topMargin: root.listY //120
            anchors.leftMargin: root.paneX + root.sw * 0.009375 //80
            width: root.paneWidth - root.sw * 0.009375
            spacing: root.sh * 0.0291667 //14

            Text {
                width: parent.width
                textFormat: Text.PlainText
                text: (diskInstall ? diskInstall.step : "") + "... " + diskRoot.percent + "%"
                color: root.primaryColor
                font.family: root.globalFont
                font.capitalization: Font.AllUppercase
                wrapMode: Text.WordWrap
                font.pixelSize: root.sh * 0.05 //24
            }
            Rectangle {
                width: parent.width
                height: root.sh * 0.0291667 //14
                color: "transparent"
                border.color: root.primaryColor
                border.width: root.px
                Rectangle {
                    objectName: "progressFill"
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.margins: 2 * root.px
                    width: (parent.width - 4 * root.px) * diskRoot.percent / 100
                    color: root.primaryColor
                }
            }
            Text {
                textFormat: Text.PlainText
                width: parent.width
                text: "Leave the " + diskRoot.medium + " in and the PC on. You can leave this page: the copy goes on."
                color: root.primaryColor
                font.family: root.globalFont
                wrapMode: Text.WordWrap
                font.pixelSize: root.sh * 0.0375 //18
            }
        }

        HintBar {
            text: root.hintLine(["back:BACK", diskRoot.listed ? "navigate:NAVIGATE" : "",
                                 diskRoot.canInstall ? "select:INSTALL"
                                 : diskRoot.diskState === "failed" ? "select:TRY AGAIN"
                                 : diskRoot.diskState === "ready" && !diskRoot.listed ? "select:LOOK AGAIN" : ""])
        }
    }

    // --- THE TWO QUESTIONS --- (Cancel first in both)
    ChoiceOverlay {
        id: erasePrompt
        objectName: "erasePrompt"
        anchors.fill: parent
        promptText: "Erase this disk?"
        subtitleText: diskRoot.chosenName + "\nOn it now: " + (diskRoot.chosen ? diskRoot.chosen.holds : "")
        choices: [{ label: "Cancel",            action: "cancel" },
                  { label: "Erase and Install", action: "erase"  }]
        onClosed: keys.forceActiveFocus()
        onActivated: function(act) {
            if (act === "erase")
                surePrompt.open()
        }
    }
    ChoiceOverlay {
        id: surePrompt
        objectName: "surePrompt"
        anchors.fill: parent
        promptText: "Are you sure?"
        subtitleText: "Everything on " + diskRoot.chosenName + " will be gone for good"
                      + (diskRoot.chosen && diskRoot.chosen.holds !== "Empty"
                         ? "\nThe PC then asks once more: hold any button for 3 seconds" : "")
        choices: [{ label: "Cancel",          action: "cancel" },
                  { label: "Yes, Erase It",   action: "erase"  }]
        onClosed: keys.forceActiveFocus()
        onActivated: function(act) {
            if (act === "erase" && diskInstall && diskRoot.chosen)
                diskInstall.install(diskRoot.chosen.name, diskRoot.chosen.id)
        }
    }

    // --- INSTALLED ---
    ChoiceOverlay {
        id: donePrompt
        objectName: "donePrompt"
        anchors.fill: parent
        promptKind: "notice"
        promptText: "OSD/OS is on the disk"
        // A disc left in starts the disk's OSD/OS (os/pc/iso.sh).
        subtitleText: (diskRoot.live ? "Restart the PC to start it from there: the disc can stay in"
                                     : "Take the USB stick out once the PC is off, then turn it on")
                      + (diskInstall && diskInstall.films === "left"
                         ? "\nThe films didn't fit: they are on the stick" : "")
        choices: {
            var off = diskRoot.autostartSession ? [{ label: "Power Off", action: "quit" }] : []
            var again = diskRoot.autostartSession && diskRoot.canRestart ? [{ label: "Restart", action: "restart" }] : []
            return (diskRoot.live ? again.concat(off) : off.concat(again)).concat([{ label: "Later", action: "later" }])
        }
        onClosed: keys.forceActiveFocus()
        onCanceled: diskRoot.goBack()
        onActivated: function(act) {
            if (act === "quit")          Qt.quit()
            else if (act === "restart")  appCore.restartSystem()
            else                         diskRoot.goBack()
        }
    }
}
