import QtQuick
import Components

// Settings → Arcade → a recomp engine's page (CPS-2 Recomp's, SF3comp's or
// Spelunkomp's), opened with its project's id (navParams.project): one of
// the engines whose games'
// code is translated ahead of time, a program per game, each for one set.
// Their programs hold the games' translated code, so OSD/OS never ships
// them: its download (ArcadeBackend::downloadRecomp()) fetches the
// project's release for this system, the version OSD/OS pins, when the user
// asks, into OSD/OS's own folder, and Remove (removeRecomp()) takes it away
// again, once asked. Installed, it plays the sets it knows at once (Auto);
// the page says how many of the folder's sets it plays. Everything it says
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
    readonly property bool busy: downloading || removing || waiting
    readonly property string name: info.name || ""
    // A newer version pinned than the one installed: the download updates.
    readonly property bool outdated: !!info.installed && !!info.version && info.version !== info.pinned

    // The page's lines, by key: what is installed, the download under it,
    // the games it plays once it is there, and its removal last (none of
    // the package's own).
    function updateKeys() {
        var made = ["recomp"]
        if (info.canDownload)
            made.push("download")
        if (info.installed)
            made.push("games")
        if (info.installed && !info.packaged)
            made.push("remove")
        setKeys(made)
    }
    onInfoChanged: updateKeys()
    Component.onCompleted: updateKeys()

    function labelOf(key) {
        switch (key) {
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
        case "download": return waiting ? "Waiting" : downloading ? progress + "%"
                                : failure !== "" && !removeFailed ? (info.notice ? "Note" : "Failed") : ""
        case "remove": return removeFailed ? "Failed" : ""
        case "games": return info.checking ? "Checking" : String(info.games || 0)
        }
        return ""
    }
    function descriptionOf(key) {
        switch (key) {
        case "recomp":
            // What went wrong first: this is the row the page opens on.
            return failure !== "" && !busy ? (info.notice ? "" : removeFailed ? "Not removed: "
                                                : info.installed ? "Not updated: " : "Not downloaded: ") + failure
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
            return removeFailed ? failure : "Its programs taken away, with the settings and saves they keep in its folder: the games play in"
                   + " MAME or FinalBurn Neo again"
        }
        return ""
    }
    function offOf(key) {
        return busy && (key === "download" || key === "remove")
               ? (waiting ? "Waiting" : downloading ? "Downloading" : "Removing") : ""
    }

    Connections {
        target: arcadeBackend
        ignoreUnknownSignals: true
        function onRecompChanged() { recompRoot.revision++ }
        function onRecompProgressChanged() { recompRoot.revision++ }
        function onScanningChanged() { recompRoot.revision++ }
        function onGamesChanged() { recompRoot.revision++ }
    }

    function selectWord(key) {
        return key === "download" && !busy ? "DOWNLOAD" : key === "remove" && !busy ? "SELECT" : ""
    }
    function choose(key) {
        if (!arcadeBackend || busy)
            return
        if (key === "download")
            arcadeBackend.downloadRecomp(project)
        else if (key === "remove")
            ask("Remove " + name + "?", "Its programs go, with their settings and saves", "Remove", "remove")
    }
    function confirmed(action) {
        if (arcadeBackend && action === "remove" && !busy)
            arcadeBackend.removeRecomp(project)
    }
}
