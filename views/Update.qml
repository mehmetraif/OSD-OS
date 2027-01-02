import QtQuick
import Components

// Software Update page — checks GitHub Releases via the UpdateManager backend
// (context property "updateManager"), downloads the platform asset, and applies
// it. All state lives in C++; this view renders updateManager.state:
//   idle | checking | upToDate | updateAvailable | downloading | readyToApply | applying | error
FocusScope {
    id: updateRoot
    // In the layout's frame (Main.qml): its rows in the pane, beside the
    // column a layout keeps on the screen.
    readonly property bool inFrame: true

    signal goBack()

    property var navParams: ({})

    property bool autostartSession: false

    // Null guards: context properties resolve to null while the view Loader
    // tears down; guarded bindings stay teardown-safe (see Main.qml mirrors).
    readonly property string updState: updateManager ? updateManager.state : "idle"
    readonly property string latestVersion: updateManager ? updateManager.latestVersion : ""
    readonly property string releaseNotes: plain(updateManager ? updateManager.releaseNotes : "")
    readonly property string errorMessage: updateManager ? updateManager.errorMessage : ""
    readonly property string applyHint: updateManager ? updateManager.applyHint : ""
    readonly property bool canApply: updateManager ? updateManager.canApply : false
    // Run from the ISO, in the PC's memory (os/pc/iso.sh): an update goes
    // with the rest once the PC is off. Installed to a disk, it stays.
    readonly property bool onDisc: !!diskInstall && diskInstall.live

    // A release's notes as the box shows them: what changed, without
    // Markdown's own signs, a heading in capitals. The table of downloads
    // after it is for GitHub's page.
    function plain(notes) {
        return String(notes).replace(/\r\n?/g, "\n")
            .replace(/(^|\n)#+[ \t]*Downloads[ \t]*(\n[\s\S]*|$)/i, "")
            .replace(/^#+[ \t]*(.*)$/gm, function(line, heading) { return heading.toUpperCase() })
            .replace(/\[([^\]\n]*)\]\(([^)\n]*)\)/g, "$1")
            .replace(/\*\*([^*\n]+)\*\*/g, "$1").replace(/`([^`\n]+)`/g, "$1")
            .replace(/^([ \t]*)[-*][ \t]+/gm, "$1• ")
            .replace(/\n{3,}/g, "\n\n").trim()
    }

    // Dev builds can check (to read the notes) but not download; on the Pi a
    // download is pointless unless the launcher can actually apply it. macOS
    // always allows download — the no-canApply fallback opens the DMG manually.
    readonly property bool canDownload: !root.devBuild && (Qt.platform.os === "osx" || canApply)

    readonly property string actionLabel: {
        switch (updState) {
        case "idle": case "upToDate": return "CHECK"
        case "error":                 return "RETRY"
        case "updateAvailable":       return canDownload ? "DOWNLOAD" : ""
        case "readyToApply":          return "INSTALL"
        default:                      return ""
        }
    }

    readonly property string statusText: {
        switch (updState) {
        case "checking":        return "Checking for updates..."
        case "upToDate":        return "You're up to date"
        case "updateAvailable": return "Update available"
        case "downloading":     return "Downloading... " + Math.round((updateManager ? updateManager.downloadProgress : 0) * 100) + "%"
        case "readyToApply":    return latestVersion + " ready to install"
        case "applying":        return "Installing " + latestVersion + "..."
        case "error":           return errorMessage
        default:                return "Press " + root.hints.select + " to check for latest"
        }
    }

    // Contextual hint under the status line, when there is something to explain
    readonly property string hintText: {
        if (root.devBuild && (updState === "updateAvailable" || updState === "readyToApply"))
            return "Dev build — self-update is disabled."
        if (!canApply && applyHint && (updState === "updateAvailable" || updState === "readyToApply"))
            return applyHint
        if (onDisc)
            return "OSD/OS runs from the disc now: an update is gone once the PC is off. "
                 + "Settings → System → Install to Disk keeps it."
        return ""
    }

    readonly property string applyActionLabel: {
        if (Qt.platform.os === "osx")
            return canApply ? "Apply & Relaunch" : "Quit & Open Disk Image"
        return updateRoot.autostartSession ? "Apply & Restart" : "Quit & Apply on Next Launch"
    }
    // No "Cancel": Back/Escape dismisses the overlay instead. A downloaded
    // update stays inert until Apply is chosen (that's when the launcher-facing
    // marker is written), so backing out truly means "not now".
    readonly property var confirmOptions: [
        { label: updateRoot.applyActionLabel, action: "apply" },
        { label: "Discard Update",            action: "discard" }
    ]

    function primaryAction() {
        if (!updateManager) return
        switch (updState) {
        case "idle": case "upToDate": case "error":
            updateManager.checkForUpdates()
            break
        case "updateAvailable":
            if (canDownload) updateManager.download()
            break
        case "readyToApply":
            confirmPrompt.open()
            break
        }
    }

    Component.onCompleted: {
        autostartSession = appCore.isAutostartSession()
        lastState = updState
    }

    // Downloaded: on to the install's question at once (Apply & Restart or
    // Discard Update), as Select would ask it, without a press between.
    property string lastState: ""
    onUpdStateChanged: {
        if (updState === "readyToApply" && lastState === "downloading" && !confirmPrompt.visible)
            confirmPrompt.open()
        lastState = updState
    }

    AppBar {
        iconSource: "../../assets/images/update.svg"
        title: "Update"
    }

    Item {
        id: content
        focus: true
        anchors.fill: parent

        Keys.onReturnPressed: updateRoot.primaryAction()
        Keys.onUpPressed:   notesFlick.scrollBy(-1)
        Keys.onDownPressed: notesFlick.scrollBy(1)
        Keys.onPressed: function(event) {
            if (root.isBack(event)) {
                if (updateRoot.updState === "downloading" && updateManager)
                    updateManager.cancelDownload()
                updateRoot.goBack()
                event.accepted = true
            }
        }

        Column {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.topMargin: root.listY //120
            // The pane's, its text in line with the title's, and its right
            // end the pane's too.
            anchors.leftMargin: root.paneX + root.sw * 0.009375 //80
            width: root.paneWidth - root.sw * 0.009375
            spacing: root.sh * 0.0291667 //14

            // Version summary
            Row {
                spacing: root.sw * 0.025 //16
                Text {
                    textFormat: Text.PlainText
                    text: "INSTALLED: " + root.appVersion
                    color: root.primaryColor
                    font.family: root.globalFont
                    font.capitalization: Font.AllUppercase
                    font.pixelSize: root.sh * 0.0375 //18
                }
                // The release's tag, as the server has it.
                Text {
                    visible: updateRoot.latestVersion !== ""
                    textFormat: Text.PlainText
                    text: "LATEST: " + updateRoot.latestVersion
                    color: root.primaryColor
                    font.family: root.globalFont
                    font.capitalization: Font.AllUppercase
                    font.pixelSize: root.sh * 0.0375 //18
                }
            }

            // Status line: the tag again, or why the check or the download
            // failed, as it was said.
            Text {
                width: parent.width
                textFormat: Text.PlainText
                text: updateRoot.statusText
                color: root.primaryColor
                font.family: root.globalFont
                font.capitalization: Font.AllUppercase
                wrapMode: Text.WordWrap
                font.pixelSize: root.sh * 0.05 //24
            }

            // Contextual hint (dev build / old launcher / non-standard install /
            // run from the ISO)
            Text {
                textFormat: Text.PlainText
                visible: updateRoot.hintText !== ""
                width: parent.width
                text: updateRoot.hintText
                color: root.primaryColor
                font.family: root.globalFont
                // As written: it holds a command or an address to type.
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                font.pixelSize: root.smallText //14
            }

            // Download progress bar
            Rectangle {
                visible: updateRoot.updState === "downloading"
                width: parent.width
                height: root.sh * 0.0291667 //14
                color: "transparent"
                border.color: root.primaryColor
                border.width: root.px
                Rectangle {
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    anchors.left: parent.left
                    anchors.margins: 2 * root.px
                    width: (parent.width - 4 * root.px) * (updateManager ? updateManager.downloadProgress : 0)
                    color: root.primaryColor
                }
            }

            // Release notes: down to the pane's foot, in every layout, so a
            // status of several lines (a check's error, Windows' install by
            // hand) leaves the box above the hint bar rather than through it.
            Rectangle {
                objectName: "releaseNotesBox"
                visible: updateRoot.releaseNotes !== ""
                width: parent.width
                height: Math.max(root.sh * 0.1166667, root.paneBottom - root.listY - y) //56
                color: "transparent"
                border.width: root.px
                border.color: root.primaryColor

                Flickable {
                    id: notesFlick
                    anchors.fill: parent
                    anchors.margins: root.sw * 0.009375 //6
                    contentHeight: notesText.height
                    clip: true

                    function scrollBy(direction) {
                        var step = height * 0.8
                        var maxY = Math.max(0, contentHeight - height)
                        contentY = Math.max(0, Math.min(maxY, contentY + direction * step))
                    }
                    Text {
                        id: notesText
                        width: notesFlick.width
                        text: updateRoot.releaseNotes
                        textFormat: Text.PlainText
                        color: root.primaryColor
                        font.family: root.globalFont
                        wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                        font.pixelSize: root.smallText //14
                    }
                }
            }
        }

        HintBar {
            text: root.hintLine(["back:BACK", updateRoot.releaseNotes !== "" ? "navigate:SCROLL" : "",
                                 updateRoot.actionLabel !== "" ? "select:" + updateRoot.actionLabel : ""])
        }
    }

    // --- INSTALL CONFIRMATION OVERLAY --- (as the Settings quit overlay)
    ChoiceOverlay {
        id: confirmPrompt
        anchors.fill: parent
        promptText: "Install update?"
        subtitleText: updateRoot.latestVersion
        choices: confirmOptions
        onActivated: function(act) {
            if (act === "apply" && updateManager) {
                // Linux exits with code 11 under autostart (see osdos-stop in
                // scripts/install.sh) or quits for apply-on-next-launch; macOS
                // spawns the swap helper and quits.
                updateManager.applyAndRestart()
            } else if (act === "discard" && updateManager) {
                updateManager.discardStagedUpdate()
            }
        }
        onClosed: content.forceActiveFocus()
    }
}
