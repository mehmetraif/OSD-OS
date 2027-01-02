import QtQuick
import Components

// What pairing a Bluetooth device needs, over Settings → Network → Bluetooth while it
// does (bluetoothManager.prompt):
// - "passkey": a code to type on the device (a keyboard), then its Enter. The
//   digits typed so far stand out, for a device that says.
// - "pin": the same for an older device, which doesn't say.
// - "confirm": does the device show the same code? CANCEL, under the cursor
//   as it opens, or PAIR (answered).
// Back gives the pairing up (canceled).
FocusScope {
    id: promptRoot

    property var prompt: ({})

    signal answered(bool accept)
    signal canceled()

    readonly property string kind: (prompt && prompt.kind) || ""
    readonly property string code: (prompt && prompt.code) || ""
    readonly property int entered: (prompt && prompt.entered) || 0
    property int choiceIndex: 0

    visible: kind !== ""
    // Hidden, it lets go of the keys: an item only hidden would keep them.
    enabled: visible
    onVisibleChanged: {
        holdSaver(visible)
        if (visible) {
            choiceIndex = 0
            forceActiveFocus()
        }
    }
    Component.onCompleted: holdSaver(visible)
    Component.onDestruction: holdSaver(false)

    // The code is read here and typed on the device, or compared with the
    // device's, with no key pressed here meanwhile: the screen saver waits
    // while it is up (IdleTracker's viewActive, as Test Patterns holds it),
    // and may come again once the pairing is done or given up.
    property bool holdingSaver: false
    function holdSaver(on) {
        if (on === holdingSaver || typeof idleTracker === "undefined" || !idleTracker)
            return
        holdingSaver = on
        idleTracker.viewActive = on
        if (!on)
            idleTracker.resetActivity()
    }

    Keys.onPressed: function(event) {
        // Ctrl+Q and the rest go on to Main.qml.
        if (event.modifiers & Qt.ControlModifier)
            return
        event.accepted = true
        if (root.isBack(event)) {
            canceled()
        } else if (kind === "confirm") {
            if (event.key === Qt.Key_Up || event.key === Qt.Key_Down)
                choiceIndex = 1 - choiceIndex
            else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)
                answered(choiceIndex === 1)
        }
    }

    PromptScreen {
        // A question to answer, or a code to type: a notice.
        kind: promptRoot.kind === "confirm" ? "question" : "notice"
        title: "Pairing"
        message: (promptRoot.prompt && promptRoot.prompt.name) || ""
        choices: promptRoot.kind === "confirm" ? ["Cancel", "Pair"] : []
        currentIndex: promptRoot.choiceIndex
        onHovered: function(index) { promptRoot.choiceIndex = index }
        hint: promptRoot.kind === "confirm"
              ? root.hintLine(["back:CANCEL", "navigate:NAVIGATE", "select:SELECT"])
              : root.hints.back + ":CANCEL"

        Column {
            width: parent.width
            spacing: root.sh * 0.0333333 //16

            Text {
                textFormat: Text.PlainText
                width: parent.width
                text: promptRoot.kind === "confirm"
                      ? "Pair it if it shows this code"
                      : "Type this code on it, then press its Enter key"
                color: root.primaryColor
                font.family: root.globalFont
                font.capitalization: Font.AllUppercase
                font.pixelSize: root.sh * 0.0375 //18
                wrapMode: Text.WordWrap
                horizontalAlignment: Text.AlignHCenter
            }

            // The code, a box per digit: those typed so far solid.
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: root.sw * 0.0125 //8
                Repeater {
                    model: promptRoot.code.length
                    delegate: Rectangle {
                        readonly property bool typed: promptRoot.kind === "passkey" && index < promptRoot.entered
                        width: digit.implicitWidth + root.sw * 0.01875 //12
                        height: digit.implicitHeight + root.sh * 0.0125 //6
                        color: typed ? root.primaryColor : "transparent"
                        antialiasing: false
                        Text {
                            id: digit
                            textFormat: Text.PlainText
                            anchors.centerIn: parent
                            text: promptRoot.code.charAt(index)
                            color: parent.typed ? root.surfaceColor : root.primaryColor
                            font.family: root.globalFont
                            font.pixelSize: root.sh * 0.1 //48
                        }
                    }
                }
            }
        }
    }
}
