import QtQuick
import Components

// Settings → System → NVIDIA Driver, on a PC whose screen is on an NVIDIA
// card (nvidiaDriver, src/system/NvidiaDriver.h): which driver runs it and
// why, and select for what can be done about it: approve NVIDIA's where
// Secure Boot asks for it, turn it off, or on again. Each takes effect as the
// PC next starts, which it offers at once. For the approval that restart
// leads to MokManager's blue screen: what to press there, and the password it
// asks for, stay on this page until then.
FocusScope {
    id: driverRoot
    // In the layout's frame (Main.qml): its rows in the pane, beside the
    // column a layout keeps on the screen.
    readonly property bool inFrame: true

    signal goBack()

    property var navParams: ({})

    // Null guards: context properties resolve to null while the view Loader
    // tears down; guarded bindings stay teardown-safe (see Update.qml).
    readonly property string now: nvidiaDriver ? nvidiaDriver.state : ""
    readonly property string next: nvidiaDriver ? nvidiaDriver.next : ""
    readonly property bool busy: !!nvidiaDriver && nvidiaDriver.busy
    readonly property string message: nvidiaDriver ? nvidiaDriver.message : ""
    readonly property string password: nvidiaDriver ? nvidiaDriver.password : ""
    readonly property bool approving: next === "approve"
    property bool canRestart: false

    Component.onCompleted: canRestart = appCore.isAutostartSession() && appCore.canRestartSystem()

    // What select does: its hint, and what is asked for.
    readonly property var action: {
        if (busy)
            return null
        if (next !== "")
            return canRestart ? { hint: "RESTART", what: "restart" } : null
        switch (now) {
        case "nvidia":   return { hint: "TURN OFF",  what: "off" }
        case "approval": return { hint: "APPROVE",   what: "approve" }
        case "off":      return { hint: "TURN ON",   what: "on" }
        case "failed":   return { hint: "TRY AGAIN", what: "on" }
        default:         return null
        }
    }

    readonly property string headline: {
        if (busy)
            return "Getting it ready..."
        switch (next) {
        case "approve": return "One step left, as the PC starts"
        case "on":      return "On from the next start"
        case "off":     return "Off from the next start"
        }
        switch (now) {
        case "nvidia":      return "NVIDIA's driver runs your card"
        case "approval":    return "NVIDIA's driver needs your approval"
        case "off":         return "NVIDIA's driver is off"
        case "failed":      return "NVIDIA's driver didn't start OSD/OS"
        case "unsupported": return "NVIDIA's driver doesn't take your card"
        default:            return "No NVIDIA card in use"
        }
    }
    readonly property string details: {
        if (approving)
            return "The restart brings up a blue screen. With a keyboard, within ten seconds:\n"
                 + "1. Press any key\n"
                 + "2. Choose Enroll MOK, then Continue, then Yes\n"
                 + "3. Type the password and press Enter\n"
                 + "4. Choose Reboot"
        if (next !== "" || busy)
            return ""
        switch (now) {
        case "nvidia":
            return "Turned off, the open driver, nouveau, runs it: slower, for when something isn't drawn right."
        case "approval":
            return "This PC's Secure Boot only takes drivers it knows. You approve this one once, with a keyboard, on a"
                 + " blue screen as the PC starts. Until then the open driver, nouveau, runs your card, slower."
        case "off":
            return "The open driver, nouveau, runs your card, slower."
        case "failed":
            return "The last start with it showed nothing, or the PC was turned off during it, so the open driver,"
                 + " nouveau, runs your card."
        case "unsupported":
            return "It is older or newer than the driver knows. The open driver, nouveau, runs it."
        default:
            return ""
        }
    }

    AppBar {
        iconSource: "../../assets/images/logo.svg"
        title: "NVIDIA Driver"
    }

    Item {
        id: keys
        anchors.fill: parent
        focus: true

        Keys.onReturnPressed: {
            if (!driverRoot.action || !nvidiaDriver)
                return
            switch (driverRoot.action.what) {
            case "restart": appCore.restartSystem(); break
            case "approve": nvidiaDriver.approve(); break
            default:        nvidiaDriver.setOn(driverRoot.action.what === "on")
            }
        }
        Keys.onPressed: function(event) {
            if (root.isBack(event)) {
                driverRoot.goBack()
                event.accepted = true
            }
        }

        Column {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.topMargin: root.listY //120
            anchors.leftMargin: root.paneX + root.sw * 0.009375 //80
            width: root.paneWidth - root.sw * 0.009375
            spacing: root.sh * 0.0291667 //14

            Text {
                textFormat: Text.PlainText
                width: parent.width
                text: driverRoot.headline
                color: root.primaryColor
                font.family: root.globalFont
                font.capitalization: Font.AllUppercase
                wrapMode: Text.WordWrap
                font.pixelSize: root.sh * 0.05 //24
            }
            Text {
                textFormat: Text.PlainText
                objectName: "driverDetails"
                visible: text !== ""
                width: parent.width
                text: driverRoot.details
                color: root.primaryColor
                font.family: root.globalFont
                wrapMode: Text.WordWrap
                font.pixelSize: root.sh * 0.0375 //18
            }
            Text {
                textFormat: Text.PlainText
                objectName: "driverPassword"
                visible: driverRoot.approving && driverRoot.password !== ""
                width: parent.width
                text: "Password: " + driverRoot.password
                color: root.primaryColor
                font.family: root.globalFont
                font.pixelSize: root.sh * 0.05 //24
            }
            // Why the last request wasn't done, as the helper says it.
            Text {
                visible: driverRoot.message !== ""
                width: parent.width
                textFormat: Text.PlainText
                text: "Not done: " + driverRoot.message
                color: root.primaryColor
                font.family: root.globalFont
                wrapMode: Text.WordWrap
                font.pixelSize: root.sh * 0.0375 //18
            }
        }

        HintBar {
            text: root.hintLine(["back:BACK", driverRoot.action ? "select:" + driverRoot.action.hint : ""])
        }
    }
}
