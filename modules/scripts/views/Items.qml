import QtQuick
import Components

FocusScope {
    id: itemsRoot
    // In the layout's frame (Main.qml): its list in the pane, beside the
    // column a layout keeps on the screen.
    readonly property bool inFrame: true

    property var navParams: ({})
    property var navListState: navParams.navListState || ({})

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    // None until the list has its model (Component.onCompleted).
    readonly property var currentScript: scriptList.model ? (scriptList.model[scriptList.currentIndex] || null) : null

    property var  pendingScript: null

    focus: true

    // Scripts marked "confirm = yes" get a yes/no prompt first; everything else
    // launches straight away.
    function activate(entry) {
        if (!entry) return
        if (entry.confirm) {
            pendingScript = entry
            confirmOverlay.open()
        } else {
            launch(entry)
        }
    }

    // The run mode decides the view: Console.qml keeps OSD/OS on screen and shows
    // the output; Takeover.qml hands the display to the script and reports back.
    function launch(entry) {
        var view = entry.mode === "takeover" ? "Takeover.qml" : "Console.qml"
        // ranScript marks the return trip, so coming back from the runner can be
        // told apart from arriving fresh — same idea as Ambient Mode's
        // returnedFromPlayer. Without it, a favorite routed here to be confirmed
        // would re-open its prompt every time the script finished.
        navigateTo(view,
                   { basename: entry.basename, name: entry.name },
                   { currentIndex: scriptList.currentIndex, ranScript: true })
    }

    // Rewrites the sidecar and rescans, so the row and the main menu both update.
    function toggleFavorite() {
        var entry = currentScript
        if (!entry) return
        var keep = scriptList.currentIndex
        if (scriptsBackend.setFavorite(entry.basename, !entry.favorite)) {
            var loaded = scriptsBackend.getScripts()
            scriptList.model = loaded
            scriptList.currentIndex = Math.min(keep, loaded.length - 1)
        } else {
            favoriteFailed.open()
        }
    }

    Keys.onPressed: function(event) {
        if (root.isBack(event)) {
            goBack()
            event.accepted = true
        } else if (event.key === Qt.Key_Right) {
            // Right, not Space: a USB remote reliably has a d-pad but often no
            // space key. Held, it changes it once, not ten times a second.
            if (!event.isAutoRepeat)
                toggleFavorite()
            event.accepted = true
        }
    }

    // ---
    // UI
    // ---

    AppBar {
        iconSource: moduleRoot.moduleIcon
        title: moduleRoot.moduleName
    }

    // Empty state
    Column {
        anchors.centerIn: parent
        spacing: root.sh * 0.0333333 //16
        visible: scriptList.count === 0
        Text {
            textFormat: Text.PlainText
            text: "No scripts found"
            color: root.primaryColor
            font.family: root.globalFont
            font.capitalization: Font.AllUppercase
            horizontalAlignment: Text.AlignHCenter
            anchors.horizontalCenter: parent.horizontalCenter
            font.pixelSize: root.sh * 0.05 //24
        }
        Text {
            textFormat: Text.PlainText
            text: "Add .sh files to the scripts folder"
            color: root.primaryColor
            font.family: root.globalFont
            font.capitalization: Font.AllUppercase
            horizontalAlignment: Text.AlignHCenter
            anchors.horizontalCenter: parent.horizontalCenter
            font.pixelSize: root.noteText //16
        }
        FolderPath {
            objectName: "emptyFolder"
            path: scriptsBackend ? scriptsBackend.scriptsFolder() : ""
            anchors.horizontalCenter: parent.horizontalCenter
        }
    }

    ListView {
        id: scriptList
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.topMargin: root.listY //120
        anchors.leftMargin: root.paneX //74
        width: root.paneWidth //492
        // A row more for each bar that is off (Main.qml's helpRoom, hintRoom).
        height: root.listHeight //224
        clip: true
        focus: true

        Keys.onReturnPressed: itemsRoot.activate(scriptList.model[scriptList.currentIndex])

        delegate: Item {
            width: scriptList.width
            height: root.menuRowHeight

            // The mode tag is laid out first so the name's clip region can stop
            // short of it — a long name must never run underneath the tag.
            Text {
                id: modeTag
                textFormat: Text.PlainText
                visible: root.monitorInk !== true
                text: (modelData.favorite ? "* " : "")
                      + (modelData.mode === "takeover" ? "TAKEOVER" : "CONSOLE")
                color: root.primaryColor
                font.family: root.globalFont
                font.capitalization: Font.AllUppercase
                anchors.verticalCenter: parent.verticalCenter
                anchors.right: parent.right
                anchors.rightMargin: root.sw * 0.009375 //6
                font.pixelSize: root.smallText //14
            }

            // The row as a monitor layout draws one, in its frame (Main.qml's):
            // the layout's cursor, its case, its colours.
            Loader {
                anchors.fill: parent
                active: root.monitorInk === true
                sourceComponent: MonitorRow {
                    label: textClip.text
                    value: modeTag.text
                    selected: scriptList.currentIndex === index
                }
            }

            ScrolledText {
                id: textClip
                visible: root.monitorInk !== true
                width: Math.min(implicitWidth,
                                scriptList.width - modeTag.width - root.sw * 0.028125)
                height: parent.height
                on: scriptList.currentIndex === index
                elides: false
                text: modelData.name
                color: scriptList.currentIndex === index ? root.cursorInk : root.primaryColor
                font.pixelSize: root.sh * 0.05 //24
                textItem.topPadding: root.sh * 0.0041667 //2
                textItem.leftPadding: root.sw * 0.009375 //6
                textItem.rightPadding: root.sw * 0.009375 //6
                textItem.bottomPadding: root.sh * 0.00625 //3

                Rectangle {
                    z: -1
                    color: root.cursorColor
                    anchors.fill: textClip.textItem
                    visible: scriptList.currentIndex === index
                }
            }
        }

        Keys.onUpPressed: {
            if (count === 0) return
            if (currentIndex > 0) currentIndex--
            else currentIndex = count - 1
            scriptList.positionViewAtIndex(scriptList.currentIndex, ListView.Contain)
        }
        Keys.onDownPressed: {
            if (count === 0) return
            if (currentIndex < count - 1) currentIndex++
            else currentIndex = 0
            scriptList.positionViewAtIndex(scriptList.currentIndex, ListView.Contain)
        }
    }

    // Flat Panel's pages for the list (Settings → Look → Menu Layout): the
    // frame says which.
    ListPager { list: scriptList }

    // The help line: the selected script's file and sidecar flags, so what
    // was parsed out of the .txt is visible without leaving the app.
    HelpLine {
        visible: !!itemsRoot.currentScript
        text: {
            var s = itemsRoot.currentScript
            if (!s) return ""
            var flags = []
            // The * before its mode: a row of its own on the main menu.
            if (s.favorite) flags.push("ON MAIN MENU")
            if (s.confirm)  flags.push("CONFIRM")
            return [s.basename].concat(flags).join("\n")
        }
    }

    Component.onCompleted: {
        var loaded = scriptsBackend.getScripts()
        scriptList.model = loaded
        if (loaded.length > 0) {
            var restore = (navListState.currentIndex !== undefined) ? navListState.currentIndex : 0
            scriptList.currentIndex = Math.min(restore, loaded.length - 1)
            scriptList.positionViewAtIndex(scriptList.currentIndex, ListView.Contain)
        }
        scriptList.forceActiveFocus()

        // Routed here by Root.qml because a main-menu favorite needs confirming:
        // select that script and open the prompt straight away. Cancelling leaves
        // the user on this list, which is a reasonable place to end up.
        // This view exists only to host the prompt when a main-menu favorite needs
        // confirming, so once its script has run there is nothing here for the user
        // — go back to where the favorite was picked rather than re-prompting.
        if (navParams.confirmScript && navListState.ranScript) {
            Qt.callLater(function() { itemsRoot.goBack() })
            return
        }

        // Deferred, because Root.qml's Loader calls forceActiveFocus() on this view
        // after onCompleted returns — opening the overlay before that would hand
        // focus straight back to the list.
        if (navParams.confirmScript) {
            Qt.callLater(function() {
                for (var i = 0; i < loaded.length; ++i) {
                    if (loaded[i].basename === navParams.confirmScript) {
                        scriptList.currentIndex = i
                        scriptList.positionViewAtIndex(i, ListView.Contain)
                        itemsRoot.activate(loaded[i])
                        return
                    }
                }
                console.log("[Scripts] favorite to confirm no longer exists: "
                            + navParams.confirmScript)
            })
        }
    }

    // --- RUN CONFIRMATION OVERLAY --- (sidecar "confirm = yes"). A window
    // over the list: every key stops at it (► would otherwise mark the
    // script a favourite under it), but for a chord like Ctrl+Q.
    ChoiceOverlay {
        id: confirmOverlay
        anchors.fill: parent
        // Above the list AND the footer, which is a later sibling and would
        // otherwise draw through the overlay.
        z: 100
        promptText: "Run script?"
        subtitleText: itemsRoot.pendingScript ? itemsRoot.pendingScript.name : ""
        // Cancel first so a stray ENTER can't run something destructive.
        choices: [{ label: "Cancel", action: "cancel" },
                  { label: "Run",    action: "run" }]

        function dismiss() {
            itemsRoot.pendingScript = null
            // Arrived here only to confirm a main-menu favorite: cancelling should
            // return to the menu, not strand the user in a list they never asked for.
            if (navParams.confirmScript) itemsRoot.goBack()
            else                         scriptList.forceActiveFocus()
        }

        onActivated: function(action) {
            var entry = itemsRoot.pendingScript
            if (action === "run" && entry) {
                // Not through dismiss(): for a favorite that path navigates
                // back, which destroys this view before launch() can be
                // called on it.
                itemsRoot.pendingScript = null
                itemsRoot.launch(entry)
            } else {
                confirmOverlay.dismiss()
            }
        }
        onCanceled: confirmOverlay.dismiss()
    }

    // ► that couldn't be saved (the scripts folder can't be written to):
    // said, rather than nothing happening.
    ChoiceOverlay {
        id: favoriteFailed
        objectName: "favoriteFailed"
        anchors.fill: parent
        z: 100
        promptKind: "notice"
        promptText: "Not saved"
        subtitleText: "The scripts folder can't be written to"
        choices: [{ label: "OK", action: "ok" }]
        onClosed: scriptList.forceActiveFocus()
    }

    // Footer: with no script, back alone. ► puts the script on the main
    // menu as a row of its own (its sidecar's favorite), or takes it off.
    HintBar {
        id: footer
        text: !itemsRoot.currentScript
              ? root.hintLine(["back:BACK"])
              : root.hintLine(["back:BACK", scriptList.count > 1 ? "navigate:NAVIGATE" : "",
                               "browse:" + (itemsRoot.currentScript.favorite ? "OFF MAIN MENU" : "ON MAIN MENU"),
                               "select:RUN"])
    }
}
