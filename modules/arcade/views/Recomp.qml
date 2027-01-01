import QtQuick
import Components

// Settings → Arcade → a recomp engine's page, one of the Arcade's modules
// (CPS-2 Recomp's, SF3comp's, …), opened with its project's id
// (navParams.project): one of the engines whose games' code is translated
// ahead of time, a program per game, each for one set. Their programs hold
// the games' translated code, so OSD/OS never ships them: Enabled turned on
// (ArcadeBackend::setRecompOn(), as ◄ ► on its row in Settings → Arcade do)
// downloads the project's release for this system, the version OSD/OS pins,
// once asked, into OSD/OS's own folder; turned off, its games and its list
// go and its programs stay. Remove (removeRecomp()) takes them away again,
// once asked. On and installed, it plays the sets it knows at once (Auto);
// the page says how many of the folder's sets it plays, and Show on Main
// Menu gives its list a row there. Everything it says
// of the project is the project's (recompInfo(): its name, what it is, its
// licence, its download's size), so another project's page is this one.
// Offered where its project has a release (Linux on arm64 and x86_64,
// Windows, macOS, as its pins say: SF3comp has none for Linux on arm64),
// or where OSD/OS's package brings its own build of the
// programs, with none of a game's code (FreeBSD's and OpenBSD's: CPS-2
// Recomp's), which is part of the package, with nothing to download or
// remove; the row is dimmed elsewhere, with why (machineCapabilities()).
KeyedPage {
    id: recompRoot
    subtitle: info.name || ""

    readonly property string project: navParams.project || ""
    // Read again as a download goes on and ends, as a removal ends, and as
    // the games are read again after.
    property int revision: 0
    readonly property var info: (revision, arcadeBackend && project !== "" ? arcadeBackend.recompInfo(project) : ({}))
    readonly property bool downloading: !!info.downloading
    readonly property int progress: info.progress || 0
    // Why the download failed, or what the user should know of one that is
    // in place (info.notice: the folder before kept, what of the user's it
    // holds not moved into the new one).
    readonly property string failure: info.message || ""
    // The failure is the removal's: said on Remove's line, not Download's.
    readonly property bool removeFailed: !!info.removeFailed
    readonly property bool removing: !!info.removing
    // Its download waiting for another engine's to end: one at a time.
    readonly property bool waiting: !!info.waiting
    // Its download, which an update started, waits for the screen to be free.
    readonly property bool paused: !!info.paused
    readonly property bool busy: downloading || removing || waiting
    readonly property string name: info.name || ""
    readonly property bool on: !!info.on
    readonly property var onOff: [{ label: "Off", value: false }, { label: "On", value: true }]
    // A newer version pinned than the one installed: the download updates.
    readonly property bool outdated: !!info.installed && !!info.version && info.version !== info.pinned

    // The page's lines, by key: whether it is on, and on the main menu once
    // it is there, what is installed, the download under it, the games it
    // plays while it is on, and its removal last (none of the package's own).
    function updateKeys() {
        var made = info.installed ? ["on", "menu", "recomp"] : ["on", "recomp"]
        if (info.canDownload)
            made.push("download")
        if (info.installed && on)
            made.push("games")
        if (info.installed && !info.packaged)
            made.push("remove")
        setKeys(made)
    }
    onInfoChanged: updateKeys()
    Component.onCompleted: updateKeys()

    function labelOf(key) {
        switch (key) {
        case "on": return "Enabled"
        case "menu": return "Show on Main Menu"
        case "recomp": return name
        case "download": return !info.installed ? "Download" : outdated ? "Update to " + info.pinned : "Download Again"
        case "games": return "Games It Plays"
        case "remove": return "Remove"
        }
        return ""
    }
    function valueOf(key) {
        switch (key) {
        case "recomp": return removing ? "Removing" : !info.installed ? "Not Installed" : info.version || "Installed"
        case "download": return waiting || paused ? "Waiting" : downloading ? progress + "%"
                                : failure !== "" && !removeFailed ? (info.notice ? "Note" : "Failed") : ""
        case "remove": return removeFailed ? "Failed" : ""
        case "games": return info.checking ? "Checking" : String(info.games || 0)
        }
        return ""
    }
    // What went wrong, if anything did: said first where the page opens.
    readonly property string failedLine: failure === "" || busy ? ""
                                         : (info.notice ? "" : removeFailed ? "Not removed: "
                                            : info.installed ? "Not updated: " : "Not downloaded: ") + failure
    function descriptionOf(key) {
        switch (key) {
        case "on":
            return (failedLine !== "" ? failedLine + "\n" : "")
                   + (on ? (info.installed ? "Its games play in it, and its list is in the Arcade"
                                           : "It plays its games once it is downloaded")
                         : info.installed ? "Off: its games play in MAME or FinalBurn Neo; its programs, settings and"
                                            + " saves stay, so turning it on again needs no download"
                                          : (info.about || name) + ". Turning it on downloads its programs"
                                            + (info.size ? ", " + info.size : ""))
        case "menu":
            return "A row of its own on the main menu, which opens the Arcade on " + name + "'s list"
                   + (info.games === 0 && !info.checking ? ": none of the games folder's sets are on it yet" : "")
        case "recomp":
            return failedLine !== "" ? failedLine
                 : info.packaged ? (info.version ? "Version " + info.version + ", p" : "P") + "art of OSD/OS's package,"
                                   + " in " + info.folder + ": built by OSD/OS from its source with none of a game's"
                                   + " code"
                 : info.installed ? (info.version ? "Version " + info.version + ", in " : "In ") + info.folder
                 : (info.about || name) + " • Free software under " + info.license + ": github.com/" + info.repo
        case "download":
            return waiting && info.makingRoom ? "Starts once there is more room: the engines' programs already here are"
                             + " being packed to a third of their size"
                 : waiting ? "Starts once " + (info.waitingFor || "the other engine") + "'s download has ended: one"
                             + " engine downloads at a time"
                 : paused ? "Goes on a moment after the video or the game on the screen"
                 : failure !== "" && !removeFailed ? failure
                 : name + " " + info.pinned + "'s programs, from its project's releases on GitHub, which hold the"
                   + " games' translated code: " + info.archive + (info.size ? ", " + info.size : "")
                   + ", into OSD/OS's own folder" + (info.installed ? ", its settings and saves kept" : "")
        case "games":
            return "The games folder's sets it plays, each checked file by file against the set its program is made"
                   + " from: Auto plays them in " + name + ", and the " + name + " list has them"
                   + (info.failed > 0 ? " • " + info.failed + (info.failed === 1 ? " set of its games doesn't pass:"
                                                                                     : " sets of its games don't pass:")
                                        + " its Game Details say which file" : "")
        case "remove":
            return removeFailed ? failure : "Its programs taken away, with the settings and saves they keep in its folder, and it is"
                   + " turned off: the games play in MAME or FinalBurn Neo again"
        }
        return ""
    }
    function offOf(key) {
        if (key === "on")
            return removing ? "Removing" : !info.installed && !on && !info.canDownload ? "No download of it for this system" : ""
        if (key === "menu")
            return on ? "" : "Only while it is on"
        return busy && (key === "download" || key === "remove")
               ? (waiting || paused ? "Waiting" : downloading ? "Downloading" : "Removing") : ""
    }

    Connections {
        target: arcadeBackend
        ignoreUnknownSignals: true
        function onRecompChanged() { recompRoot.revision++ }
        function onRecompProgressChanged() { recompRoot.revision++ }
        function onScanningChanged() { recompRoot.revision++ }
        function onGamesChanged() { recompRoot.revision++ }
    }

    // On or off, both of them.
    function choicesOf(key) {
        return key === "on" || key === "menu" ? onOff : []
    }
    function chosenOf(key) {
        return key === "on" ? (on ? 1 : 0) : info.onMenu ? 1 : 0
    }
    function pick(key, value) {
        if (!arcadeBackend)
            return
        if (key === "menu")
            arcadeBackend.setRecompOnMenu(project, value)
        else if (value && !info.installed && info.ask)
            ask(info.ask.question, info.ask.about, info.ask.verb, "on")
        else
            arcadeBackend.setRecompOn(project, value)
    }

    function selectWord(key) {
        return key === "download" && !busy ? "DOWNLOAD" : key === "remove" && !busy ? "SELECT" : ""
    }
    function choose(key) {
        if (!arcadeBackend || busy)
            return
        // One not here yet is turned on with it.
        if (key === "download" && !info.installed)
            arcadeBackend.setRecompOn(project, true)
        else if (key === "download")
            arcadeBackend.downloadRecomp(project)
        else if (key === "remove")
            ask("Remove " + name + "?", "Its programs go, with their settings and saves", "Remove", "remove")
    }
    function confirmed(action) {
        if (arcadeBackend && action === "on")
            arcadeBackend.setRecompOn(project, true)
        else if (arcadeBackend && action === "remove" && !busy)
            arcadeBackend.removeRecomp(project)
    }
}
