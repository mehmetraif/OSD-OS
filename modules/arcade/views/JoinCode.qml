import QtQuick
import Components

// Online Games' Join by Code (its last row, on the Arcade screen and in the
// tree): a recomp engine's match that isn't in its lobby, one hosted with
// Host Password, joined by the code its host's game shows. Over the list, in
// the layout's frame as Settings' pages of keys are (inFrame: Root.qml's
// coverInFrame), in the standard window (PromptScreen): the code typed on
// the code's keys (OnScreenKeyboard's alphabet), six of the services' letters
// and digits, no 0, 1, I, L or O, shown in two halves as the games show it
// ("K7Q-M2X"); a keyboard's letters go in in capitals, its dashes and spaces
// left out. OK, with the six typed, looks it up on each installed engine's
// service (ArcadeBackend::lookUpCode()), the screen saying so meanwhile, back
// stopping it. Found, the match is joined as a listed one is (Play.qml,
// Root.qml's startGame(): ArcadeBackend::joinCode()); found by more than one
// engine's service, which one is asked first. What stands in the way (no
// match with the code, another version, a game not in the library, Online
// Play off, no engine that joins by code) is said in the standard window,
// back from which is the code again, as typed. Back from the keys goes back
// to the list.
FocusScope {
    id: codeRoot
    objectName: "joinCode"

    property var navParams: ({})

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    // In the layout's frame (Main.qml), as Settings' pages are.
    readonly property bool inFrame: true

    focus: true

    // The services' letters (recompnet's kCodeLetters), and a code as the
    // games show it, in two halves.
    readonly property string letters: "23456789ABCDEFGHJKMNPQRSTUVWXYZ"
    function spaced(code) {
        return code.length > 3 ? code.slice(0, 3) + "-" + code.slice(3) : code
    }

    // The code being looked up ("" while it is typed), and the matches found
    // by more than one engine's service, to choose from.
    property string looking: ""
    property var found: []

    function lookUp(code) {
        if (!arcadeBackend)
            return
        var asked = arcadeBackend.lookUpCode(code)
        if (asked.state === "looking") {
            looking = asked.code
            waiting.forceActiveFocus()
            return
        }
        answer(asked)
    }
    // Back while it is looked up: the services' answers go nowhere, and the
    // code is there to change.
    function stopLooking() {
        if (arcadeBackend)
            arcadeBackend.cancelCodeLookup()
        looking = ""
        keys.forceActiveFocus()
    }
    function answer(result) {
        looking = ""
        keys.forceActiveFocus()
        if (result.state === "found" && result.matches.length === 1) {
            join(result.matches[0], result.code)
        } else if (result.state === "found") {
            found = result.matches
            engineChoice.code = result.code
            engineChoice.open()
        } else {
            notice.promptText = result.title || "Code Not Looked Up"
            notice.subtitleText = result.message || ""
            notice.open()
        }
    }
    // Joined as a listed match is: Root.qml joins it by its code
    // (online.code) in its engine.
    function join(match, code) {
        codeRoot.navigateTo("Play.qml", { game: match.set, title: match.title,
                                          online: { code: code, engine: match.engine, host: "" } }, {})
    }

    Connections {
        target: arcadeBackend
        ignoreUnknownSignals: true
        function onCodeLookedUp(result) {
            if (codeRoot.looking !== "")
                codeRoot.answer(result)
        }
    }
    Component.onDestruction: if (looking !== "" && arcadeBackend) arcadeBackend.cancelCodeLookup()

    // While it is looked up the keys rest, and back stops it: the keys
    // are this item's meanwhile.
    Item {
        id: waiting
        Keys.onPressed: function(event) {
            if (event.modifiers & Qt.ControlModifier)
                return
            event.accepted = true
            if (codeRoot.looking !== "" && root.isBack(event) && !event.isAutoRepeat)
                codeRoot.stopLooking()
        }
    }

    PromptScreen {
        id: screen
        title: "Join by Code"
        message: codeRoot.looking !== "" ? "Looking up " + codeRoot.spaced(codeRoot.looking) + "…"
                                         : "Type the code the host's game shows"
        hint: codeRoot.looking !== "" ? root.hintLine(["back:CANCEL"])
                                      : root.hintLine(["back:BACK", "arrows:MOVE", keys.selectHint()])

        // The keys, as big as the room under the message lets them be (a key
        // 1.4 letters high, OnScreenKeyboard's inline layout: the line typed
        // and five rows, 8.8 letters in all, a few pixels more as each is
        // rounded), and no wider than eight keys of about two letters each;
        // in the middle of the pane.
        readonly property real messageRoom: root.sh * 0.0416667 * 2.4
        readonly property real keysRoom: middleHeight - messageRoom - 2 * root.px - 4
        readonly property int keysFont: Math.max(6, Math.floor(Math.min(root.sh * 0.05, keysRoom / 8.8,
                                                                        middleWidth / 8 / 1.3)))
        OnScreenKeyboard {
            id: keys
            objectName: "codeKeys"
            inline: true
            visible: codeRoot.looking === ""
            alphabet: codeRoot.letters
            maxLength: 6
            minLength: 6
            format: codeRoot.spaced
            fontSize: screen.keysFont
            width: Math.min(screen.middleWidth, 8 * Math.ceil(screen.keysFont * 1.9))
            height: 6 * Math.round(screen.keysFont * 1.4) + Math.round(screen.keysFont * 0.4) + 2 * root.px
            x: Math.round((screen.middleWidth - width) / 2)
            focus: true
            onAccepted: function(text) { codeRoot.lookUp(text) }
            onCanceled: codeRoot.goBack()
            // Round the rows' ends, as the full keyboard goes.
            onPastEnd: function(direction) { keys.moveTo(keys.row, direction > 0 ? 0 : keys.rows[keys.row].length - 1) }
        }
    }

    // On the first key, nothing typed (its own open() would take its
    // visible from the screen's binding).
    Component.onCompleted: keys.forceActiveFocus()

    // What stands in the way, back from which is the code as typed.
    ChoiceOverlay {
        id: notice
        objectName: "codeNotice"
        anchors.fill: parent
        promptKind: "notice"
        onClosed: keys.forceActiveFocus()
    }

    // The engine to join it in, where more than one engine's service knows
    // the code; back from it, the code as typed.
    ChoiceOverlay {
        id: engineChoice
        objectName: "codeEngines"
        anchors.fill: parent
        property string code: ""
        promptText: "Which Engine?"
        subtitleText: codeRoot.spaced(code) + " is a match in more than one: join it in"
        choices: codeRoot.found.map(function(match) {
            return { label: match.core + ": " + match.title, action: match.engine }
        })
        onClosed: keys.forceActiveFocus()
        onActivated: function(action) {
            for (var i = 0; i < codeRoot.found.length; ++i) {
                if (codeRoot.found[i].engine === action)
                    codeRoot.join(codeRoot.found[i], code)
            }
        }
    }
}
