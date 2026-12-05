// The landing page's live screens: OSD/OS Setup's preview (setup/js/preview),
// drawn as the app draws it, in place of a picture, playing on its own as a
// remote would drive it.
//
// - The Arcade section's screen (#arcade-live): the Arcade screen in a look
//   picked at random each time the page is opened (a theme, and each of its
//   effects either the theme's or another), its games browsed, its filters
//   gone round, coins put in and, in the Orb look, a game started.
// - The themes' screen (#theme-live): each theme in turn, the main menu and
//   the Arcade screen, from one to the other with the theme's own window
//   change; a theme chosen with its button is shown at once, and stays a
//   while.
//
// js/home.js has the theme buttons and the Pause button: each screen, once
// it draws, hands it its controls ("osdos:live": { kind, theme(), pause(),
// sync(), onTheme }).
//
// Either is driven by hand once clicked: the arrows, Enter, Esc and 5 for a
// coin, and plays on by itself a while after the last key. A visitor who
// asked for less motion gets them held still until Play. Where none of it
// can be drawn (no modules, no schema), the stills and recordings in the
// HTML stay.
import { Preview } from "../setup/js/preview/preview.mjs";
import { ARCADE } from "../setup/js/preview/look.mjs";
import { ARCADE_FILTERS } from "../setup/js/preview/screens.mjs";

const BASE = "setup/";
const STEP = 1300;          // between two keys, as a hand on a remote
const HANDS_OFF = 12000;    // after the last key pressed by hand
const THEME_STAY = 20000;   // a theme chosen by hand, before the next comes
const lessMotion = matchMedia("(prefers-reduced-motion: reduce)").matches;

const pick = list => list[Math.floor(Math.random() * list.length)];
const sleep = ms => new Promise(done => setTimeout(done, ms));

let schemaLoad = null;
function schema() {
    schemaLoad ??= fetch(BASE + "schema.json").then(reply => {
        if (!reply.ok)
            throw new Error(`schema.json: ${reply.status}`);
        return reply.json();
    });
    return schemaLoad;
}

// Each row's default, as a card without a setup file has it.
const defaults = rows => Object.fromEntries(rows.filter(row => row.key).map(row => [row.key, row.default]));
const valuesOf = row => (row.options || []).map(option => Array.isArray(option) ? option[1] : option);
const appRow = (s, key) => s.app.flatMap(group => group.settings).find(row => row.key === key);

// The card's settings for the preview, with these over the defaults: the
// main menu's usual modules on, the Arcade among them.
const SHOWN = ["com.osdos.local_files", "com.osdos.playlists", "com.osdos.plex", "com.osdos.youtube", ARCADE,
               "com.osdos.highscores"];
function settingsOf(s, app, arcade = {}) {
    return {
        app: { ...defaults(s.app.flatMap(group => group.settings)), ...app },
        modules: s.modules.map(module => ({
            id: module.id, name: module.name, folder: module.folder, group: module.group,
            enabled: SHOWN.includes(module.id),
            values: { ...defaults(module.settings), ...(module.id === ARCADE ? arcade : {}) },
        })),
        // A Web API key, so that a game's picture says only which file it
        // would be: the page has none of the games' pictures.
        wifi: true, account: false, key: true,
    };
}

// A screen in its figure, in place of the picture and the video there, both
// kept for a browser that can't run this.
function mount(figure, preview, label) {
    const still = figure.querySelector("img");
    preview.canvas.setAttribute("aria-label", label);
    still.before(preview.element);
    still.hidden = true;
    const video = figure.querySelector("video");
    if (video) {
        video.pause();
        video.hidden = true;
    }
}

// Keys pressed by hand: the screen plays on by itself a while after the last.
function watchHands(preview) {
    const hands = { last: -Infinity };
    const touched = () => { hands.last = performance.now(); };
    preview.canvas.addEventListener("keydown", touched);
    preview.canvas.addEventListener("pointerdown", () => { touched(); preview.canvas.focus(); });
    hands.away = () => performance.now() - hands.last > HANDS_OFF;
    return hands;
}

const press = (preview, key) => preview.key({ key, repeat: false, preventDefault() {} });

// Once the figure nears the screen.
function whenNear(element, then) {
    if (!("IntersectionObserver" in window))
        return then();
    const watcher = new IntersectionObserver(entries => {
        if (entries.some(e => e.isIntersecting)) {
            watcher.disconnect();
            then();
        }
    }, { rootMargin: "300px" });
    watcher.observe(element);
}

// --- The Arcade section: a look at random, the Arcade screen browsed.
function randomLook(s) {
    const options = key => valuesOf(appRow(s, key));
    // A theme, and each effect the theme's ("") or another, Off now and then.
    const themes = options("osd_theme").filter(v => v !== "" && v !== "Off");
    const either = (key, offToo) => Math.random() < 0.5 ? ""
        : pick(options(key).filter(v => v !== "" && (offToo || v !== "Off")));
    return {
        app: {
            osd_theme: pick(themes),
            background_effect: either("background_effect", true),
            screen_effect: either("screen_effect", false),
            text_effect: either("text_effect", true),
            selector_effect: either("selector_effect", false),
            startup_module: ARCADE,
        },
        arcade: { list_style: pick(valuesOf(s.modules.find(m => m.id === ARCADE).settings.find(r => r.key === "list_style"))) },
    };
}

function lookName(s, look) {
    const theme = s.looks.themes[look.app.osd_theme];
    const effects = ["background_effect", "screen_effect", "text_effect", "selector_effect"]
        .map(key => look.app[key]).filter(v => v && v !== "Off");
    return [theme ? theme.name : "OSD/OS", ...effects].join(" · ");
}

async function arcadeScreen(figure) {
    const s = await schema();
    const preview = new Preview(s.looks, BASE, { controls: false });
    const state = { paused: lessMotion };
    const name = figure.querySelector("[data-live-name]");
    const show = () => {
        const look = randomLook(s);
        preview.update(settingsOf(s, look.app, look.arcade));
        if (name)
            name.textContent = lookName(s, look).toUpperCase();
    };
    show();
    mount(figure, preview, "The Arcade screen, live, in a look picked at random: click it, then use the arrow keys, Enter, Escape and 5 for a coin");
    const shuffle = figure.querySelector("[data-live-shuffle]");
    if (shuffle) {
        shuffle.hidden = false;
        shuffle.addEventListener("click", show);
    }
    preview.hold(state.paused);
    document.dispatchEvent(new CustomEvent("osdos:live", { detail: {
        kind: "arcade",
        pause(paused) {
            state.paused = paused;
            preview.hold(paused);
        },
    } }));
    const hands = watchHands(preview);
    for (;;) {
        await sleep(STEP + Math.random() * 500);
        if (state.paused || !hands.away() || document.visibilityState === "hidden")
            continue;
        // Left by hand for the main menu: back in.
        if (preview.screen !== "arcade") {
            preview.go("arcade");
            continue;
        }
        const filter = ARCADE_FILTERS[preview.arcade.filter];
        const orb = preview.orbOn();
        if (orb && preview.orb.launching)
            continue;
        const r = Math.random();
        // Search's keys aren't typed on: on to the next filter.
        if (filter && filter.id === "search")
            press(preview, "ArrowRight");
        else if (orb && r < 0.08) {
            press(preview, "Enter");
            await sleep(3000);
        } else if (r < 0.62)
            press(preview, "ArrowDown");
        else if (r < 0.72)
            press(preview, "ArrowUp");
        else if (r < 0.88)
            press(preview, Math.random() < 0.8 ? "ArrowRight" : "ArrowLeft");
        else if (preview.arcade.credits < 9)
            press(preview, "5");
    }
}

// --- The themes: each in turn, the main menu and the Arcade screen.
async function themeScreen(figure) {
    const s = await schema();
    const themes = Object.keys(s.looks.themes);
    const preview = new Preview(s.looks, BASE, { controls: false });
    const state = { theme: null, paused: lessMotion, chosenAt: -Infinity };
    // The theme shown, by hand or in turn: on the other screen, through the
    // theme's own window change from the one before.
    const showTheme = (id, turn) => {
        if (!s.looks.themes[id])
            return;
        state.theme = id;
        preview.update(settingsOf(s, { osd_theme: id }));
        if (turn && !state.paused)
            preview.go(preview.screen === "main" ? "arcade" : "main");
    };
    const live = {
        kind: "themes",
        theme(id) {
            state.chosenAt = performance.now();
            showTheme(id, true);
        },
        // The theme js/home.js has marked, shown as it is, with no window change.
        sync(id) {
            if (id !== state.theme)
                showTheme(id, false);
        },
        pause(paused) {
            state.paused = paused;
            preview.hold(paused);
        },
        // Called as the next theme comes in turn: js/home.js marks its button.
        onTheme: null,
    };
    showTheme(themes.includes("trinitron") ? "trinitron" : themes[0]);
    mount(figure, preview, "OSD/OS's themes, live, one after the other: click it, then use the arrow keys, Enter and Escape");
    preview.hold(state.paused);
    document.dispatchEvent(new CustomEvent("osdos:live", { detail: live }));
    const hands = watchHands(preview);
    const idle = () => state.paused || !hands.away() || document.visibilityState === "hidden";
    // A theme shown as a hand would show it: a few rows of the main menu,
    // down to ARCADE and in, a few games, and back.
    const browse = async count => {
        for (let i = 0; i < count; ++i) {
            await sleep(STEP);
            if (idle())
                return false;
            press(preview, preview.screen === "main" ? (Math.random() < 0.8 ? "ArrowDown" : "ArrowUp")
                                                     : (Math.random() < 0.85 ? "ArrowDown" : "ArrowRight"));
        }
        return true;
    };
    const toOther = async () => {
        if (preview.screen === "arcade") {
            await sleep(STEP);
            if (idle())
                return false;
            press(preview, "Escape");
            return true;
        }
        const arcade = preview.look.menu.findIndex(row => row.id === ARCADE);
        while (preview.screen === "main" && preview.main.index !== arcade) {
            await sleep(STEP * 0.6);
            if (idle())
                return false;
            press(preview, preview.main.index < arcade ? "ArrowDown" : "ArrowUp");
        }
        await sleep(STEP);
        if (idle())
            return false;
        press(preview, "Enter");
        return true;
    };
    for (;;) {
        await sleep(STEP);
        if (idle() || performance.now() - state.chosenAt < THEME_STAY)
            continue;
        if (!await browse(2) || !await toOther() || !await browse(3))
            continue;
        await sleep(STEP);
        if (idle() || performance.now() - state.chosenAt < THEME_STAY)
            continue;
        const next = themes[(themes.indexOf(state.theme) + 1) % themes.length];
        showTheme(next, true);
        if (live.onTheme)
            live.onTheme(next);
    }
}

for (const [id, start] of [["arcade-live", arcadeScreen], ["theme-live", themeScreen]]) {
    const figure = document.getElementById(id);
    if (figure)
        whenNear(figure, () => start(figure).catch(() => {}));
}
