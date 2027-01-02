import QtQuick
import Components

FocusScope {
    focus: true
    id: authRoot

    // In a layout's frame (Settings → Look → Menu Layout), as the module's
    // other pages are: the form in the pane (Main.qml's), as wide as it
    // leaves for the server's field, and the user's and password's side by
    // side.
    readonly property bool inFrame: true
    readonly property bool paned: root.framed === true || root.monitorFramed === true
    readonly property real formWidth: paned ? Math.min(root.sw * 0.71875, root.paneWidth - root.sw * 0.025)
                                            : root.sw * 0.71875 //460

    property var navParams: ({})

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    // What was typed here before, while the app runs (TypedFields), else the
    // address signed in at last. The password is always typed again.
    readonly property var kept: TypedFields.get(moduleRoot.moduleId)
    property string serverUrl: kept.server !== undefined ? kept.server
                               : (appCore.get_setting(moduleRoot.moduleId, "server_url") || "")
    property string username: kept.user || ""
    property string password: ""
    onServerUrlChanged: TypedFields.keep(moduleRoot.moduleId, { server: serverUrl })
    onUsernameChanged: TypedFields.keep(moduleRoot.moduleId, { user: username })
    onMethodChanged: TypedFields.keep(moduleRoot.moduleId, { method: method })
    property bool waiting: false
    property string errorMsg: ""

    // The sign-in method is chosen FIRST, because it decides what the form
    // below asks for: a direct sign-in needs a server URL and the server
    // account username, while Emby Connect needs the emby.media email and no
    // server URL at all (connect_authenticate ignores it — the server is
    // resolved from the account). Asking for credentials before the method is
    // known meant the field could only be labelled for one of the two.
    property int method: kept.method === 1 ? 1 : 0   // 0 = Your Server, 1 = Emby Connect

    // Focus order, which shifts because Connect drops the server URL row:
    //   Direct : 0 method, 1 server URL, 2 username, 3 password, 4 Sign In
    //   Connect: 0 method,              1 email,     2 password, 3 Sign In
    property int focusIndex: 0
    readonly property int idxMethod: 0
    // -1 when Emby Connect is active: the server URL field is hidden but still
    // exists, and if its index matched the email field's the hidden TextInput
    // would win the focus binding and swallow every keystroke.
    readonly property int idxServer: method === 0 ? 1 : -1
    readonly property int idxUser:   method === 0 ? 2 : 1
    readonly property int idxPass:   method === 0 ? 3 : 2
    readonly property int idxSubmit: method === 0 ? 4 : 3
    readonly property int itemCount: method === 0 ? 5 : 4

    // Switching method can strand focus past the end of the shorter Connect
    // sequence; a stale error from the other method is also no longer relevant.
    function setMethod(m) {
        if (method === m) return
        method = m
        errorMsg = ""
        if (focusIndex > idxSubmit) focusIndex = idxSubmit
    }

    Connections {
        target: embyBackend

        function onAuthStateChanged() {
            // Root.qml owns post-auth routing and server_url persistence (the single
            // funnel for both direct and Emby Connect sign-in); here we just drop the
            // connecting spinner.
            if (embyBackend.get_auth_state() === "authed")
                authRoot.waiting = false
        }

        function onErrorOccurred(msg) {
            authRoot.waiting = false
            authRoot.errorMsg = msg
        }

        // Emby Connect: more than one server on the account — let the user pick.
        function onConnectServersReady(servers) {
            authRoot.waiting = false
            authRoot.navigateTo("ConnectServers.qml", { servers: servers }, {})
        }

        function onConnectFailed(msg) {
            authRoot.waiting = false
            authRoot.errorMsg = msg
        }
    }

    Component.onCompleted: {
        focusIndex = 0
    }

    // Navigation keys — don't intercept modifier keys so Shift/CapsLock work.
    // Backspace is deliberately NOT a BACK shortcut here (unlike the browse
    // views) so it deletes characters while a text field is focused; ESC/Back
    // leaves the auth screen.
    Keys.onPressed: function(event) {
        // Never intercept bare modifier keys
        if (event.key === Qt.Key_Shift || event.key === Qt.Key_Control ||
            event.key === Qt.Key_Alt   || event.key === Qt.Key_Meta ||
            event.key === Qt.Key_AltGr) {
            return
        }
        if (event.key === Qt.Key_Escape || event.key === Qt.Key_Back) {
            goBack()
            event.accepted = true
            return
        }
        if (waiting) {
            event.accepted = true
            return
        }
        // On the method row Left/Right pick between the two options (radio
        // semantics — the pair sits side by side, so horizontal keys selecting
        // between them is what the layout implies). Everywhere else they step
        // like Tab, as on the rest of the form.
        if (focusIndex === idxMethod
            && (event.key === Qt.Key_Left || event.key === Qt.Key_Right)) {
            authRoot.setMethod(event.key === Qt.Key_Right ? 1 : 0)
            event.accepted = true
            return
        }
        // Every field/button is one linear sequence. Down/Right/Tab advance
        // through it and Up/Left/Shift+Tab retreat, wrapping around at the ends
        // — so all of them behave like Tab. (This means Left/Right no longer
        // move the text cursor within a field.)
        if (event.key === Qt.Key_Down || event.key === Qt.Key_Right
            || event.key === Qt.Key_Tab) {
            focusIndex = (focusIndex + 1) % itemCount
            event.accepted = true
        } else if (event.key === Qt.Key_Up || event.key === Qt.Key_Left
                   || event.key === Qt.Key_Backtab) { // Backtab = Shift+Tab
            focusIndex = (focusIndex + itemCount - 1) % itemCount
            event.accepted = true
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
            // Enter on the method row confirms the choice and moves into the
            // form rather than submitting an empty one; on a field it opens
            // the on-screen keyboard, for a remote or a pad (a keyboard types
            // into the field as well).
            if (focusIndex === idxMethod) focusIndex = idxMethod + 1
            else if (focusIndex !== idxSubmit) authRoot.typeField(focusIndex)
            else if (method === 1) authRoot.submitConnect()
            else authRoot.submit()
            event.accepted = true
        }
    }

    // The field the cursor is on (focusIndex), on the on-screen keyboard:
    // what is there, the address else http:// to go on from. OK goes on to
    // the next field, or to Sign In.
    property int typing: -1
    function typeField(index) {
        typing = index
        keyboard.masked = index === idxPass
        keyboard.title = index === idxServer ? "Server Address"
                       : index === idxPass ? "Password"
                       : method === 1 ? "Email" : "Username"
        keyboard.open(index === idxServer ? (serverUrl !== "" ? serverUrl : "http://")
                    : index === idxPass ? password : username)
    }
    function typed(text) {
        if (typing === idxServer)
            serverUrl = text.trim()
        else if (typing === idxPass)
            password = text
        else
            username = text.trim()
        typing = -1
        errorMsg = ""
        focusIndex = Math.min(focusIndex + 1, idxSubmit)
        refocus()
    }
    // The keys back to the field the cursor is on, or to the form.
    function refocus() {
        var field = focusIndex === idxServer ? serverField
                  : focusIndex === idxUser ? userField
                  : focusIndex === idxPass ? passField : null
        if (field)
            field.takeFocus()
        else
            authRoot.forceActiveFocus()
    }

    // Direct sign-in against a single server (server URL + username + password).
    function submit() {
        if (waiting) return
        if (serverUrl === "") {
            errorMsg = "Please enter the server's address"
            return
        }
        if (username === "") {
            errorMsg = "Please enter a username"
            return
        }
        waiting = true
        errorMsg = ""
        embyBackend.authenticate(authRoot.serverUrl, authRoot.username, authRoot.password)
    }

    // Emby Connect: cloud sign-in with the emby.media account (email +
    // password). No server URL is involved — servers are discovered from the
    // account, and a picker appears if there is more than one.
    function submitConnect() {
        if (waiting) return
        if (username === "") {
            errorMsg = "Enter your Emby Connect email"
            return
        }
        waiting = true
        errorMsg = ""
        embyBackend.connect_authenticate(authRoot.username, authRoot.password)
    }

    // ---
    // UI
    // ---

    // Header
    AppBar {
        iconSource: moduleRoot.moduleIcon
        title: moduleRoot.moduleName
        subtitle: "Connect to Server"
    }

    Column {
        id: form
        anchors.top: parent.top
        // Close enough to the title bar, with the method row, for the Sign
        // In button to stay clear of the footer hints, and for three lines
        // of the status line under it.
        anchors.topMargin: root.paneTop //100
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.horizontalCenterOffset: authRoot.paned ? root.paneX + root.paneWidth / 2 - root.sw / 2 : 0
        spacing: root.sh * 0.0333333 //16
        // Not under the on-screen keyboard, whose ground starts below the
        // title bar, above the pane's top. Drawn transparent rather than
        // hidden, so the field the keyboard gives the keys back to can take
        // them as it closes.
        opacity: keyboard.visible ? 0 : 1

        // Reusable labelled text field. Up/Down navigation and Enter/Escape are
        // handled by authRoot.Keys — each TextInput forwards keys up by not
        // accepting them (matching the module's other input screens).
        component Field: Column {
            id: fieldRoot
            property alias label: fieldLabel.text
            property alias text: fieldInput.text
            property int index: 0
            property bool masked: false
            signal edited(string value)
            function takeFocus() { fieldInput.forceActiveFocus() }
            spacing: root.sh * 0.0166667 //8
            width: root.sw * 0.5 //320

            Text {
                id: fieldLabel
                textFormat: Text.PlainText
                color: root.primaryColor
                font.family: root.globalFont
                font.capitalization: Font.AllUppercase
                font.pixelSize: root.smallText //14
            }

            Rectangle {
                width: parent.width
                height: root.sh * 0.075 //36
                color: root.surfaceColor
                border.color: root.primaryColor
                border.width: root.sh * 0.003125 //2

                TextInput {
                    id: fieldInput
                    anchors.fill: parent
                    anchors.margins: root.sh * 0.0166667 //8
                    color: root.primaryColor
                    font.family: root.globalFont
                    font.pixelSize: root.sh * 0.0375 //18
                    clip: true
                    echoMode: masked ? TextInput.Password : TextInput.Normal
                    // A hidden field must never hold focus — it would take the
                    // keystrokes meant for whichever field replaced it.
                    focus: fieldRoot.visible && authRoot.focusIndex === index

                    onTextChanged: edited(text)

                    Keys.onPressed: function(event) {
                        event.accepted = false
                    }
                }
            }
        }

        // One of the two sign-in methods. Selecting is what focusing does — the
        // row is a single focus stop and Left/Right move between the options,
        // so there is no separate "confirm" step to forget. The one chosen is
        // filled while the cursor is on the row, and marked ► once it leaves,
        // so the form always shows which one SIGN IN will use.
        component MethodOption: Rectangle {
            id: opt
            property string label: ""
            property int value: 0
            readonly property bool selected: authRoot.method === value
            readonly property bool rowFocused: authRoot.focusIndex === authRoot.idxMethod

            width: authRoot.paned ? (authRoot.formWidth - root.sw * 0.1125) / 2 : root.sw * 0.321875 //218
            height: root.sh * 0.0583333 //28
            color: selected && rowFocused ? root.primaryColor : root.surfaceColor
            border.color: root.primaryColor
            border.width: root.sh * 0.003125 //2

            Text {
                textFormat: Text.PlainText
                anchors.centerIn: parent
                text: (opt.selected && !opt.rowFocused ? "► " : "") + opt.label
                color: opt.selected && opt.rowFocused ? root.surfaceColor
                     : root.primaryColor
                font.family: root.globalFont
                font.capitalization: Font.AllUppercase
                font.pixelSize: root.smallText //14
            }
        }

        // Group 1 — inputs (method, then the credentials that method needs)
        Column {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: root.sh * 0.05 //24

            // Sign-in method — first, because it decides everything below it
            Column {
                anchors.horizontalCenter: parent.horizontalCenter

                Row {
                    spacing: root.sw * 0.025 //16
                    MethodOption { label: "Your Server"; value: 0 }
                    Text {
                        textFormat: Text.PlainText
                        text: "OR"
                        color: root.primaryColor
                        font.family: root.globalFont
                        font.capitalization: Font.AllUppercase
                        font.pixelSize: root.smallText //14
                        anchors.verticalCenter: parent.verticalCenter
                    }
                    MethodOption { label: "Emby Connect";   value: 1 }
                }
            }
            Column {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: root.sh * 0.033 //16

                // Server URL — direct sign-in only; Emby Connect resolves the
                // server from the account, so showing it there would imply it
                // matters. Column positioners skip invisible children, so the row
                // collapses rather than leaving a gap.
                Field {
                    id: serverField
                    visible: authRoot.method === 0
                    label: "Server Address:"
                    index: authRoot.idxServer
                    text: authRoot.serverUrl
                    width: authRoot.formWidth //460
                    anchors.horizontalCenter: parent.horizontalCenter
                    onEdited: function(value) { authRoot.serverUrl = value }
                }

                Row {
                    anchors.horizontalCenter: parent.horizontalCenter
                    spacing: root.sw * 0.0375 //24

                    // Username field — half of the Server URL width (minus the Row
                    // spacing) so the two fields together line up with the field above.
                    Field {
                        id: userField
                        // Direct sign-in takes the server account username; Emby
                        // Connect takes the emby.media email. The method is already
                        // chosen by the time this is reached, so the label is
                        // always the one that will actually work.
                        label: authRoot.method === 1 ? "Email:" : "Username:"
                        index: authRoot.idxUser
                        text: authRoot.username
                        width: (authRoot.formWidth - root.sw * 0.0375) / 2 //218
                        onEdited: function(value) { authRoot.username = value }
                    }

                    // Password field
                    Field {
                        id: passField
                        label: "Password:"
                        index: authRoot.idxPass
                        masked: true
                        text: authRoot.password
                        width: (authRoot.formWidth - root.sw * 0.0375) / 2 //218
                        onEdited: function(value) { authRoot.password = value }
                    }
                }
            }
        }

        // Group 2 — the Sign In button, the status line under it.
        Column {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: root.sh * 0.025 //16

            // Single submit — the method row above already decided which flow
            // this runs.
            Rectangle {
                width: root.sw * 0.1875 //120
                height: root.sh * 0.0583333 //28
                anchors.horizontalCenter: parent.horizontalCenter
                color: focusIndex === idxSubmit ? root.primaryColor : root.surfaceColor
                border.color: root.primaryColor
                border.width: root.sh * 0.003125 //2

                Text {
                    textFormat: Text.PlainText
                    anchors.centerIn: parent
                    text: "Sign In"
                    color: focusIndex === idxSubmit ? root.surfaceColor : root.primaryColor
                    font.family: root.globalFont
                    font.capitalization: Font.AllUppercase
                    font.pixelSize: root.smallText //14
                }
            }
        }
    }

    // The status line, under the form: connecting > error > what the row
    // under the cursor is for. As many lines as it needs, across the form's
    // width (a server's address is one long name, broken where the line
    // ends), down to the hint bar and no further.
    Text {
        id: statusLine
        textFormat: Text.PlainText
        readonly property real limit: root.monitorFramed === true ? root.paneBottom : hintBar.y
        anchors.top: form.bottom
        anchors.topMargin: root.sh * 0.025 //12
        anchors.horizontalCenter: form.horizontalCenter
        width: authRoot.formWidth
        height: Math.max(font.pixelSize * 1.3, limit - y - root.sh * 0.0125)
        opacity: keyboard.visible ? 0 : 1
        text: waiting ? "CONNECTING..."
            : (errorMsg !== "" ? errorMsg
            : (focusIndex === idxMethod
               ? (method === 1 ? "Emby Connect: your emby.media account finds your server"
                               : "Your server, at home or away: sign in by its address")
            : (method === 1 ? "EMBY CONNECT USES YOUR EMBY.MEDIA EMAIL"
            : "SIGN IN WITH YOUR SERVER ACCOUNT")))
        color: root.primaryColor
        font.family: root.globalFont
        font.capitalization: Font.AllUppercase
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignTop
        wrapMode: Text.Wrap
        // A long one on a screen of few lines is drawn smaller, to fit.
        fontSizeMode: Text.VerticalFit
        minimumPixelSize: root.sh * 0.0291667 //14
        maximumLineCount: Math.max(1, Math.floor(height / (minimumPixelSize * 1.2)))
        elide: Text.ElideRight
        clip: true
        font.pixelSize: root.smallText //14
    }

    // Footer: on the method row ◄ ► choose and select goes on to the form.
    HintBar {
        id: hintBar
        text: focusIndex === idxMethod ? root.hintLine(["back:BACK", "navigate:NAVIGATE", "change:CHOOSE", "select:NEXT"])
              : root.hintLine(["back:BACK", "navigate:NAVIGATE", "select:" + (focusIndex === idxSubmit ? "SIGN IN" : "TYPE")])
    }

    OnScreenKeyboard {
        id: keyboard
        anchors.fill: parent
        caseSensitive: true
        maxLength: 200
        onAccepted: function(text) { authRoot.typed(text) }
        onCanceled: {
            authRoot.typing = -1
            authRoot.refocus()
        }
    }
}
