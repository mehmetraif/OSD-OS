// OSD/OS Setup's live preview against the app: each of the app's shaders made
// WebGL's (site/setup/js/preview/glsl.mjs) taking only what the preview sets it, a
// look worked out from the settings as Main.qml works it out (look.mjs), the
// selector effects (selector.mjs) drawn as src/fx/SelectorFx.cpp draws them,
// and the Orb look (orb.mjs) as modules/arcade/views/OrbLook.qml has it: its
// shaders taking what its materials set them, its meshes, its colours in
// linear light and its nodes turned as Qt Quick 3D turns them.
//   node --test tests/site/*.test.mjs
import { test, after } from "node:test";
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { existsSync, mkdtempSync, readFileSync, readdirSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { fileURLToPath } from "node:url";
import { fromQt, fromQt3D, uniformsOf } from "../../site/setup/js/preview/glsl.mjs";
import { lookOf, partAt, ARCADE } from "../../site/setup/js/preview/look.mjs";
import { SelectorFx } from "../../site/setup/js/preview/selector.mjs";
import { arcadeLayout, arcadeHintPairs, ARCADE_FILTERS, ORB_ROWS, camcorderGroups, MENU_PALETTES, drawMainMenu,
         mainMenuTop, monitorFxArea, GAMES, SW, SH, PX } from "../../site/setup/js/preview/screens.mjs";
import { Tree, gamesTree, treePane, rowWidth, drawTree, eachDot, ROW } from "../../site/setup/js/preview/tree.mjs";
import { Saver, LOGO, LOGO_HEIGHT } from "../../site/setup/js/preview/saver.mjs";
import { MATERIALS, SHADER_FILES, tube, slab, chamfered, bar, node, point, IDENTITY, linear }
    from "../../site/setup/js/preview/orb.mjs";

const root = fileURLToPath(new URL("../..", import.meta.url));
const out = mkdtempSync(join(tmpdir(), "osdos-preview-"));
after(() => rmSync(out, { recursive: true, force: true }));
execFileSync("python3", ["-I", join(root, "scripts/build-site.py"), out], { stdio: "ignore" });
const looks = JSON.parse(readFileSync(join(out, "setup/schema.json"), "utf8")).looks;

// What preview.mjs sets each kind of the app's shaders, by the names the app's
// ShaderEffects set them by: a shader taking anything else would go without it.
const SET = {
    background: ["size", "origin", "stage", "time", "ink", "paper", "look", "clock", "span", "noiseMap", "codeMap"],
    transition: ["progress", "resolution", "px", "corner", "ink", "from", "to"],
    effects: ["resolution", "px", "time", "scanlines", "curvature", "glow", "bleed", "noise", "vignette",
              "rainbow", "shimmer", "flicker", "inkGlow", "ink", "paper", "frameInk", "framePaper", "source"],
};

test("each of the app's shaders, made WebGL's, takes what the preview sets it", () => {
    const transitions = Object.values(looks.transitionShaders);
    const frags = readdirSync(join(root, "shaders")).filter(f => f.endsWith(".frag"));
    assert.ok(frags.length >= 10);
    for (const file of frags) {
        const name = file.slice(0, -5);
        const source = readFileSync(join(root, "shaders", file), "utf8");
        const made = fromQt(source);
        assert.match(made, /^#version 300 es\nprecision highp float;\n/, name);
        assert.doesNotMatch(made, /#version 440|std140|binding\s*=|location\s*=\s*\d+\s*\)\s*in\b/, `${name}: Qt's own left`);
        // The rest of it the app's code as it is.
        const body = source.replace(/^#version[^\n]*\n/, "");
        const tail = body.slice(body.indexOf("void main"));
        assert.ok(made.endsWith(tail), `${name}: its main() untouched`);
        const kind = name === "effects" ? "effects" : transitions.includes(name) ? "transition" : "background";
        const taken = uniformsOf(source).filter(u => !u.startsWith("qt_"));
        assert.ok(taken.length > 0, name);
        for (const uniform of taken)
            assert.ok(SET[kind].includes(uniform), `${name}'s ${uniform}: the preview doesn't set it`);
    }
});

test("a uniform block's members, each a uniform, its comments gone", () => {
    const made = fromQt(`#version 440
layout(location = 0) in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;
    float qt_Opacity;
    vec2 size;      // in art pixels; the window's
    float time;
};
layout(binding = 1) uniform sampler2D source;
void main() { fragColor = texture(source, qt_TexCoord0) * time; }
`);
    assert.equal(made, `#version 300 es
precision highp float;
precision highp int;
in vec2 qt_TexCoord0;
layout(location = 0) out vec4 fragColor;
uniform mat4 qt_Matrix;
uniform float qt_Opacity;
uniform vec2 size;
uniform float time;
uniform sampler2D source;
void main() { fragColor = texture(source, qt_TexCoord0) * time; }
`);
    // A brace, or the block's own end, in a comment isn't its end.
    assert.deepEqual(uniformsOf(`#version 440
layout(std140, binding = 0) uniform buf {
    mat4 qt_Matrix;   // }; not the end
    float qt_Opacity; /* nor } this */
    /* a block's
       comment }; */ vec2 size;
};
void main() {}
`), ["qt_Matrix", "qt_Opacity", "size"]);
});

// What the page holds: each row's value, the modules on.
const settings = (app, modules = [], more = {}) => ({ app, modules, wifi: false, account: false, key: false, ...more });

test("a look's colours: Settings' scheme, else the theme's, else Video 1", () => {
    const video1 = looks.schemes["Video 1"];
    let look = lookOf(looks, settings({ osd_theme: "", color_scheme: "" }));
    assert.deepEqual([look.primary, look.surface, look.windowColor], [video1.primary, video1.surface, video1.surface]);
    // The theme's, by a scheme's name or its own two.
    look = lookOf(looks, settings({ osd_theme: "late-show", color_scheme: "" }));
    assert.equal(look.surface, looks.schemes[looks.themes["late-show"].colors].surface);
    look = lookOf(looks, settings({ osd_theme: "inferno", color_scheme: "" }));
    assert.deepEqual([look.primary, look.surface], [looks.themes.inferno.colors.primary, looks.themes.inferno.colors.surface]);
    // Settings' own over the theme's.
    look = lookOf(looks, settings({ osd_theme: "inferno", color_scheme: "Terminal" }));
    assert.equal(look.primary, looks.schemes.Terminal.primary);
    // OSD Background Off: on black, in the lighter of the two; Window: black
    // round the window.
    const t120 = looks.schemes["T-120"];
    look = lookOf(looks, settings({ color_scheme: "T-120", osd_background: "Off" }));
    assert.deepEqual([look.primary, look.surface, look.windowColor], [t120.surface, "#000000", "#000000"]);
    look = lookOf(looks, settings({ color_scheme: "T-120", osd_background: "Window" }));
    assert.deepEqual([look.primary, look.surface, look.windowColor], [t120.primary, t120.surface, "#000000"]);
});

test("a look's effects and skin: Settings' row unless it is THEME, else the theme's", () => {
    const theme = { osd_theme: "inferno", skin: "", background_effect: "", selector_effect: "", transition: "",
                    screen_effect: "", text_effect: "" };
    let look = lookOf(looks, settings(theme));
    assert.equal(look.background, looks.background[looks.themes.inferno.effects.background].shader);
    assert.equal(look.selector, looks.themes.inferno.effects.selector);
    assert.equal(look.transition, "Flames");
    assert.deepEqual(look.skin, looks.skins[looks.themes.inferno.skin]);
    look = lookOf(looks, settings({ ...theme, skin: "Off", background_effect: "Off", selector_effect: "Snow", transition: "Off" }));
    assert.deepEqual([look.background, look.selector, look.transition, look.skin], ["", "Snow", "", {}]);
    // A preset's knobs as Main.qml has them, a theme's own as it gives them.
    look = lookOf(looks, settings({ ...theme, osd_theme: "late-show" }));
    for (const [knob, value] of Object.entries(looks.screen[looks.themes["late-show"].effects.screen]))
        assert.equal(look.screen[knob], value, knob);
    assert.ok(look.text.flicker > 0);
    look = lookOf(looks, settings({ ...theme, osd_theme: "green-screen" }));
    assert.equal(look.screen.scanlines, looks.themes["green-screen"].effects.screen.scanlines);
    assert.equal(look.screen.noise, 0);
    // A cube's old names, from a theme or a config of before: the cube.
    look = lookOf(looks, settings({ ...theme, osd_theme: "", transition: "Cube Left" }));
    assert.equal(look.transition, "Cube");
    // Without a theme, nothing moves.
    look = lookOf(looks, settings({ osd_theme: "" }));
    assert.deepEqual([look.background, look.selector, look.transition], ["", "", ""]);
    assert.ok(Object.values(look.screen).every(v => v === 0) && Object.values(look.text).every(v => v === 0));
});

test("the Demo's parts come in their order, as the app has them", () => {
    const { parts } = lookOf(looks, settings({ background_effect: "Demo" })).backgroundFx;
    const app = new Function(readFileSync(join(root, "views/Components/Demo.js"), "utf8").replace(/^\.pragma.*$/m, "") + "\nreturn at;")();
    const seen = new Set();
    for (let time = 0; time < 300; time += 0.5) {
        const now = partAt(parts, time);
        assert.deepEqual(now, app(parts, time), `${time} s`);
        assert.ok(now.clock >= 0 && now.clock < parts[now.index].span);
        seen.add(now.index);
    }
    assert.equal(seen.size, parts.length);
});

test("the main menu's rows and the status icons, from the modules on", () => {
    const modules = [
        { id: "com.osdos.youtube", name: "YouTube", folder: "youtube", enabled: true, values: {} },
        { id: ARCADE, name: "Arcade", folder: "arcade", enabled: true,
          values: { high_scores: "On", online_high_scores: "RetroAchievements", online_play: "Off", lan_play: "On",
                    list_style: "3D Curved", hint_bar: "Off" } },
        { id: "com.osdos.plex", name: "Plex", folder: "plex", enabled: false, values: {} },
    ];
    let look = lookOf(looks, settings({ status_icons: "On" }, modules, { wifi: true, account: true }));
    // In the order the schema lists them (the main menu's), not their folders'.
    assert.deepEqual(look.menu.map(m => m.name), ["YouTube", "Arcade"]);
    assert.deepEqual(look.statusIcons, ["hiscore", "trophy", "network", "signal4"]);
    assert.deepEqual([look.arcade.listStyle, look.arcade.hintBar, look.arcade.helpLine], ["3D Curved", false, true]);
    // The trophy with an account to send the scores to; nothing with Status
    // Icons off, nor the Arcade's with it off.
    look = lookOf(looks, settings({ status_icons: "On" }, modules));
    assert.deepEqual(look.statusIcons, ["hiscore", "network"]);
    look = lookOf(looks, settings({ status_icons: "Off" }, modules, { wifi: true, account: true }));
    assert.deepEqual(look.statusIcons, []);
    modules[1].enabled = false;
    look = lookOf(looks, settings({ status_icons: "On" }, modules, { wifi: true, account: true }));
    assert.deepEqual([look.menu.map(m => m.name), look.statusIcons], [["YouTube"], ["signal4"]]);
});

// Menu Layout's Camcorder: the main menu's rows in groups, as ModuleList.qml
// makes them (its settings group, TV / Movie, Arcade, More), the groups with
// none left out, Settings' last.
test("the main menu in Menu Layout's Camcorder: its groups, as the app makes them", () => {
    // In the main menu's order, which the schema lists them in.
    const modules = [
        { id: "com.osdos.plex", name: "Plex", folder: "plex", group: "TV / Movie", enabled: true, values: {} },
        { id: "com.osdos.youtube", name: "YouTube", folder: "youtube", group: "TV / Movie", enabled: true, values: {} },
        { id: ARCADE, name: "Arcade", folder: "arcade", group: "Arcade", enabled: true, values: {} },
        { id: "com.osdos.scripts", name: "Scripts", folder: "scripts", group: "Modules", enabled: true, values: {} },
    ];
    let look = lookOf(looks, settings({}, modules));
    assert.equal(look.menuLayout, "Standard");
    look = lookOf(looks, settings({ menu_layout: "Camcorder" }, modules));
    assert.equal(look.menuLayout, "Camcorder");
    const groups = camcorderGroups(look.menu);
    assert.deepEqual(groups.map(g => [g.label, g.icon, g.rows.map(r => r.name)]),
                     [["TV / Movie", "tv", ["Plex", "YouTube"]], ["Arcade", "joystick", ["Arcade"]],
                      ["More", "apps", ["Scripts"]], ["Settings", "gear", ["Settings"]]]);
    // A group with nothing on is left out.
    modules[2].enabled = false;
    assert.deepEqual(camcorderGroups(lookOf(looks, settings({}, modules)).menu).map(g => g.label),
                     ["TV / Movie", "More", "Settings"]);
});

// Menu Layout's monitor layouts: their colours as Main.qml's menuPalette has
// them, and the main menu drawn in each, its rows' labels as the app writes
// them (Broadcast's "..." and its Settings row, Flat Panel's mixed case); the
// frame's ground apart, under the background effect it has on it, and the
// selected row's line the selector's box, as in the app.
test("the main menu in Menu Layout's monitor layouts: Main.qml's colours, the rows as the app draws them", () => {
    const main = readFileSync(join(root, "Main.qml"), "utf8");
    const block = main.slice(main.indexOf("readonly property var menuPalette"), main.indexOf("})[menuLayout]"));
    const qml = {};
    for (const [, name, body] of block.matchAll(/"([^"]+)":\s*\{([^}]*)\}/g))
        qml[name] = Object.fromEntries([...body.matchAll(/(\w+):\s*"(#[0-9A-Fa-f]{6})"/g)].map(([, k, v]) => [k, v]));
    assert.deepEqual(MENU_PALETTES, qml);
    const modules = [
        { id: "com.osdos.youtube", name: "YouTube", folder: "youtube", group: "TV / Movie", enabled: true, values: {} },
        { id: ARCADE, name: "Arcade", folder: "arcade", group: "Arcade", enabled: true, values: {} },
    ];
    for (const layout of Object.keys(MENU_PALETTES)) {
        const look = lookOf(looks, settings({ menu_layout: layout }, modules));
        assert.equal(look.menuLayout, layout);
        const texts = [], fills = new Set();
        const ctx = {
            save() {}, restore() {}, beginPath() {}, rect() {}, clip() {}, drawImage() {},
            measureText: s => ({ width: s.length * 12 }),
            fillRect() { fills.add(this.fillStyle); },
            fillText(s) { texts.push(s); },
        };
        const box = drawMainMenu(ctx, look, { logo: () => null, skin: () => null }, { index: 0, top: 0, since: 0 }, 0);
        assert.ok(box && box.w > 0 && box.h === SH * 0.0583333, `${layout}: the selected line is the selector's box`);
        assert.ok(fills.has(MENU_PALETTES[layout].ground), layout);
        // The frame's ground on its own, and none of it with the rest.
        const frameFills = new Set(), ownFills = new Set();
        const frameCtx = { ...ctx, fillRect() { frameFills.add(this.fillStyle); } };
        const ownCtx = { ...ctx, fillRect() { ownFills.add(this.fillStyle); }, fillText() {} };
        drawMainMenu(ownCtx, look, { logo: () => null, skin: () => null }, { index: 0, top: 0, since: 0 }, 0, frameCtx);
        assert.ok(frameFills.has(MENU_PALETTES[layout].ground), `${layout}: the frame's ground apart`);
        assert.ok(!ownFills.has(MENU_PALETTES[layout].ground), `${layout}: no ground over the effect`);
        // The effect's area: the whole screen, or all of Studio Monitor's
        // inside, whose round corners are drawn over it.
        const area = monitorFxArea(look);
        if (layout === "Studio Monitor") {
            assert.ok(area.x > 0 && area.y > SH * 0.1625 && area.y + area.h < SH * 0.8958333, `${layout}: ${JSON.stringify(area)}`);
            assert.ok(box.x >= area.x && box.x + box.w <= area.x + area.w, layout);
            assert.ok(Math.abs(area.y - SH * 0.175) < 0.01, `${layout}: from the inside's top, ${area.y}`);
            assert.ok(ownFills.has(MENU_PALETTES[layout].accent), `${layout}: the corners over the effect`);
        } else {
            assert.deepEqual(area, { x: 0, y: 0, w: SW, h: SH });
        }
        // Studio Monitor opens on the first row's group, TV / Movie's.
        const rows = { "Studio Monitor": ["TV / MOVIE", "YOUTUBE"], "Broadcast": ["ARCADE...", "YOUTUBE...", "SETTINGS..."],
                       "Flat Panel": ["Arcade", "YouTube"] }[layout];
        for (const row of rows)
            assert.ok(texts.includes(row), `${layout}: ${row} in ${texts}`);
    }
    // No frame, and no area of its own, in the two-colour layouts.
    for (const layout of ["Standard", "Camcorder"])
        assert.equal(monitorFxArea(lookOf(looks, settings({ menu_layout: layout }, modules))), null);
});

test("the main menu with the Title Bar off: no title, its rows from higher up", () => {
    const modules = Array.from({ length: 14 }, (_, i) => ({ id: `com.example.m${i}`, name: `Module ${i}`, folder: `m${i}`,
                                                            group: "TV / Movie", enabled: true, values: {} }));
    modules.push({ id: ARCADE, name: "Arcade", folder: "arcade", group: "Arcade", enabled: true, values: { online_play: "On" } });
    const drawn = (layout, title) => {
        const { ctx, texts } = paper();
        const look = lookOf(looks, settings({ menu_layout: layout, title_bar: title, status_icons: "On" }, modules));
        assert.equal(look.titleBar, title !== "Off");
        drawMainMenu(ctx, look, noAssets, { index: 0, top: 0, since: 0 }, 0);
        const rows = texts.filter(({ s }) => /^module \d+/i.test(s));
        return { first: rows[0].y, last: rows.at(-1).y, count: rows.length, title: texts.some(({ s, y }) => y < rows[0].y && /osd|movie/i.test(s)) };
    };
    const rowH = SH * 0.0583333;
    for (const [layout, up] of [["Standard", 2 * rowH], ["Camcorder", 2 * rowH], ["Studio Monitor", 26], ["Broadcast", 24], ["Flat Panel", 16]]) {
        const on = drawn(layout, "On"), off = drawn(layout, "Off");
        assert.ok(on.title && !off.title, layout);
        assert.ok(Math.abs(on.first - off.first - up) < 0.01, `${layout}: ${on.first - off.first}`);
    }
    // The rows shown, as the cursor goes down them.
    const at = title => mainMenuTop(lookOf(looks, settings({ title_bar: title }, modules)), 11, 0);
    assert.ok(Math.abs(at("On") - at("Off") - 2 * rowH) < 0.01);
});

test("Settings in the main menu, or left out of it", () => {
    const modules = [
        { id: "com.osdos.youtube", name: "YouTube", folder: "youtube", group: "TV / Movie", enabled: true, values: {} },
        { id: ARCADE, name: "Arcade", folder: "arcade", group: "Arcade", enabled: true, values: {} },
    ];
    const textsOf = app => {
        const texts = [];
        const ctx = {
            save() {}, restore() {}, beginPath() {}, rect() {}, clip() {}, drawImage() {}, fillRect() {},
            measureText: s => ({ width: s.length * 12 }),
            fillText(s) { texts.push(s); },
        };
        drawMainMenu(ctx, lookOf(looks, settings(app, modules)), { logo: () => null, skin: () => null },
                     { index: 0, top: 0, since: 0 }, 0);
        return texts;
    };
    // Its row, as the app has it: Standard's and Broadcast's last (the hint
    // bar says SETTINGS too, which it does either way).
    const count = app => textsOf(app).filter(text => text === "SETTINGS").length;
    const always = count({ menu_settings: "Off" });
    assert.equal(count({ menu_settings: "On" }), always + 1);
    assert.equal(count({}), always + 1);
    assert.ok(textsOf({ menu_layout: "Broadcast", menu_settings: "On" }).includes("SETTINGS..."));
    assert.ok(!textsOf({ menu_layout: "Broadcast", menu_settings: "Off" }).includes("SETTINGS..."));
    // Its icon, the last of the column.
    const look = lookOf(looks, settings({ menu_layout: "Camcorder", menu_settings: "Off" }, modules));
    assert.equal(look.settingsInMenu, false);
    assert.deepEqual(camcorderGroups(look.menu, look.settingsInMenu).map(g => g.label), ["TV / Movie", "Arcade"]);
    // With no module on, there all the same.
    assert.equal(lookOf(looks, settings({ menu_settings: "Off" }, [])).settingsInMenu, true);
});

// A canvas's context that keeps what is written on it, and where; its letters
// six tenths of their size wide, as VCR OSD Mono's nearly are.
function paper() {
    const texts = [];
    return { texts, ctx: {
        save() {}, restore() {}, beginPath() {}, rect() {}, clip() {}, drawImage() {}, fillRect() {},
        measureText(s) { return { width: s.length * parseFloat(this.font) * 0.6 }; },
        fillText(s, x, y) { texts.push({ s, x, y }); },
    } };
}
const noAssets = { logo: () => null, skin: () => null };
const arcadeWith = values => [{ id: ARCADE, name: "Arcade", folder: "arcade", group: "Arcade", enabled: true, values }];

test("Arcade's Original screen: its folders, as ArcadeBackend lists them", () => {
    let look = lookOf(looks, settings({ osd_theme: "orb" }, arcadeWith({ screen: "Original" })));
    assert.deepEqual([look.arcade.original, look.orb], [true, false], "the Orb look is the Arcade screen's alone");
    assert.equal(lookOf(looks, settings({ osd_theme: "orb" }, arcadeWith({ screen: "Arcade" }))).orb, true);
    const names = (fetch, path) => fetch(path).map(item => item.name);
    const plain = gamesTree(GAMES, look.arcade);
    assert.deepEqual(names(plain, "top"), ["Recently Played", "Favorites", "Search", "All Games", "Players", "Years", "Makers"]);
    look = lookOf(looks, settings({}, arcadeWith({ screen: "Original", online_play: "On", lan_play: "On" })));
    const fetch = gamesTree(GAMES, look.arcade);
    assert.deepEqual(names(fetch, "top").slice(0, 3), ["Online Games", "LAN Games", "Recently Played"]);
    // Named as the backend names them, and in its order.
    const backend = readFileSync(join(root, "src/modules/arcade/ArcadeBackend.cpp"), "utf8");
    const entries = backend.slice(backend.indexOf("QVariant ArcadeBackend::requestEntries("));
    const listed = entries.slice(entries.indexOf('"Online Games"'));
    let at = -1;
    for (const name of ["Online Games", "LAN Games", "Search", "All Games", "Players", "Years", "Makers"]) {
        const found = listed.indexOf(`"${name}"`, at + 1);
        assert.ok(found > at, `${name} in requestEntries()`);
        at = found;
    }
    for (const { name, detail } of [...fetch("online"), ...fetch("lan")]) {
        assert.ok(backend.includes(`"${name}"`), name);
        assert.ok(backend.replace(/"\s*\n\s*"/g, "").includes(detail), detail);
    }
    // Every game under All Games by its name, and in one folder of each kind.
    const all = names(fetch, "all");
    assert.equal(all.length, GAMES.length);
    assert.ok(all.every((name, i) => !i || all[i - 1].toLowerCase() < name.toLowerCase()));
    for (const kind of ["players", "years", "makers"])
        assert.deepEqual(fetch(kind).flatMap(folder => names(fetch, folder.path)).sort(), all.slice().sort(), kind);
    for (const list of ["recent", "favorites"])
        assert.ok(fetch(list).length > 1 && fetch(list).every(item => all.includes(item.name)), list);
    assert.deepEqual(names(fetch, "players"), ["1 Player", "2 Players", "4 Players"]);
    assert.equal(fetch("years/1990s").find(g => g.game === "sf2").detail, "1991\nCapcom\n2 players\nsf2.zip");
});

test("the tree's rows round its line, its branches and its keys, as TreeBrowser has them", () => {
    const look = lookOf(looks, settings({ hint_bar: "On", help_line: "On" }, arcadeWith({ screen: "Original" })));
    const { ctx, texts } = paper();
    const tree = new Tree(gamesTree(GAMES, look.arcade), rowWidth(ctx), treePane(look), 0);
    const draw = now => { texts.length = 0; return drawTree(ctx, look, noAssets, tree, now, false); };
    const written = () => texts.map(t => t.s);
    // The first row on the line through the middle, the others under it, and
    // no row cut by the help line.
    draw(0);
    const first = draw(200);
    assert.deepEqual([first.box.x, Math.round(first.box.y), first.box.h], [SW * 0.115625, Math.round(SH * 0.2083333 + treePane(look).spine - ROW / 2), ROW]);
    for (const s of ["ARCADE", "RECENTLY PLAYED", "FAVORITES", "PAC-MAN (MIDWAY)", "Games folder: /media/OSD-OS/Games/Arcade",
                     "[ESC]:BACK [▲▼◄►]:NAVIGATE [ENTER]:OPEN"])
        assert.ok(written().includes(s), `${s} in ${written()}`);
    assert.ok(!written().includes("MAKERS"), "seven rows down is under the help line");
    // Up from the first is the last; the branches go, and grow again once
    // the cursor has rested.
    assert.equal(tree.key("ArrowUp", 1000), true);
    assert.equal(tree.current.name, "Makers");
    assert.ok(draw(1050).sliding && !written().includes("CAPCOM"));
    draw(1200);
    assert.ok(draw(1400).sliding === false && written().includes("CAPCOM"), `${written()}`);
    // A row at a time slides: halfway there it is between two rows.
    tree.key("ArrowUp", 2000);
    const going = draw(2020).box.y;
    assert.ok(going < first.box.y && going > first.box.y - ROW, `${going}`);
    assert.equal(draw(2500).box.y, first.box.y);
    // Into a folder: its name in the title bar, its rows beside the folder's.
    assert.equal(tree.current.name, "Years");
    tree.key("ArrowRight", 3000);
    assert.equal(tree.folderName, "Years");
    draw(4000);
    assert.ok(["YEARS", "1980S", "1990S"].every(s => written().includes(s)), `${written()}`);
    tree.key("ArrowDown", 4000);
    tree.key("Enter", 4100);
    draw(5000);
    assert.equal(tree.current.game, "sf2");
    assert.ok(written().includes("[ESC]:BACK [▲▼◄]:NAVIGATE [►]:OPTIONS [ENTER]:PLAY"), `${written()}`);
    assert.ok(written().includes("1991  •  Capcom  •  2 players  •  sf2.zip"), `${written()}`);
    // Out again, back on the row it was left on; back at the top leaves.
    tree.key("ArrowLeft", 5000);
    assert.deepEqual([tree.folderName, tree.current.name], ["Years", "1990s"]);
    tree.key("Escape", 5000);
    assert.equal(tree.key("ArrowLeft", 5000), true);
    assert.equal(tree.key("Escape", 5000), "leave");
    assert.equal(tree.key("5", 5000), false);
    // Held still, all of it at rest at once.
    tree.key("ArrowUp", 6000);
    assert.equal(drawTree(ctx, look, noAssets, tree, 6000, true).sliding, false);
    // Laid out again with other folders, those open stay open.
    tree.key("ArrowDown", 7000);
    tree.key("Enter", 7000);
    assert.equal(tree.folderName, "Years");
    const online = lookOf(looks, settings({ hint_bar: "Off", help_line: "Off" }, arcadeWith({ screen: "Original", online_play: "On" })));
    tree.fit(gamesTree(GAMES, online.arcade), rowWidth(ctx), treePane(online), 8000);
    assert.equal(tree.folderName, "Years");
    tree.key("Escape", 8000);
    assert.equal(tree.current.name, "Years");
    // With neither bar, down to the content box's foot.
    assert.deepEqual(treePane(online).reserved, 0);
    assert.ok(treePane(online).bottom > treePane(look).bottom);
    // With no title bar, from its top, the folder's name nowhere, and the
    // row under the cursor in the middle all the same.
    const bare = lookOf(looks, settings({ title_bar: "Off", hint_bar: "On", help_line: "On" }, arcadeWith({ screen: "Original" })));
    assert.equal(treePane(bare).top, SH * 0.11875);
    assert.equal(treePane(bare).bottom, treePane(look).bottom);
    tree.fit(gamesTree(GAMES, bare.arcade), rowWidth(ctx), treePane(bare), 9000);
    texts.length = 0;
    const held = drawTree(ctx, bare, noAssets, tree, 9000, true);
    assert.ok(!written().includes("ARCADE"));
    assert.ok(Math.abs(held.box.y - (treePane(bare).top + treePane(bare).spine - ROW / 2)) < 0.01);
});

test("the tree's branches keep within its area and out of each other's way", () => {
    const look = lookOf(looks, settings({ hint_bar: "On", help_line: "On" }, arcadeWith({ screen: "Original", online_play: "On", lan_play: "On" })));
    const { ctx } = paper();
    const tree = new Tree(gamesTree(GAMES, look.arcade), rowWidth(ctx), treePane(look), 0);
    const pane = treePane(look);
    for (let row = 0; row < tree.items().length; ++row) {
        tree.key("ArrowDown", row * 1000);
        const view = tree.at(row * 1000 + 900, true);
        for (const block of view.blocks) {
            assert.ok(pane.spine + block.top >= -1e-6 && pane.spine + block.top + block.rows.length * block.pitch <= tree.height + 0.5,
                      `${tree.current.name}: ${block.rows[0].label}`);
            assert.ok(view.x + block.x + block.width <= pane.right + 1e-6, `${tree.current.name}: ${block.rows[0].label} on the screen`);
            for (const other of view.blocks)
                assert.ok(other === block || other.x !== block.x || other.top + other.rows.length * other.pitch <= block.top + 1e-6
                          || block.top + block.rows.length * block.pitch <= other.top + 1e-6, "no two on one another");
        }
        // One for every folder on the screen with something in it.
        const shown = view.columns.at(-1).rows.map(r => tree.items().find(item => item.name === r.label))
            .filter(item => item.isFolder && tree.listing(item.path).items.length);
        const column = Math.min(...view.blocks.map(block => block.x));
        assert.equal(view.blocks.filter(block => block.x === column).length, shown.length, tree.current.name);
        // The line to the folder under the cursor's in full, the others' half
        // as dense.
        assert.ok(view.wires.filter(wire => !wire.faint).length <= 1);
        let dots = 0;
        eachDot(view.wires, pane.spine, tree.height, (x, y, size) => {
            ++dots;
            assert.ok(y > -size && y <= tree.height, `a dot at ${y}`);
        });
        assert.equal(dots > 0, view.wires.length > 0);
    }
});

test("a folder opened leaves the others' branches over and under its rows, where there is room", () => {
    const look = lookOf(looks, settings({ hint_bar: "On", help_line: "On" }, arcadeWith({ screen: "Original" })));
    const { ctx, texts } = paper();
    const tree = new Tree(gamesTree(GAMES, look.arcade), rowWidth(ctx), treePane(look), 0);
    const pane = treePane(look);
    const check = now => {
        const view = tree.at(now, true);
        const open = tree.items().length, first = -(tree.trail.at(-1).sel + 0.5) * ROW;
        for (const block of view.beside) {
            const foot = block.top + block.rows.length * block.pitch;
            assert.ok(block.faint && pane.spine + block.top >= -0.5 && pane.spine + foot <= tree.height + 0.5, block.rows[0].label);
            assert.ok(view.x + block.x + block.width <= pane.right + 0.5, `${block.rows[0].label} on the screen`);
            for (const other of [...view.beside, ...view.blocks])
                assert.ok(other.x <= block.x || block.x + block.width < other.x || foot <= other.top + 1
                          || other.top + other.rows.length * other.pitch <= block.top + 1, `${block.rows[0].label} clear of ${other.rows[0].label}`);
            assert.ok(block.x !== tree.xs.at(-1) || foot <= first + 0.5 || block.top >= first + open * ROW - 0.5,
                      `${block.rows[0].label} clear of the folder's own rows`);
            for (const other of view.beside)
                assert.ok(other === block || other.x !== block.x || other.top + other.rows.length * other.pitch <= block.top + 0.5
                          || foot <= other.top + 0.5, "no two on one another");
        }
        return view.beside.map(block => block.path);
    };
    assert.deepEqual(check(0), []);
    while (tree.current.name !== "Favorites")
        tree.key("ArrowDown", 0);
    tree.key("Enter", 1000);
    const beside = check(2000);
    assert.ok(beside.includes("recent") && beside.includes("all"), `${beside}`);
    texts.length = 0;
    drawTree(ctx, look, noAssets, tree, 2000, true);
    assert.ok(texts.some(t => t.s === "PAC-MAN (MIDWAY)"), "Recently Played's, over Favorites' own");
    // Pushed along as the cursor moves, and there as it goes.
    tree.key("ArrowDown", 3000);
    assert.ok(tree.at(3050).moving);
    assert.ok(check(4000).includes("recent"));
    tree.key("ArrowLeft", 5000);
    assert.deepEqual(check(6000), []);
    // A narrow folder's: whole where nothing is to the right of them.
    while (tree.current.name !== "Years")
        tree.key("ArrowDown", 7000);
    tree.key("Enter", 8000);
    assert.ok(check(9000).includes("players"));
    const wide = tree.at(9000, true).beside.find(block => block.path === "players");
    assert.ok(wide.width > tree.ws.at(-1) && wide.width === wide.full, `${wide.width} of ${wide.full}`);
});

test("the screen saver: the app's logo, as large and as fast as there, never off the screen", () => {
    const qml = readFileSync(join(root, "views/Components/ScreenSaver.qml"), "utf8");
    assert.ok(qml.includes("sourceSize.height: Math.round(saver.height * 0.07)") && qml.includes("speed: height / 8")
              && qml.includes("(1 + Math.random() * 1.5) * speed"), "ScreenSaver.qml's own numbers");
    assert.equal(LOGO_HEIGHT, Math.round(SH * 0.07));
    assert.ok(existsSync(join(out, "setup", LOGO)));
    const width = 73;
    for (let n = 0; n < 20; ++n) {
        const saver = new Saver();
        assert.ok(saver.v.every(v => Math.abs(v) >= SH / 8 && Math.abs(v) <= 2.5 * SH / 8), `${saver.v}`);
        saver.step(0, width);
        const from = [saver.x, saver.y];
        const turned = new Set();
        for (let now = 16; now < 30000; now += 16) {
            const before = saver.v.slice();
            saver.step(now, width);
            assert.ok(saver.x >= 0 && saver.x <= SW - width && saver.y >= 0 && saver.y <= SH - LOGO_HEIGHT, `${saver.x},${saver.y}`);
            saver.v.forEach((v, i) => { if (v !== before[i]) turned.add(i); });
        }
        assert.equal(turned.size, 2, "off the sides and off the top and the foot");
        assert.notDeepEqual([saver.x, saver.y], from);
        // A long wait counted as a tenth of a second.
        const x = saver.x, y = saver.y;
        saver.step(90000, width);
        assert.ok(Math.abs(saver.x - x) <= 15.001 && Math.abs(saver.y - y) <= 15.001);
    }
    // After how long: its row's time, or never.
    assert.deepEqual(["OFF", "60", "600", undefined].map(time => lookOf(looks, settings({ screensaver_timeout: time })).saverAfter),
                     [0, 60, 600, 300]);
});

test("each selector effect, drawn the same from the same start, round the box", () => {
    const box = { x: 40, y: 50, w: 120, h: 12 };
    for (const effect of ["Sparkles", "Welding", "Lightning", "Rainbow", "Snow"]) {
        const a = new SelectorFx(320, 240), b = new SelectorFx(320, 240);
        a.setEffect(effect);
        b.setEffect(effect);
        let drawn = 0;
        for (let i = 0; i < 60; ++i) {
            a.tick(box);
            b.tick(box);
            drawn += !a.blank;
        }
        assert.ok(drawn > 0, `${effect} draws`);
        assert.deepEqual(a.frame, b.frame, effect);
        // Premultiplied: no colour brighter than its pixel is solid.
        for (let p = 0; p < a.frame.length; p += 4)
            assert.ok(Math.max(a.frame[p], a.frame[p + 1], a.frame[p + 2]) <= a.frame[p + 3], `${effect} at ${p / 4}`);
    }
    // The rainbow under the box, across it.
    const rainbow = new SelectorFx(320, 240);
    rainbow.setEffect("Rainbow");
    rainbow.tick(box);
    for (let p = 0; p < rainbow.frame.length; p += 4) {
        if (!rainbow.frame[p + 3])
            continue;
        const x = (p / 4) % 320, y = Math.floor(p / 4 / 320);
        assert.ok(y >= box.y + box.h && x >= box.x && x < box.x + box.w, `rainbow at ${x},${y}`);
    }
});

test("a selector draws nothing without a box or an effect, and stops clear", () => {
    const fx = new SelectorFx(320, 240);
    fx.setEffect("Sparkles");
    for (let i = 0; i < 10; ++i)
        assert.equal(fx.tick(null), false);
    assert.ok(fx.blank && fx.frame.every(v => v === 0));
    for (let i = 0; i < 10; ++i)
        fx.tick({ x: 40, y: 50, w: 120, h: 12 });
    assert.ok(!fx.blank);
    // Its last frame a clear one, to be drawn too; then nothing.
    assert.equal(fx.stop(), true);
    assert.ok(fx.blank && fx.frame.every(v => v === 0));
    assert.equal(fx.stop(), false);
    fx.setEffect("Rainbow");
    fx.tick({ x: 40, y: 50, w: 120, h: 12 });
    assert.equal(fx.tick(null), true, "the rainbow cleared once its box goes");
    assert.ok(fx.blank && fx.frame.every(v => v === 0));
    assert.equal(fx.tick(null), false);
    fx.setEffect("Nothing");
    assert.equal(fx.kind, "");
    assert.equal(fx.tick({ x: 40, y: 50, w: 120, h: 12 }), false);
});

// The properties each of OrbLook.qml's custom materials sets its shaders, by
// the shader's file: a colour a vec4, a number a float, a texture a sampler2D.
function orbMaterials() {
    const qml = readFileSync(join(root, "modules/arcade/views/OrbLook.qml"), "utf8");
    const types = { color: "vec4", real: "float", TextureInput: "sampler2D" };
    const found = {};
    for (let at = qml.indexOf("CustomMaterial {"); at >= 0; at = qml.indexOf("CustomMaterial {", at + 1)) {
        let depth = 0, end = at;
        for (let i = qml.indexOf("{", at); i < qml.length; ++i) {
            depth += qml[i] === "{" ? 1 : qml[i] === "}" ? -1 : 0;
            if (depth === 0) {
                end = i;
                break;
            }
        }
        const block = qml.slice(at, end);
        const properties = Object.fromEntries([...block.matchAll(/^\s*property (color|real|TextureInput) (\w+)/gm)]
            .map(([, type, name]) => [name, types[type]]));
        for (const [, shader] of block.matchAll(/"orb\/(\w+)\.frag"/g))
            found[shader] = properties;
    }
    return found;
}

test("the Orb look's shaders made WebGL's, the app's code as it is, taking what its materials set them", () => {
    assert.deepEqual(SHADER_FILES.slice().sort(), readdirSync(join(root, "modules/arcade/views/orb"))
        .filter(f => /\.(vert|frag)$/.test(f)).sort());
    const qml = orbMaterials();
    assert.deepEqual(Object.keys(qml).sort(), ["fog", "fogLive", "glass", "screen"]);
    for (const [name, material] of Object.entries(MATERIALS)) {
        const vertex = readFileSync(join(root, "modules/arcade/views/orb", material.vertex), "utf8");
        const made = fromQt3D(vertex, "vertex");
        assert.match(made, /^#version 300 es\nprecision highp float;\n/, name);
        assert.ok(made.endsWith(vertex), `${name}: its vertex shader as it is`);
        for (const builtIn of ["VERTEX", "NORMAL", "UV0", "MODEL_MATRIX", "NORMAL_MATRIX", "MODELVIEWPROJECTION_MATRIX", "CAMERA_POSITION"])
            assert.match(made, new RegExp(`\\b${builtIn};`), `${name}: ${builtIn}`);
        // The sheets' stand-in for a PrincipledMaterial is the page's own.
        if (!material.fragment)
            continue;
        const source = readFileSync(join(root, "modules/arcade/views/orb", material.fragment), "utf8");
        const fragment = fromQt3D(source, "fragment", material.properties);
        assert.ok(fragment.endsWith(source), `${name}: its fragment shader as it is`);
        assert.deepEqual(material.properties, qml[material.fragment.slice(0, -5)], `${name}: OrbLook.qml's properties`);
        for (const [property, type] of Object.entries(material.properties))
            assert.ok(fragment.includes(`uniform ${type} ${property};`), `${name}: ${property}`);
        assert.match(fragment, /out vec4 FRAGCOLOR;/);
    }
});

test("the Orb look's meshes, made as OrbLook.qml makes them", () => {
    // A closed tube round the panel's outline: a ring of sides a corner, two
    // triangles a side between rings, every normal of length 1.
    const outline = chamfered(0, 0, 330, 500, 24);
    assert.deepEqual(outline[0], [-165 + 24, 250]);
    const t = tube(outline, 6, 10, true);
    assert.equal(t.positions.length, outline.length * 10);
    assert.equal(t.indexes.length, outline.length * 10 * 6);
    assert.ok(t.normals.every(n => Math.abs(Math.hypot(...n) - 1) < 1e-9));
    assert.ok(t.indexes.every(i => i < t.positions.length));
    // An open tube has one ring fewer between.
    assert.equal(tube([[0, 0, 0], [10, 0, 0]], 3, 8, false).indexes.length, 8 * 6);
    // A slab: its two faces fanned, four corners a side.
    const s = slab(outline, -8, 10);
    assert.equal(s.positions.length, 2 * outline.length + 4 * outline.length);
    assert.equal(s.indexes.length, 2 * 3 * (outline.length - 2) + 6 * outline.length);
    assert.deepEqual([Math.min(...s.positions.map(p => p[2])), Math.max(...s.positions.map(p => p[2]))], [-13, -3]);
    // The selected bar deeper and further right.
    const right = m => Math.max(...m.positions.map(p => p[0])), deep = m => Math.max(...m.positions.map(p => p[2]));
    assert.deepEqual([right(bar(false)), right(bar(true)), deep(bar(false)), deep(bar(true))], [149, 157, 11, 15]);
});

test("the Orb look's nodes turned as Qt Quick 3D turns them, its colours in linear light as Qt gives them", () => {
    const near = (a, b) => a.every((v, i) => Math.abs(v - b[i]) < 1e-9);
    // Round y, its right side away: x to -z.
    assert.ok(near(point(node(IDENTITY, { ry: 90 }), [1, 0, 0]), [0, 0, -1]));
    // Round z, then x, then y (QQuaternion::fromEulerAngles()); then the
    // position: x goes to y, to z, to x; y to -x, stays, to z.
    const m = node(IDENTITY, { x: 5, rx: 90, ry: 90, rz: 90 });
    assert.ok(near(point(m, [1, 0, 0]), [6, 0, 0]));
    assert.ok(near(point(m, [0, 1, 0]), [5, 0, 1]));
    // Scale before the turn: a unit along x scaled by 2 and turned.
    assert.ok(near(point(node(IDENTITY, { ry: 90, s: [2, 1, 1] }), [1, 0, 0]), [0, 0, -2]));
    // Qt's curve: a grey of 0.5 at 0.21497 (55 of 255, as Qt Quick 3D draws it).
    const [r, , , a] = linear([0.5, 0.5, 0.5]);
    assert.ok(Math.abs(r - 0.21497) < 1e-4 && a === 1);
    assert.equal(Math.round(r * 255), 55);
});

test("the Orb theme draws the Arcade screen in its look, its rows on its panel", () => {
    const orb = lookOf(looks, settings({ osd_theme: "orb", color_scheme: "", orb_fog: "Picture" }));
    assert.deepEqual([orb.orb, orb.orbFogLive, orb.primary, orb.surface],
                     [true, false, looks.themes.orb.colors.primary, looks.themes.orb.colors.surface]);
    assert.equal(lookOf(looks, settings({ osd_theme: "orb", orb_fog: "Live" })).orbFogLive, true);
    assert.equal(lookOf(looks, settings({ osd_theme: "inferno" })).orb, false);
    // Eight rows, never the wheel, its design as large as fits above the help
    // line (ArcadeScreen.qml's orbScale), in the middle across.
    const L = arcadeLayout({ ...orb, arcade: { ...orb.arcade, listStyle: "3D Curved" } });
    assert.deepEqual([L.perPage, L.wheel, ORB_ROWS], [8, false, 8]);
    assert.ok(Math.abs(L.orbScale - (552 - 90) / 520) < 1e-9);
    assert.ok(Math.abs(L.orbLeft + 360 * L.orbScale - 480) < 1e-9);
    // The keys at its foot: COIN where it buys a credit, not on Search.
    const all = ARCADE_FILTERS[0], search = ARCADE_FILTERS.find(f => f.id === "search");
    const words = pairs => pairs.map(p => p.word);
    assert.deepEqual(words(arcadeHintPairs({}, all, all.games[0])), ["BACK", "COIN", "PLAY", "OPTIONS"]);
    assert.deepEqual(words(arcadeHintPairs({}, search, search.games[1])), ["BACK", "PLAY", "OPTIONS"]);
    assert.deepEqual(words(arcadeHintPairs({}, search, search.games[0])), ["BACK", "SEARCH"]);
    assert.deepEqual(words(arcadeHintPairs({ typing: true }, search, search.games[0])), ["DONE", "MOVE", "TYPE"]);
});
