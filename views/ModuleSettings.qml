import QtQuick
import Components

FocusScope {
    id: moduleSettingsRoot
    // In the layout's frame (Main.qml): its rows in the pane, beside the
    // column a layout keeps on the screen.
    readonly property bool inFrame: true

    signal navigateTo(string path, var params, var listState)
    signal goBack()

    property var navParams: ({})
    property var navListState: navParams.navListState || ({})
    property string moduleId: navParams.moduleId || ""
    property string moduleName: ""
    // A submenu row (manifest "type": "submenu", its own rows in "settings")
    // opens this view again on just those rows, e.g. YouTube's ADVANCED.
    property string submenuKey: navParams.submenu || ""
    property string submenuLabel: ""
    // A group's page (Settings → Arcade): after this module's rows, those of
    // the group's other modules, each module under its name as a heading. A
    // row of another module is marked as its (_module): saved there, and its
    // choices, sign-in, pages and actions are that module's.
    property var alsoModules: submenuKey === "" ? (navParams.alsoModules || []) : []

    property var schemaItems: []    // filtered schema entries from JSON
    property var currentValues: ({}) // config.modules[moduleId]
    property var alsoValues: ({})    // module id -> config.modules[id], for alsoModules
    // key -> [{id, label}] loaded from backend; another module's as "id/key"
    // (rowId()).
    property var dynamicOptions: ({})
    property string authState: ""
    property var alsoAuthStates: ({}) // module id -> its sign-in state
    property var moduleNames: ({})    // module id -> its name

    // `keepId`: the row the cursor stays on, as in buildModel().
    function loadSettings(keepId) {
        var allSettings = appCore.get_settings()
        var saved = allSettings.modules || {}
        currentValues = saved[moduleId] || {}
        var also = {}
        for (var a = 0; a < alsoModules.length; a++)
            also[alsoModules[a]] = saved[alsoModules[a]] || {}
        alsoValues = also

        var mods = appCore.get_installed_modules()
        var names = {}
        for (var i = 0; i < mods.length; i++)
            names[mods[i].id] = mods[i].name
        moduleNames = names
        moduleName = names[moduleId] || ""

        buildModel(keepId)
    }

    // The module a row is of, and its name among the page's rows: its key,
    // another module's "id/key", which is also where its choices are kept.
    function moduleOf(item) {
        return item._module || moduleId
    }
    function rowId(item) {
        return optionKey(item._module || "", item.key)
    }
    function optionKey(mid, key) {
        return mid !== "" ? mid + "/" + key : key
    }
    // The values saved for a row's module.
    function valuesOf(item) {
        return item._module ? (alsoValues[item._module] || {}) : currentValues
    }
    // A row's saved value, and the values with a new one, by its key: one
    // in dot-notation ("libraries.somekey") is the somekey of libraries, as
    // AppCore saves and reads it (putSetting(), get_setting()).
    function savedIn(values, key) {
        var parts = String(key).split(".")
        if (parts.length !== 2)
            return values[key]
        var sub = values[parts[0]]
        return sub && typeof sub === "object" ? sub[parts[1]] : undefined
    }
    function savedOf(item) {
        return savedIn(valuesOf(item), item.key)
    }
    function withSaved(values, key, value) {
        var updated = Object.assign({}, values)
        var parts = String(key).split(".")
        if (parts.length !== 2) {
            updated[key] = value
            return updated
        }
        var sub = updated[parts[0]]
        sub = Object.assign({}, sub && typeof sub === "object" ? sub : {})
        sub[parts[1]] = value
        updated[parts[0]] = sub
        return updated
    }

    // The submenu row with this key, at any depth.
    function findSubmenu(list, key) {
        var row = findRow(list, key)
        return row && row.type === "submenu" ? row : null
    }

    // The page made: the schemas and the sign-in states read, and the list
    // given its rows. `keepId`: the row the cursor stays on (rowId()), where
    // the rows are made again round it. What dims a row changing later
    // (another row's value, a sign-in, what the server can do) doesn't make
    // the page again: followRows().
    function buildModel(keepId) {
        readSchemas()
        readAuth()
        placeRows(offeredRows(), keepId)
    }

    // The schemas, this module's (its submenu's rows, on a submenu's page)
    // and the group's other modules': a manifest's, which stays as it is
    // while the app runs, so read as the page is made and not again.
    function readSchemas() {
        var schema = appCore.get_module_settings_schema(moduleId)
        fullSchema = schema
        if (submenuKey !== "") {
            var submenu = findSubmenu(schema, submenuKey)
            submenuLabel = submenu ? (submenu.label || "") : ""
            schema = submenu ? (submenu.settings || []) : []
        }
        menuSchema = schema
        var schemas = {}
        for (var a = 0; a < alsoModules.length; a++)
            schemas[alsoModules[a]] = appCore.get_module_settings_schema(alsoModules[a]) || []
        alsoSchemas = schemas
    }

    // Who is signed in, for the modules with a row that asks.
    function readAuth() {
        authState = needsAuth(menuSchema) ? appCore.get_module_auth_state(moduleId) : ""
        var states = {}
        for (var a = 0; a < alsoModules.length; a++) {
            var mid = alsoModules[a]
            states[mid] = needsAuth(alsoSchemas[mid]) ? appCore.get_module_auth_state(mid) : ""
        }
        alsoAuthStates = states
    }

    // The page's rows as they are offered now: this menu's, then each other
    // module's under its name as a heading.
    function offeredRows() {
        var filtered = offered(menuSchema, "")
        for (var a = 0; a < alsoModules.length; a++) {
            var rows = offered(alsoSchemas[alsoModules[a]], alsoModules[a])
            if (rows.length > 0)
                filtered = filtered.concat([{ type: "section", label: moduleNames[alsoModules[a]] || alsoModules[a] }], rows)
        }
        return filtered
    }

    // Counted up as a row changes in place (followRows()), so the lines
    // read theirs again: the list keeps its model, its lines and its place.
    property int revision: 0

    // What dims a row may have changed: another row's value, a sign-in, what
    // the server can do. The rows are worked out again, and those that are
    // dimmed or usable otherwise are put in their places, the others and the
    // list left as they are: no line is made again, the list isn't scrolled,
    // the cursor is where it was. The rows are the same rows whatever is
    // dimmed (none is ever hidden); were they not, the list is given the
    // new ones, the cursor kept on its row.
    function followRows() {
        var rows = offeredRows()
        var same = rows.length === schemaItems.length
        for (var i = 0; same && i < rows.length; i++)
            same = rows[i].type === schemaItems[i].type && rows[i].key === schemaItems[i].key
                   && rows[i]._module === schemaItems[i]._module
        if (!same) {
            placeRows(rows, currentKey())
            return
        }
        var changed = false
        for (i = 0; i < rows.length; i++) {
            if (rows[i]._off === schemaItems[i]._off && rows[i]._offBy === schemaItems[i]._offBy)
                continue
            schemaItems[i] = rows[i]
            changed = true
        }
        if (changed)
            revision++
    }

    // The list given its rows, the cursor on the row to keep, else where it
    // was left (navListState), never on a heading.
    function placeRows(filtered, keepId) {
        schemaItems = filtered
        revision++

        if (filtered.length > 0) {
            var restore = (navListState.currentIndex !== undefined) ? navListState.currentIndex : 0
            for (var k = 0; keepId !== undefined && k < filtered.length; k++) {
                if (filtered[k].type !== "section" && rowId(filtered[k]) === keepId) restore = k
            }
            restore = Math.min(restore, filtered.length - 1)
            // Never on a heading.
            while (restore < filtered.length - 1 && filtered[restore].type === "section")
                restore++
            settingsList.currentIndex = restore
            settingsList.show(settingsList.currentIndex)
        }
    }

    // Whether any of these rows wants to know who is signed in: one usable
    // only then, or the module's SIGN IN, which shows it ("account").
    function needsAuth(schema) {
        for (var n = 0; n < schema.length; n++) {
            if (schema[n].requires_auth || schema[n].account)
                return true
        }
        return false
    }
    function signedOut(state) {
        return state === "none" || state === ""
    }
    // Why a row waits for a sign-in: where to sign in, the menu's SIGN IN
    // row ("Sign in first (SIGN IN above)") where it has one.
    function authReason(schema) {
        var row = Array.from(schema || []).filter(function(r) { return r.account })[0]
        return row ? "Sign in first (" + String(row.label || "Sign In").toUpperCase() + " above)"
                   : "Only once signed in"
    }

    // A menu's rows on the page (another module's, `mid`, marked as its), all
    // of them: one a sign-in, a capability or another row's value keeps back
    // is dimmed rather than hidden, the cursor stopping on it and the help
    // line saying why (_off; _offBy, what keeps it back: "auth",
    // "capability", "shown_with" or "shown_unless").
    function offered(schema, mid) {
        var state = mid !== "" ? (alsoAuthStates[mid] || "") : authState
        var caps = dynamicOptions[optionKey(mid, "_capabilities")] || []
        var rows = []
        for (var i = 0; i < schema.length; i++) {
            var item = schema[i]
            var off = "", by = ""
            if (item.requires_auth && signedOut(state)) {
                off = authReason(schema)
                by = "auth"
            } else if (capabilityOf(item) && caps.indexOf(capabilityOf(item).name) < 0) {
                off = capabilityOf(item).reason
                by = "capability"
            } else if (item.shown_with && !shownWith(item.shown_with, mid)) {
                off = shownWithReason(item.shown_with, mid)
                by = "shown_with"
            } else if (item.shown_unless && shownWith(item.shown_unless, mid)) {
                off = shownUnlessReason(item.shown_unless, mid)
                by = "shown_unless"
            }
            var row = mid !== "" ? Object.assign({ _module: mid }, item) : item
            rows.push(off !== "" ? Object.assign({ _off: off, _offBy: by }, row) : row)
        }
        return rows
    }

    // What a row's "requires_capability" asks of the backend, as { name,
    // slot, reason }: the capability, the backend's slot that reports it
    // as the page opens ("" for a backend that reports it of itself, as
    // Jellyfin's mediasegments comes with its choices), and the help line's
    // reason while it isn't there. The manifest names it alone
    // ("mediasegments": "Not offered by the server") or as { "name", "slot",
    // "reason" }, as Arcade's rows that do something only on a Raspberry Pi:
    // { "name": "raspberry_pi", "slot": "machineCapabilities", "reason":
    // "Only on a Raspberry Pi" }.
    function capabilityOf(item) {
        var need = item.requires_capability
        if (!need)
            return null
        if (typeof need === "object")
            return { name: String(need.name), slot: String(need.slot || ""),
                     reason: String(need.reason || "Not offered by the server") }
        return { name: String(need), slot: "", reason: "Not offered by the server" }
    }

    // What a row's "shown_with" waits for, in words: "Only with Screen on
    // Arcade", an on or off one's "Only with Online Play on", several "… or
    // …".
    function shownWithReason(cond, mid) {
        var all = conditions(cond)
        // One condition in its own words ("reason"), as an app setting's
        // has them: where it is changed.
        if (all.length === 1 && all[0].reason)
            return String(all[0].reason)
        var parts = all.map(function(one) { return conditionWords(one, mid) })
        return "Only with " + parts.join(" or ")
    }
    // What a row's "shown_unless" is kept back by, in words: the first of
    // its conditions that holds, in its own words ("reason") where it has
    // them, else "Not with Screen on Arcade".
    function shownUnlessReason(cond, mid) {
        var holding = conditions(cond).filter(function(one) { return shownWith(one, mid) })[0]
        if (!holding)
            return ""
        return holding.reason ? String(holding.reason) : "Not with " + conditionWords(holding, mid)
    }
    // A condition in words: another row's label and the value it waits for,
    // or the theme's part and what it is.
    function conditionWords(one, mid) {
        var value = String(one.value)
        if (one.theme !== undefined)
            return "the theme's " + one.theme + " " + value
        if (one.app !== undefined)
            return one.reason ? String(one.reason) : "the app's " + one.app + " on " + value
        var row = findRow(mid !== "" ? (alsoSchemas[mid] || []) : fullSchema, one.key)
        var label = row ? (row.label || one.key) : one.key
        var lower = value.toLowerCase()
        return lower === "on" || lower === "off" ? label + " " + lower : label + " on " + value
    }

    // The module's whole schema, submenus and all, and this menu's rows, as
    // buildModel() last read them; the other modules' schemas by id.
    property var fullSchema: []
    property var menuSchema: []
    property var alsoSchemas: ({})

    // Whether a row usable only while another of the module's (`mid`, ""
    // for this page's own) has a value (manifest "shown_with": { "key",
    // "value" }), such as the Arcade module's rows for its Arcade screen, can
    // be used now: that row's value as the page shows it, and never while
    // that row can't be used itself. A list of them holds while any holds.
    // A condition may be on the theme in force instead (Settings → Look →
    // Theme, Main.qml's root.theme): { "theme", "value" }, one of its parts
    // and what it is, such as its look for the Arcade screen ("arcade":
    // "orb"). "shown_unless" is the same turned round: its row can't be used
    // while a condition holds (the Arcade screen's List Style in the Orb
    // look, which lays the list out itself). Or on an app setting:
    // { "app", "value", "reason" }, one of the app's keys (app.<key> in
    // config.json) and the value it is saved as, such as Settings → Startup's
    // Start On naming the module ("startup_module": "com.osdos.scripts"),
    // followed as it changes (onAppSettingChanged).
    function shownWith(cond, mid, depth) {
        if (cond.app !== undefined)
            return String(appValue(cond.app)) === String(cond.value)
        if (cond.theme !== undefined) {
            var part = (root.theme || {})[cond.theme]
            return String(part === undefined || part === null ? "" : part) === String(cond.value)
        }
        if (cond.key === undefined)
            return conditions(cond).some(function(one) { return shownWith(one, mid, depth) })
        mid = mid || ""
        var row = findRow(mid !== "" ? (alsoSchemas[mid] || []) : fullSchema, cond.key)
        depth = depth || 0
        if (!row || depth > 8)
            return false
        if (row.shown_with && !shownWith(row.shown_with, mid, depth + 1))
            return false
        if (row.shown_unless && shownWith(row.shown_unless, mid, depth + 1))
            return false
        return String(valueOf(mid !== "" ? Object.assign({ _module: mid }, row) : row)) === String(cond.value)
    }

    // A row's "shown_with" or "shown_unless" as a list of its conditions:
    // one, or a list of them, which from the manifest is a sequence rather
    // than a JS Array.
    function conditions(cond) {
        return !cond ? [] : cond.key !== undefined || cond.theme !== undefined || cond.app !== undefined
                           ? [cond] : Array.from(cond)
    }

    // The app settings the rows' conditions ask for, by key: read once, and
    // as AppCore says one has changed. "" for one not saved.
    property var appValues: ({})
    function appValue(key) {
        if (appValues[key] === undefined) {
            var saved = appCore.get_setting("", key)
            appValues[key] = saved === undefined || saved === null ? "" : saved
        }
        return appValues[key]
    }
    // Whether a row of the page waits on this app setting.
    function followsApp(key) {
        var rows = [menuSchema].concat(alsoModules.map(function(mid) { return alsoSchemas[mid] || [] }))
        return rows.some(function(list) {
            return Array.from(list).some(function(row) {
                return conditions(row.shown_with).concat(conditions(row.shown_unless))
                           .some(function(one) { return one.app === key })
            })
        })
    }

    // A row's value as the page shows it: a toggle's "ON" or "OFF", a list's
    // choice, a slider's 0 to 100, an unset one's default (a dynamic list's
    // first choice).
    function valueOf(item) {
        var saved = savedOf(item)
        if (item.type === "slider") {
            var n = parseInt(saved)
            if (isNaN(n))
                n = item.default !== undefined ? item.default : 100
            return Math.max(0, Math.min(100, n))
        }
        if (item.type === "toggle") {
            if (saved === undefined || saved === null) saved = (item.default === "ON")
            return (saved === true || saved === "ON") ? "ON" : "OFF"
        }
        // A dynamic list's choice, once its choices are in (chosenIndex());
        // until then, what is saved.
        if (item.options_source === "dynamic") {
            var at = chosenIndex(item)
            if (at >= 0)
                return dynamicOptions[rowId(item)][at].id
        }
        if (saved !== undefined && saved !== null && saved !== "")
            return saved
        return item.options_source === "dynamic" ? "" : item.default || ""
    }

    // A list's own choices (manifest "options") as { id, label }: each a
    // string, saved and shown as written, or { "id", "label" }, the label
    // shown over the id saved (Weather's Time per Screen: "1 min" over
    // "60 SEC"), as a dynamic list's are.
    function staticChoices(item) {
        return Array.from(item.options || []).map(function(o) {
            return o !== null && typeof o === "object"
                   ? { id: String(o.id), label: String(o.label !== undefined ? o.label : o.id) }
                   : { id: String(o), label: String(o) }
        })
    }
    // Where a list of its own choices is: the one saved (or its default),
    // -1 where no choice is that.
    function staticIndex(item, choices) {
        var value = String(valueOf(item))
        for (var i = 0; i < choices.length; i++) {
            if (choices[i].id === value)
                return i
        }
        return -1
    }

    // Which of its choices a dynamic list is on, the one rule for what the
    // row shows, what ◄ ► step from and what the rows that go with it follow:
    // the choice saved, by its id; for a row that was a toggle once and is
    // still saved as true or false, the choice that form is now (its `old`),
    // as the module's player takes it (util/PlaybackOptions.h's chosen());
    // with nothing saved, or a choice no longer offered, the one the backend
    // marks as where an install starts from (`default`: true, as Catalog
    // Region's time zone's country), else the row's own default by its id,
    // else the first. -1 while it has no choices.
    function chosenIndex(item) {
        var opts = dynamicOptions[rowId(item)] || []
        var saved = savedOf(item)
        var toggle = typeof saved === "boolean"
        for (var i = 0; i < opts.length; i++) {
            if (toggle ? opts[i].old === saved : opts[i].id === saved)
                return i
        }
        for (i = 0; i < opts.length; i++) {
            if (opts[i].default === true)
                return i
        }
        for (i = 0; item.default !== undefined && i < opts.length; i++) {
            if (opts[i].id === item.default)
                return i
        }
        return opts.length > 0 ? 0 : -1
    }

    // The row with this key, at any depth.
    function findRow(list, key) {
        for (var i = 0; i < list.length; i++) {
            if (list[i].key === key) return list[i]
            var inner = list[i].type === "submenu" ? findRow(list[i].settings || [], key) : null
            if (inner) return inner
        }
        return null
    }

    // Whether a row of this menu is dimmed or not by this key's value, of
    // this page's own module or another's (`mid`).
    function rowsFollow(key, mid) {
        var rows = mid ? (alsoSchemas[mid] || []) : menuSchema
        for (var i = 0; i < rows.length; i++) {
            if (conditions(rows[i].shown_with).concat(conditions(rows[i].shown_unless))
                    .some(function(one) { return one.key === key })) return true
        }
        return false
    }

    // Asks the backend for the choices of the dynamic rows it hasn't been
    // asked for yet (a row a sign-in or a capability no longer keeps back),
    // or of all of them again (a sign-in changes them). A multi-select
    // row's too, for how many of them are on (multiValue()); its own page
    // asks again as it opens. And, once a page, for the capabilities a row
    // waits on whose backend reports them when asked (capabilityOf()'s slot).
    property var askedOptions: ({})
    function requestOptions(again) {
        var called = {}   // (a slot that sends several rows' choices, once)
        for (var i = 0; i < schemaItems.length; i++) {
            var item = schemaItems[i]
            var id = rowId(item)
            var cap = capabilityOf(item)
            var capId = cap && cap.slot !== "" ? optionKey(item._module || "", "_capabilities") + ":" + cap.slot : ""
            if (capId !== "" && !askedOptions[capId]) {
                askedOptions[capId] = true
                appCore.invoke_module_action(moduleOf(item), cap.slot)
            }
            if (item.options_source === "dynamic" && item.options_slot
                && item._offBy !== "auth" && item._offBy !== "capability"
                && (again || (dynamicOptions[id] === undefined && !askedOptions[id]))) {
                askedOptions[id] = true
                var slot = optionKey(item._module || "", item.options_slot)
                if (!called[slot])
                    appCore.invoke_module_action(moduleOf(item), item.options_slot)
                called[slot] = true
            }
        }
    }

    // A backend that sends a row's choices again may have put its value back
    // (a profile switch that failed): the saved value is read again.
    function readAgain(mid, own, key) {
        var saved = appCore.get_setting(mid, key)
        var shown = own === "" ? currentValues : (alsoValues[own] || {})
        if (saved === undefined || savedIn(shown, key) === saved) return
        var values = withSaved(shown, key, saved)
        if (own === "") {
            currentValues = values
        } else {
            var all = Object.assign({}, alsoValues)
            all[own] = values
            alsoValues = all
        }
    }

    // The row the cursor is on (rowId()).
    function currentKey() {
        var item = schemaItems[settingsList.currentIndex]
        return item ? rowId(item) : undefined
    }

    // Rows that show their current value after the dots: a module_view row
    // too where its options_slot sends it (sentValue()).
    function hasValue(item) {
        return item.type === "toggle" || item.type === "list_single" || item.type === "directory_browser"
               || item.type === "text" || item.type === "text_list" || item.type === "multiselect_submenu"
               || !!item.account || sendsValue(item)
    }

    // A module_view row's value, where its page holds it: the label of the
    // one choice its options_slot sends (Arcade's Online Name, the name in
    // force), "" until it has come.
    function sendsValue(item) {
        return item.type === "module_view" && item.options_source === "dynamic" && !!item.options_slot
    }
    function sentChoice(item) {
        return (dynamicOptions[rowId(item)] || [])[0] || {}
    }
    function sentValue(item) {
        var sent = sentChoice(item)
        return sent.label ? String(sent.label) : ""
    }

    // A module_view row that is on or off too ("on_off": true: Arcade's
    // engines), as a module's own row on Settings' pages: ◄ ► turn it, its
    // key saved true or false, and select opens its page (in the two-step
    // layouts ► too, and its page turns it). Its one choice sent says how it
    // stands: label, its value ("On", "45%"); on; note, what more there is to
    // say of it, first on the help line; and ask, where turning it on does
    // something worth a question first (a download): { question, about,
    // verb }.
    function switches(item) {
        return !!item && !item._off && item.type === "module_view" && item.on_off === true
    }
    function switchedOn(item) {
        var sent = sentChoice(item)
        return sent.on !== undefined ? sent.on === true : savedOf(item) === true
    }
    function turnSwitch(item) {
        var on = switchedOn(item)
        var ask = on ? null : sentChoice(item).ask
        if (!ask) {
            store(item, !on)
            return
        }
        asking = { confirm: ask.question, description: ask.about, verb: ask.verb, _turnsOn: item }
        confirmPrompt.open()
    }
    // What is said of a row before its description: why it can't be used
    // now, or a switch's note.
    function firstWords(item) {
        var said = !item ? "" : item._off || (item.on_off === true ? sentChoice(item).note : "") || ""
        return said !== "" ? said + "\n" : ""
    }

    // SIGN IN's value ("account": true, a module_view row): who is signed
    // in, the name its options_slot sends as its one choice (the backend's
    // get_account(), sentValue()), else Signed In; Signed Out while the
    // module's sign-in state says no one is (get_module_auth_state()).
    function accountValue(item) {
        if (signedOut(item._module ? (alsoAuthStates[item._module] || "") : authState))
            return "Signed Out"
        return sentValue(item) || "Signed In"
    }

    // A multi-select row's value: All, None or "3 of 4", its choices on as
    // its page shows them (saved, else as their default says, else on).
    // Before its choices are in, or with none, what is saved can say only
    // how many are off ("2 Off"); with nothing off saved, nothing.
    function multiValue(item) {
        var saved = savedOf(item)
        saved = saved && typeof saved === "object" ? saved : {}
        var opts = dynamicOptions[rowId(item)]
        var choices = opts ? Array.from(opts).filter(function(o) { return !o.heading && o.id !== undefined }) : []
        if (choices.length === 0) {
            var offs = Object.keys(saved).filter(function(id) { return saved[id] === false }).length
            return offs > 0 ? offs + " Off" : ""
        }
        var on = choices.filter(function(o) {
            return saved[o.id] !== undefined ? saved[o.id] === true : o.default !== false
        }).length
        return on === choices.length ? "All" : on === 0 ? "None" : on + " of " + choices.length
    }

    function currentDisplayValue(item) {
        var key = item.key
        var type = item.type

        if (type === "toggle")
            return valueOf(item)

        if (type === "list_single") {
            if (item.options_source === "dynamic") {
                var at = chosenIndex(item)
                return at >= 0 ? dynamicOptions[rowId(item)][at].label : "---"
            }
            // Its choice's name; a value no choice is (saved by an older
            // version) as it is.
            var choices = staticChoices(item)
            var own = staticIndex(item, choices)
            return own >= 0 ? choices[own].label : (valueOf(item) || "---")
        }

        if (type === "directory_browser") {
            var saved = savedOf(item) || ""
            return saved !== "" ? saved : "Default"
        }

        // A line typed on the on-screen keyboard: what was typed, or that
        // something was (a key or a password, "secret", is never shown).
        if (type === "text") {
            var typed = String(savedOf(item) || "")
            return typed === "" ? "Not Set" : item.secret ? "Set" : typed
        }

        // A list of typed lines (its own page): how many there are.
        if (type === "text_list") {
            var lines = savedOf(item)
            var count = lines && lines.length !== undefined && typeof lines !== "string" ? lines.length : 0
            return count === 0 ? "None" : String(count)
        }

        if (type === "multiselect_submenu")
            return multiValue(item)

        if (item.account)
            return accountValue(item)
        if (sendsValue(item))
            return sentValue(item)

        return ""
    }

    // A row's new value, saved in its module and shown. One that couldn't be
    // saved (a full card) leaves the row on what is still saved: false.
    // `soon`, a slider's step: in force at once, and written to config.json
    // once the steps rest or the page is left (AppCore::save_setting_soon()),
    // not at every step with the key held down; should that write fail, the
    // row goes back to what is saved (onSettingsNotSaved).
    function store(item, value, soon) {
        var saved = soon ? appCore.save_setting_soon(moduleOf(item), item.key, value)
                         : appCore.save_setting(moduleOf(item), item.key, value)
        if (!saved)
            return false
        var updated = withSaved(valuesOf(item), item.key, value)
        if (item._module) {
            var all = Object.assign({}, alsoValues)
            all[item._module] = updated
            alsoValues = all
        } else {
            currentValues = updated
        }
        return true
    }

    // Broadcast and Flat Panel (Settings → Look → Menu Layout, Main.qml's
    // twoStep) change a value in two steps, as Settings does there: select
    // on a toggle, a list or a slider starts it (editIndex), ▲ ▼ step it
    // with nothing saved (stepEdit(): editSteps, the value it would take
    // shown, steppedValue()), select saves it through cycleValue(), and back, or
    // the cursor moved by the mouse, leaves it as it was. ◄ ► change nothing
    // there.
    property int editIndex: -1
    property int editSteps: 0
    function stepped(item) {
        return !!item && !item._off && (changes(item) || item.type === "slider")
    }
    function steppedValue(item, steps) {
        if (item.type === "toggle")
            return (valueOf(item) === "ON") === (steps % 2 === 0) ? "ON" : "OFF"
        if (item.type === "slider")
            return Math.max(0, Math.min(100, valueOf(item) + steps * (item.step || 10))) + "%"
        var dynamic = item.options_source === "dynamic"
        var opts = dynamic ? (dynamicOptions[rowId(item)] || []) : staticChoices(item)
        if (opts.length === 0)
            return currentDisplayValue(item)
        var at = dynamic ? chosenIndex(item) : Math.max(0, staticIndex(item, opts))
        return opts[((at + steps) % opts.length + opts.length) % opts.length].label
    }
    // ▲ (1) or ▼ (-1) on the value being changed. A slider's step past an
    // end, which leaves it where it is, isn't counted: the first step back
    // then moves it, as in Settings.
    function stepEdit(direction) {
        var item = schemaItems[editIndex]
        if (item && item.type === "slider"
                && steppedValue(item, editSteps + direction) === steppedValue(item, editSteps))
            return
        editSteps += direction
    }
    function confirmEdit() {
        var index = editIndex, steps = editSteps
        var item = schemaItems[index]
        editIndex = -1
        if (item && steppedValue(item, steps) !== steppedValue(item, 0))
            cycleValue(index, steps)
    }

    // A row's value a step on (1) or back (-1); or, saved from a value
    // changed in two steps, as many steps as it was moved. `soon`, a ◄ ►
    // step: a list's choice is in force at once and written to config.json
    // as a slider's is, once the steps rest or the page is left
    // (AppCore::save_setting_soon()), not at each step, each write synced to
    // the card on the app's thread. Its backend reads it through AppCore,
    // which has what is held; nothing outside the app reads it from the
    // file right after a step.
    function cycleValue(index, direction, soon) {
        var item = schemaItems[index]
        if (!item || item._off) return

        if (switches(item)) {
            if (direction % 2 !== 0)
                turnSwitch(item)
            settingsList.forceLayout()
        } else if (item.type === "toggle") {
            if (direction % 2 !== 0)
                store(item, currentDisplayValue(item) !== "ON")
            settingsList.forceLayout()
        } else if (item.type === "list_single") {
            var opts
            if (item.options_source === "dynamic") {
                opts = dynamicOptions[rowId(item)] || []
                if (opts.length === 0) return
                var curIdx = chosenIndex(item)
                var newIdx = ((curIdx + direction) % opts.length + opts.length) % opts.length
                // A row whose backend acts on it at once (apply_slot: Plex's
                // user and server) is written at once: only a value on the
                // card is acted on, as one that can't be written isn't.
                if (store(item, opts[newIdx].id, soon === true && !item.apply_slot) && item.apply_slot) {
                    appCore.invoke_module_action(moduleOf(item), item.apply_slot)
                }
            } else {
                opts = staticChoices(item)
                if (opts.length === 0) return
                // From the value shown: an unset one shows its default.
                var ci = Math.max(0, staticIndex(item, opts))
                store(item, opts[((ci + direction) % opts.length + opts.length) % opts.length].id, soon === true)
            }
            settingsList.forceLayout()
        } else if (item.type === "slider") {
            // A step toward one end, 10 unless the row says.
            var at = valueOf(item)
            var v = Math.max(0, Math.min(100, at + direction * (item.step || 10)))
            if (v === at) return
            store(item, v, true)
        }
        // The rows that go with this one's value: dimmed or not as it is
        // now, in place.
        if (rowsFollow(item.key, item._module)) {
            followRows()
            requestOptions(false)
        }
    }

    // A line select leads on from, to a page of its own: a submenu's rows, a
    // multi-select's choices, the module's own view, the folder picker. ►
    // opens it too (but one ► turns on: switches()), and its line ends in a
    // ►.
    // A dimmed line (_off) neither opens nor changes.
    function opens(item) {
        return !!item && !item._off && (item.type === "submenu" || item.type === "multiselect_submenu"
                                        || item.type === "module_view" || item.type === "directory_browser"
                                        || item.type === "text" || item.type === "text_list")
    }
    // A line whose value ◄ ► change on it: between a ◄ and a ►.
    function changes(item) {
        return !!item && !item._off && (item.type === "toggle" || item.type === "list_single")
    }

    // An action row (manifest "type": "action"): select calls its slot on
    // the module's backend, and the help line says what became of it until
    // the cursor moves, with Settings' Help Line off too: the row's own
    // words ("done": "Watch Later deleted"), else its label and "done", or
    // that it wasn't done where the backend has no such slot. A row that
    // deletes or signs out carries "confirm", a question asked first in the
    // standard window: Cancel, under the cursor as it opens, then the row's
    // own verb (verbOf()); back is Cancel.
    property string notice: ""
    property var asking: null
    function activateAction(item) {
        notice = ""
        if (!item.confirm) {
            runAction(item)
            return
        }
        asking = item
        confirmPrompt.open()
    }
    // What a question's second answer, and the hint on an action row, say:
    // the row's "verb" ("Delete" for Delete Watch Later), else its label
    // ("Sign Out").
    function verbOf(item) {
        return item ? String(item.verb || item.label || "OK") : ""
    }
    function runAction(item) {
        // A row turned on (turnSwitch()): its value says the rest.
        if (item._turnsOn) {
            store(item._turnsOn, true)
            return
        }
        var called = appCore.invoke_module_action(moduleOf(item), item.action_slot)
        notice = called === false ? "Not done: " + (item.label || item.action_slot) + " isn't offered by the module now"
                                  : item.done ? String(item.done) : (item.label || "") + ": done"
    }

    // Forward dynamicOptionsReady from appCore into our local cache
    Connections {
        target: appCore
        function onDynamicOptionsReady(mid, key, items) {
            var own = mid === moduleSettingsRoot.moduleId ? "" : mid
            if (own !== "" && moduleSettingsRoot.alsoModules.indexOf(mid) < 0) return
            var updated = Object.assign({}, moduleSettingsRoot.dynamicOptions)
            updated[optionKey(own, key)] = items
            moduleSettingsRoot.dynamicOptions = updated
            readAgain(mid, own, key)
            // The rows dimmed or not anew, in place, when the choices decide
            // which can be used: the capabilities (requires_capability) or
            // a row others follow (shown_with).
            if (key === "_capabilities" || rowsFollow(key, own))
                followRows()
            else
                settingsList.forceLayout()
            // The choices of the rows the capabilities no longer keep back.
            if (key === "_capabilities")
                requestOptions(false)
        }
        function onModuleAuthStateChanged(mid) {
            if (mid !== moduleSettingsRoot.moduleId && moduleSettingsRoot.alsoModules.indexOf(mid) < 0) return
            readAuth()
            followRows()
            requestOptions(true)
        }
    }

    // A slider's steps that couldn't be written (a full card): the values
    // read again as saved, the cursor kept on its row.
    Connections {
        target: appCore
        ignoreUnknownSignals: true
        function onSettingsNotSaved() { moduleSettingsRoot.loadSettings(moduleSettingsRoot.currentKey()) }
        // An app setting a row waits on, changed (Settings → Startup's Start
        // On): the rows dimmed or not anew, in place.
        function onAppSettingChanged(key, value) {
            if (!moduleSettingsRoot.followsApp(key))
                return
            moduleSettingsRoot.appValues[key] = value
            moduleSettingsRoot.followRows()
            moduleSettingsRoot.requestOptions(false)
        }
    }

    // A slider's steps wait to be written until they rest: leaving the page
    // writes them at once. AppCore as the page opened, for that: the context
    // property may read null while the view Loader tears down.
    property var core: null
    Component.onDestruction: if (core) core.flush_settings()

    Component.onCompleted: {
        core = appCore
        // Opened on a row (ModuleRouter.openSettings(): a page that names a
        // setting), the cursor on it, by its key, wherever the page puts
        // it among its headings; back on the page, where it was left.
        loadSettings(navListState.currentIndex === undefined && navParams.focusKey ? navParams.focusKey : undefined)
        // Kick off loading dynamic option lists for any dynamic settings
        requestOptions(true)
    }

    AppBar {
        iconSource: "../../assets/images/settings.svg"
        title: "Settings"
        subtitle: moduleSettingsRoot.submenuLabel !== ""
                  ? moduleName + " / " + moduleSettingsRoot.submenuLabel : moduleName
    }

    MenuList {
        id: settingsList
        model: schemaItems
        focus: true

        // The page a line leads to (opens).
        function openRow(item) {
            if (item.type === "multiselect_submenu") {
                var mid = moduleSettingsRoot.moduleOf(item)
                moduleSettingsRoot.navigateTo("views/MultiSelectSettings.qml", {
                    moduleId: mid,
                    moduleName: mid === moduleSettingsRoot.moduleId ? moduleName : (moduleNames[mid] || mid),
                    settingKey: item.key,
                    settingLabel: item.label,
                    help: item.description || ""
                }, { currentIndex: settingsList.currentIndex })
            } else if (item.type === "submenu") {
                moduleSettingsRoot.navigateTo("views/ModuleSettings.qml", {
                    moduleId: moduleSettingsRoot.moduleOf(item),
                    submenu: item.key
                }, { currentIndex: settingsList.currentIndex })
            } else if (item.type === "module_view") {
                // The module itself, which its Root.qml opens on one of its
                // own views by these params, e.g. Netflix's sign-in page; back
                // from it comes back here. Enabled or not.
                moduleSettingsRoot.navigateTo(appCore.module_entry_point(moduleSettingsRoot.moduleOf(item)),
                                              item.params || {},
                                              { currentIndex: settingsList.currentIndex })
            } else if (item.type === "text_list") {
                // A list of typed lines, on a page of its own.
                var owner = moduleSettingsRoot.moduleOf(item)
                moduleSettingsRoot.navigateTo("views/TextListSettings.qml", {
                    moduleId: owner,
                    moduleName: owner === moduleSettingsRoot.moduleId ? moduleName : (moduleNames[owner] || owner),
                    settingKey: item.key,
                    settingLabel: item.label,
                    help: item.description || "",
                    applySlot: item.apply_slot || "",
                    maxLength: item.max_length || 64,
                    maxLines: item.max_lines || 50
                }, { currentIndex: settingsList.currentIndex })
            } else if (item.type === "text") {
                // Typed on the on-screen keyboard, over the page: what is
                // saved to start from, kept on OK, left as it was on back.
                moduleSettingsRoot.typingRow = item
                keyboard.title = item.label || ""
                keyboard.maxLength = item.max_length || 64
                keyboard.masked = !!item.secret
                keyboard.open(String(moduleSettingsRoot.savedOf(item) || ""))
            } else if (item.type === "directory_browser") {
                // Picked on the file picker's tree; "" is the module's own.
                moduleSettingsRoot.navigateTo("views/FilePicker.qml", {
                    moduleId: moduleSettingsRoot.moduleOf(item),
                    settingKey: item.key,
                    currentPath: moduleSettingsRoot.savedOf(item) || "",
                    defaultLabel: "Default Folder",
                    label: item.label
                }, { currentIndex: settingsList.currentIndex })
            }
        }

        // A value being changed in two steps: the cursor stays, ▲ ▼ step
        // the value (▲ on, ▼ back, as in Settings).
        held: moduleSettingsRoot.editIndex >= 0
        onHeldStep: function(delta) { moduleSettingsRoot.stepEdit(-delta) }

        Keys.onLeftPressed: {
            if (root.twoStep) {
                // Flat Panel: ◄ is back, and leaves a value being changed.
                if (root.flatLayout) {
                    if (moduleSettingsRoot.editIndex >= 0)
                        moduleSettingsRoot.editIndex = -1
                    else
                        moduleSettingsRoot.goBack()
                }
                return
            }
            moduleSettingsRoot.cycleValue(currentIndex, -1, true)
        }
        Keys.onRightPressed: {
            var item = schemaItems[currentIndex]
            if (moduleSettingsRoot.editIndex >= 0)
                return
            if (moduleSettingsRoot.opens(item) && (root.twoStep || !moduleSettingsRoot.switches(item)))
                openRow(item)
            else if (!root.twoStep)
                moduleSettingsRoot.cycleValue(currentIndex, 1, true)
        }

        Keys.onReturnPressed: {
            if (moduleSettingsRoot.editIndex >= 0) {
                moduleSettingsRoot.confirmEdit()
                return
            }
            var item = schemaItems[currentIndex]
            if (!item || item._off) return
            if (root.twoStep && moduleSettingsRoot.stepped(item)) {
                moduleSettingsRoot.editSteps = 0
                moduleSettingsRoot.editIndex = currentIndex
                return
            }
            if (item.type === "toggle")
                moduleSettingsRoot.cycleValue(currentIndex, 1)
            else if (moduleSettingsRoot.opens(item))
                openRow(item)
            else if (item.type === "action")
                moduleSettingsRoot.activateAction(item)
        }
        // What an action did is said until the cursor moves on; a value
        // being changed is left as it was.
        onCurrentIndexChanged: {
            moduleSettingsRoot.notice = ""
            moduleSettingsRoot.editIndex = -1
        }

        Keys.onPressed: function(event) {
            if (root.isBack(event)) {
                if (moduleSettingsRoot.editIndex >= 0)
                    moduleSettingsRoot.editIndex = -1
                else
                    moduleSettingsRoot.goBack()
                event.accepted = true
            }
        }

        // Lines read like a camcorder's menu: "DISPLAY······ON", another
        // module's under its name as a heading ("HIGH SCORES ─────"). A line
        // that leads to a page ends in a ►; a toggle's or a list's value,
        // which ◄ ► change, stands between a ◄ and a ►. A slider ("type":
        // "slider") is its label, and the deck's tape bar in whole lines
        // under it, as in Settings: ◄ ► move the ▼ between its ends
        // ("start_text", "end_text"), a "step" at a time; in a monitor
        // layout's frame its line alone, its value a number ("60%").
        delegate: SettingRow {
            id: rowItem
            required property var modelData
            required property int index
            // The row as it is now, read again as one is dimmed or not in
            // place (followRows(), revision): the list's own copy of it
            // (modelData) is as the list was given it.
            readonly property var row: (moduleSettingsRoot.revision, moduleSettingsRoot.schemaItems[index]) || modelData
            width: settingsList.width
            heading: row.type === "section"
            label: row.label || ""
            value: moduleSettingsRoot.editIndex === index
                ? moduleSettingsRoot.steppedValue(row, moduleSettingsRoot.editSteps)
                : moduleSettingsRoot.hasValue(row)
                ? moduleSettingsRoot.currentDisplayValue(row)
                : slider && monitor ? (moduleSettingsRoot.revision, moduleSettingsRoot.valueOf(row)) + "%" : ""
            editing: moduleSettingsRoot.editIndex === index
            opens: moduleSettingsRoot.opens(row)
            changes: moduleSettingsRoot.changes(row)
            dimmed: !!row._off
            selected: settingsList.currentIndex === index
            slider: row.type === "slider"
            barShown: !row._off
            barValue: moduleSettingsRoot.valueOf(row) / 100
            startText: row.start_text || ""
            endText: row.end_text || ""
        }
    }

    // --- HELP TEXT --- (shown when a focused row has a description), on one
    // line that scrolls when it is too long for the box.
    // A dimmed row's says first why it can't be used now.
    // What an action did (notice) in their place, said whatever Settings'
    // Help Line is.
    HelpLine {
        objectName: "helpLine"
        property var currentRow: (moduleSettingsRoot.revision, moduleSettingsRoot.schemaItems[settingsList.currentIndex])
        visible: moduleSettingsRoot.notice !== "" || !!(currentRow && (currentRow.description || currentRow._off))
        always: moduleSettingsRoot.notice !== ""
        text: moduleSettingsRoot.notice !== "" ? moduleSettingsRoot.notice
              : moduleSettingsRoot.firstWords(currentRow) + ((currentRow && currentRow.description) || "")
        // The value on the row, or the one being chosen in the two-step
        // layouts: the line shows the row's first sentence and that value's
        // [ ] alone, as Settings' does.
        value: moduleSettingsRoot.notice !== "" || !currentRow || !moduleSettingsRoot.hasValue(currentRow) ? ""
               : moduleSettingsRoot.switches(currentRow) ? (moduleSettingsRoot.switchedOn(currentRow) ? "On" : "Off")
               : moduleSettingsRoot.editIndex === settingsList.currentIndex
                 ? moduleSettingsRoot.steppedValue(currentRow, moduleSettingsRoot.editSteps)
                 : moduleSettingsRoot.currentDisplayValue(currentRow)
    }

    // The keys that do something on the row under the cursor, and what:
    // ◄ ► change a toggle's, a list's or a slider's value (select, in the
    // two-step layouts, starts that); select or ► opens a line that leads
    // to a page; ◄ ► turn one that is on or off too, as a module's row on
    // Settings' pages, and its hints are that row's; select on an action does
    // it, in its own verb. A dimmed row offers nothing but the way on and the
    // way back.
    function hintParts(item, editing, twoStep) {
        if (editing)
            return ["back:CANCEL", "navigate:CHANGE", "select:CONFIRM"]
        var parts = ["back:BACK", "navigate:NAVIGATE"]
        if (!item || item._off || item.type === "section")
            return parts
        if (stepped(item))
            return parts.concat([twoStep ? "select:CHANGE" : "change:CHANGE"])
        // (NAVIGATE left out, for the room of two.)
        if (switches(item))
            return ["back:BACK", ""].concat(twoStep ? ["select:SETTINGS"] : ["change:ON/OFF", "select:SETTINGS"])
        if (opens(item))
            return parts.concat(["select:OPEN"])
        if (item.type === "action")
            return parts.concat(["select:" + verbOf(item).toUpperCase()])
        return parts
    }

    HintBar {
        id: footer
        objectName: "hintBar"
        property var currentRow: (moduleSettingsRoot.revision, moduleSettingsRoot.schemaItems[settingsList.currentIndex])
        text: root.hintLine(moduleSettingsRoot.hintParts(currentRow, moduleSettingsRoot.editIndex >= 0, root.twoStep))
        // In a monitor's layout, its key guide as Settings' pages word it:
        // the row's own keys (those after back's and the cursor's).
        guide: root.studioLayout || root.broadcastLayout || root.flatLayout
               ? Hints.settingsGuide(root.hints, root.studioLayout ? "studio" : root.broadcastLayout ? "broadcast" : "flat",
                                     moduleSettingsRoot.editIndex >= 0,
                                     moduleSettingsRoot.hintParts(currentRow, false, root.twoStep).slice(2))
               : []
    }

    // An action row's question (its "confirm"), what it does under it, and
    // the answers: Cancel first, under the cursor, then the action's verb.
    // The answer is taken once the window has closed and the list has the
    // keys again; back, or Cancel, does nothing.
    ChoiceOverlay {
        id: confirmPrompt
        objectName: "confirmPrompt"
        anchors.fill: parent
        promptText: moduleSettingsRoot.asking ? String(moduleSettingsRoot.asking.confirm) : ""
        subtitleText: moduleSettingsRoot.asking ? (moduleSettingsRoot.asking.description || "") : ""
        choices: [{ label: "Cancel", action: "cancel" },
                  { label: moduleSettingsRoot.verbOf(moduleSettingsRoot.asking), action: "do" }]
        onActivated: function(action) {
            var item = moduleSettingsRoot.asking
            if (action === "do" && item)
                moduleSettingsRoot.runAction(item)
        }
        onClosed: settingsList.forceActiveFocus()
    }

    // A "text" row's keyboard: an address, a place's name, a key. Upper and
    // lower case as typed, and nothing typed is an answer too (the row unset).
    property var typingRow: null
    OnScreenKeyboard {
        id: keyboard
        objectName: "keyboard"
        anchors.fill: parent
        visible: false
        caseSensitive: true
        allowEmpty: true
        onAccepted: function(text) {
            var item = moduleSettingsRoot.typingRow
            moduleSettingsRoot.typingRow = null
            keyboard.close()
            // A key typed goes no further than the settings.
            keyboard.text = ""
            settingsList.forceActiveFocus()
            if (item && moduleSettingsRoot.store(item, text.trim()) && item.apply_slot)
                appCore.invoke_module_action(moduleSettingsRoot.moduleOf(item), item.apply_slot)
        }
        onCanceled: {
            moduleSettingsRoot.typingRow = null
            keyboard.close()
            keyboard.text = ""
            settingsList.forceActiveFocus()
        }
    }
}
