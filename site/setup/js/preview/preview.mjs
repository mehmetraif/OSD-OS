// OSD/OS Setup's live preview: the main menu and the Arcade screen as the app
// draws them at 640×480, in the look the form holds, moving as they move on
// the TV: the app's own shaders for the background, the screen and the text
// (shaders/*.frag, on WebGL 2), its selector effects (SelectorFx), its window
// changes as the preview goes from one screen to the other, and a theme's Orb
// look of the Arcade screen in 3D (orb.mjs). With Arcade's Screen on Original,
// its games are the tree OSD/OS has there (tree.mjs). Clicked, it takes the
// remote's keys: ▲ ▼ to move, ◄ ► the Arcade screen's filters (in the tree,
// out of a folder and into it), select on ARCADE to open it (in the Orb look,
// on a game to start it), back to leave it, 5 for a coin. The screen saver
// (saver.mjs) has a tab of its own, and comes up as its row is given a time; a
// key or a click only puts it away. One element, kept as the page draws its form again; update() gives it
// the settings. The landing page shows it too (js/live.mjs), without its tabs
// and its line (options.controls false), driven by key() as a remote would,
// and held still (hold()) for a visitor who asked for less motion.
import { lookOf, partAt, rgbOf, bytesOf, ARCADE, SCREEN_KNOBS, TEXT_KNOBS } from "./look.mjs";
import { el } from "../dom.mjs";
import { Assets } from "./assets.mjs";
import { SelectorFx, FRAME } from "./selector.mjs";
import { SW, SH, PX, fillRect, drawGround, drawMainMenu, monitorFxArea, MENU_PALETTES, mainMenuTop, drawArcade, ARCADE_FILTERS, GAMES, arcadeFilter, arcadeLayout,
         arcadeSelectedRow, screenMoves, KEY_ROWS, lastKeyOf, columnOf } from "./screens.mjs";
import { Tree, gamesTree, treePane, rowWidth, drawTree } from "./tree.mjs";
import { Saver, LOGO, LOGO_HEIGHT } from "./saver.mjs";
import { Renderer } from "./renderer.mjs";
import { OrbLook } from "./orb.mjs";

const TICK = FRAME * 1000;
// The window changes (WindowChange.qml): how long each takes, and how it eases.
const DURATIONS = { Cube: 650, Wave: 900, Drop: 1000, Flames: 1500, Glitch: 700 };
const EASINGS = {
    Wave: t => t,
    Flames: t => t,
    Glitch: t => t,
    Drop: t => 1 - (1 - t) * (1 - t),
    other: t => t < 0.5 ? 2 * t * t : 1 - 2 * (1 - t) * (1 - t),
};
// One face of the cube as it turns (WindowChange.qml's cubeMatrix()), column after
// column as WebGL takes a matrix.
function cubeMatrix(isNew, progress, direction) {
    const across = direction < 2;
    const w = across ? SW : SH, h = w / 2;
    const turn = progress * Math.PI / 2, c = Math.cos(turn), s = Math.sin(turn);
    let a, b, z, e;
    if (!isNew) {
        a = c; b = h - h * c - h * s; z = -s; e = h + h * s - h * c;
    } else {
        a = s; b = h + h * c - h * s; z = c; e = h - h * s - h * c;
    }
    if (direction % 2 === 1) {
        b = w - a * w - b;
        e = z * w + e;
        z = -z;
    }
    const d = 2.5 * w, cx = SW / 2, cy = SH / 2;
    const rows = across
        ? [[a + cx * z / d, 0, 0, b + cx * e / d], [cy * z / d, 1, 0, cy * e / d], [0, 0, 0, 0], [z / d, 0, 0, 1 + e / d]]
        : [[1, cx * z / d, 0, cx * e / d], [0, a + cy * z / d, 0, b + cy * e / d], [0, 0, 0, 0], [0, z / d, 0, 1 + e / d]];
    const out = new Float32Array(16);
    for (let row = 0; row < 4; ++row)
        for (let col = 0; col < 4; ++col)
            out[col * 4 + row] = rows[row][col];
    return out;
}
// Whether a face is turned towards the eye (WindowChange.qml's facing()).
const facing = (isNew, progress) => (isNew ? Math.sin : Math.cos)(progress * Math.PI / 2) * (2 * 2.5 + 1) > 1;

export class Preview {
    // looks: schema.json's; base: where the page's files are.
    constructor(looks, base = "", options = {}) {
        this.looks = looks;
        this.base = base;
        this.look = null;
        this.settings = null;
        // The Orb look's scene, made once a theme with it is shown; given up
        // where its shaders can't be used (the Arcade screen's own is drawn
        // then, as the app draws it without Qt Quick 3D).
        this.orb = null;
        this.orbFailed = false;
        this.orbShown = false;
        this.home = "main";
        this.screen = "main";
        this.main = { index: 0, top: 0, since: 0 };
        this.arcade = { filter: 0, selected: 0, wheelTop: 0, credits: 0, since: 0,
                        words: "", typing: false, keysRow: 0, keysCol: 0 };
        // The Arcade module's tree (Original), and whether it is on its way
        // somewhere: it is drawn at every frame then.
        this.tree = null;
        this.sliding = false;
        // The screen saver, over whichever screen is shown.
        this.saver = null;
        this.fxTime = 0;
        this.change = null;
        // Drawn again from scratch at the next frame: the ground and the view.
        this.dirty = true;
        this.selectors = { back: new SelectorFx(SW / PX, SH / PX), front: new SelectorFx(SW / PX, SH / PX) };

        this.canvas = el("canvas", { width: SW, height: SH, tabindex: "0", class: "screen",
                                     "aria-label": "OSD/OS as it will look, live: click it, then use the arrow keys, Enter and Escape" });
        this.tabs = {};
        const tabRow = el("div", { class: "tabs", role: "tablist", "aria-label": "Preview" });
        for (const [screen, label] of [["main", "Main Menu"], ["arcade", "Arcade"], ["saver", "Screen Saver"]]) {
            this.tabs[screen] = el("button", { type: "button", role: "tab", class: "tab", id: `preview-${screen}`,
                                               onclick: () => screen === "saver" ? this.save(true) : this.go(screen) }, label);
            tabRow.append(this.tabs[screen]);
        }
        this.caption = el("figcaption", {});
        this.element = options.controls === false ? el("div", { class: "preview bare" }, this.canvas)
                                                  : el("figure", { class: "preview" }, tabRow, this.canvas, this.caption);
        // Held: the picture as it is, nothing on it moving.
        this.held = false;

        this.groundCanvas = el("canvas", { width: SW, height: SH });
        // A monitor layout's frame's ground, under its own background effect
        // and over the screen's.
        this.frameCanvas = el("canvas", { width: SW, height: SH });
        this.contentCanvas = el("canvas", { width: SW, height: SH });
        this.assets = new Assets(base, () => this.redraw());
        // Everything with the deck's letters once they are in.
        if (document.fonts)
            document.fonts.load(`24px "VCR OSD Mono"`).then(() => { this.fitTree(); this.redraw(); }, () => {});

        this.renderer = null;
        this.flat = null;
        try {
            this.renderer = new Renderer(this.canvas, SW, SH, {});
        } catch {
            this.flat = this.canvas.getContext("2d");
        }
        if (this.renderer) {
            Promise.all(looks.shaders.map(name => fetch(`${base}shaders/${name}.frag`)
                .then(r => r.ok ? r.text() : "").then(text => [name, text], () => [name, ""])))
                .then(list => {
                    this.renderer.sources = Object.fromEntries(list.filter(([, text]) => text));
                    this.redraw();
                });
            // The GPU reset: nothing drawn until it is back, then all of it
            // made again.
            this.lost = false;
            this.canvas.addEventListener("webglcontextlost", e => {
                e.preventDefault();
                this.lost = true;
                this.change = null;
            });
            this.canvas.addEventListener("webglcontextrestored", () => {
                this.renderer = new Renderer(this.canvas, SW, SH, this.renderer.sources);
                this.orb = null;
                this.orbShown = false;
                this.lost = false;
                this.redraw();
            });
        }

        this.canvas.addEventListener("keydown", e => this.key(e));
        this.canvas.addEventListener("click", () => this.save(false));
        this.visible = true;
        if ("IntersectionObserver" in window) {
            new IntersectionObserver(entries => {
                this.visible = entries[entries.length - 1].isIntersecting;
                this.wake();
            }).observe(this.element);
        }
        document.addEventListener("visibilitychange", () => this.wake());
        // The next frame asked for: one at a time.
        this.frameId = null;
        this.wake();
    }

    // The settings the form holds (look.mjs's), and the screen OSD/OS opens
    // on with them: the Arcade screen when it starts on the Arcade module.
    update(settings) {
        // The Arcade screen's rows before: a game keeps its row on the wheel
        // as their number changes (ArcadeScreen.qml's onPerPageChanged).
        const old = this.look, saved = this.settings;
        const before = this.look && arcadeLayout(this.look);
        const row = before ? arcadeSelectedRow(before, arcadeFilter(this.arcade), this.arcade) : 0;
        this.settings = settings;
        this.look = lookOf(this.looks, settings);
        // The Orb look where WebGL 2 draws it.
        if (this.look.orb && (!this.renderer || this.orbFailed))
            this.look.orb = false;
        const after = arcadeLayout(this.look);
        if (before && after.wheel && (after.perPage !== before.perPage || !before.wheel))
            this.placeWheel(Math.min(row, after.perPage - 1));
        // The screen saver as its row is given a time, away again as another
        // row is changed: what that changes is under it.
        this.tabs.saver.hidden = !this.look.saverAfter;
        const others = held => JSON.stringify({ ...held, app: { ...held.app, screensaver_timeout: "" } });
        if (saved && settings.app.screensaver_timeout !== saved.app.screensaver_timeout)
            this.saver = this.look.saverAfter ? this.saver || new Saver() : null;
        else if (saved && this.saver && others(saved) !== others(settings))
            this.saver = null;
        const home = settings.app.startup_module === ARCADE ? "arcade" : "main";
        if (home !== this.home) {
            this.home = home;
            this.show(home);
        } else if (this.screen === "arcade" && old && old.arcade.original !== this.look.arcade.original) {
            this.show("arcade");
        }
        this.fitTree();
        this.main.index = Math.min(this.main.index, Math.max(0, this.look.menu.length - 1));
        this.main.top = mainMenuTop(this.look, this.main.index, this.main.top);
        // As Main.qml has its two: the rainbow behind the view, the rest in
        // front.
        const { back, front } = this.selectors;
        back.setEffect(this.look.selector === "Rainbow" ? "Rainbow" : "");
        front.setEffect(this.look.selector !== "Rainbow" ? this.look.selector : "");
        this.colourSelectors();
        this.markTabs();
        this.redraw();
    }

    redraw() {
        this.dirty = true;
        this.wake();
    }

    // The two colours the menus are drawn in (Main.qml's primaryColor and
    // surfaceColor): the scheme's, or in a monitor layout's frame, which
    // the main menu is in, the layout's text and ground; and the text
    // effect's second two (frameInk, framePaper), Studio Monitor's
    // lettering on its blue there, else the same two again.
    menuColours() {
        const look = this.look;
        const pal = this.screen === "main" ? MENU_PALETTES[look.menuLayout] : null;
        const ink = pal ? pal.ink : look.primary, paper = pal ? pal.ground : look.surface;
        const studio = pal && look.menuLayout === "Studio Monitor";
        return { ink, paper, frameInk: studio ? pal.soft : ink, framePaper: studio ? pal.accent : paper };
    }
    // The selectors' colours, the menus': the box's colour, and its
    // background's for what passes over the box.
    colourSelectors() {
        const { ink, paper } = this.menuColours();
        this.selectors.back.ink = this.selectors.front.ink = bytesOf(ink);
        this.selectors.front.paper = bytesOf(paper);
    }

    // Held still, or let go: drawn once more either way.
    hold(held) {
        this.held = held;
        this.redraw();
    }

    // The tab of what is shown, and the line under it.
    markTabs() {
        const shown = this.saver ? "saver" : this.screen;
        for (const [screen, tab] of Object.entries(this.tabs)) {
            tab.classList.toggle("chosen", screen === shown);
            tab.setAttribute("aria-selected", String(screen === shown));
        }
        if (!this.settings)
            return;
        const theme = this.looks.themes[this.settings.app.osd_theme];
        const minutes = this.look.saverAfter / 60;
        this.caption.textContent = this.saver
            ? `The screen saver, as it comes up after ${minutes} ${minutes === 1 ? "minute" : "minutes"} without a key. `
              + "Click it or press a key to put it away."
            : `${theme ? theme.name : "No theme, OSD/OS's own look"}, live at 640×480`
              + (this.flat ? " without its effects: this browser has no WebGL 2" : " with OSD/OS's own effects")
              + ". Click it, then ▲ ▼ ◄ ►, Enter and Esc, as on the remote; 5 is a coin.";
    }

    // The screen saver up, or put away.
    save(up) {
        if (up === !!this.saver || !this.look)
            return;
        this.saver = up ? new Saver() : null;
        this.change = null;
        this.markTabs();
        this.redraw();
    }

    // A screen at once, as it is when OSD/OS opens on it.
    show(screen) {
        this.screen = screen;
        this.change = null;
        if (this.look)
            this.colourSelectors();
        if (screen === "arcade")
            this.openArcade();
        this.markTabs();
        this.redraw();
    }

    // The Arcade module opened: its first filter with games (Start Filter's
    // if it has any), on its first game, in the wheel's top row; no credits,
    // and Search with no words. With Original, the tree at its top.
    openArcade() {
        this.tree = null;
        this.fitTree();
        const start = ARCADE_FILTERS.findIndex(f => f.id === this.look.arcade.startFilter);
        const now = performance.now();
        this.arcade = { filter: Math.max(0, start), selected: 0, wheelTop: 0, credits: 0, since: now,
                        words: "", typing: false, keysRow: 0, keysCol: 0 };
        this.placeWheel(0);
        if (this.orb)
            this.orb.open(now);
    }
    // Original's tree for the settings there are, laid out again in the
    // letters and the room there are; the folders open in it stay open.
    fitTree() {
        if (!this.look || !this.look.arcade.original || this.screen !== "arcade")
            return;
        const layout = [gamesTree(GAMES, this.look.arcade), rowWidth(this.contentCanvas.getContext("2d")), treePane(this.look)];
        if (this.tree)
            this.tree.fit(...layout, performance.now());
        else
            this.tree = new Tree(...layout, performance.now());
    }
    placeWheel(row) {
        const L = arcadeLayout(this.look);
        const count = arcadeFilter(this.arcade).games.length;
        this.arcade.wheelTop = count >= L.perPage ? ((this.arcade.selected - row) % count + count) % count : 0;
    }
    // ◄ ►: the next filter round, on its first game, at the top of the list
    // (on the wheel, in its top row); Search on its own row
    // (ArcadeScreen.qml's cycle()). In the Orb look, a nudge across.
    cycle(delta) {
        const a = this.arcade;
        a.filter = (a.filter + delta + ARCADE_FILTERS.length) % ARCADE_FILTERS.length;
        a.selected = 0;
        this.placeWheel(0);
        a.since = performance.now();
        if (this.orbOn())
            this.orb.nudge(delta, 0);
    }
    // Whether the Orb look draws the Arcade screen now.
    orbOn() {
        return this.screen === "arcade" && !!this.look && this.look.orb && !!this.orb && this.orb.ready;
    }
    // Search: its keys handed the keys, at the left end of their row, or
    // with a letter typed on a keyboard (the box then on OK); the list for
    // what is typed, on Search's own row; OK down to the first game found.
    enterKeys(typed) {
        const a = this.arcade;
        a.typing = true;
        a.keysCol = 0;
        if (typed)
            this.typeIn(typed);
    }
    typeIn(typed) {
        const a = this.arcade;
        if (a.words.length < 40)
            this.searchFor(a.words + typed.toUpperCase());
        a.keysRow = KEY_ROWS.length - 1;
        a.keysCol = KEY_ROWS[a.keysRow].length - 1;
    }
    searchFor(words) {
        const a = this.arcade;
        a.words = words;
        a.selected = 0;
        this.placeWheel(0);
        a.since = performance.now();
    }
    pressKey(key, L) {
        const a = this.arcade;
        if (key === "OK") {
            a.typing = false;
            if (arcadeFilter(a).games.length > 1) {
                a.selected = 1;
                this.placeWheel(Math.min(1, L.perPage - 1));
            }
        } else if (key === "DEL") {
            this.searchFor(a.words.slice(0, -1));
        } else if (a.words.length < 40) {
            this.searchFor(a.words + (key === "SPACE" ? " " : key));
        }
    }
    // Search's keys while they have the keys (OnScreenKeyboard): the arrows
    // from key to key, ◄ ► pressed at a row's end round the filters (not
    // while held), select types, back returns to the list.
    keysKey(e, L) {
        const a = this.arcade;
        const last = KEY_ROWS.length - 1;
        if (e.key === "ArrowUp" || e.key === "ArrowDown") {
            const down = e.key === "ArrowDown";
            const col = down && a.keysRow === last - 1 ? lastKeyOf(a.keysCol)
                      : !down && a.keysRow === last ? columnOf(a.keysCol) : a.keysCol;
            a.keysRow = (a.keysRow + (down ? 1 : -1) + KEY_ROWS.length) % KEY_ROWS.length;
            a.keysCol = Math.max(0, Math.min(KEY_ROWS[a.keysRow].length - 1, col));
        } else if (e.key === "ArrowLeft" || e.key === "ArrowRight") {
            const step = e.key === "ArrowLeft" ? -1 : 1;
            if (a.keysCol === (step < 0 ? 0 : KEY_ROWS[a.keysRow].length - 1)) {
                if (!e.repeat) {
                    a.typing = false;
                    this.cycle(step);
                }
            } else {
                a.keysCol += step;
            }
        } else if (e.key === "Enter") {
            this.pressKey(KEY_ROWS[a.keysRow][a.keysCol], L);
        } else if (e.key === "Escape") {
            a.typing = false;
        } else if (e.key === "Backspace") {
            this.pressKey("DEL", L);
        } else if (e.key.length === 1 && e.key > " ") {
            this.typeIn(e.key);
        } else {
            return false;
        }
        return true;
    }

    // To the other screen as the app changes windows: the face as it was
    // caught, then the transition in force (none: at once).
    go(screen) {
        this.save(false);
        if (screen === this.screen || !this.look)
            return;
        const kind = this.look.transition;
        if (kind && this.renderer && !this.lost) {
            const usable = !(kind in this.looks.transitionShaders)
                || this.renderer.shader(this.looks.transitionShaders[kind]);
            const r = this.renderer;
            r.bindTarget(r.targets.last);
            r.clear([0, 0, 0, 0]);
            r.draw(r.blit, r.targets.last, { blend: false, textures: { source: r.targets.face.texture } });
            this.change = { kind: usable ? kind : "Fade", start: performance.now(), direction: Math.floor(Math.random() * 4) };
        }
        this.screen = screen;
        if (screen === "arcade")
            this.openArcade();
        else
            this.main.since = performance.now();
        this.markTabs();
        this.redraw();
    }

    key(e) {
        if (!this.look)
            return;
        const now = performance.now();
        if (this.saver) {
            // Spent on putting it away; Tab, on to the next line of the
            // page, and a key held with another are not the remote's.
            if (["Tab", "Shift", "Control", "Alt", "Meta"].includes(e.key) || e.ctrlKey || e.altKey || e.metaKey)
                return;
            this.save(false);
        } else if (this.screen === "main") {
            const rows = this.look.menu;
            if (e.key === "ArrowUp" || e.key === "ArrowDown") {
                if (rows.length) {
                    this.main.index = (this.main.index + (e.key === "ArrowUp" ? rows.length - 1 : 1)) % rows.length;
                    this.main.top = mainMenuTop(this.look, this.main.index, this.main.top);
                    this.main.since = now;
                }
            } else if (e.key === "Enter") {
                if (rows[this.main.index] && rows[this.main.index].id === ARCADE)
                    this.go("arcade");
            } else {
                return;
            }
        } else if (this.look.arcade.original) {
            const taken = this.tree.key(e.key, now);
            if (!taken)
                return;
            if (taken === "leave")
                this.go("main");
        } else {
            const a = this.arcade;
            const L = arcadeLayout(this.look);
            const filter = arcadeFilter(a);
            const count = filter.games.length;
            const onSearch = filter.id === "search";
            const chosen = filter.games[a.selected];
            const orb = this.orbOn() ? this.orb : null;
            if (orb && orb.launching) {
                // A game starting, the camera going into the orb: no key
                // counts.
            } else if (a.typing) {
                if (!this.keysKey(e, L))
                    return;
            } else if (e.key === "ArrowUp" || e.key === "ArrowDown") {
                const delta = e.key === "ArrowUp" ? -1 : 1;
                const row = arcadeSelectedRow(L, filter, a) + delta;
                if (L.wheel && count >= L.perPage && (row < 0 || row >= L.perPage))
                    a.wheelTop = (a.wheelTop + delta + count) % count;
                a.selected = (a.selected + delta + count) % count;
                a.since = now;
                if (orb)
                    orb.nudge(0, delta);
            } else if (e.key === "ArrowRight" && onSearch) {
                // On Search, its keys lie to the right.
                this.enterKeys("");
            } else if (e.key === "ArrowLeft" || e.key === "ArrowRight") {
                this.cycle(e.key === "ArrowLeft" ? -1 : 1);
            } else if (e.key === "Enter" && onSearch && chosen.search) {
                this.enterKeys("");
            } else if (e.key === "Enter" && orb && chosen && !chosen.search) {
                // The Orb look starts a game: the panels swing out and the
                // camera goes into the orb, and the list is back after it.
                orb.launch(now);
            } else if (e.key === "5") {
                // A coin, where the credits are shown: not over Search's keys.
                if (!onSearch)
                    a.credits = Math.min(9, a.credits + 1);
            } else if (e.key === "Escape" || e.key === "Backspace") {
                this.go("main");
            } else if (onSearch && e.key.length === 1 && e.key > " ") {
                this.enterKeys(e.key);
            } else {
                return;
            }
        }
        e.preventDefault();
        this.redraw();
    }

    // Running while it can be seen; held, only until what changed is drawn.
    wake() {
        const run = this.visible && document.visibilityState !== "hidden" && !!this.look
            && (!this.held || this.dirty || !!this.change);
        if (run && this.frameId === null) {
            this.lastTick = performance.now();
            this.frameId = requestAnimationFrame(t => this.frame(t));
        } else if (!run && this.frameId !== null) {
            cancelAnimationFrame(this.frameId);
            this.frameId = null;
        }
    }

    frame(now) {
        this.frameId = requestAnimationFrame(t => this.frame(t));
        if (this.held) {
            if (!this.lost && (this.dirty || this.change))
                this.draw(now);
            this.wake();
            return;
        }
        // The app's clock: a tick every 33 ms, the effects' time with it
        // while one of them moves, and the selectors a frame on each.
        if (now - this.lastTick > 1000)
            this.lastTick = now - TICK;
        let ticked = false, selected = false;
        while (now - this.lastTick >= TICK) {
            this.lastTick += TICK;
            ticked = true;
            // Without WebGL 2 there are no effects and no selectors to move.
            if (this.flat)
                continue;
            if (this.moving())
                this.fxTime = (this.fxTime + FRAME) % 3600;
            // A selector's new frame, the last one it clears too.
            for (const fx of Object.values(this.selectors))
                selected = (fx.kind ? fx.tick(this.box) : fx.stop()) || selected;
        }
        // Drawn again while anything on it moves, or once anything changed;
        // the Orb look, the tree on its way and the screen saver at every
        // frame, as the app draws them.
        const effects = !this.flat && this.moving();
        if (!this.lost && (this.dirty || this.change || this.saver || this.sliding || this.orbOn()
                           || (ticked && (effects || selected || this.screenMoving))))
            this.draw(now);
    }

    // The Orb look's scene, made the first time a theme with it is shown.
    orbLook() {
        if (!this.orb && this.renderer && !this.orbFailed) {
            this.orb = new OrbLook(this.renderer, this.base, failed => {
                if (!failed) {
                    this.redraw();
                    return;
                }
                this.orbFailed = true;
                this.orb = null;
                if (this.settings)
                    this.update(this.settings);
            });
        }
        return this.orb;
    }

    // Whether the effects' time runs (Main.qml's fxMoving).
    moving() {
        const look = this.look;
        return !!look.background || (this.shaded()
            && (look.screen.noise > 0 || look.text.rainbow > 0 || look.text.shimmer > 0 || look.text.flicker > 0));
    }
    shaded() {
        const look = this.look;
        return SCREEN_KNOBS.some(k => look.screen[k] > 0) || TEXT_KNOBS.some(k => look.text[k] > 0);
    }

    draw(now) {
        const look = this.look;
        if (this.saver) {
            this.drawSaver(now);
            return;
        }
        const fresh = this.dirty;
        if (fresh) {
            const ctx = this.groundCanvas.getContext("2d");
            ctx.clearRect(0, 0, SW, SH);
            this.area = drawGround(ctx, look, this.assets);
            this.dirty = false;
        }
        // The Orb look's scene, opened as it is first shown; its help line
        // and status icons go as its panels swing out for a game.
        const orb = this.screen === "arcade" && look.orb && !this.flat ? this.orbLook() : null;
        const scene = orb && orb.ready;
        if (scene && !this.orbShown)
            orb.open(now);
        this.orbShown = !!scene;
        const going = scene ? orb.swing : 0;
        // The view, drawn again only when it changed or moves.
        const redrawn = fresh || this.screenMoving || this.sliding || going !== this.drawnGoing;
        if (redrawn) {
            const ctx = this.contentCanvas.getContext("2d");
            ctx.clearRect(0, 0, SW, SH);
            const frameCtx = this.frameCanvas.getContext("2d");
            frameCtx.clearRect(0, 0, SW, SH);
            this.drawnGoing = going;
            let box;
            this.sliding = false;
            if (this.screen === "main")
                box = drawMainMenu(ctx, look, this.assets, this.main, now, frameCtx);
            else if (look.arcade.original)
                ({ box, sliding: this.sliding } = drawTree(ctx, look, this.assets, this.tree, now, this.held));
            else
                box = drawArcade(ctx, look, this.assets, this.arcade, now, going);
            this.frameArea = this.screen === "main" ? monitorFxArea(look) : null;
            this.screenMoving = screenMoves();
            this.box = box ? { x: box.x / PX, y: box.y / PX, w: box.w / PX, h: box.h / PX } : null;
        }

        if (this.flat) {
            this.flat.clearRect(0, 0, SW, SH);
            this.flat.drawImage(this.groundCanvas, 0, 0);
            this.flat.drawImage(this.frameCanvas, 0, 0);
            this.flat.drawImage(this.contentCanvas, 0, 0);
            return;
        }
        const r = this.renderer;
        const T = r.targets;
        // The scheme's two, the screen's own ground's, and the two the menus
        // are drawn in (the layout's in a monitor layout's frame).
        const schemeInk = [...rgbOf(look.primary), 1], schemePaper = [...rgbOf(look.surface), 1];
        const colours = this.menuColours();
        const ink = [...rgbOf(colours.ink), 1], paper = [...rgbOf(colours.paper), 1];
        if (fresh)
            r.upload("ground", this.groundCanvas, SW, SH, r.gl.NEAREST);
        const content = redrawn ? r.upload("content", this.contentCanvas, SW, SH, r.gl.NEAREST) : r.textures.content;
        const frame = !this.frameArea ? null
                    : redrawn ? r.upload("frame", this.frameCanvas, SW, SH, r.gl.NEAREST) : r.textures.frame;

        // The window's face: its ground, the background effect over it in art
        // pixels (and a monitor layout's frame's ground with its own), the Orb
        // look's scene, the rainbow behind the view, the view, the other
        // selectors.
        r.bindTarget(T.face);
        r.clear([0, 0, 0, 0]);
        r.copy(r.textures.ground, T.face);
        // The background effect, or the Demo's part there is now, with the
        // picture the clouds and the seas are made of once it is in.
        const parts = look.backgroundFx.parts;
        const part = parts ? partAt(parts, this.fxTime) : null;
        const effect = part ? parts[part.index] : look.backgroundFx;
        const bg = look.background && r.shader(effect.shader);
        const noise = bg && bg.uniforms.has("noiseMap") ? this.assets.image("shaders/fx-noise.png") : null;
        if (noise && !r.textures.fxNoise)
            r.upload("fxNoise", noise, 0, 0, r.gl.LINEAR, r.gl.REPEAT);
        const code = bg && bg.uniforms.has("codeMap") ? this.assets.image("shaders/fx-code.png") : null;
        if (code && !r.textures.fxCode)
            r.upload("fxCode", code, 0, 0, r.gl.LINEAR);
        // The background effect in `area` of the face, in two colours, drawn
        // through `target` (T's by its name), at its art pixels.
        const background = (name, area, fxInk, fxPaper) => {
            const cols = Math.ceil(area.w / PX), rows = Math.ceil(area.h / PX);
            if (!T[name] || T[name].width !== cols || T[name].height !== rows)
                T[name] = r.target(cols, rows, r.gl.NEAREST);
            r.bindTarget(T[name]);
            r.clear([0, 0, 0, 0]);
            r.draw(bg, T[name], { blend: false, uniforms: { size: [cols, rows], origin: [Math.round(area.x / PX), Math.round(area.y / PX)],
                                                             stage: [SW / PX, SH / PX], time: this.fxTime, ink: fxInk, paper: fxPaper,
                                                             look: effect.look || 0, clock: part ? part.clock : this.fxTime,
                                                             span: effect.span || 0 },
                                          textures: { noiseMap: r.textures.fxNoise, codeMap: r.textures.fxCode } });
            r.copy(T[name].texture, T.face, [area.x, area.y, cols * PX, rows * PX]);
        };
        if (bg)
            background("bg", this.area, schemeInk, schemePaper);
        if (frame) {
            r.copy(frame, T.face);
            if (bg)
                background("frameBg", this.frameArea, ink, paper);
        }
        if (scene)
            r.copy(orb.render(look, this.arcade, now), T.face, null, { opacity: orb.opacity(now) });
        const selectorFrame = (name, fx) => fx.kind && !fx.blank ? r.upload(name, fx.frame, SW / PX, SH / PX, r.gl.NEAREST) : null;
        const back = selectorFrame("selectorBack", this.selectors.back);
        if (back)
            r.copy(back, T.face);
        r.copy(content, T.face);
        const front = selectorFrame("selectorFront", this.selectors.front);
        if (front)
            r.copy(front, T.face);

        // The screen: the window, or a window change playing out.
        r.bindTarget(T.screen);
        r.clear([...rgbOf(look.windowColor), 1]);
        const change = this.change;
        let progress = 1;
        if (change) {
            const t = Math.min(1, (now - change.start) / (DURATIONS[change.kind] || 480));
            progress = (EASINGS[change.kind] || EASINGS.other)(t);
            if (t >= 1)
                this.change = null;
        }
        if (!this.change) {
            r.copy(T.face.texture, T.screen);
        } else if (change.kind === "Fade") {
            r.copy(T.face.texture, T.screen);
            r.copy(T.last.texture, T.screen, null, { opacity: 1 - progress });
        } else if (change.kind === "Cube") {
            r.clear([0, 0, 0, 1]);
            if (facing(false, progress))
                r.copy(T.last.texture, T.screen, null, { transform: cubeMatrix(false, progress, change.direction) });
            if (facing(true, progress))
                r.copy(T.face.texture, T.screen, null, { transform: cubeMatrix(true, progress, change.direction) });
        } else {
            if (change.kind === "Ripple")
                r.clear([0, 0, 0, 1]);
            r.draw(r.shader(this.looks.transitionShaders[change.kind]), T.screen, {
                uniforms: { progress, resolution: [SW, SH], px: PX, ink,
                            corner: [change.direction % 2, Math.floor(change.direction / 2)] },
                textures: { from: T.last.texture, to: T.face.texture } });
        }

        this.present();
    }

    // The screen saver: over all of the screen, the effects over it too.
    drawSaver(now) {
        this.dirty = false;
        const logo = this.assets.picture(LOGO, LOGO_HEIGHT);
        const width = logo ? logo.width : 0;
        if (logo)
            this.saver.step(this.held ? this.saver.last ?? now : now, width);
        const { x, y } = this.saver;
        if (this.flat) {
            fillRect(this.flat, 0, 0, SW, SH, "#000000");
            if (logo)
                this.flat.drawImage(logo, x, y, width, LOGO_HEIGHT);
            return;
        }
        const r = this.renderer;
        r.bindTarget(r.targets.screen);
        r.clear([0, 0, 0, 1]);
        if (logo)
            r.copy(r.upload("saver", logo, 0, 0, r.gl.LINEAR), r.targets.screen, [x, y, width, LOGO_HEIGHT]);
        this.present();
    }

    // The screen on to the page, through the screen's and the text's effects.
    present() {
        const look = this.look, r = this.renderer, T = r.targets;
        const [ink, paper, frameInk, framePaper] = ["ink", "paper", "frameInk", "framePaper"]
            .map(name => [...rgbOf(this.menuColours()[name]), 1]);
        const effects = this.shaded() && r.shader("effects");
        if (effects) {
            r.draw(effects, null, { blend: false, textures: { source: T.screen.texture }, uniforms: {
                resolution: [SW, SH], px: PX, time: this.fxTime, ...look.screen,
                rainbow: look.text.rainbow, shimmer: look.text.shimmer, flicker: look.text.flicker,
                inkGlow: look.text.glow, ink, paper, frameInk, framePaper } });
        } else {
            r.draw(r.blit, null, { blend: false, textures: { source: T.screen.texture } });
        }
    }
}
