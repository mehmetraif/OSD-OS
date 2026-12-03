import QtQuick
import Components

// A network game's password, typed on the on-screen keyboard in the
// standard window (ChoiceOverlay): what it is for in the title bar
// (promptText), the keyboard under it, a star for each letter typed (SHOW
// shows them). Letters in both cases and every sign, given as typed, 64 at
// most; a password RetroArch can't take ArcadeBackend refuses as the game
// starts (libretro::passwordProblem()). OK says entered(text), back
// canceled(), and the window then closes (closed()). It keeps nothing: the
// keyboard is emptied as it closes, and what was typed is the host's
// alone, to hand on to the game and forget.
//     PasswordPrompt {
//         id: password
//         anchors.fill: parent
//         promptText: "Join ann's game"
//         onEntered: function(text) { … }
//         onCanceled: list.forceActiveFocus()
//     }
//     … password.ask("")
ChoiceOverlay {
    id: prompt

    // Over the keys, what is typed.
    property string keysTitle: "Password"
    // Whether OK takes nothing typed: a host's password may be none.
    property bool allowEmpty: false

    signal entered(string text)

    // Opened on what was typed before (a host's, to change), else empty.
    function ask(initial) {
        open()
        keys.active = true
        keys.item.open(initial || "")
    }
    // The keyboard emptied, what it was for said, then the window closed:
    // what follows (a game started, the options again) is up before it
    // goes, so that nothing behind it takes the moment between for the end
    // of it all (the Orb look's start undone, Root.qml's gameUp).
    function finish(typed, accepted) {
        keys.item.text = ""
        keys.item.revealed = false
        if (accepted)
            entered(typed)
        else
            canceled()
        close()
    }

    // The keyboard, made as it is first asked for and kept from then on,
    // empty while it isn't up: it goes on with its own signals as it closes,
    // which a keyboard made and unmade with the window couldn't.
    Loader {
        id: keys
        anchors.fill: parent
        active: false
        sourceComponent: OnScreenKeyboard {
            objectName: "passwordKeys"
            title: prompt.keysTitle
            caseSensitive: true
            masked: true
            maxLength: 64
            allowEmpty: prompt.allowEmpty
            onAccepted: function(text) { prompt.finish(text, true) }
            onCanceled: prompt.finish("", false)
        }
    }
}
