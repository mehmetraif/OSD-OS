import QtQuick
import Components

// Settings → Arcade → CPS-2 Recomp: the third engine, native ports of
// Capcom's CPS-2 and CPS-1 games, a program per game, each for one set. Its
// programs hold the games' translated code, so OSD/OS never ships them: its
// download (ArcadeBackend::downloadRecomp()) fetches the project's release
// for this system, the version OSD/OS pins, when the user asks, into
// OSD/OS's own folder, and Remove (removeRecomp()) takes it away again,
// once asked. Installed, it plays the sets it knows at once (Auto); the
// page says how many of the folder's sets it plays. Offered where its
// project has a release (Linux on arm64 and x86_64, Windows, macOS): the
// row is dimmed elsewhere, with why (machineCapabilities()).
KeyedPage {
    id: recompRoot
    subtitle: "CPS-2 Recomp"

    readonly property bool downloading: arcadeBackend ? arcadeBackend.recompDownloading : false
    readonly property int progress: arcadeBackend ? arcadeBackend.recompProgress : 0
    readonly property string failure: arcadeBackend ? arcadeBackend.recompMessage : ""
    readonly property bool removing: arcadeBackend ? arcadeBackend.recompRemoving : false
    // Read again as a download or a removal ends, and as the games are read
    // again after.
    property int revision: 0
    readonly property var info: (revision, downloading, removing, arcadeBackend ? arcadeBackend.recompInfo() : ({}))
    readonly property bool busy: downloading || removing
    // A newer version pinned than the one installed: the download updates.
    readonly property bool outdated: !!info.installed && !!info.version && info.version !== info.pinned

    // The page's lines, by key: what is installed, the download under it,
    // the games it plays once it is there, and its removal last.
    function updateKeys() {
        var made = ["recomp"]
        if (info.canDownload)
            made.push("download")
        if (info.installed)
            made.push("games", "remove")
        setKeys(made)
    }
    onInfoChanged: updateKeys()
    Component.onCompleted: updateKeys()

    function labelOf(key) {
        switch (key) {
        case "recomp": return "CPS-2 Recomp"
        case "download": return !info.installed ? "Download" : outdated ? "Update to " + info.pinned : "Download Again"
        case "games": return "Games It Plays"
        case "remove": return "Remove"
        }
        return ""
    }
    function valueOf(key) {
        switch (key) {
        case "recomp": return removing ? "Removing" : !info.installed ? "Not Installed" : info.version || "Installed"
        case "download": return downloading ? progress + "%" : (failure !== "" ? "Failed" : "")
        case "games": return info.checking ? "Checking" : String(info.games || 0)
        }
        return ""
    }
    function descriptionOf(key) {
        switch (key) {
        case "recomp":
            return info.installed ? (info.version ? "Version " + info.version + ", in " : "In ") + info.folder
                 : "Native ports of Capcom's CPS-2 and CPS-1 games, a program per game, with training mode,"
                   + " widescreen and its own menu • Free software under GPL-3.0: github.com/tmcleroy/cps2recomp"
        case "download":
            return failure !== "" ? failure
                 : "CPS-2 Recomp " + info.pinned + "'s programs, from its project's releases on GitHub, which hold the"
                   + " games' translated code: " + info.archive + ", some 250 MB, into OSD/OS's own folder"
                   + (info.installed ? ", its settings and saves kept" : "")
        case "games":
            return "The games folder's sets it plays, each checked file by file against the set its program is made"
                   + " from: Auto plays them in CPS-2 Recomp, and the CPS-2 Recomp list has them"
                   + (info.failed > 0 ? " • " + info.failed + (info.failed === 1 ? " set of its games doesn't pass:"
                                                                                     : " sets of its games don't pass:")
                                        + " its Game Details say which file" : "")
        case "remove":
            return "Its programs taken away, with the settings and saves they keep in its folder: the games play in"
                   + " MAME or FinalBurn Neo again"
        }
        return ""
    }
    function offOf(key) {
        return busy && (key === "download" || key === "remove") ? (downloading ? "Downloading" : "Removing") : ""
    }

    Connections {
        target: arcadeBackend
        ignoreUnknownSignals: true
        function onRecompChanged() { recompRoot.revision++ }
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
            arcadeBackend.downloadRecomp()
        else if (key === "remove")
            ask("Remove CPS-2 Recomp?", "Its programs go, with their settings and saves", "Remove", "remove")
    }
    function confirmed(action) {
        if (arcadeBackend && action === "remove" && !busy)
            arcadeBackend.removeRecomp()
    }
}
