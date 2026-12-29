// OSD/OS Setup's settings against the app's own: schema.json as
// scripts/build-site.py makes it, each row one the app has, offering the
// values the app takes, in the page's views, the website's files all there
// (the landing page's pictures and themes, and Setup's live preview, the
// app's shaders, the Orb look's and the skins' pictures among them), the looks
// the preview draws as Main.qml has them, and the time zones the card has.
//   node --test tests/site/*.test.mjs
import { test, after } from "node:test";
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { existsSync, mkdtempSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { fileURLToPath } from "node:url";
import * as core from "../../site/setup/js/core.mjs";

const root = fileURLToPath(new URL("../..", import.meta.url));
const out = mkdtempSync(join(tmpdir(), "osdos-site-"));
after(() => rmSync(out, { recursive: true, force: true }));
execFileSync("python3", ["-I", join(root, "scripts/build-site.py"), out], { stdio: "ignore" });
const setup = join(out, "setup");
const schema = JSON.parse(readFileSync(join(setup, "schema.json"), "utf8"));
const read = path => readFileSync(join(root, path), "utf8");
// Settings' source: the page, and the rows it makes its pages of.
const settingsQml = read("views/Settings.qml") + read("views/SettingsPages.js");
const mainQml = read("Main.qml");
const appRows = schema.app.flatMap(group => group.settings);
const valuesOf = row => row.options.map(([, value]) => String(value));

// The names a QML list (`name: [...]` or `var name = [...]`) or object of
// presets (`name: ({ "A": ..., })`) holds.
function qmlNames(source, name) {
    const list = source.match(new RegExp(`${name}\\s*[:=]\\s*\\[([^\\]]*)\\]`));
    if (list)
        return [...list[1].matchAll(/"([^"]+)"/g)].map(m => m[1]);
    const object = source.match(new RegExp(`${name}\\s*:\\s*\\(\\{([\\s\\S]*?)\\}\\)`));
    assert.ok(object, `${name} in the QML`);
    // The keys at the block's own depth: a scheme's colours lie deeper.
    const keys = [...object[1].matchAll(/^( *)"([^"]+)"\s*:/gm)].map(m => [m[1].length, m[2]]);
    const depth = Math.min(...keys.map(([d]) => d));
    return keys.filter(([d]) => d === depth).map(([, key]) => key);
}

// Every file a page's HTML and CSS name, there beside it (a recording the
// script swaps in too); a link to another page or a fragment isn't a file,
// and a query is the page's own (setup/?device=arcade).
function filesNamed(folder, html, css) {
    const named = [];
    for (const [, path] of readFileSync(join(folder, html), "utf8").matchAll(/(?:href|src|data-recording)="([^":#?]+)(?:\?[^":#]*)?"/g))
        named.push([html, path]);
    for (const [, path] of readFileSync(join(folder, css), "utf8").matchAll(/url\("([^"]+)"\)/g))
        named.push([css, path]);
    return named;
}

test("the website's files are all there", () => {
    // The landing page, at the root.
    for (const file of ["index.html", "style.css", "js/home.js", "js/live.mjs", "themes.json", ".nojekyll",
                        "fonts/VCR_OSD_MONO_1.001.ttf", "fonts/LICENSE-vcr-osd-mono.txt", "img/icon-16.png", "img/icon-32.png"])
        assert.ok(existsSync(join(out, file)), file);
    for (const [file, path] of filesNamed(out, "index.html", "style.css"))
        assert.ok(existsSync(join(out, path)), `${file}'s ${path}`);
    const landing = readFileSync(join(out, "index.html"), "utf8");
    assert.ok(landing.includes('href="setup/"'), "the landing page leads to Setup");
    // An MP4 recording plays in the video beside its still, muted and put
    // away until it plays: the tour's, and the theme preview's (Orb's).
    assert.match(landing, /data-recording="assets\/tour\.mp4"[^>]*>\s*<video id="tour-video"[^>]*\bmuted\b[^>]*\bhidden\b/,
                 "the tour's video beside its still");
    assert.match(landing, /<img id="theme-image"[^>]*>\s*<video id="theme-video"[^>]*\bmuted\b[^>]*\bhidden\b/,
                 "the theme preview's video beside its still");
    // Nothing of the page from elsewhere: no script, style, font or picture
    // off the site.
    const loads = [...landing.matchAll(/<(?:script|img)\b[^>]*\bsrc="([^"]+)"|<link\b[^>]*\brel="(?:stylesheet|icon|preload)"[^>]*\bhref="([^"]+)"/g)]
        .map(m => m[1] || m[2]);
    assert.ok(loads.length >= 4 && loads.every(u => !/^(?:https?:)?\/\//.test(u)), `nothing loaded from elsewhere: ${loads.join(" ")}`);
    assert.ok(!/url\(["']?(?:https?:)?\/\//.test(readFileSync(join(out, "style.css"), "utf8")), "no style from elsewhere");
    execFileSync("node", ["--check", join(out, "js/home.js")], { stdio: "ignore" });
    // The live screens: Setup's preview, imported from under setup/.
    execFileSync("node", ["--check", join(out, "js/live.mjs")], { stdio: "ignore" });
    for (const [, path] of readFileSync(join(out, "js/live.mjs"), "utf8").matchAll(/^import [^;]* from "(\.[^"]+)";/gm))
        assert.ok(existsSync(join(out, "js", path)), `js/live.mjs's ${path}`);
    assert.match(landing, /<script type="module" src="js\/live\.mjs"><\/script>/);
    for (const id of ["arcade-live", "theme-live"])
        assert.match(landing, new RegExp(`<figure [^>]*id="${id}"[^>]*>[\\s\\S]*?<img `), `${id} keeps its still`);
    // The wordmark: the logo's letters alone, cut to them.
    const wordmark = readFileSync(join(out, "assets/osdos-wordmark.svg"), "utf8");
    assert.match(wordmark, /viewBox="58 31 323 64"/);
    assert.ok(!wordmark.includes('<rect'), "no ground and no rule");
    assert.equal(wordmark.match(/<path /g).length, 1, "the letters alone, not the line");
    // OSD/OS Setup, under setup/.
    for (const file of ["index.html", "style.css", "js/core.mjs", "js/page.mjs", "schema.json",
                        "fonts/VCR_OSD_MONO_1.001.ttf", "fonts/LICENSE-vcr-osd-mono.txt", "img/logo.svg", "img/logo-bug.svg", "img/arcade.svg",
                        "img/icon-16.png", "img/icon-32.png"])
        assert.ok(existsSync(join(setup, file)), `setup/${file}`);
    for (const file of readdirSync(join(root, "site/setup/js/preview")))
        assert.ok(existsSync(join(setup, "js/preview", file)), `setup/js/preview/${file}`);
    for (const [file, path] of filesNamed(setup, "index.html", "style.css"))
        assert.ok(existsSync(join(setup, path)), `setup/${file}'s ${path}`);
    assert.ok(readFileSync(join(setup, "index.html"), "utf8").includes('href="../"'), "Setup leads back to the landing page");
    // Every module the page's scripts import, where they import it from.
    for (const dir of ["js", "js/preview"]) {
        for (const file of readdirSync(join(setup, dir)).filter(f => f.endsWith(".mjs"))) {
            const source = readFileSync(join(setup, dir, file), "utf8");
            for (const [, path] of source.matchAll(/^import [^;]* from "(\.[^"]+)";/gm))
                assert.ok(existsSync(join(setup, dir, path)), `setup/${dir}/${file}'s ${path}`);
        }
    }
});

test("the landing page's themes are the app's, the ones Setup offers, each with its colours and pictures", () => {
    const themes = JSON.parse(readFileSync(join(out, "themes.json"), "utf8"));
    const folders = readdirSync(join(root, "assets/themes"))
        .filter(folder => existsSync(join(root, "assets/themes", folder, "theme.json"))).sort();
    assert.deepEqual(themes.map(t => t.id).sort(), folders);
    const offered = valuesOf(appRows.find(r => r.key === "osd_theme")).filter(v => v !== "" && v !== "Off");
    assert.deepEqual(offered.sort(), folders, "Setup offers every theme, Orb among them");
    for (const theme of themes) {
        assert.equal(theme.name, JSON.parse(read(`assets/themes/${theme.id}/theme.json`)).name);
        assert.ok(theme.about.length > 0, `${theme.id}'s line`);
        assert.match(theme.primary, /^#[0-9A-Fa-f]{6}$/, theme.id);
        assert.match(theme.surface, /^#[0-9A-Fa-f]{6}$/, theme.id);
        assert.match(theme.recording, /\.(?:gif|mp4)$/, theme.id);
        for (const file of [theme.still, theme.recording])
            assert.ok(existsSync(join(out, file)), `${theme.id}'s ${file}`);
    }
    // Orb's look is the Arcade screen's alone: its recording, an MP4, is
    // made there, and its line says so.
    const orb = themes.find(t => t.id === "orb");
    assert.match(orb.recording, /\.mp4$/);
    assert.match(orb.recorded, /Arcade screen/);
    assert.ok(themes.filter(t => t.id !== "orb").every(t => !("recorded" in t)), "the others recorded in the menus");
});

test("the Orb look's shaders and fog picture, as they are, where the preview reads them", () => {
    const orb = join(root, "modules/arcade/views/orb");
    const files = readdirSync(orb).filter(f => /\.(vert|frag)$/.test(f) || f === "fog.png");
    assert.ok(files.includes("glass.frag") && files.includes("fog.png"));
    for (const file of files)
        assert.ok(readFileSync(join(setup, "orb", file)).equals(readFileSync(join(orb, file))), file);
    // Orb's theme says so to the preview.
    assert.equal(schema.looks.themes.orb.arcade, "orb");
});

test("the live preview draws with the app's own shaders, as they are", () => {
    const frags = readdirSync(join(root, "shaders")).filter(f => f.endsWith(".frag"));
    assert.deepEqual(schema.looks.shaders, frags.map(f => f.slice(0, -5)).sort());
    for (const file of frags)
        assert.equal(readFileSync(join(setup, "shaders", file), "utf8"), read(`shaders/${file}`), file);
    // Each background's and window change's shader, by the names Main.qml
    // gives them.
    const backgrounds = Object.values(schema.looks.background).flatMap(effect => [effect, ...(effect.parts || [])]);
    for (const name of [...backgrounds.map(effect => effect.shader), ...Object.values(schema.looks.transitionShaders)])
        assert.ok(schema.looks.shaders.includes(name), name);
    assert.ok(schema.looks.shaders.includes("effects"));
    // What the clouds and the seas are made of and the code on Data City's
    // towers, and the Demo's parts, each with its seconds: a whole number of
    // times in the effects' clock's hour.
    for (const name of ["fx-noise.png", "fx-code.png"])
        assert.ok(readFileSync(join(setup, "shaders", name)).equals(readFileSync(join(root, "assets/images", name))), name);
    const { parts } = schema.looks.background.Demo;
    assert.ok(parts.length >= 6 && parts.every(part => part.span > 0));
    assert.equal(3600 % parts.reduce((sum, part) => sum + part.span, 0), 0);
    assert.equal(schema.looks.background["Sea Night"].look, 1);
});

test("the looks the preview draws are Main.qml's, each theme's and each skin's", () => {
    const looks = schema.looks;
    // Every colour scheme Settings offers, with its two colours.
    for (const name of valuesOf(appRows.find(r => r.key === "color_scheme")).filter(v => v !== "" && v !== "Off")) {
        assert.match(looks.schemes[name].primary, /^#[0-9A-Fa-f]{6}$/, name);
        assert.match(looks.schemes[name].surface, /^#[0-9A-Fa-f]{6}$/, name);
    }
    assert.deepEqual(Object.keys(looks.screen).sort(), qmlNames(mainQml, "screenPresets").sort());
    assert.deepEqual(Object.keys(looks.text).sort(), qmlNames(mainQml, "textPresets").sort());
    assert.deepEqual(Object.keys(looks.background).sort(), qmlNames(mainQml, "backgroundPresets").sort());
    assert.deepEqual(looks.selector.slice().sort(), qmlNames(mainQml, "selectorPresets").sort());
    assert.deepEqual(looks.transition.slice().sort(), qmlNames(mainQml, "transitionPresets").sort());
    for (const knobs of [...Object.values(looks.screen), ...Object.values(looks.text)])
        assert.ok(Object.values(knobs).length && Object.values(knobs).every(v => typeof v === "number"));
    // Each theme Settings offers, and the pictures of every skin.
    const themes = valuesOf(appRows.find(r => r.key === "osd_theme")).filter(v => v !== "" && v !== "Off");
    assert.deepEqual(Object.keys(looks.themes).sort(), themes.sort());
    const skins = [...Object.values(looks.skins), ...Object.values(looks.themes).map(t => t.skin).filter(s => typeof s === "object")];
    assert.ok(skins.length > 0);
    for (const skin of skins) {
        for (const part of Object.values(skin)) {
            assert.ok(existsSync(join(setup, part.source)), part.source);
            assert.equal(part.border.length, 4);
            assert.ok(!("file" in part), "no path of the build's own");
        }
    }
    for (const theme of Object.values(looks.themes)) {
        if (typeof theme.skin === "string")
            assert.ok(theme.skin in looks.skins, theme.skin);
        if (typeof theme.colors === "string")
            assert.ok(theme.colors in looks.schemes, theme.colors);
    }
});

test("a skin's pictures only from its own folder, as the app takes them", () => {
    const dir = mkdtempSync(join(tmpdir(), "osdos-skin-"));
    try {
        const check = `
import importlib.util, json, os, pathlib, sys
spec = importlib.util.spec_from_file_location("site", sys.argv[1])
site = importlib.util.module_from_spec(spec)
spec.loader.exec_module(site)
root = pathlib.Path(sys.argv[2])
look = root / "look"
(look / "sub").mkdir(parents=True)
for name in ("look/a.png", "look/sub/b.png", "look/a.txt", "outside.png"):
    (root / name).write_bytes(b"x")
os.symlink(root / "outside.png", look / "link.png")
parts = {}
for image in ("a.png", "sub/b.png", "sub/../a.png", "../outside.png", str(root / "outside.png"), "link.png", "a.txt", ""):
    part = site.skin_part({"image": image, "border": [1, 2, 3, 4.5]}, look, "skins/look")
    parts[image] = part and {"source": part["source"], "border": part["border"]}
print(json.dumps(parts))`;
        const parts = JSON.parse(execFileSync("python3", ["-I", "-B", "-c", check, join(root, "scripts/build-site.py"), dir], { encoding: "utf8" }));
        // A side of the border a whole number, or none (QJsonValue::toInt()).
        const kept = { source: "skins/look/a.png", border: [1, 2, 3, 0] };
        assert.deepEqual(parts["a.png"], kept);
        assert.deepEqual(parts["sub/b.png"], { source: "skins/look/sub/b.png", border: [1, 2, 3, 0] });
        assert.deepEqual(parts["sub/../a.png"], kept);
        for (const image of Object.keys(parts).filter(i => !["a.png", "sub/b.png", "sub/../a.png"].includes(i)))
            assert.equal(parts[image], null, image);
    } finally {
        rmSync(dir, { recursive: true, force: true });
    }
});

test("the time zones the card has, by their names there", () => {
    for (const zone of ["Europe/Istanbul", "Asia/Kolkata", "Europe/Kyiv", "America/New_York", "UTC"])
        assert.ok(schema.zones.includes(zone), zone);
    // tzdata-legacy's older names, which a browser may offer, aren't on the card.
    for (const zone of ["Asia/Calcutta", "Europe/Kiev", "US/Eastern"])
        assert.ok(!schema.zones.includes(zone), zone);
});

test("a theme's parts and the sliders' ends, as Settings has them", () => {
    assert.deepEqual(appRows.filter(r => r.theme_part).map(r => r.key).sort(), qmlNames(settingsQml, "themeParts").sort());
    for (const row of appRows.filter(r => r.type.startsWith("slider"))) {
        assert.ok(settingsQml.includes(`startText: "${row.start_text}"`) && settingsQml.includes(`endText: "${row.end_text}"`),
                  `${row.key}: ${row.start_text} … ${row.end_text}`);
    }
});

test("a folder it didn't build isn't replaced", () => {
    const mine = mkdtempSync(join(tmpdir(), "osdos-not-site-"));
    try {
        writeFileSync(join(mine, "keep.txt"), "mine");
        assert.throws(() => execFileSync("python3", ["-I", join(root, "scripts/build-site.py"), mine], { stdio: "pipe" }));
        assert.equal(readFileSync(join(mine, "keep.txt"), "utf8"), "mine");
    } finally {
        rmSync(mine, { recursive: true, force: true });
    }
});

test("every General and TV / Movie row is one of Settings'", () => {
    assert.ok(appRows.length > 20);
    for (const row of appRows)
        assert.ok(settingsQml.includes(`"${row.key}"`), `app.${row.key} in views/Settings.qml or SettingsPages.js`);
});

test("the looks offered are the app's", () => {
    const offered = key => valuesOf(appRows.find(r => r.key === key)).filter(v => v !== "" && v !== "Off").sort();
    assert.deepEqual(offered("text_effect"), qmlNames(mainQml, "textPresets").sort());
    assert.deepEqual(offered("background_effect"), qmlNames(mainQml, "backgroundPresets").sort());
    assert.deepEqual(offered("screen_effect"), qmlNames(mainQml, "screenPresets").sort());
    assert.deepEqual(offered("selector_effect"), qmlNames(mainQml, "selectorPresets").sort());
    assert.deepEqual(offered("transition"), qmlNames(mainQml, "transitionPresets").sort());
    // Settings offers Main.qml's schemes (root.allSchemes), as the page does.
    assert.deepEqual(offered("color_scheme"), qmlNames(mainQml, "schemes").sort());
    assert.match(settingsQml, /partRow\("color_scheme",[^)]*root\.allSchemes/);
    const folders = dir => readdirSync(join(root, "assets", dir), { withFileTypes: true })
        .filter(e => e.isDirectory() && existsSync(join(root, "assets", dir, e.name, `${dir.slice(0, -1)}.json`)))
        .map(e => e.name).sort();
    assert.deepEqual(offered("osd_theme"), folders("themes"));
    assert.deepEqual(offered("skin"), folders("skins"));
    // Orb Fog with a theme of the Orb look, as Settings offers it.
    const fog = appRows.find(r => r.key === "orb_fog");
    assert.deepEqual([valuesOf(fog), fog.default, fog.shown_with], [["Picture", "Live"], "Picture", { key: "osd_theme", value: "orb" }]);
    assert.match(settingsQml, /key: "orb_fog",[\s\S]*?options: \["Picture", "Live"\]/);
});

test("YouTube's everyday rows come before its Advanced heading, their keys as saved", () => {
    const youtube = schema.modules.find(m => m.id === "com.osdos.youtube");
    const rows = youtube.settings.map(r => r.type === "heading" ? `# ${r.label}` : r.key);
    assert.deepEqual(rows, ["subscriptions", "playlists", "subtitles", "subtitle_language", "audio_language",
                            "resume_playback", "video_scaling", "display_shorts", "# Advanced",
                            "playback_resolution", "video_codec", "max_frame_rate", "playback_speed"]);
});

test("a manifest's choice with a label shows it over the value saved", () => {
    const weather = schema.modules.find(m => m.id === "com.osdos.weather");
    const row = weather.settings.find(r => r.key === "screen_time");
    assert.deepEqual(row.options, [["10 sec", "10 SEC"], ["30 sec", "30 SEC"], ["1 min", "60 SEC"]]);
    assert.equal(row.default, "10 SEC");
});

test("a manifest's condition on an app setting is passed over, the row shown whatever is set", () => {
    const manifest = JSON.parse(readFileSync(join(root, "modules/ambient_mode/manifest.json"), "utf8"));
    const inManifest = manifest.settings.find(r => r.key === "auto_launch");
    assert.equal(inManifest.shown_with.app, "startup_module");
    const ambient = schema.modules.find(m => m.id === "com.osdos.ambient_mode");
    const row = ambient.settings.find(r => r.key === "auto_launch");
    assert.ok(row, "Auto-Launch Playback is on the page");
    assert.equal(row.shown_with, undefined);
});

test("the rows of the page's Basic and Logins views", () => {
    const rows = [...appRows.map(r => ["app", r]), ...schema.modules.flatMap(m => m.settings.map(r => [m.id, r]))];
    for (const [scope, row] of rows)
        assert.ok(row.view === undefined || ["basic", "logins"].includes(row.view), `${scope}.${row.key}: ${row.view}`);
    const inView = view => rows.filter(([, r]) => r.view === view).map(([scope, r]) => `${scope}.${r.key}`).sort();
    // How the card starts, its look, the monitor's way round and the
    // arcade's playing together; what it signs in with.
    assert.deepEqual(inView("basic"), ["app.monitor", "app.osd_theme", "app.startup_module",
                                       "com.osdos.arcade.lan_play", "com.osdos.arcade.online_play",
                                       "com.osdos.weather.location"]);
    assert.deepEqual(inView("logins"), ["com.osdos.arcade.online_name", "com.osdos.emby.server_url",
                                        "com.osdos.jellyfin.server_url", "com.osdos.netflix.tmdb_api_key",
                                        "com.osdos.plex.auto_sign_in", "com.osdos.prime_video.tmdb_api_key"]);
    // A line typed on the device (a manifest's "text" row) is a line of text
    // here, a key hidden as a password is.
    const typed = rows.filter(([, r]) => ["server_url", "location", "tmdb_api_key"].includes(r.key));
    assert.equal(typed.length, 5);
    for (const [scope, row] of typed) {
        assert.equal(row.type, "text", `${scope}.${row.key}`);
        assert.equal(!!row.secret, row.key === "tmdb_api_key", `${scope}.${row.key}`);
    }
    // A list of typed lines (a manifest's "text_list" row) is a line each
    // here, none unless typed, no more or longer than the app takes.
    const lists = rows.filter(([, r]) => r.type === "lines").map(([scope, r]) => `${scope}.${r.key}`).sort();
    assert.deepEqual(lists, ["com.osdos.weather.music_list", "com.osdos.weather.other_places",
                             "com.osdos.youtube.playlists", "com.osdos.youtube.subscriptions"]);
    for (const [scope, row] of rows.filter(([, r]) => r.type === "lines")) {
        assert.deepEqual(row.default, [], `${scope}.${row.key}`);
        assert.ok(row.max_length > 0 && row.max_lines > 0, `${scope}.${row.key}`);
    }
    // A module's views name its own rows.
    const extra = JSON.parse(read("site/setup/schema-extra.json"));
    for (const [id, more] of Object.entries(extra.modules)) {
        const keys = schema.modules.find(m => m.id === id).settings.map(r => r.key);
        for (const key of Object.keys(more.views || {}))
            assert.ok(keys.includes(key), `${id}'s view of ${key}`);
    }
});

test("each module's rows are its manifest's, with values it takes", () => {
    const manifests = new Map();
    for (const dir of readdirSync(join(root, "modules"))) {
        const path = join(root, "modules", dir, "manifest.json");
        if (existsSync(path)) {
            const manifest = JSON.parse(readFileSync(path, "utf8"));
            manifests.set(manifest.id, manifest);
        }
    }
    assert.deepEqual(schema.modules.map(m => m.id).sort(), [...manifests.keys()].sort());
    for (const module of schema.modules) {
        const keys = new Set();
        const walk = settings => settings.forEach(s => { keys.add(s.key); walk(s.settings || []); });
        walk(manifests.get(module.id).settings || []);
        for (const row of module.settings.filter(r => r.type !== "heading"))
            assert.ok(keys.has(row.key) || ["server_url"].includes(row.key), `${module.id}: ${row.key} in its manifest`);
    }
    const startOn = valuesOf(appRows.find(r => r.key === "startup_module")).filter(v => v !== "None");
    for (const id of startOn)
        assert.ok(manifests.has(id), `Start On's ${id}`);
});

// The modules in the main menu's order, as AppCore makes it: by group (TV /
// Movie, Arcade, the rest), then by each manifest's menu_order. Setup's page,
// its preview's main menu and Start On's choices take them so.
test("the modules in the main menu's order", () => {
    const menu = ["local_files", "playlists", "plex", "jellyfin", "emby", "youtube", "netflix", "prime_video",
                  "nfc_reader", "weather", "ambient_mode", "arcade", "highscores", "scripts"]
        .map(name => `com.osdos.${name}`);
    assert.deepEqual(schema.modules.map(m => m.id), menu);
    const startOn = valuesOf(appRows.find(r => r.key === "startup_module")).filter(v => v !== "None");
    assert.deepEqual(startOn, menu);
});

test("Arcade's rows without the headings Settings groups them under, each shown as the app has it", () => {
    const arcade = schema.modules.find(m => m.id === "com.osdos.arcade").settings;
    // The manifest's "section" rows are the device's headings alone.
    assert.ok(arcade.every(r => r.key !== undefined || r.type === "heading"));
    assert.ok(!arcade.some(r => ["Games", "Arcade Screen", "Online and LAN"].includes(r.label)));
    const attract = arcade.find(r => r.key === "attract_after");
    assert.deepEqual(attract.shown_with, { key: "screen", value: "Arcade" });
    assert.deepEqual(attract.shown_unless, { key: "attract_mode", value: "Off" });
    // Its times written as the menus write them, over the values saved.
    assert.deepEqual(attract.options, [["30 sec", "30 Seconds"], ["1 min", "1 Minute"], ["2 min", "2 Minutes"],
                                       ["5 min", "5 Minutes"]]);
    assert.equal(attract.default, "1 Minute");
    // A condition on the theme isn't passed on.
    assert.equal(arcade.find(r => r.key === "list_style").shown_unless, undefined);
    // Game Pictures' own setting, by its names over the values saved.
    const pictures = arcade.find(r => r.key === "pictures_source");
    // Named Source, short enough beside RetroAchievements in Camcorder.
    assert.equal(pictures.label, "Source");
    assert.deepEqual(pictures.options.map(([name]) => name), ["Both", "RetroAchievements", "progetto-SNAPS", "Off"]);
    assert.deepEqual(pictures.options[0], ["Both", "RetroAchievements, then progetto-SNAPS"]);
    assert.equal(pictures.default, "RetroAchievements, then progetto-SNAPS");

    // On the device, Enabled and then the groups' headings, in order, with
    // High Scores' own row named so, and a help line on every row.
    const read = dir => JSON.parse(readFileSync(join(root, "modules", dir, "manifest.json"), "utf8")).settings;
    const rows = read("arcade");
    assert.equal(rows[0].key, "enabled");
    assert.deepEqual(rows.filter(r => r.type === "section").map(r => r.label),
                     ["Modules", "Games", "Arcade Screen", "Playing", "Scores and Pictures", "Online and LAN", "Emulators"]);
    assert.equal(read("highscores")[0].label, "High Scores");
    const walk = list => list.flatMap(r => [r, ...walk(r.settings || [])]);
    for (const row of walk(rows).concat(read("highscores")).filter(r => r.type !== "section"))
        assert.ok(row.description, `${row.key} has a help line`);
});

// The recomp engines, on or off as the Arcade's modules are on the device,
// first of its rows, in the projects' order, off unless set (a device's
// package may bring one, on there), and read back from a device's codes.
test("Arcade's recomp engines are toggles, first of its rows", () => {
    const projects = JSON.parse(readFileSync(join(root, "modules/arcade/recomp-projects.json"), "utf8")).projects;
    const arcade = schema.modules.find(m => m.id === "com.osdos.arcade").settings;
    const engines = arcade.filter(r => r.key?.startsWith("recomp_on."));
    assert.deepEqual(engines.map(r => r.key), projects.map(p => `recomp_on.${p.id}`));
    assert.deepEqual(engines.map(r => r.label), projects.map(p => p.name));
    assert.deepEqual(arcade.slice(0, engines.length), engines);
    for (const row of engines) {
        assert.deepEqual([row.type, row.on, row.off, row.default], ["toggle", true, false, false]);
        // Without what the device's help line says of the page it opens.
        assert.doesNotMatch(row.help, /Select|removal/);
        assert.match(row.help, /\. \[ON\] Downloaded from its project's releases the first time/);
    }
    const read = core.fitImport({ config: { modules: { "com.osdos.arcade": {
        recomp_on: { cps2recomp: true, another: true }, recomp_known: ["cps2recomp"] } } } }, schema);
    assert.deepEqual(read.state.config, { modules: { "com.osdos.arcade": { recomp_on: { cps2recomp: true } } } });
    assert.deepEqual(read.dropped, ["modules.com.osdos.arcade.recomp_on.another", "modules.com.osdos.arcade.recomp_known"]);
});

// The rows for how the emulators play and how a game over the network is
// shown, in their groups on the device, each with the default the backend
// takes while nothing is saved (ArcadeBackend::applySetting(), GameSystem).
test("Arcade's emulator and network rows in their groups, with the backend's defaults", () => {
    const rows = JSON.parse(readFileSync(join(root, "modules/arcade/manifest.json"), "utf8")).settings;
    const groupOf = key => {
        let group = "";
        for (const row of rows) {
            if (row.type === "section")
                group = row.label;
            if (row.key === key || (row.settings || []).some(r => r.key === key))
                return row.settings ? `${group} / ${row.label}` : group;
        }
        return "";
    };
    assert.equal(groupOf("show_ping"), "Online and LAN");
    assert.equal(rows[rows.findIndex(r => r.key === "online_name") + 1].key, "show_ping");
    // Recomp Input Delay after LAN Sync, Auto unless chosen, a frame count
    // or Auto in each choice as the backend reads it.
    assert.equal(groupOf("recomp_input_delay"), "Online and LAN");
    assert.equal(rows[rows.findIndex(r => r.key === "lan_sync") + 1].key, "recomp_input_delay");
    const delay = rows.find(r => r.key === "recomp_input_delay");
    assert.equal(delay.default, "Auto");
    for (const option of delay.options)
        assert.match(option, /^(Auto|[0-8] Frames?)$/);
    assert.equal(groupOf("sound_buffer"), "Emulators");
    assert.equal(groupOf("cpu_full_speed"), "Emulators");
    assert.equal(groupOf("show_stats"), "Emulators");
    assert.equal(rows[rows.findIndex(r => r.key === "cpu_full_speed") + 1].key, "show_stats");
    assert.equal(groupOf("mame_vsync"), "Emulators / Emulator Video");
    assert.equal(groupOf("frame_buffers"), "Emulators / Emulator Video");
    assert.equal(groupOf("own_video_mode"), "Emulators / Emulator Video");

    const arcade = schema.modules.find(m => m.id === "com.osdos.arcade").settings;
    const row = key => arcade.find(r => r.key === key);
    assert.deepEqual([row("show_ping").type, row("show_ping").default], ["toggle", false]);
    assert.deepEqual(row("show_ping").shown_with, [{ key: "online_play", value: "On" }, { key: "lan_play", value: "On" }]);
    assert.deepEqual([row("cpu_full_speed").type, row("cpu_full_speed").default], ["toggle", true]);
    // Game's Own Mode: Auto unless it is set, on the page as on the device.
    assert.equal(row("own_video_mode").default, "Auto");
    assert.deepEqual(valuesOf(row("own_video_mode")), ["Auto", "On", "Off"]);
    // Integer Scale: Off unless it is set.
    assert.equal(row("integer_scale").default, "Off");
    assert.equal(row("own_video_mode").label, "Game's Own Mode");
    assert.deepEqual(valuesOf(row("mame_vsync")), ["Auto", "On", "Off"]);
    assert.deepEqual(valuesOf(row("frame_buffers")), ["Auto", "Two", "Three"]);
    assert.deepEqual(valuesOf(row("sound_buffer")), ["Auto", "RetroArch's"]);
    // Show Stats: off unless set, as libretro::statsOf() reads a value it
    // doesn't know; each value's help in the row's own words.
    assert.deepEqual(valuesOf(row("show_stats")), ["Off", "FPS", "FPS + System"]);
    assert.equal(row("show_stats").default, "Off");
    const stats = rows.find(r => r.key === "show_stats").description;
    for (const value of ["[OFF]", "[FPS]", "[FPS + SYSTEM]"])
        assert.ok(stats.includes(value), value);
    for (const key of ["mame_vsync", "frame_buffers", "sound_buffer"])
        assert.equal(row(key).default, "Auto", key);
    // Online Name's help names where the device's name is seen: System
    // Information, a row of System's own.
    const onlineName = rows.find(r => r.key === "online_name").description;
    assert.match(onlineName, /\(Settings → System → System Information\)/);
    assert.ok(settingsQml.includes('label: "System Information"'));
    // Vertical Games' help names Screen's row by the name it has, Rotation.
    const vertical = rows.flatMap(r => [r, ...(r.settings || [])]).find(r => r.key === "vertical_monitor");
    assert.match(vertical.description, /Settings > Screen > Rotation/);
    assert.ok(settingsQml.includes('label: "Rotation"'));
    // LAN Sync's help on Smooth says which machine should host, in the part
    // the help line shows with Smooth on the row.
    const lanSync = rows.find(r => r.key === "lan_sync").description;
    const smooth = lanSync.slice(lanSync.indexOf("[SMOOTH]"), lanSync.indexOf("[RESPONSIVE]"));
    assert.match(smooth, /the fastest machine on a cable should host/);
    // Relay Server's choices come from the backend on the device (the one
    // nearest the time zone marked): the page keeps the same five.
    assert.equal(rows.find(r => r.key === "relay_server").options_slot, "relayServerOptions");
    assert.deepEqual(valuesOf(row("relay_server")), ["New York", "Madrid", "São Paulo", "Singapore", "Chuncheon"]);
});

test("defaults are among the values, and rows show with rows that are there", () => {
    const scopes = [["app", appRows], ...schema.modules.map(m => [m.id, m.settings])];
    for (const [scope, rows] of scopes) {
        const keys = new Set(rows.map(r => r.key));
        for (const row of rows) {
            if (row.type === "choice")
                assert.ok(valuesOf(row).includes(String(row.default)), `${scope}.${row.key}: ${row.default}`);
            if (row.type === "toggle")
                assert.ok([row.on, row.off].includes(row.default), `${scope}.${row.key}: ${row.default}`);
            for (const c of [row.shown_with, row.shown_unless].flat().filter(Boolean))
                assert.ok(keys.has(c.key), `${scope}.${row.key} shows with ${c.key}`);
        }
    }
});

test("every display output is a preset the zip can carry, on the boards Settings offers it", () => {
    assert.ok(schema.presets.length > 10);
    for (const preset of schema.presets) {
        assert.ok(existsSync(join(setup, "presets", `osdos-display-${preset.id}.txt`)), preset.id);
        assert.ok(preset.models.length > 0 && preset.models.every(m => ["pi3", "pi4", "pi5"].includes(m)), preset.id);
        // Under its kind's heading, and with what the page says of it.
        assert.ok(preset.group && preset.about, preset.id);
    }
    assert.deepEqual(schema.presets.find(p => p.id === "hdmi").models, ["pi3", "pi4", "pi5"]);
    assert.ok(schema.countries.some(([, code]) => code === "TR"));
});
