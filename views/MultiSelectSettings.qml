import QtQuick
import Components

// A module's multiselect_submenu row (Plex's Libraries, Arcade's Menu
// Filters): a line for each of the backend's choices (dynamicOptionsReady,
// [{ id, label, default }]), ON or OFF, the row saved whole at every change
// as { "<id>": true or false } under its key, so an id may hold any
// character. A choice not saved there is as its default says, else ON. A
// heading among them ({ label, heading: true }) groups the choices under it,
// up to the next, and turns them all on at once, or all off once they all
// are on. A line that is no choice ({ label, note: true, value, help }) says
// what there is to say of one: Menu Filters' genres while they aren't there.
// Until the backend answers, the page says Loading…; an answer with no
// choices, No Choices, and why where the backend says: an answer of one entry
// that is no choice, { problem: "The server could not be reached" }, as the
// media servers' Libraries give.
FocusScope {
    id: multiSelectRoot
    // In the layout's frame (Main.qml): its rows in the pane, beside the
    // column a layout keeps on the screen.
    readonly property bool inFrame: true

    signal goBack()

    property var navParams: ({})
    property string moduleId: navParams.moduleId || ""
    property string settingKey: navParams.settingKey || ""
    property string settingLabel: navParams.settingLabel || ""
    property string moduleName: navParams.moduleName || moduleId.split(".").pop().toUpperCase()
    // The row's help, on every choice's line.
    property string help: navParams.help || ""

    property var options: []         // [{id, label, default}], and [{label, heading}]
    property var enabledMap: ({})    // id -> bool, as the page shows them
    property var saved: ({})         // the row as saved, read as the choices come
    property bool answered: false    // the backend has said what the choices are
    property string problem: ""      // why there are none, where it says
    // The list's lines: the choices, or one line that is none of them, read
    // alone, while they are on their way or there are none.
    readonly property var rows: options.length > 0 ? options
                              : [{ note: true, label: answered ? "No Choices" : "Loading…" }]

    function buildEnabledMap() {
        // Through get_setting(), which reads a key in dot-notation as it
        // is saved.
        saved = appCore.get_setting(moduleId, settingKey) || {}
        var map = {}
        for (var i = 0; i < options.length; i++) {
            var option = options[i]
            if (!option.heading && !option.note)
                map[option.id] = saved[option.id] !== undefined ? saved[option.id] : option.default !== false
        }
        enabledMap = map
    }

    // The ids of the choices under the heading at index.
    function groupOf(index) {
        var ids = []
        for (var i = index + 1; i < options.length && !options[i].heading; i++) {
            if (!options[i].note)
                ids.push(options[i].id)
        }
        return ids
    }

    // A choice flipped, or a heading's group all on (off once they all are),
    // and the row saved.
    function toggleItem(index) {
        var option = options[index]
        if (!option || option.note)
            return
        var ids = option.heading ? groupOf(index) : [option.id]
        var on = !ids.every(function(id) { return enabledMap[id] })
        var shown = Object.assign({}, enabledMap)
        var kept = Object.assign({}, saved)
        for (var i = 0; i < ids.length; i++)
            shown[ids[i]] = kept[ids[i]] = on
        // Not saved (the card full): the page shows what is saved.
        if (!appCore.save_setting(moduleId, settingKey, kept))
            return
        enabledMap = shown
        saved = kept
    }

    Connections {
        target: appCore
        function onDynamicOptionsReady(mid, key, items) {
            if (mid !== multiSelectRoot.moduleId || key !== multiSelectRoot.settingKey) return
            // One entry saying why there are no choices is none itself.
            var why = items.length === 1 && items[0].problem ? String(items[0].problem) : ""
            multiSelectRoot.problem = why
            multiSelectRoot.options = why !== "" ? [] : items
            multiSelectRoot.answered = true
            multiSelectRoot.buildEnabledMap()
        }
    }

    Component.onCompleted: {
        // The setting may sit in a submenu ("type": "submenu").
        var find = function(list) {
            for (var i = 0; i < list.length; i++) {
                if (list[i].key === settingKey && list[i].options_slot) return list[i]
                var inner = list[i].type === "submenu" ? find(list[i].settings || []) : null
                if (inner) return inner
            }
            return null
        }
        var setting = find(appCore.get_module_settings_schema(moduleId))
        if (setting)
            appCore.invoke_module_action(moduleId, setting.options_slot)
    }

    AppBar {
        iconSource: "../../assets/images/settings.svg"
        title: "Settings"
        subtitle: moduleName + " / " + settingLabel
    }

    // "NAME····◄ ON ►", a heading "GENRES ─────" over its choices. A name too
    // long for its line is cut short rather than its ON or OFF.
    MenuList {
        id: optionsList
        model: multiSelectRoot.rows
        focus: true
        // A heading is a line of its own here, which turns its group on or
        // off: the cursor, and the mouse, stop on every line.
        rule: function(row) { return !!row }

        delegate: MenuRow {
            required property var modelData
            required property int index
            width: optionsList.width
            height: root.menuRowHeight
            label: modelData.label || ""
            heading: !!modelData.heading
            value: modelData.note ? modelData.value || ""
                 : modelData.heading ? "" : (multiSelectRoot.enabledMap[modelData.id] ? "ON" : "OFF")
            changes: !modelData.heading && !modelData.note
            keepValue: true
            selected: optionsList.currentIndex === index && multiSelectRoot.options.length > 0
        }

        Keys.onLeftPressed: multiSelectRoot.toggleItem(currentIndex)
        Keys.onRightPressed: multiSelectRoot.toggleItem(currentIndex)
        Keys.onReturnPressed: multiSelectRoot.toggleItem(currentIndex)
        Keys.onPressed: function(event) {
            if (root.isBack(event)) {
                multiSelectRoot.goBack()
                event.accepted = true
            }
        }
    }

    // What a heading does, on its line, and the row's own help on a
    // choice's; or why there are no choices, which is said whatever
    // Settings' Help Line is: it is all the page has to say.
    HelpLine {
        objectName: "helpLine"
        readonly property var currentRow: multiSelectRoot.options[optionsList.currentIndex]
        readonly property bool heading: !!(currentRow && currentRow.heading)
        visible: text !== ""
        always: multiSelectRoot.problem !== ""
        text: multiSelectRoot.problem !== "" ? multiSelectRoot.problem
              : heading ? "Turns all of the choices under it on or off"
              : currentRow && currentRow.note ? currentRow.help || ""
              : currentRow ? multiSelectRoot.help : ""
    }

    // ◄ ► and select alike flip the choice under the cursor, or a heading's
    // whole group; Loading… and No Choices offer only the way back.
    HintBar {
        id: footer
        objectName: "hintBar"
        readonly property var currentRow: multiSelectRoot.options[optionsList.currentIndex]
        text: !currentRow ? root.hintLine(["back:BACK"])
              : currentRow.note ? root.hintLine(["back:BACK", "navigate:NAVIGATE"])
              : root.hintLine(["back:BACK", "navigate:NAVIGATE"]) + " " + root.hints.change + "/"
                + root.hintLine([currentRow.heading ? "select:CHANGE ALL" : "select:CHANGE"])
    }
}
