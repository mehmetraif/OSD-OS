import QtQuick
import Components

// A playlist's page: PLAY, its ORDER (in order, or shuffled), ADD VIDEOS,
// RENAME, DELETE PLAYLIST, then its videos, each with where it comes from or,
// on an offline list, how its download is going. Select on a video offers to
// play the list from it, move it, or take it off (after asking).
FocusScope {
    id: pageRoot
    // In the layout's frame (Main.qml): its tree or list in the pane, beside
    // the column a layout keeps on the screen.
    readonly property bool inFrame: true

    property var navParams: ({})
    property var navListState: navParams.navListState || ({})
    readonly property string playlistId: navParams.playlistId || ""

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    property var playlist: ({})
    property var rows: []
    // Downloads under way: { key: percent }, kept apart from rows so a
    // percent changes a line without rebuilding the list.
    property var progress: ({})
    readonly property bool offline: playlist.kind === "offline"
    readonly property var currentRow: rows[list.currentIndex]

    readonly property var sourceNames: ({
        "com.osdos.local_files": "Local", "com.osdos.youtube": "YouTube",
        "com.osdos.jellyfin": "Jellyfin", "com.osdos.emby": "Emby" })

    function itemValue(item) {
        if (item.state === "missing")
            return "Missing"
        if (!offline)
            return sourceNames[item.module] || ""
        if (item.state === "ready") return "Ready"
        if (item.state === "downloading") return (progress[item.key] !== undefined ? progress[item.key] : item.percent) + "%"
        if (item.state === "failed") return item.reason === "not allowed" ? "Not Allowed" : "Failed"
        return "Queued"
    }

    function rowsFrom(p) {
        var items = p.items || []
        var ready = 0, failed = 0
        for (var i = 0; i < items.length; i++) {
            if (items[i].state === "ready") ready++
            if (items[i].state === "failed") failed++
        }
        var out = [{ type: "play", label: "Play",
                     value: p.kind === "offline" ? ready + " of " + items.length + " Ready" : items.length + " Videos" },
                   { type: "order", label: "Order", value: p.order === "shuffle" ? "Shuffle" : "In Order" },
                   { type: "add", label: "Add Videos" },
                   { type: "rename", label: "Rename" }]
        if (failed > 0)
            out.push({ type: "retry", label: "Retry Downloads" })
        out.push({ type: "delete", label: "Delete Playlist" })
        if (items.length > 0)
            out.push({ type: "section", label: "Videos" })
        for (var j = 0; j < items.length; j++)
            out.push({ type: "item", item: items[j], label: items[j].title })
        return out
    }

    // The first of the rows that is a video, or -1.
    function firstVideoRow(list) {
        for (var i = 0; i < list.length; i++) {
            if (list[i].type === "item")
                return i
        }
        return -1
    }

    // Where the cursor goes in the rows made anew, from the row it was on
    // (was, the index-th of before): the same row, wherever it is now, a
    // video by its id (moved up or down, or pushed along by a line that came
    // or went above it: Retry Downloads) and a line of the menu by what it
    // does. A video taken off leaves it on the one that took its place, the
    // last one's on the new last; a line that is gone, on the row at its
    // place.
    function cursorRow(before, index) {
        var was = before[index]
        if (was) {
            for (var i = 0; i < rows.length; i++) {
                if (rows[i].type === was.type && (was.type !== "item" || rows[i].item.id === was.item.id))
                    return i
            }
            var first = firstVideoRow(rows)
            if (was.type === "item" && first >= 0)
                return Math.min(first + index - firstVideoRow(before), rows.length - 1)
        }
        return Math.max(0, Math.min(index, rows.length - 1))
    }

    function reload() {
        if (!playlistsBackend)
            return
        var current = list.currentIndex
        var before = rows
        var y = list.contentY
        playlist = playlistsBackend.playlist(playlistId)
        if (!playlist.id) {
            // Deleted. A turn later: as the page opens (onCompleted), the
            // router isn't listening yet.
            Qt.callLater(pageRoot.goBack)
            return
        }
        progress = ({})
        rows = rowsFrom(playlist)
        list.currentIndex = cursorRow(before, current)
        // Scrolled as it was, but for a row the cursor went out of view with.
        list.contentY = y
        list.show(list.currentIndex)
        if (rows[list.currentIndex] && rows[list.currentIndex].type === "section")
            list.step(1)
    }

    function play(fromItemId) {
        pageRoot.navigateTo("Player.qml", { playlistId: playlistId, fromItemId: fromItemId || "" },
                            { currentIndex: list.currentIndex })
    }

    Component.onCompleted: {
        reload()
        if (!playlist.id)
            return
        if (navListState.currentIndex !== undefined)
            list.currentIndex = Math.min(navListState.currentIndex, rows.length - 1)
        // An empty list (one just made): on ADD VIDEOS, as PLAY has
        // nothing to play.
        else if ((playlist.items || []).length === 0 && !navParams.resumePlayer)
            list.currentIndex = rows.findIndex(function(r) { return r.type === "add" })
        // The list playing behind the menus: on to its player, back from
        // which lands here.
        else if (navParams.resumePlayer)
            Qt.callLater(function() {
                pageRoot.navigateTo("Player.qml", navParams.resumePlayer, { currentIndex: list.currentIndex })
            })
    }

    Connections {
        target: playlistsBackend
        function onPlaylistsChanged() { pageRoot.reload() }
        function onDownloadProgress(key, percent) {
            var p = Object.assign({}, pageRoot.progress)
            p[key] = percent
            pageRoot.progress = p
        }
    }

    AppBar {
        iconSource: moduleRoot.moduleIcon
        title: moduleRoot.moduleName
        subtitle: pageRoot.playlist.name || ""
    }

    MenuList {
        id: list
        model: pageRoot.rows
        focus: true

        function toggleOrder() {
            playlistsBackend.setOrder(pageRoot.playlistId, pageRoot.playlist.order === "shuffle" ? "inorder" : "shuffle")
        }
        // Add Videos' page: select or ► on its line.
        function addVideos() {
            pageRoot.navigateTo("AddVideos.qml", { playlistId: pageRoot.playlistId,
                                                   playlistName: pageRoot.playlist.name,
                                                   kind: pageRoot.playlist.kind },
                                { currentIndex: list.currentIndex })
        }
        Keys.onLeftPressed: { if (pageRoot.currentRow && pageRoot.currentRow.type === "order") toggleOrder() }
        Keys.onRightPressed: {
            var row = pageRoot.currentRow
            if (row && row.type === "order")
                toggleOrder()
            else if (row && row.type === "add")
                addVideos()
        }
        Keys.onReturnPressed: {
            var row = pageRoot.currentRow
            if (!row)
                return
            switch (row.type) {
            case "play":
                pageRoot.play("")
                break
            case "order":
                toggleOrder()
                break
            case "add":
                addVideos()
                break
            case "rename":
                osk.open(pageRoot.playlist.name || "")
                break
            case "retry":
                playlistsBackend.retryDownloads(pageRoot.playlistId)
                break
            case "delete":
                confirm.open()
                break
            case "item":
                itemOptions.item = row.item
                itemOptions.open()
                break
            }
        }
        Keys.onPressed: function(event) {
            if (root.isBack(event)) {
                pageRoot.goBack()
                event.accepted = true
            }
        }

        // The order, which ◄ ► switch, between ◄ and ►; Add Videos, a page,
        // ending in ►.
        delegate: MenuRow {
            width: list.width
            height: root.menuRowHeight
            heading: modelData.type === "section"
            // A video's title gives way to where it is.
            keepValue: modelData.type === "item"
            label: modelData.label || ""
            value: modelData.type === "item" ? pageRoot.itemValue(modelData.item) : (modelData.value || "")
            opens: modelData.type === "add"
            changes: modelData.type === "order"
            selected: list.currentIndex === index
        }
    }

    HelpLine {
        visible: !osk.visible && !itemOptions.visible && !confirm.visible && !removeConfirm.visible
        readonly property var row: pageRoot.currentRow
        text: !row ? ""
            : row.type === "play" ? (pageRoot.offline
                ? "Plays the videos on the device; the others as their downloads finish"
                : "YouTube, Jellyfin and Emby videos need the network")
            : row.type === "order" ? "[IN ORDER] One after another, from where it stopped  [SHUFFLE] In a new order each time"
            : row.type === "add" ? (pageRoot.offline
                ? "From Local Files, YouTube, Jellyfin or Emby, each downloaded once"
                : "From Local Files, YouTube, Jellyfin or Emby")
            : row.type === "retry" ? "Downloads that failed, once more"
            : row.type === "delete" ? (pageRoot.offline ? "Its downloads go too, unless another offline playlist has them" : "")
            : row.type === "item" ? ((row.item.state === "failed" || row.item.state === "missing") && row.item.reason
                ? row.item.title + ": " + (row.item.reason === "not allowed" ? "the server doesn't let this user download it" : row.item.reason)
                : row.item.title)
            : ""
    }

    HintBar {
        visible: !osk.visible && !itemOptions.visible && !confirm.visible && !removeConfirm.visible
        text: root.hintLine(["back:BACK", "navigate:NAVIGATE",
                             pageRoot.currentRow && pageRoot.currentRow.type === "order" ? "change:CHANGE" : "",
                             "select:SELECT"])
    }

    // A video's own choices.
    ChoiceOverlay {
        id: itemOptions
        anchors.fill: parent
        property var item: null
        promptText: "Video"
        subtitleText: item ? item.title : ""
        choices: [{ label: "Play from Here", action: "play" },
                  { label: "Move Up", action: "up" },
                  { label: "Move Down", action: "down" },
                  { label: "Remove from Playlist", action: "remove" }]
        onActivated: function(action) {
            if (!item)
                return
            if (action === "play")
                pageRoot.play(item.id)
            else if (action === "up")
                playlistsBackend.moveItem(pageRoot.playlistId, item.id, -1)
            else if (action === "down")
                playlistsBackend.moveItem(pageRoot.playlistId, item.id, 1)
            else if (action === "remove") {
                removeConfirm.item = item
                removeConfirm.open()
            }
        }
        onClosed: list.forceActiveFocus()
    }

    // Taking a video off asks first, Cancel under the cursor: on an offline
    // list its download goes with it.
    ChoiceOverlay {
        id: removeConfirm
        objectName: "removeConfirm"
        anchors.fill: parent
        property var item: null
        readonly property bool download: pageRoot.offline && !!item
                                         && item.module !== "com.osdos.local_files"
        promptText: "Remove from playlist?"
        subtitleText: item ? item.title : ""
        choices: [{ label: "Cancel", action: "cancel" },
                  { label: "Remove", action: "remove",
                    description: download ? "Its download goes too, unless another offline playlist has it" : "" }]
        onActivated: function(action) {
            if (action === "remove" && item)
                playlistsBackend.removeItem(pageRoot.playlistId, item.id)
        }
        onClosed: list.forceActiveFocus()
    }

    // Deleting asks first, Cancel under the cursor.
    ChoiceOverlay {
        id: confirm
        anchors.fill: parent
        promptText: "Delete playlist?"
        subtitleText: pageRoot.playlist.name || ""
        choices: [{ label: "Cancel", action: "cancel" }, { label: "Delete", action: "delete" }]
        onActivated: function(action) {
            if (action === "delete")
                playlistsBackend.deletePlaylist(pageRoot.playlistId)
        }
        onClosed: list.forceActiveFocus()
    }

    OnScreenKeyboard {
        id: osk
        anchors.fill: parent
        title: "Playlist Name"
        onAccepted: function(text) {
            playlistsBackend.renamePlaylist(pageRoot.playlistId, text)
            list.forceActiveFocus()
        }
        onCanceled: list.forceActiveFocus()
    }
}
