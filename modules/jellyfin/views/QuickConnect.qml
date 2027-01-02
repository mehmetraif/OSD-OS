import QtQuick
import Components

FocusScope {
    id: qcRoot
    // In the layout's frame (Main.qml): what it says in the middle of the
    // pane, beside the column a layout keeps on the screen.
    readonly property bool inFrame: true

    property var navParams: ({})

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    property string serverUrl: navParams.serverUrl || ""
    property string code: navParams.code || ""
    property string secret: navParams.secret || ""
    property bool approved: false
    property bool failed: false
    property string errorMsg: ""
    property int pollCount: 0

    // When approved, authenticate: Root.qml routes to the libraries as the
    // auth state changes.
    Connections {
        target: jellyfinBackend

        function onQuickConnectApproved() {
            pollTimer.stop()
            qcRoot.approved = true
            // Exchange the quick connect secret for an access token
            jellyfinBackend.quick_connect_authenticate(qcRoot.secret)
        }

        // TRY AGAIN's new code.
        function onQuickConnectCodeReady(code, secret) {
            qcRoot.code = code
            qcRoot.secret = secret
            qcRoot.failed = false
            qcRoot.errorMsg = ""
            qcRoot.pollCount = 0
            pollTimer.restart()
        }

        function onQuickConnectFailed(msg) {
            pollTimer.stop()
            qcRoot.failed = true
            qcRoot.errorMsg = msg
        }

        // The exchange after the approval failing is told as an error alone:
        // without this the screen stood on APPROVED for good.
        function onErrorOccurred(msg) {
            if (!qcRoot.approved || qcRoot.failed)
                return
            qcRoot.approved = false
            qcRoot.failed = true
            qcRoot.errorMsg = msg
        }
    }

    Component.onCompleted: {
        if (serverUrl === "") {
            errorMsg = "NO SERVER URL"
            failed = true
            return
        }
        // Auth.qml asked for the code and opens this page with it.
        pollTimer.restart()
    }

    // After a failure with a server to ask: a new code asked for.
    readonly property bool canRetry: failed && serverUrl !== ""
    function tryAgain() {
        approved = false
        failed = false
        errorMsg = ""
        code = ""
        secret = ""
        pollCount = 0
        jellyfinBackend.quick_connect_initiate(serverUrl)
    }

    focus: true
    Keys.onPressed: function(event) {
        if (root.isBack(event)) {
            jellyfinBackend.quick_connect_cancel()
            goBack()
            event.accepted = true
        } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Enter) && canRetry) {
            tryAgain()
            event.accepted = true
        }
    }

    // Poll every 2 seconds
    Timer {
        id: pollTimer
        interval: 2000
        repeat: true
        onTriggered: {
            if (qcRoot.secret !== "" && !approved && !failed) {
                pollCount++
                jellyfinBackend.quick_connect_poll(qcRoot.secret)
                // Give up after 60 polls (2 minutes)
                if (pollCount >= 60) {
                    stop()
                    failed = true
                    errorMsg = "CODE EXPIRED"
                }
            }
        }
    }

    // ---
    // UI
    // ---

    AppBar {
        iconSource: moduleRoot.moduleIcon
        title: moduleRoot.moduleName
        subtitle: "Quick Connect"
    }

    // Body
    Column {
        anchors.centerIn: parent
        // In the middle of the pane, in a layout's frame (Main.qml's).
        anchors.horizontalCenterOffset: root.framed || root.monitorFramed === true
                                        ? root.paneX + root.paneWidth / 2 - root.sw / 2 : 0
        anchors.verticalCenterOffset: root.monitorFramed === true
                                      ? (root.paneTop + root.paneBottom) / 2 - root.sh / 2 : 0
        spacing: root.sh * 0.05 //24

        Text {
            textFormat: Text.PlainText
            visible: !failed && code !== ""
            text: qcRoot.code
            color: root.primaryColor
            font.family: root.globalFont
            font.capitalization: Font.AllUppercase
            horizontalAlignment: Text.AlignHCenter
            anchors.horizontalCenter: parent.horizontalCenter
            font.pixelSize: root.sh * 0.1166667 //56
            font.letterSpacing: root.sw * 0.025 // 16
        }

        // Within the content's width: a long address goes on to a line more
        // rather than off the screen's edges.
        Text {
            textFormat: Text.PlainText
            visible: !failed && code !== ""
            text: "Enter the above code at:\n" + serverUrl + "/web/#quickconnect"
            color: root.primaryColor
            font.family: root.globalFont
            font.capitalization: Font.AllUppercase
            width: root.paneWidth //492
            wrapMode: Text.Wrap
            horizontalAlignment: Text.AlignHCenter
            anchors.horizontalCenter: parent.horizontalCenter
            font.pixelSize: root.noteText //16
            lineHeight: 1.3
        }

        // Status
        Row {
            visible: !failed
            anchors.horizontalCenter: parent.horizontalCenter
            Text {
                textFormat: Text.PlainText
                text: approved ? "Approved"
                            : (code !== "" ? "Waiting"
                                            : "Connecting")
                color: root.primaryColor
                font.family: root.globalFont
                font.capitalization: Font.AllUppercase
                font.pixelSize: root.noteText  // 16
            }
            Text {
                id: dots
                textFormat: Text.PlainText
                text: "..."
                color: root.primaryColor
                font.family: root.globalFont
                font.pixelSize: root.noteText //16
                SequentialAnimation on opacity {
                    running: !failed && !approved
                    loops: Animation.Infinite
                    NumberAnimation { to: 0.2; duration: 600 }
                    NumberAnimation { to: 1.0; duration: 600 }
                }
            }
        }

        // Error state: alone in the column, across its middle, wrapped
        // inside the content's width as Plex's sign-in wraps its own (the
        // server's words can be long, with the address asked in them), and
        // cut after six lines.
        Text {
            textFormat: Text.PlainText
            visible: failed
            anchors.horizontalCenter: parent.horizontalCenter
            text: qcRoot.errorMsg
            color: root.primaryColor
            font.family: root.globalFont
            font.capitalization: Font.AllUppercase
            width: root.paneWidth //492
            wrapMode: Text.Wrap
            maximumLineCount: 6
            elide: Text.ElideRight
            horizontalAlignment: Text.AlignHCenter
            font.pixelSize: root.sh * 0.05 // 24
        }

    }

    // Footer
    HintBar {
        text: failed ? root.hintLine(["back:BACK", qcRoot.canRetry ? "select:TRY AGAIN" : ""])
                     : root.hintLine(["back:CANCEL"])
    }
}
