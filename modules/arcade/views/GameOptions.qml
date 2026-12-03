import QtQuick
import Components

// A game's options (EntryOptions: its favourite, Play at Startup), for the
// game they were opened for (offer()), whatever the list under them does
// meanwhile: the host's own first (firstChoices: Play, Game Details), then
// what is set for it, each chosen over the options (GameChoice): a vertical
// game's monitor (while Settings → Screen → Rotation isn't turned), which it
// is played and hosted with, its difficulty where MAME plays it with a DIP
// switch for it, and its engine where MAME and FinalBurn Neo both have it;
// with Online Play on, hosting it, and with LAN Play on, hosting it on the
// local network, and where either can, Host Password: none unless one is
// typed (PasswordPrompt), the options then back with the cursor on the
// first Host line, so that hosting without one stays one select. The
// password goes to the game hosted (Root.qml's netplayPassword), and is
// forgotten as the options close any other way: never saved, every game
// hosted asks again. Those that start the game (starts) come first, a line
// under them. The host acts on its own and on hosting (activated(action):
// "details", "host", "hostLan", or one of firstChoices'), with set and
// title; closed() once the options and what was chosen over them have
// gone, for the host to take the keys back.
//     GameOptions {
//         id: options
//         anchors.fill: parent
//         firstChoices: [{ label: "Game Details", action: "details" }]
//         onActivated: function(action) { … options.set, options.title }
//         onFavoritesEdited: tree.refresh("favorites")
//         onClosed: tree.forceActiveFocus()
//     }
//     … options.offer({ name, path: "game:" + set, isFolder: false })
Item {
    id: gameOptions

    property alias firstChoices: options.firstChoices
    // Counted up by the host as what it knows of its games changes: the
    // choices are read again.
    property int revision: 0
    // The game the options are for, and its title.
    readonly property var entry: options.entry
    readonly property string set: entry && String(entry.path).indexOf("game:") === 0
                                  ? String(entry.path).substring(5) : ""
    readonly property string title: entry ? entry.name || "" : ""
    // The options themselves are up; they, or a setting chosen over them.
    readonly property bool menuUp: options.visible
    readonly property bool up: menuUp || monitor.visible || difficulty.visible || engines.visible
                               || hostKeys.visible
    // Host Password's, for the game hosted from these options.
    property string hostPassword: ""

    signal activated(string action)
    signal favoritesEdited()
    // A setting kept for the game.
    signal chosen()
    signal closed()

    function offer(item) {
        hostPassword = ""
        options.offer(item)
    }
    // The options again, for the same game, the cursor on the line of an
    // action.
    function reopen(action) {
        options.offer(options.entry)
        for (var i = 0; i < options.choices.length; i++) {
            if (options.choices[i].action === action) {
                options.choiceIndex = i
                return
            }
        }
    }

    // What Host LAN Game says under the options while the cursor is on it:
    // the warning of this machine's link to the network (2.4 GHz Wi-Fi with
    // Bluetooth pads), then the advice on which machine should host, each
    // a line of its own; "" with neither.
    function hostingNote() {
        if (!arcadeBackend)
            return ""
        return [arcadeBackend.lanLinkWarning(-1), arcadeBackend.hostAdvice()].filter(Boolean).join("\n")
    }

    // Read again as a setting is kept.
    property int kept: 0
    function settingKept() {
        kept++
        chosen()
    }
    function optionsClosed() {
        if (!monitor.visible && !difficulty.visible && !engines.visible)
            closed()
    }

    EntryOptions {
        id: options
        anchors.fill: parent
        moduleId: moduleRoot.moduleId
        // Made as the options open, not for every game the cursor passes.
        moreChoices: !options.visible ? []
                     : (gameOptions.revision, gameOptions.kept,
                        (monitor.offered(gameOptions.set)
                         ? [{ label: monitor.lineFor(gameOptions.set), action: "monitor" }] : [])
                        .concat(difficulty.offered(gameOptions.set)
                         ? [{ label: difficulty.lineFor(gameOptions.set), action: "difficulty" }] : [])
                        .concat(engines.offered(gameOptions.set)
                         ? [{ label: engines.lineFor(gameOptions.set), action: "engine" }] : [])
                        .concat(gameOptions.hostLines(gameOptions.hostPassword !== "")))
        onActivated: function(action) {
            // Host Password's goes to the game hosted, and is forgotten
            // whatever else is chosen.
            var password = gameOptions.hostPassword
            if (action !== "password")
                gameOptions.hostPassword = ""
            if (action === "monitor")
                monitor.offer(gameOptions.set, gameOptions.title)
            else if (action === "difficulty")
                difficulty.offer(gameOptions.set, gameOptions.title)
            else if (action === "engine")
                engines.offer(gameOptions.set, gameOptions.title)
            else if (action === "password")
                hostKeys.ask(password)
            else if (action === "noPassword")
                gameOptions.reopen("noPassword")
            else {
                if (action === "host" || action === "hostLan")
                    moduleRoot.netplayPassword = password
                gameOptions.activated(action)
            }
        }
        onCanceled: gameOptions.hostPassword = ""
        onFavoritesEdited: gameOptions.favoritesEdited()
        onClosed: gameOptions.optionsClosed()
    }
    // Hosting the game, online and on the local network, where it can be,
    // and then Host Password, with whether one is typed. A game hosted in a
    // recomp engine takes one as its project does (hostPassword()): online,
    // a match out of its lobby, which the line says; where it can't take
    // one, the line says so, and select on it only brings the options back.
    function hostLines(typed) {
        if (!arcadeBackend)
            return []
        var lines = []
        if (arcadeBackend.canHost(gameOptions.set))
            lines.push({ label: "Host Online Game", action: "host", starts: true })
        if (arcadeBackend.canHostLan(gameOptions.set))
            lines.push({ label: "Host LAN Game", action: "hostLan", starts: true, description: hostingNote() })
        if (lines.length > 0) {
            var password = arcadeBackend.hostPassword(gameOptions.set)
            lines.push(password.taken ? { label: "Host Password: " + (typed ? "Set" : "None"), action: "password",
                                          description: password.note || "" }
                                      : { label: "Host Password: Can't Take One", action: "noPassword",
                                          description: password.note || "" })
        }
        return lines
    }
    // Host Password's keys, over the options, which come back as the
    // password is typed, on the first Host line to host with it, or as back
    // leaves it as it was, on Host Password.
    PasswordPrompt {
        id: hostKeys
        anchors.fill: parent
        promptText: "Host Password"
        subtitleText: gameOptions.title
        keysTitle: "None lets anyone join"
        allowEmpty: true
        onEntered: function(text) {
            gameOptions.hostPassword = text
            gameOptions.reopen(arcadeBackend && arcadeBackend.canHost(gameOptions.set) ? "host" : "hostLan")
        }
        onCanceled: gameOptions.reopen("password")
    }
    GameChoice {
        id: monitor
        anchors.fill: parent
        // Settings → Arcade → Emulator Video's name for the same three
        // turns, its value this option's Default.
        name: "Vertical Games"
        // "Vertical Games: Default" on the options, which fits the line.
        shortLine: true
        choicesFor: function(game) { return arcadeBackend ? arcadeBackend.monitorChoices(game) : [] }
        keep: function(game, id) { if (arcadeBackend) arcadeBackend.setMonitor(game, id) }
        onChosen: gameOptions.settingKept()
        onClosed: gameOptions.closed()
    }
    GameChoice {
        id: difficulty
        anchors.fill: parent
        name: "Difficulty"
        choicesFor: function(game) { return arcadeBackend ? arcadeBackend.difficultyChoices(game) : [] }
        keep: function(game, id) { if (arcadeBackend) arcadeBackend.setDifficulty(game, id) }
        onChosen: gameOptions.settingKept()
        onClosed: gameOptions.closed()
    }
    GameChoice {
        id: engines
        anchors.fill: parent
        name: "Engine"
        least: 3
        choicesFor: function(game) { return arcadeBackend ? arcadeBackend.engineChoices(game) : [] }
        keep: function(game, id) { if (arcadeBackend) arcadeBackend.setEngine(game, id) }
        onChosen: gameOptions.settingKept()
        onClosed: gameOptions.closed()
    }
}
