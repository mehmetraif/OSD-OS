// The on-screen keyboard of the browser OSD/OS opens for Netflix, Prime Video
// and YouTube's sign-in: the menus' own (views/Components/OnScreenKeyboard.qml)
// drawn over the page, for a remote or a pad. web-player.sh puts it in the
// extension it makes for each run, beside settings.js:
//
//   globalThis.osdosKeyboard = { ink, paper, console }
//
// the colours it is drawn in, and whether the browser has the screen to itself
// (no desktop). It also keeps a remote's Home and Search from the browser,
// which would leave the service for a start page of its own.
//
// It opens on a text field as the page or the arrows go to it, and with select
// on one. The arrows move the box, select types what is in it, back closes the
// keyboard and leaves the field as it is. OK goes on to the form's next empty
// field, and from its last is Enter there, which sends the form. A letter
// typed on a real keyboard is the field's, and closes it: from then on it
// stays away until an arrow is pressed.
//
// An air mouse's OK is a left click, wherever its pointer happens to be. With
// the arrows used last that is select all the same: on the key in the box, or
// on what the arrows went to in the page. The pointer has the click once it is
// moved a good way, and the box follows it over the keys.
//
// The field keeps the focus throughout and the letters go into it as typed
// ones do (execCommand), so the page sees them as it sees a keyboard's.
(() => {
    "use strict"

    // Put into a page once, whichever way it came first.
    if (globalThis.osdosKeyboardIsOn)
        return
    globalThis.osdosKeyboardIsOn = true

    const settings = globalThis.osdosKeyboard || {}
    const INK = settings.ink || "#ffffff"
    const PAPER = settings.paper || "#0000aa"

    const TYPES = new Set(["text", "email", "password", "search", "tel", "url", "number"])
    const NUMBERS = new Set(["numeric", "tel", "decimal"])
    // A frame too small to hold the keyboard goes without.
    const MIN_WIDTH = 240
    const MIN_HEIGHT = 200

    const LETTERS = ["abcdefghij", "klmnopqrst", "uvwxyz0123", "456789-'.&"]
    const SIGNS = "@_!?#$%*+="
    const MORE_SIGNS = "/:,;()[]\"\\"
    const MORE_SIGNS_SHIFTED = "/:^`<>{}~|"
    // How far the pointer goes, of the window's width or height, before it is
    // moved on purpose: a hand pressing a remote's buttons moves it as well.
    const STRAY = 0.15

    let field = null            // the field typed into, while the keyboard shows
    let rows = []
    let row = 0
    let col = 0
    let shifted = false
    let revealed = false
    let typist = false          // a real keyboard was typed on last
    let ui = null
    const taken = new Set()     // keys whose press was the keyboard's: their release is too
    let pointing = !settings.console    // the pointer was used last, not the arrows
    let pointer = null          // where it is
    let rest = null             // where it was as an arrow or OK was last pressed
    let clickTaken = false      // a click that was select: the page gets none of it
    let arrowAt = 0             // when an arrow was last pressed
    let reached = null          // what the arrows went to in the page

    // ── The fields ──────────────────────────────────────────────────────────

    function isField(el) {
        return (el instanceof HTMLTextAreaElement || (el instanceof HTMLInputElement && TYPES.has(el.type)))
            && !el.readOnly && !el.disabled
    }

    // What has the focus, in a component's shadow root too.
    function focused() {
        let el = document.activeElement
        while (el) {
            const inside = el.shadowRoot || (globalThis.chrome?.dom?.openOrClosedShadowRoot
                && el instanceof HTMLElement ? chrome.dom.openOrClosedShadowRoot(el) : null)
            if (!inside || !inside.activeElement)
                return el
            el = inside.activeElement
        }
        return null
    }

    function shows(el) {
        const box = el.getBoundingClientRect()
        return box.width > 1 && box.height > 1 && getComputedStyle(el).visibility !== "hidden"
    }

    function nextEmpty(el) {
        if (!el.form)
            return null
        const all = Array.from(el.form.elements)
        return all.slice(all.indexOf(el) + 1).find(other => isField(other) && other.value === "" && shows(other)) || null
    }

    // ── The keys ────────────────────────────────────────────────────────────

    function layout() {
        if (field.type === "tel" || field.type === "number" || NUMBERS.has(field.inputMode)) {
            return [["1", "2", "3", "4", "5"], ["6", "7", "8", "9", "0"],
                    field.type === "tel" ? ["+", "DEL", "OK"] : ["DEL", "OK"]]
        }
        const cased = keys => (shifted ? keys.toUpperCase() : keys).split("")
        return [
            ...LETTERS.map(cased),
            SIGNS.split(""),
            (shifted ? MORE_SIGNS_SHIFTED : MORE_SIGNS).split(""),
            field.type === "password" ? ["SHIFT", "SPACE", "DEL", revealed ? "HIDE" : "SHOW", "OK"]
                                      : ["SHIFT", "SPACE", "DEL", "OK"]
        ]
    }

    // A row up or down, round the ends, the column carried over to a row of
    // another length by its place across the keyboard.
    function step(by) {
        const to = (row + by + rows.length) % rows.length
        const from = rows[row].length
        const across = rows[to].length
        col = from === across ? col : Math.min(across - 1, Math.floor((col + 0.5) * across / from))
        row = to
    }

    function atEnd() {
        // By the selection, as an email's or a number's field has no
        // setSelectionRange().
        document.getSelection()?.modify?.("move", "forward", "documentboundary")
    }

    function type(text) {
        if (focused() !== field)
            field.focus()
        document.execCommand("insertText", false, text)
    }

    // Select on a key. True where the press is the page's: OK on a form's
    // last field, which is Enter there.
    function press(key) {
        switch (key) {
        case "DEL":
            document.execCommand("delete")
            break
        case "SHIFT":
            shifted = !shifted
            break
        case "SHOW":
        case "HIDE":
            revealed = key === "SHOW"
            break
        case "SPACE":
            type(" ")
            break
        case "OK": {
            const next = nextEmpty(field)
            if (field.value !== "" && next) {
                next.focus()
                return false
            }
            const sends = field.value !== "" && !(field instanceof HTMLTextAreaElement)
            hide()
            return sends
        }
        default:
            type(key)
        }
        draw()
        return false
    }

    // OK clicked: no Enter to hand the page.
    function send(el) {
        if (!el.form)
            return
        const button = Array.from(el.form.elements).find(other => other.type === "submit")
        if (!button)
            el.form.requestSubmit()
        else if (!button.disabled)
            button.click()
    }

    // Select by a click, on the key in the box.
    function select() {
        const el = field
        if (press(rows[row][col]))
            send(el)
    }

    // ── Drawing ─────────────────────────────────────────────────────────────

    const STYLE = `
        :host { all: initial !important; position: fixed !important; inset: 0 !important; margin: 0 !important;
                width: 100% !important; height: 100% !important; border: 0 !important; padding: 0 !important;
                background: transparent !important; overflow: visible !important; pointer-events: none !important;
                z-index: 2147483647 !important; display: block !important; }
        :host([hidden]) { display: none !important; }
        .board { position: absolute; left: 0; right: 0; box-sizing: border-box; background: var(--paper);
                 color: var(--ink); font-family: "OSDOS Keyboard", monospace; pointer-events: auto;
                 padding: calc(10 * var(--u)) 12.5% calc(24 * var(--u)); user-select: none; cursor: default;
                 font-size: calc(20 * var(--u)); line-height: calc(26 * var(--u)); }
        .board.top { padding-top: calc(24 * var(--u)); padding-bottom: calc(10 * var(--u)); }
        .line { box-sizing: border-box; height: calc(30 * var(--u)); border: max(1px, var(--u)) solid var(--ink);
                padding: 0 calc(8 * var(--u)); margin-bottom: calc(6 * var(--u)); overflow: hidden;
                display: flex; justify-content: flex-end; }
        .typed { flex: 0 0 auto; margin-right: auto; white-space: pre; }
        .typed::after { content: ""; display: inline-block; width: calc(11 * var(--u)); height: calc(15 * var(--u));
                        margin-left: calc(2 * var(--u)); vertical-align: calc(-1 * var(--u)); background: var(--ink); }
        .blank .typed::after { background: transparent; }
        .row { display: flex; }
        .key { flex: 1 1 0; text-align: center; white-space: pre; }
        .key span { display: inline-block; padding: 0 calc(6 * var(--u)); }
        .key.on span { background: var(--ink); color: var(--paper); }
    `

    function element(name, parent) {
        const el = document.createElement("div")
        el.className = name
        parent.append(el)
        return el
    }

    function make() {
        const host = document.createElement("osdos-keyboard")
        const shadow = host.attachShadow({ mode: "closed" })
        const sheet = new CSSStyleSheet()
        sheet.replaceSync(STYLE)
        shadow.adoptedStyleSheets = [sheet]
        const board = element("board", shadow)
        // A page's own rules on its colours never reach in here.
        board.style.setProperty("--ink", INK)
        board.style.setProperty("--paper", PAPER)
        const typed = element("typed", element("line", board))
        const keys = element("keys", board)
        // The box goes to the key under a pointer moved there, and a click
        // types it, and leaves the field its focus.
        board.addEventListener("pointermove", event => {
            const at = pointing && field && event.target.closest(".key")
            if (!at || (row === Number(at.dataset.row) && col === Number(at.dataset.col)))
                return
            row = Number(at.dataset.row)
            col = Number(at.dataset.col)
            draw()
        })
        for (const name of ["mousedown", "mouseup", "pointerdown", "pointerup"])
            board.addEventListener(name, event => { event.preventDefault(); event.stopPropagation() })
        board.addEventListener("click", event => {
            event.stopPropagation()
            const at = event.target.closest(".key")
            if (!at || !field)
                return
            row = Number(at.dataset.row)
            col = Number(at.dataset.col)
            select()
        })
        // The menus' letters: the page's rules on fonts are for its own.
        if (globalThis.chrome?.runtime?.getURL) {
            fetch(chrome.runtime.getURL("font.ttf"))
                .then(answer => answer.arrayBuffer())
                .then(bytes => new FontFace("OSDOS Keyboard", bytes).load())
                .then(face => document.fonts.add(face))
                .catch(() => {})
        }
        return { host, board, typed, keys, drawn: "", blink: 0 }
    }

    function draw() {
        if (!field)
            return
        rows = layout()
        row = Math.min(row, rows.length - 1)
        col = Math.min(col, rows[row].length - 1)
        const said = JSON.stringify(rows)
        if (said !== ui.drawn) {
            ui.drawn = said
            ui.keys.replaceChildren()
            rows.forEach((keys, r) => {
                const line = element("row", ui.keys)
                keys.forEach((key, c) => {
                    const cell = element("key", line)
                    cell.dataset.row = r
                    cell.dataset.col = c
                    const label = document.createElement("span")
                    label.textContent = key
                    cell.append(label)
                })
            })
        }
        for (const cell of ui.keys.querySelectorAll(".key"))
            cell.classList.toggle("on", Number(cell.dataset.row) === row && Number(cell.dataset.col) === col)
        ui.typed.textContent = field.type === "password" && !revealed ? "*".repeat(field.value.length) : field.value
    }

    // Over the half of the page the field isn't in, the field scrolled clear
    // of it where the page can.
    function place() {
        const unit = Math.min(innerHeight / 480, innerWidth / 640)
        ui.board.style.setProperty("--u", unit + "px")
        let box = field.getBoundingClientRect()
        if (box.top < 0 || box.bottom > innerHeight) {
            field.scrollIntoView({ block: "center", behavior: "instant" })
            box = field.getBoundingClientRect()
        }
        const top = box.top + box.height / 2 > innerHeight / 2
        ui.board.classList.toggle("top", top)
        ui.board.style.top = top ? "0" : "auto"
        ui.board.style.bottom = top ? "auto" : "0"
        const board = ui.board.getBoundingClientRect()
        if (top && box.top < board.bottom)
            scrollBy({ top: box.top - board.bottom - box.height / 2, behavior: "instant" })
        else if (!top && box.bottom > board.top)
            scrollBy({ top: box.bottom - board.top + box.height / 2, behavior: "instant" })
    }

    function show(el) {
        if (innerWidth < MIN_WIDTH || innerHeight < MIN_HEIGHT)
            return
        if (!ui)
            ui = make()
        const again = field === el
        field = el
        if (!again) {
            shifted = false
            revealed = false
            // On text to edit, the box on OK, one select from keeping it.
            rows = layout()
            row = el.value !== "" ? rows.length - 1 : 0
            col = el.value !== "" ? rows[row].length - 1 : 0
            atEnd()
        }
        // Anew each time: a page that draws itself again may have thrown it
        // out, and the top layer keeps the last one shown over the rest.
        if (!ui.host.isConnected)
            document.documentElement.append(ui.host)
        ui.host.hidden = false
        if (ui.host.showPopover) {
            ui.host.popover = "manual"
            if (ui.host.matches(":popover-open"))
                ui.host.hidePopover()
            ui.host.showPopover()
        }
        draw()
        place()
        if (!ui.blink) {
            ui.blink = setInterval(() => {
                ui.board.classList.toggle("blank")
                // The field gone with no word of it, as the page moves on.
                if (field && focused() !== field)
                    hide()
            }, 500)
        }
    }

    function hide() {
        field = null
        if (!ui)
            return
        clearInterval(ui.blink)
        ui.blink = 0
        ui.host.hidden = true
        if (ui.host.hidePopover && ui.host.matches(":popover-open"))
            ui.host.hidePopover()
    }

    // ── What the page and the keys do ───────────────────────────────────────

    function followFocus() {
        const el = focused()
        if (el && isField(el) && !typist)
            show(el)
        else if (field && el !== field)
            hide()
    }

    const ARROWS = { ArrowUp: [-1, 0], ArrowDown: [1, 0], ArrowLeft: [0, -1], ArrowRight: [0, 1] }
    const BACK = new Set(["Escape", "BrowserBack", "GoBack"])
    // What would leave the service for the browser's own pages.
    const LEAVES = new Set(["BrowserHome", "BrowserSearch", "BrowserFavorites"])

    // Whether a press is the keyboard's, and no longer the page's.
    function takes(event) {
        if (LEAVES.has(event.key))
            return true
        const chord = event.ctrlKey || event.altKey || event.metaKey
        const letter = event.key.length === 1 && (!chord || event.getModifierState("AltGraph"))
        const arrow = ARROWS[event.key]
        if (arrow) {
            pointing = false
            rest = pointer
            arrowAt = Date.now()
        }
        if (!field) {
            const el = focused()
            if (arrow)
                typist = false
            if (!el || !isField(el))
                return false
            if (letter)
                typist = true
            if (event.key !== "Enter" || typist || chord)
                return false
            if (!event.repeat)
                show(el)
            return true
        }
        if (letter) {
            typist = true
            hide()
            return false
        }
        if (chord)
            return false
        if (arrow) {
            if (arrow[0])
                step(arrow[0])
            else
                col = (col + arrow[1] + rows[row].length) % rows[row].length
            draw()
            return true
        }
        if (event.key === "Enter")
            return event.repeat || !press(rows[row][col])
        // Backspace deletes in the field itself; with nothing there it is
        // back, as a remote's may be.
        if (BACK.has(event.key) || (event.key === "Backspace" && field.value === "")) {
            if (!event.repeat)
                hide()
            return true
        }
        return false
    }

    function swallow(event) {
        event.preventDefault()
        event.stopImmediatePropagation()
    }

    addEventListener("keydown", event => {
        if (!event.isTrusted)
            return
        if (takes(event)) {
            taken.add(event.code || event.key)
            swallow(event)
        } else {
            taken.delete(event.code || event.key)
        }
    }, true)
    addEventListener("keyup", event => {
        if (event.isTrusted && taken.delete(event.code || event.key))
            swallow(event)
    }, true)

    // The pointer, before the page hears of it.
    function follow(event) {
        pointer = { x: event.clientX, y: event.clientY }
        if (!rest)
            rest = pointer
        if (Math.abs(pointer.x - rest.x) > innerWidth * STRAY || Math.abs(pointer.y - rest.y) > innerHeight * STRAY)
            pointing = true
    }

    // Whether a click is select, with the arrows used last: the box's key
    // typed, else the field with the focus given its keyboard, or what the
    // arrows went to in the page chosen. Where they went to nothing (a
    // player's picture) the click is the page's.
    function clicks(event) {
        if (event.pointerType !== "mouse")
            pointing = true
        if (event.button !== 0 || pointing)
            return false
        if (field) {
            select()
        } else {
            const el = focused()
            if (el && isField(el) && !typist)
                show(el)
            else if (el && el === reached)
                el.click()
            else
                return false
        }
        rest = pointer
        return true
    }

    addEventListener("pointermove", event => {
        if (event.isTrusted)
            follow(event)
    }, true)
    addEventListener("pointerdown", event => {
        if (!event.isTrusted)
            return
        follow(event)
        clickTaken = clicks(event)
        if (clickTaken)
            swallow(event)
    }, true)
    // The rest of a click that was select, up to the next one's start.
    for (const name of ["mousedown", "pointerup", "mouseup", "click", "dblclick"]) {
        addEventListener(name, event => {
            if (event.isTrusted && clickTaken)
                swallow(event)
        }, true)
    }

    // A remote's back that is a mouse's right button (an air mouse's) opens no
    // menu of the browser's.
    if (settings.console)
        addEventListener("contextmenu", swallow, true)

    addEventListener("focusin", () => {
        reached = Date.now() - arrowAt < 500 ? focused() : null
        followFocus()
    }, true)
    addEventListener("focusout", () => setTimeout(followFocus, 0), true)
    addEventListener("input", () => draw(), true)
    // The window takes its size after the page's first moments.
    addEventListener("resize", () => { if (field) place(); else followFocus() })
    addEventListener("load", () => followFocus())
    if (document.readyState !== "loading")
        followFocus()
})()
