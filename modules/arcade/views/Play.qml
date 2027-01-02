import QtQuick
import Components

// A game in MAME (ArcadeBackend::play). This view says which game and how to
// come back (Settings → Arcade → Start Info Screen), then MAME has the screen
// until the game ends, and the view goes back to the list. The game is
// started under its loading screen (GameLoading.qml), how to come back on it
// too, drawn a moment before: on a headless Pi nothing is drawn while MAME
// runs, and what the screen showed just before the hand-off stays there
// while MAME starts. A game that couldn't start, or that MAME ended with an
// error, says why here, and so does one that was played and stopped (over
// the network, as its host left the game), and one played out that has
// something to say (the Pi short of power or throttled during it); one
// played out with nothing to say goes straight back. With Start Info Screen
// off a game starts from the list itself (Root.qml's playGame), and this
// view opens only for that, with navParams.error (it never started) or
// navParams.failed (it ended any other way than played out, or played out
// with a notice: reason, message and output).
// Root.qml starts the game, with the credits bought, and puts it on Recently
// Played once it has started (startGame()), and keeps the screen saver off
// while it runs.
//
// From the Arcade screen (ArcadeScreen.qml) it has that screen's bar, says
// how many credits go in, and takes COIN (another credit: MAME's 5, which a
// pad's Coin, its Back unless its Arcade Buttons say, is meanwhile) and
// START or select (the game at once) before the game starts; the credits go
// in with the game, MAME's or FinalBurn Neo's (ArcadeBackend::play), and are
// spent.
//
// The way back is MAME's own, Coin and Start together on any player's
// controller or Esc on a keyboard (the controller file ArcadeBackend writes),
// so that MAME saves the game's high scores and settings as it closes, and
// RetroArch's the same. A recomp engine's game (CPS-2 Recomp's, SF3comp's,
// Spelunkomp's) opens its
// own menu on those (ArcadeBackend::wayBack()): on Linux the two held for two
// seconds end it (PadHold), a tap opening the menu; elsewhere its menu's
// Quit is the way. TAD reComp Programs' have no menu: Coin and Start as the
// Game Buttons written for them have them, held for two seconds, or Esc, end
// them on every system.
// While it runs every key reaches this view too (both read the controllers)
// and is taken here, so none acts on the menus underneath; a remote's Back,
// which no game reads, held for two seconds ends the game where the app
// reads the keys beside it (the Pi's console).
FocusScope {
    id: playRoot

    property var navParams: ({})
    readonly property string game: navParams.game || ""
    readonly property string title: navParams.title || game
    // Online: { room, host }, a room of the lobby joined, or { hosting:
    // true }, the game hosted; on the local network with lan: true too; null
    // for a game played here alone. A recomp engine's room with its engine
    // and whether it is watched ({ room, host, engine, watch }).
    readonly property var online: navParams.online || null
    // Online, whether it goes with a password (Root.qml's netplayPassword,
    // which the game takes as it starts): read as the page opens, never the
    // password itself.
    property bool withPassword: false

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    focus: true

    // "opening", "loading" (the loading screen drawn, the game about to be
    // started), "running", "error" (never started), "failed" (MAME ended with
    // an error), "stopped" (played, and ended from outside) or "canceled".
    property string phase: "opening"
    property string message: ""
    property string output: ""
    // Player 1's Coin and Start, their Arcade Buttons' off line, as their
    // controller's labels name them ("COIN + START" on a JAMMA stick, "BACK +
    // START" on a pad with A below); "" with no controller. A recomp engine's
    // game's, where its programs have a menu, are the pad's own Back and
    // Start, which open it; TAD reComp Programs' read their Coin and Start
    // from the Game Buttons OSD/OS writes, so theirs are those.
    property string exitKeys: ""
    // They are its Start alone, the pad having no Back: no tap of two opens
    // a recomp engine's own menu then, and the hold is longer (PadHold).
    property bool startAlone: false
    // The engine it plays in, whether that is a recomp engine and its name
    // ("CPS-2 Recomp"), and how it is left there (wayBack()): "together",
    // "hold", "menu" or "quit". Over the network, the room's engine, or for a game
    // hosted the one it is hosted in (netEngine()): a recomp engine's, or
    // RetroArch's, on FinalBurn Neo's core or TAD reComp's.
    readonly property var details: arcadeBackend && game !== "" && !online ? arcadeBackend.gameDetails(game) : ({})
    readonly property string netEngine: !online ? ""
                                        : online.engine ? online.engine
                                        : online.hosting && arcadeBackend ? arcadeBackend.netEngine(game, !!online.lan)
                                        : "fbneo"
    readonly property string engine: !!online ? netEngine : details.engine || ""
    readonly property bool recompGame: !!online ? netEngine !== "fbneo" && netEngine !== "tadrecomp"
                                                : !!details.recompEngine
    readonly property string engineName: !!online ? (recompGame && arcadeBackend ? arcadeBackend.engineName(netEngine) : "")
                                                  : details.engineName || ""
    // Over the network, a recomp engine's room watched rather than joined.
    readonly property bool watching: !!online && !!online.watch
    readonly property string wayBack: arcadeBackend && engine !== "" ? arcadeBackend.wayBack(engine) : "together"
    // Played from the Arcade screen rather than the original tree.
    readonly property bool arcade: moduleRoot.arcadeScreen
    // The credits bought beforehand go in a game played here, in MAME or
    // FinalBurn Neo; one over the network takes none, its coins going in the
    // game, nor one in a recomp engine (CPS-2 Recomp and the rest), whose program has
    // its own coins (and its menu its own Free play), nor one in a RetroArch
    // OSD/OS has no private way into (ownCoins). On Free Play every game
    // starts with the most (Root.qml).
    readonly property bool takesCredits: !online && !details.ownCoins
    // The loading screen up: from just before the game is started until it
    // ends.
    readonly property bool loadingShown: phase === "loading" || phase === "running"
    readonly property bool before: phase === "opening" || loadingShown
    // How to come back, line by line.
    readonly property var howTo: wayBack === "hold" && startAlone
                                 ? ["Hold " + exitKeys + " for five seconds", "to come back to OSD/OS",
                                    "Esc on a keyboard is the game's menu"]
                               : wayBack === "hold"
                                 ? (exitKeys !== "" ? ["Hold " + exitKeys + " to come back to OSD/OS",
                                                       "A tap opens the game's menu",
                                                       "Esc on a keyboard, and Quit there"]
                                                    : ["Press Esc on a keyboard for the game's menu",
                                                       "and Quit there to come back to OSD/OS"])
                               : wayBack === "quit"
                                 ? (exitKeys !== "" ? ["Hold " + exitKeys + " for two seconds",
                                                       "to come back to OSD/OS",
                                                       "or Esc on a keyboard"]
                                                    : ["Press Esc on a keyboard", "to come back to OSD/OS"])
                               : wayBack === "menu"
                                 ? ["Press " + (exitKeys !== "" ? exitKeys + " together" : "Esc on a keyboard"),
                                    "for the game's menu, and Quit there", "to come back to OSD/OS"]
                               : exitKeys !== "" ? ["Press " + exitKeys + " together", "to come back to OSD/OS",
                                                    "or Esc on a keyboard"]
                                                 : ["Press Esc on a keyboard", "to come back to OSD/OS"]
    // A pad's Coin (its Back unless its Arcade Buttons say) is COIN before a
    // game from the Arcade screen (InputManager): another credit, but on Free
    // Play and over the network.
    readonly property bool takesCoin: arcade && phase === "opening" && takesCredits && !moduleRoot.freePlay
    // The finer print: in the Arcade screen's look, no smaller than its own
    // letters (the hint bar's).
    readonly property real smallText: arcade ? root.sh * 0.0375 : root.smallText //18, or 14
    // Hosting on the local network: the warning of this machine's link to
    // the network (2.4 GHz Wi-Fi with Bluetooth pads), then the advice on
    // which machine should host, as Host LAN Game gave them, those there
    // are; read as the page opens.
    readonly property var hostingNote: !!online && !!online.hosting && !!online.lan && arcadeBackend
                                       ? [arcadeBackend.lanLinkWarning(-1), arcadeBackend.hostAdvice(game)].filter(Boolean)
                                       : []

    // The loading screen first, the game a moment later (start()).
    function launch() {
        if (playRoot.phase === "opening")
            playRoot.phase = "loading"
    }
    function start() {
        if (moduleRoot.startGame(playRoot.game, playRoot.title, playRoot.online)) {
            playRoot.phase = "running"
        } else {
            playRoot.phase = "error"
            playRoot.message = arcadeBackend ? arcadeBackend.lastError() : ""
        }
    }
    // A game that ended any other way than played out, by ArcadeBackend's
    // finished(): its reason, what to tell the player (notice) and what the
    // engine printed. One "stopped" was played, and ended from outside (over
    // the network, as its host left the game): its name and the notice. One
    // "ok" that has a notice (the Pi ran short of power or slowed itself
    // down during it, GameSystem) says it the same way. Any other
    // ("failed", "failed_to_start") could not be played, and says so with
    // the engine's own lines.
    function ended(reason, notice, printed) {
        playRoot.phase = reason === "stopped" || reason === "ok" ? "stopped" : "failed"
        playRoot.message = notice || ""
        playRoot.output = playRoot.phase === "failed" ? printed || "" : ""
    }

    Component.onCompleted: {
        // Why a game played from the list didn't (Root.qml's playGame).
        if (navParams.error !== undefined) {
            phase = "error"
            message = navParams.error
        } else if (navParams.failed) {
            ended(navParams.reason, navParams.message, navParams.output)
        }
        withPassword = !!online && !!moduleRoot.netplayPassword
        var players = inputManager ? inputManager.players : []
        var key = players.length > 0 ? players[0].playing : ""
        // Online in RetroArch, a pad's Arcade Buttons play only on the panel
        // layout (ArcadeBackend::onlineLayout()): on the local network the
        // panel's for a game of up to four players, hosted or joined; through
        // the lobby a host's own choice by its players and the game's, and a
        // game joined learns its host's as it starts, so its pad's own binds
        // are assumed. A recomp engine's game plays each machine's own.
        var padsOwn = !!online && !recompGame
                      && !(arcadeBackend && arcadeBackend.onlineLayout(playRoot.game, !!online.hosting,
                                                                       !!online.lan) === "panel")
        // A recomp engine's game with its own menu opens it on the pad's own
        // Back and Start, whatever its Game Buttons say; TAD reComp
        // Programs', with none ("quit"), end on the Coin and Start of the
        // Game Buttons written for it, as any other player's Arcade Buttons.
        startAlone = !!key && wayBack === "hold" && !inputManager.padHas(key, "back")
        if (startAlone)
            exitKeys = inputManager.buttonLabel(key, "start")
        else if (key && (padsOwn || (recompGame && wayBack !== "quit")))
            exitKeys = inputManager.buttonLabel(key, "back") + " + " + inputManager.buttonLabel(key, "start")
        else if (key)
            exitKeys = inputManager.arcadeLabel(key, "coin") + " + " + inputManager.arcadeLabel(key, "start")
    }

    // Long enough to read how to come back: from the Arcade screen every
    // time, from the tree the first game this run, as the loading screen says
    // it too while MAME starts; otherwise that screen at once.
    Timer {
        interval: playRoot.arcade ? 3000 : arcadeBackend && arcadeBackend.played ? 0 : 1500
        running: playRoot.phase === "opening"
        onTriggered: playRoot.launch()
    }
    // The loading screen on the screen before the game is started, as a
    // headless Pi hands it over (Root.qml's handOverDelay).
    Timer {
        interval: moduleRoot.handOverDelay
        running: playRoot.phase === "loading"
        onTriggered: playRoot.start()
    }

    Connections {
        target: arcadeBackend
        function onFinished(exitCode, reason, notice) {
            if (playRoot.phase !== "running")
                return
            // Back to the list, as after a video, unless the game played out
            // has something to say (the Pi ran short of power or throttled
            // during it): then it is said here first.
            if (reason === "ok" && !notice) {
                playRoot.goBack()
                return
            }
            playRoot.ended(reason, notice, arcadeBackend.output())
        }
    }

    Keys.onPressed: function(event) {
        event.accepted = true
        if (event.isAutoRepeat)
            return
        if (playRoot.arcade && playRoot.phase === "opening") {
            // As on the Arcade screen: COIN buys another credit, START or
            // select plays at once.
            if (event.key === Qt.Key_5) {
                if (playRoot.takesCoin)
                    moduleRoot.addCredit()
                return
            }
            if (event.key === Qt.Key_Space || event.key === Qt.Key_1
                || event.key === Qt.Key_Return || event.key === Qt.Key_Enter) {
                playRoot.launch()
                return
            }
        }
        // A remote's Back, which no game reads, held while the game runs.
        if (event.key === Qt.Key_Back && playRoot.phase === "running") {
            remoteHold.restart()
            return
        }
        if (!root.isBack(event))
            return
        if (playRoot.phase === "opening") {
            playRoot.phase = "canceled"
            playRoot.goBack()
        } else if (playRoot.phase === "error" || playRoot.phase === "failed" || playRoot.phase === "stopped") {
            playRoot.goBack()
        }
    }
    Keys.onReleased: function(event) {
        event.accepted = true
        if (event.key === Qt.Key_Back && !event.isAutoRepeat)
            remoteHold.stop()
    }
    // A remote's Back held for two seconds ends the game the way its own way
    // back does (ArcadeBackend::leaveGame()): a way back with a remote alone.
    Timer {
        id: remoteHold
        interval: 2000
        onTriggered: {
            if (playRoot.phase === "running" && arcadeBackend)
                arcadeBackend.leaveGame()
        }
    }

    // ---
    // UI
    // ---

    AppBar {
        visible: !playRoot.arcade
        iconSource: moduleRoot.moduleIcon
        title: moduleRoot.moduleName
    }

    // The Arcade screen's bar: PLAY ▶, or STOP ■ for a game that didn't, or
    // was stopped.
    ArcadeBar {
        visible: playRoot.arcade
        text: playRoot.before ? "Play" : "Stop"
        icon: playRoot.before ? "play" : "stop"
    }

    Column {
        x: root.sw * 0.125 //80
        y: root.sh * 0.25 //120
        width: root.sw * 0.75 //480
        spacing: root.sh * 0.025 //12

        // The deck's own display, as for a video (the Arcade screen's bar
        // says it).
        Row {
            visible: !playRoot.arcade && playRoot.before
            spacing: root.sw * 0.0125 //8
            Text {
                id: playLabel
                textFormat: Text.PlainText
                text: "PLAY"
                color: root.primaryColor
                font.family: root.globalFont
                font.pixelSize: root.sh * 0.05 //24
            }
            PixelIcon {
                name: "play"
                color: root.primaryColor
                anchors.verticalCenter: playLabel.verticalCenter
            }
        }

        Text {
            width: parent.width
            text: playRoot.phase === "error" || playRoot.phase === "failed"
                  ? "Could not play " + playRoot.title : playRoot.title
            textFormat: Text.PlainText
            color: root.primaryColor
            font.family: root.globalFont
            font.capitalization: Font.AllUppercase
            font.pixelSize: root.sh * 0.05 //24
            wrapMode: Text.WordWrap
            maximumLineCount: 2
            elide: Text.ElideRight
        }

        // How to come back, in a box, the way a deck prints a notice.
        Rectangle {
            visible: playRoot.before
            width: parent.width
            height: howTo.height + 2 * root.sh * 0.025
            color: "transparent"
            border.width: root.px
            border.color: root.primaryColor
            antialiasing: false
            Column {
                id: howTo
                x: root.sw * 0.0125 //8
                y: root.sh * 0.025 //12
                width: parent.width - 2 * x
                spacing: root.sh * 0.0125 //6
                Repeater {
                    model: playRoot.howTo
                    Text {
                        textFormat: Text.PlainText
                        required property string modelData
                        width: parent.width
                        text: modelData
                        color: root.primaryColor
                        font.family: root.globalFont
                        font.capitalization: Font.AllUppercase
                        font.pixelSize: root.sh * 0.0375 //18
                        elide: Text.ElideRight
                    }
                }
            }
        }

        // Online: whose game it joins, or watches, or that it is hosted, and
        // whether with a password; hosting on the local network, under it the
        // warning of this machine's link to the network, then the advice on
        // which machine should host, each where there is one
        // (hostingNote()). A recomp engine's game says its engine; hosted
        // with a password, it is out of its lobby, joined with the code the
        // game shows; joined by its code (Join by Code), that code.
        Text {
            readonly property string withPassword: playRoot.withPassword ? " with a password" : ""
            readonly property string inEngine: playRoot.recompGame ? " in " + playRoot.engineName : ""
            visible: !!playRoot.online && playRoot.before
            width: parent.width
            text: !playRoot.online ? ""
                  : playRoot.online.hosting ? (playRoot.online.lan ? ["Hosting on this network" + inEngine
                                                                      + (playRoot.recompGame ? "" : withPassword)
                                                                      + ": others join from LAN Games"]
                                                                     .concat(playRoot.hostingNote).join("\n")
                                               : playRoot.recompGame && playRoot.withPassword
                                                 ? "Hosting online" + inEngine
                                                   + ", out of its lobby: others join with the code the game shows"
                                               : playRoot.recompGame ? "Hosting online" + inEngine
                                                                       + ": others join from Online Games"
                                                                     : "Hosting online" + withPassword
                                                                       + ": others join from RetroArch's lobby")
                  : playRoot.online.code ? "Joining match " + playRoot.online.code.slice(0, 3) + "-"
                                           + playRoot.online.code.slice(3) + " online" + inEngine
                  : (playRoot.watching ? "Watching " : "Joining ") + Words.possessive(playRoot.online.host || "a player")
                    + " game " + (playRoot.online.lan ? "on this network" : "online") + inEngine
                    + (playRoot.recompGame ? "" : withPassword)
            textFormat: Text.PlainText
            color: root.primaryColor
            font.family: root.globalFont
            font.capitalization: Font.AllUppercase
            font.pixelSize: root.sh * 0.0375 //18
            wrapMode: Text.WordWrap
        }

        // The credits going in with the game, from the Arcade screen.
        Text {
            textFormat: Text.PlainText
            visible: playRoot.arcade && playRoot.before
            width: parent.width
            text: playRoot.watching ? "Watching: the players' coins are their own"
                  : playRoot.recompGame ? playRoot.engineName + ": insert a coin in the game"
                                          + (playRoot.wayBack === "quit" ? "" : ", or Free play in its menu")
                  : !!playRoot.online ? "Over the network: insert a coin in the game"
                  : !playRoot.takesCredits ? "Insert a coin in the game"
                  : moduleRoot.freePlay ? "Free Play: " + moduleRoot.maxCredits + " credits go in as the game starts"
                  : moduleRoot.credits === 0 ? "No credit: insert a coin in the game"
                  : moduleRoot.credits + (moduleRoot.credits === 1 ? " credit goes" : " credits go")
                    + " in as the game starts"
            color: root.primaryColor
            font.family: root.globalFont
            font.capitalization: Font.AllUppercase
            font.pixelSize: root.sh * 0.0375 //18
            wrapMode: Text.WordWrap
        }

        // Why it didn't play, or why it stopped, and what MAME said: as it
        // is, markup and all.
        Text {
            visible: playRoot.phase === "error" || playRoot.phase === "failed" || playRoot.phase === "stopped"
            width: parent.width
            text: playRoot.message
            textFormat: Text.PlainText
            color: root.primaryColor
            font.family: root.globalFont
            font.capitalization: Font.AllUppercase
            font.pixelSize: root.sh * 0.0375 //18
            wrapMode: Text.WrapAtWordBoundaryOrAnywhere
        }
        // How to put the engine on, for this system (AppCore::installHint()),
        // under the backend's sentence that it is missing.
        Text {
            textFormat: Text.PlainText
            readonly property string program: moduleRoot.missingProgram(playRoot.message)
            visible: playRoot.phase === "error" && program !== ""
            width: parent.width
            text: program !== "" ? appCore.installHint(program) : ""
            color: root.primaryColor
            font.family: root.globalFont
            font.pixelSize: playRoot.smallText
            wrapMode: Text.WordWrap
        }
        Rectangle {
            visible: playRoot.phase === "failed" && playRoot.output !== ""
            width: parent.width
            height: root.sh * 0.2 + root.hintRoom //96
            color: "transparent"
            border.width: root.px
            border.color: root.primaryColor
            antialiasing: false
            clip: true
            Text {
                anchors.fill: parent
                anchors.margins: root.sw * 0.0125 //8
                text: playRoot.output
                textFormat: Text.PlainText
                // The end of the output is where the error is.
                verticalAlignment: Text.AlignBottom
                color: root.primaryColor
                font.family: root.globalFont
                font.pixelSize: playRoot.smallText
                wrapMode: Text.WrapAtWordBoundaryOrAnywhere
            }
        }
    }

    HintBar {
        visible: !playRoot.loadingShown
        text: playRoot.phase !== "opening" ? root.hints.back + ":BACK"
              : playRoot.arcade ? root.hintLine(["back:CANCEL", playRoot.takesCoin ? "coin:COIN" : "", "play_pause:PLAY"])
              : root.hints.back + ":CANCEL"
    }

    GameLoading {
        anchors.fill: parent
        visible: playRoot.loadingShown
        title: playRoot.title
        note: playRoot.howTo.join("\n")
    }
}
