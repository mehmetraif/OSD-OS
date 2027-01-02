// OSD/OS Setup's page: the form made from schema.json (scripts/build-site.py
// writes it from the app), what it holds, and the file it gives
// (core.mjs makes it). Only what is changed goes into the file, marked • on
// its line; ↺ takes a line out again. Three views show fewer of its lines or
// all of them (core.VIEWS); what any of them set stays set.
import * as core from "./core.mjs";
import { el } from "./dom.mjs";
import { Preview } from "./preview/preview.mjs";

let schema = null;
let state = fresh();
// The live preview, made once the schema is in and kept as the form is drawn
// again.
let preview = null;

function fresh() {
    return {
        // autoStartup: what Start On was before Arcade Cabinet set it
        // ({ was }), which TV puts back; null once it is the user's own.
        kind: "tv", showTv: false, autoStartup: null,
        model: "pi4",
        displayPreset: "",
        deviceName: "",
        wifiCountry: "", wifiSsid: "", wifiPassword: "", wifiHidden: false,
        passwordPlain: "", passwordHash: "",
        // Password login off until turned on: a key is the safer way in.
        sshEnabled: null, sshPasswordLogin: false, sshKeys: "",
        // The firewall left as the card has it until chosen.
        firewallEnabled: null,
        firewallHome: false,
        // The system's security updates likewise: on, on a new card.
        securityUpdates: null,
        timezone: "", keyboard: "",
        // raToken: a device's sign-in, its token, brought by its Export to
        // OSD/OS Setup in place of the password it doesn't keep.
        raUser: "", raPassword: "", raToken: "", raKey: "",
        config: {},
        // A module's favourites brought from a device or a file, by id:
        // games' sets (the Arcade's).
        favorites: {},
    };
}

// The form's view (core.VIEWS): Basic, Logins or Advanced, Basic at first;
// kept in the browser for the next visit, where it can be.
const VIEW_KEY = "osdos-setup-view";
let view = (() => {
    try {
        const kept = localStorage.getItem(VIEW_KEY);
        return core.VIEWS.some(v => v.id === kept) ? kept : "basic";
    } catch {
        return "basic";
    }
})();
// Whether the view shows a line of the form in `part` ("basic", "logins", or
// "advanced" for one Advanced alone shows).
const shows = part => core.inView(view, part);

function setView(id) {
    view = id;
    try {
        localStorage.setItem(VIEW_KEY, id);
    } catch {
        // Kept for this visit only.
    }
    render();
}

// The rows a theme gives (Settings' themeParts, marked theme_part in the
// schema): THEME while there is a theme, set back to it as one is chosen.
let THEME_PARTS = [];
const TV_GROUP = "TV / Movie";
// Settings → System → Firewall's choices, under its own names.
const FIREWALL = [["This Network", "on"], ["Home Networks", "home"], ["Off", "off"]];
// And Security Updates'.
const SECURITY_UPDATES = [["On", "on"], ["Off", "off"]];

// --- Small builders.
// A line: the label, dots, then its control against the line's end, and its
// help under it. `changed` marks it as in the file, with ↺ to take it out (a
// line without one keeps its room, so that every control ends alike).
function line(label, control, { help = "", changed = false, onReset = null, id = control.id } = {}) {
    const row = el("div", { class: "row" + (changed ? " changed" : "") },
        el("label", { for: id, text: label }),
        el("span", { class: "dots", "aria-hidden": "true" }),
        control,
        onReset ? el("button", { type: "button", class: "reset secondary", title: "Leave it as the card has it",
                                 id: changed && id ? `${id}-reset` : null, "data-focus-after": id || null,
                                 "aria-label": `${label}: leave it as the card has it`, onclick: onReset }, "↺")
                : el("span", { class: "reset", "aria-hidden": "true" }));
    const wrap = el("div", { class: "line" }, row);
    if (help)
        wrap.append(el("p", { class: "help", text: help }));
    return wrap;
}

// The same id each time the form is drawn, so that focus finds its line again.
function idFor(...path) {
    return "o-" + path.join("-").replace(/[^A-Za-z0-9_-]/g, "_");
}

// A choice of [label, value] options; one with a third item goes under that
// heading, with those after it that have the same.
function select(options, value, onchange, { id, leave = null } = {}) {
    const node = el("select", { id, onchange: e => onchange(e.target.value) },
        leave !== null ? el("option", { value: "", text: leave }) : null);
    let under = null;
    for (const [label, v, heading = ""] of options) {
        if (heading && under?.label !== heading)
            node.append(under = el("optgroup", { label: heading }));
        (heading ? under : node).append(el("option", { value: v, text: label }));
    }
    node.value = value;
    return node;
}

function checkbox(checked, onchange, { id, label = "" } = {}) {
    return el("input", { type: "checkbox", id, checked, "aria-label": label || null,
                         onchange: e => onchange(e.target.checked) });
}

// A checkbox with ON or OFF after it, as the app's toggles read; nothing
// after it while it is left as the card has it (`unset`).
function toggle(on, onchange, { id, unset = false } = {}) {
    const state = el("span", { class: "state", text: unset ? "" : on ? "ON" : "OFF" });
    return el("span", { class: "toggle" }, checkbox(on, value => {
        state.textContent = value ? "ON" : "OFF";
        onchange(value);
    }, { id }), state);
}

// A password with its SHOW / HIDE button; one shown stays shown as the form
// is drawn again.
const shownSecrets = new Set();
function secret(value, oninput, { id, placeholder = "", autocomplete = "off" } = {}) {
    const shown = shownSecrets.has(id);
    const input = el("input", { type: shown ? "text" : "password", id, value, placeholder, autocomplete,
                                spellcheck: "false", oninput: e => oninput(e.target.value) });
    const button = el("button", { type: "button", class: "secondary", id: `${id}-show`, "aria-pressed": String(shown),
                                  "aria-controls": id, text: shown ? "Hide" : "Show" });
    button.addEventListener("click", () => {
        const show = input.type === "password";
        input.type = show ? "text" : "password";
        button.textContent = show ? "Hide" : "Show";
        button.setAttribute("aria-pressed", String(show));
        if (show)
            shownSecrets.add(id);
        else
            shownSecrets.delete(id);
    });
    const wrap = el("span", { class: "secret" }, input, button);
    wrap.id = id + "-wrap";
    return wrap;
}

function text(value, oninput, { id, placeholder = "", maxlength = null, onchange = null } = {}) {
    return el("input", { type: "text", id, value, placeholder, spellcheck: "false", autocomplete: "off", maxlength,
                         oninput: e => oninput(e.target.value), onchange });
}

function section(title, help, ...children) {
    return el("section", {}, el("h2", { text: title }), help ? el("p", { class: "section-help", text: help }) : null,
              ...children);
}

function say(message, ok = false) {
    const status = document.getElementById("status");
    status.textContent = message;
    status.className = "status" + (ok ? " ok" : message ? " error" : "");
}

// --- The parts of the form.
// One of a few choices, each with what it means, the one chosen inverted as a
// menu's line: [value, name, about].
function chooser(name, label, choices, chosen, onchoose) {
    return el("div", { class: "kinds", role: "radiogroup", "aria-label": label },
        choices.map(([value, title, about]) => el("label", { class: "kind" + (chosen === value ? " chosen" : "") },
            el("input", { type: "radio", name, value, id: idFor(name, value), checked: chosen === value,
                          onchange: () => onchoose(value) }),
            el("span", { class: "kind-name", text: title }),
            el("span", { class: "kind-about", text: about }))));
}

// Which of the settings the form shows.
function views() {
    return section("Settings Shown", "Fewer of them, or all. What is set in one view stays set in the others, and goes into the file.",
        chooser("view", "Settings shown", core.VIEWS.map(v => [v.id, v.name, v.about]), view, setView));
}

// What the card goes into, first: a cabinet starts on the Arcade screen, and
// the TV's settings are put away.
function device() {
    if (!shows("basic"))
        return null;
    const kinds = [
        ["tv", "TV", "Films, series and arcade games on a TV: OSD/OS starts on its main menu, TV / Movie and Arcade side by side."],
        ["arcade", "Arcade Cabinet", "Arcade games in a cabinet, alone or with other machines on the network: OSD/OS starts on the Arcade screen, and the TV / Movie settings are put away."],
    ];
    return section("Device", "What the card goes into. The settings below follow it, and anything can still be changed.",
        chooser("kind", "Device", kinds, state.kind, setKind));
}

function setKind(kind) {
    if (kind === state.kind)
        return;
    state.kind = kind;
    const path = ["app", "startup_module"];
    const startup = core.getPath(state.config, path);
    if (kind === "arcade") {
        // On the Arcade screen from the start, its settings open below.
        if (startup === undefined || startup === "None") {
            core.setPath(state.config, path, core.ARCADE_MODULE);
            state.autoStartup = { was: startup };
        }
        openModules.add(core.ARCADE_MODULE);
    } else if (state.autoStartup && startup === core.ARCADE_MODULE) {
        if (state.autoStartup.was === undefined)
            core.deletePath(state.config, path);
        else
            core.setPath(state.config, path, state.autoStartup.was);
        state.autoStartup = null;
    }
    render();
}

function raspberryPi() {
    if (!shows("basic"))
        return null;
    const models = [["Raspberry Pi 5", "pi5"], ["Raspberry Pi 4", "pi4"], ["Raspberry Pi 3", "pi3"]];
    return section("Raspberry Pi", "Which Pi the card is for: the display outputs below are the ones it has.",
        line("Model", select(models, state.model, value => {
            state.model = value;
            const preset = schema.presets.find(p => p.id === state.displayPreset);
            if (preset && !preset.models.includes(value))
                state.displayPreset = "";
            render();
        }, { id: "model" })));
}

function displayOutput() {
    if (!shows("basic"))
        return null;
    let offered = schema.presets.filter(p => p.models.includes(state.model));
    // A cabinet's JAMMA board first.
    if (state.kind === "arcade")
        offered = [...offered.filter(p => p.id.startsWith("jamma-")), ...offered.filter(p => !p.id.startsWith("jamma-"))];
    // The kinds of output as Display Output's first step has them, one with
    // a single output here without a heading of its own.
    const alone = p => offered.filter(o => o.group === p.group).length === 1;
    const chosen = schema.presets.find(p => p.id === state.displayPreset);
    // Its warning once, as the paragraph under the line.
    const help = chosen ? chosen.about : "Leave as it is: a new card starts on HDMI.";
    return section("Display Output", "The picture's way out of the Pi, read as the Pi powers on: for a CRT or a JAMMA cabinet, the one it needs.",
        line("Output", select(offered.map(p => [p.label, p.id, alone(p) ? "" : p.group]), state.displayPreset, value => {
            state.displayPreset = value;
            render();
        }, { id: "display", leave: "Leave as it is" }), {
            help, changed: !!state.displayPreset,
            onReset: () => { state.displayPreset = ""; render(); },
        }),
        chosen && chosen.warning ? el("p", { class: "help warn", text: chosen.warning }) : null);
}

// The device's name in Advanced; Wi-Fi in Logins.
function network() {
    const named = shows("advanced"), wifi = shows("logins");
    if (!named && !wifi)
        return null;
    const name = state.deviceName ? core.hostnameFor(state.deviceName) : null;
    return section("Network", "The device's name tells it apart from others on the network (Settings → System → System Information shows it). Wi-Fi joins a network at start; Ethernet needs nothing.",
        named ? [
            line("Device Name", text(state.deviceName, value => { state.deviceName = value; refreshDeviceNameHelp(); markChanged("device-name", !!value); },
                                     { id: "device-name", placeholder: "osdos" }),
                 { changed: !!state.deviceName, onReset: () => { state.deviceName = ""; render(); } }),
            el("p", { class: "help" + (name && name.why ? " error" : ""), id: "device-name-help", text: deviceNameHelp() }),
        ] : null,
        wifi ? wifiLines() : null);
}

function wifiLines() {
    return [
        line("Wi-Fi Country", select(schema.countries, state.wifiCountry, value => { state.wifiCountry = value; render(); },
                                     { id: "wifi-country", leave: "Leave as it is" }),
             { help: "The country whose rules Wi-Fi keeps to. Raspberry Pi OS keeps Wi-Fi off until one is set.",
               changed: !!state.wifiCountry, onReset: () => { state.wifiCountry = ""; render(); } }),
        line("Wi-Fi Network", text(state.wifiSsid, value => { state.wifiSsid = value; refreshWifiHelp(); markChanged("wifi-ssid", !!value); },
                                   { id: "wifi-ssid", placeholder: "The network's name" }),
             { changed: !!state.wifiSsid, onReset: () => { state.wifiSsid = ""; state.wifiPassword = ""; state.wifiHidden = false; render(); } }),
        line("Wi-Fi Password", secret(state.wifiPassword, value => { state.wifiPassword = value; refreshWifiHelp(); },
                                      { id: "wifi-password", placeholder: "Empty for an open network" }),
             { id: "wifi-password" }),
        line("Hidden Network", toggle(state.wifiHidden, value => { state.wifiHidden = value; }, { id: "wifi-hidden" }),
             { id: "wifi-hidden", help: "On for a network that doesn't say its name." }),
        el("p", { class: "help", id: "wifi-help" }),
    ];
}

function deviceNameHelp() {
    if (!state.deviceName)
        return "Empty: the name it has (osdos on a new card).";
    const name = core.hostnameFor(state.deviceName);
    return name.why || `On the network as ${name.name} (${name.name}.local).`;
}

function refreshDeviceNameHelp() {
    const node = document.getElementById("device-name-help");
    if (!node)
        return;
    node.textContent = deviceNameHelp();
    node.classList.toggle("error", !!state.deviceName && !!core.hostnameFor(state.deviceName).why);
}

function wifiProblem() {
    if (!state.wifiSsid)
        return "";
    return core.checkWifi(state.wifiSsid, state.wifiPassword)
        || (state.wifiCountry ? "" : "Choose the Wi-Fi Country too: Wi-Fi stays off without one");
}

function refreshWifiHelp() {
    const node = document.getElementById("wifi-help");
    if (!node)
        return;
    const problem = wifiProblem();
    node.textContent = problem;
    node.classList.toggle("error", !!problem);
}

function markChanged(id, changed) {
    const node = document.getElementById(id);
    const row = node && node.closest(".row");
    if (row)
        row.classList.toggle("changed", changed);
}

// Time zones as the card has them: the zone list's names (build-site.py
// reads them from the time zone database), not a browser's older ones. pi's
// password, SSH, the firewall and the security updates in Logins, the time
// zone in Basic, the keyboard in Advanced alone.
function system() {
    const logins = shows("logins"), basic = shows("basic"), keyboard = shows("advanced");
    if (!logins && !basic && !keyboard)
        return null;
    const imported = state.passwordHash && !state.passwordPlain;
    const zones = schema.zones.map(z => [z.replace(/_/g, " "), z]);
    return section("System", "The user OSD/OS runs as, pi, and the system around it, as Raspberry Pi Imager would set them.",
        logins ? [
            line("pi's Password", secret(state.passwordPlain, value => { state.passwordPlain = value; markChanged("pi-password", !!value || !!state.passwordHash); },
                                         { id: "pi-password", placeholder: imported ? "Kept from the imported file" : "Empty: as it is",
                                           autocomplete: "new-password" }),
                 { id: "pi-password", changed: !!(state.passwordPlain || state.passwordHash),
                   help: `For logging in, over SSH too, and for sudo: ${core.PASSWORD_RULE}. Only its hash goes into the file.`,
                   onReset: () => { state.passwordPlain = ""; state.passwordHash = ""; render(); } }),
            line("SSH", toggle(state.sshEnabled === true, value => { state.sshEnabled = value; render(); },
                               { id: "ssh", unset: state.sshEnabled === null }),
                 { id: "ssh", changed: state.sshEnabled !== null,
                   help: "A login from another computer: ssh pi@<device name>.local.",
                   onReset: () => { state.sshEnabled = null; state.sshPasswordLogin = false; state.sshKeys = ""; render(); } }),
            state.sshEnabled ? line("Password Login", toggle(state.sshPasswordLogin, value => { state.sshPasswordLogin = value; },
                                                             { id: "ssh-password-login" }),
                                    { id: "ssh-password-login",
                                      help: "On: with pi's password, set above. Off (the safer): only the keys below log in." }) : null,
            state.sshEnabled ? el("div", { class: "line" },
                el("label", { for: "ssh-keys", class: "label", text: "SSH Keys" }),
                el("textarea", { id: "ssh-keys", placeholder: "ssh-ed25519 AAAA… one public key a line", spellcheck: "false",
                                 oninput: e => { state.sshKeys = e.target.value; } }, state.sshKeys)) : null,
            line("Firewall", select(FIREWALL, state.firewallEnabled === null ? "" : !state.firewallEnabled ? "off"
                                              : state.firewallHome ? "home" : "on",
                                    value => {
                                        state.firewallEnabled = value ? value !== "off" : null;
                                        state.firewallHome = value === "home";
                                        render();
                                    }, { id: "firewall", leave: "Leave as it is" }),
                 { id: "firewall", changed: state.firewallEnabled !== null,
                   help: "Which devices can connect to it. This Network: only those on the network it is connected to."
                         + " Home Networks: your other home networks' too. Off: anything that reaches it.",
                   onReset: () => { state.firewallEnabled = null; state.firewallHome = false; render(); } }),
            line("Security Updates", select(SECURITY_UPDATES, state.securityUpdates === null ? "" : state.securityUpdates ? "on" : "off",
                                            value => { state.securityUpdates = value ? value === "on" : null; render(); },
                                            { id: "security-updates", leave: "Leave as it is" }),
                 { id: "security-updates", changed: state.securityUpdates !== null,
                   help: "Fixes for holes in the system under OSD/OS, looked for daily and put in while nothing plays."
                         + " A new card has them on. Off: they come only with a new image. OSD/OS itself is updated on its Update page.",
                   onReset: () => { state.securityUpdates = null; render(); } }),
        ] : null,
        basic ? line("Time Zone", select(zones, state.timezone, value => { state.timezone = value; render(); },
                                         { id: "timezone", leave: "Leave as it is" }),
                     { changed: !!state.timezone, onReset: () => { state.timezone = ""; render(); } }) : null,
        keyboard ? line("Keyboard", select(schema.keyboards, state.keyboard, value => { state.keyboard = value; render(); },
                                           { id: "keyboard", leave: "Leave as it is" }),
                        { help: "A keyboard's layout, at Exit to Terminal.", changed: !!state.keyboard,
                          onReset: () => { state.keyboard = ""; render(); } }) : null);
}

// --- OSD/OS's own settings: app.<key>, and modules.<id>.<key>.
const theme = () => core.getPath(state.config, ["app", "osd_theme"]) || "";

// What a row holds, as the app reads it: its default when unset; a theme's
// part left at THEME without a theme as what it is then (its first choice);
// an old word for a number as that number.
function valueAt(scope, row) {
    const set = core.getPath(state.config, [...scope, ...core.keyPath(row.key)]);
    let value = set === undefined ? row.default : set;
    if (row.theme_part && !theme() && value === "")
        value = themeless(row)[0][1];
    if (row.legacy && typeof value === "string" && value.toLowerCase() in row.legacy)
        value = row.legacy[value.toLowerCase()];
    return value;
}

// A theme's part's choices without a theme: THEME is no choice then.
function themeless(row) {
    return row.options.filter(([, v]) => v !== "");
}

function setValue(scope, key, value) {
    core.setPath(state.config, [...scope, ...core.keyPath(key)], value);
    if (scope.length === 1 && key === "startup_module")
        state.autoStartup = null;
    // As Settings does: a theme chosen sets its parts back to THEME.
    if (scope.length === 1 && key === "osd_theme") {
        for (const part of THEME_PARTS)
            core.setPath(state.config, ["app", part], "");
    }
    render();
}

function unset(scope, key) {
    core.deletePath(state.config, [...scope, ...core.keyPath(key)]);
    if (scope.length === 1 && key === "startup_module")
        state.autoStartup = null;
    render();
}

function settingLine(scope, row) {
    if (row.type === "heading")
        return el("h3", { class: "subheading", text: row.label });
    const value = valueAt(scope, row);
    const changed = core.getPath(state.config, [...scope, ...core.keyPath(row.key)]) !== undefined;
    const id = idFor(...scope, row.key);
    let control;
    switch (row.type) {
    case "toggle": {
        control = toggle(core.toggleOn(row, value), checked => setValue(scope, row.key, checked ? row.on : row.off), { id });
        break;
    }
    case "choice": {
        let options = row.theme_part && !theme() ? themeless(row) : row.options;
        if (!options.some(([, v]) => String(v) === String(value)))
            options = [...options, [String(value), String(value)]];
        control = select(options, String(value), v => setValue(scope, row.key, v), { id });
        break;
    }
    case "slider":
        control = slider(row, id, value, true, v => setValue(scope, row.key, v));
        break;
    case "slider_off": {
        const on = value !== row.off;
        control = el("span", { class: "slider" },
            checkbox(on, checked => setValue(scope, row.key, checked ? row.on_default : row.off),
                     { id: id + "-on", label: `${row.label} on` }),
            slider(row, id, on ? value : row.on_default, on, v => setValue(scope, row.key, v)));
        break;
    }
    case "multi": {
        const current = core.isPlainObject(value) ? value : {};
        control = el("span", { class: "multi", id },
            row.options.map(([label, v]) => el("label", { class: "pick" },
                checkbox(current[v] !== false, checked => setValue(scope, row.key, { ...current, [v]: checked }),
                         { id: `${id}-${String(v).replace(/[^A-Za-z0-9_-]/g, "_")}` }),
                " " + label)));
        break;
    }
    case "lines": {
        // A list typed a line each (channels, places, links): its count on
        // the line, the lines under it, kept as the app keeps them.
        const lines = Array.isArray(value) ? value.map(String) : [];
        const count = lines.length === 0 ? "None" : lines.length === 1 ? "1 line" : `${lines.length} lines`;
        const wrap = line(row.label, el("span", { class: "value", id: id + "-count", text: count }),
                          { id, help: row.help, changed, onReset: () => unset(scope, row.key) });
        wrap.firstChild.after(el("textarea", {
            id, spellcheck: "false", placeholder: row.placeholder || "One a line",
            onchange: e => setValue(scope, row.key, core.listLines(e.target.value, row)),
        }, lines.join("\n")));
        return wrap;
    }
    default:
        // A key or a password of a module's ("secret"): hidden until shown,
        // as the Wi-Fi's is.
        if (row.secret) {
            control = secret(String(value ?? ""), v => { core.setPath(state.config, [...scope, ...core.keyPath(row.key)], v.trim()); markChanged(id, true); },
                             { id, placeholder: row.placeholder || "" });
            break;
        }
        control = text(String(value ?? ""), v => { core.setPath(state.config, [...scope, ...core.keyPath(row.key)], v); markChanged(id, true); },
                       { id, placeholder: row.placeholder || "", maxlength: row.max_length || null,
                         // As the app keeps it: without spaces at either end.
                         onchange: row.trim ? e => {
                             e.target.value = e.target.value.trim();
                             core.setPath(state.config, [...scope, ...core.keyPath(row.key)], e.target.value);
                         } : null });
    }
    return line(row.label, control, { id, help: row.help, changed, onReset: () => unset(scope, row.key) });
}

// A slider with its ends' words, as the app's (TRANSPARENT … SOLID), and the
// number it is at.
function slider(row, id, value, enabled, onchange) {
    return el("span", { class: "slider" },
        row.start_text ? el("span", { class: "end", text: row.start_text }) : null,
        el("input", { type: "range", id, min: row.min, max: row.max, step: row.step, value, disabled: !enabled,
                      "aria-valuetext": `${value}${row.start_text ? ` (${row.start_text} ${row.min} to ${row.end_text} ${row.max})` : ""}`,
                      onchange: e => onchange(Number(e.target.value)) }),
        row.end_text ? el("span", { class: "end", text: row.end_text }) : null,
        el("span", { class: "state", text: enabled ? String(value) : "OFF" }));
}

function settingLines(scope, rows) {
    const valueOf = key => {
        const row = rows.find(r => r.key === key);
        return row ? valueAt(scope, row) : core.getPath(state.config, [...scope, ...core.keyPath(key)]);
    };
    return rows.filter(row => shows(row.view) && core.shown(row, valueOf)).map(row => settingLine(scope, row));
}

function retroAchievements() {
    return el("div", { class: "account" },
        el("h3", { class: "subheading", text: "RetroAchievements Account" }),
        el("p", { class: "help", text: "Signed in as OSD/OS starts: RetroArch swaps the password for a token, and the password is kept nowhere. The Web API key, from retroachievements.org's Settings page, reads the leaderboards and achievements." }),
        // Another name, the device's sign-in isn't its.
        line("User Name", text(state.raUser, v => { state.raUser = v; state.raToken = ""; markChanged("ra-user", !!v); },
                               { id: "ra-user", onchange: () => render() }),
             { changed: !!state.raUser, onReset: () => { state.raUser = ""; state.raToken = ""; render(); } }),
        state.raToken && !state.raPassword
            ? line("Sign-In", el("span", { class: "value", id: "ra-token", text: "The device's, carried over" }),
                   { changed: true, help: "Brought from the device's codes, in place of the password: signed in as OSD/OS starts. A password typed below goes in its place.",
                     onReset: () => { state.raToken = ""; render(); } })
            : null,
        line("Password", secret(state.raPassword, v => { state.raPassword = v; markChanged("ra-password", !!v); },
                                { id: "ra-password", autocomplete: "new-password" }),
             { id: "ra-password", changed: !!state.raPassword, onReset: () => { state.raPassword = ""; render(); } }),
        line("Web API Key", secret(state.raKey, v => { state.raKey = v; markChanged("ra-key", !!v); }, { id: "ra-key" }),
             { id: "ra-key", changed: !!state.raKey, onReset: () => { state.raKey = ""; render(); } }));
}

const startupModule = () => core.getPath(state.config, ["app", "startup_module"]);

// Whether a module is on as the file would leave it: as set, else as its
// manifest has it, and on with the module OSD/OS starts on.
function moduleEnabled(module) {
    const set = core.getPath(state.config, ["modules", module.id, "enabled"]);
    return set === undefined ? module.enabled || startupModule() === module.id : set;
}

function moduleBlock(module) {
    const scope = ["modules", module.id];
    const enabledSet = core.getPath(state.config, [...scope, "enabled"]);
    const startsOn = startupModule() === module.id;
    const enabled = moduleEnabled(module);
    const open = openModules.has(module.id);
    const details = el("details", { open: open || null },
        el("summary", { text: `${module.name} ${enabled ? "· ON" : "· OFF"}` }),
        line("Enabled", toggle(enabled, on => setValue(scope, "enabled", on), { id: idFor(...scope, "enabled") }),
             { id: idFor(...scope, "enabled"), changed: enabledSet !== undefined, onReset: () => unset(scope, "enabled"),
               help: startsOn && enabledSet === undefined ? "On: OSD/OS starts on it (Start On)." : "On the main menu, or not." }),
        settingLines(scope, module.settings),
        favoritesLine(module),
        module.retroachievements && shows("logins") ? retroAchievements() : null);
    details.addEventListener("toggle", () => {
        if (details.open) openModules.add(module.id);
        else openModules.delete(module.id);
    });
    return details;
}
const openModules = new Set();

// A module's favourites brought in (from a device's codes or a file): how
// many, the file adding them to the device's list; ↺ leaves them out.
function favoritesLine(module) {
    const sets = (state.favorites || {})[module.id] || [];
    if (!sets.length)
        return null;
    const count = sets.length === 1 ? "1 game" : `${sets.length} games`;
    return line("Favorites", el("span", { class: "value", id: `${module.id}-favorites`, text: `${count}, carried over` }),
                { changed: true, help: `Added to the favorites as OSD/OS starts: ${sets.slice(0, 8).join(", ")}${sets.length > 8 ? "…" : ""}`,
                  onReset: () => { const next = { ...state.favorites }; delete next[module.id]; state.favorites = next; render(); } });
}

// What the live preview draws with: every row as the card would have it
// (each unset one at its default; a theme's part "" for THEME, as the app
// reads it), each module on or off as the file would leave it.
function previewSettings() {
    const values = (scope, rows) => Object.fromEntries(rows.filter(row => row.key).map(row => {
        const set = core.getPath(state.config, [...scope, ...core.keyPath(row.key)]);
        return [row.key, set === undefined ? row.default : set];
    }));
    return {
        app: values(["app"], schema.app.flatMap(group => group.settings)),
        modules: schema.modules.map(module => ({
            id: module.id, name: module.name, folder: module.folder, group: module.group,
            enabled: moduleEnabled(module),
            values: values(["modules", module.id], module.settings),
        })),
        wifi: !!state.wifiSsid,
        account: !!(state.raUser && (state.raPassword || state.raToken)),
        key: !!state.raKey,
    };
}

function osdos() {
    const arcade = state.kind === "arcade";
    // A cabinet's TV / Movie settings out of the way, unless asked for.
    const tvShown = !arcade || state.showTv;
    const parts = [preview.element];
    if (arcade) {
        parts.push(line("TV / Movie Settings", toggle(state.showTv, value => { state.showTv = value; render(); },
                                                      { id: "show-tv" }),
                        { id: "show-tv", help: "Off: the TV / Movie settings and modules stay as they are, out of sight." }));
    }
    for (const group of schema.app) {
        if (group.title === TV_GROUP && !tvShown)
            continue;
        const lines = settingLines(["app"], group.settings);
        if (lines.length)
            parts.push(el("details", { open: true }, el("summary", { text: group.title }), lines));
    }
    // The modules, each on or off with the view's lines of it: in Logins,
    // those that sign in or connect to something.
    const listed = module => view !== "logins" || module.retroachievements || module.settings.some(r => r.view === "logins");
    const modules = schema.modules.filter(listed);
    let groups = [...new Set(modules.map(m => m.group))].filter(g => g !== TV_GROUP || tvShown);
    // A cabinet's own modules first.
    if (arcade)
        groups = [...groups.filter(g => g === "Arcade"), ...groups.filter(g => g !== "Arcade")];
    for (const group of groups) {
        parts.push(el("h3", { class: "group", text: group === "Modules" ? "Other Modules" : `${group} Modules` }));
        for (const module of modules.filter(m => m.group === group))
            parts.push(moduleBlock(module));
    }
    return section("OSD/OS", "OSD/OS's own settings, as Settings has them. Each module's section has its settings; a module that is off stays off the main menu.", parts);
}

function render() {
    const form = document.getElementById("form");
    const scroll = window.scrollY;
    // Every control has an id, the same each time, so that focus finds its
    // line again (a radio moved to with the arrow keys, which redraws the
    // form, included); a ↺ goes with what it took out of the file, and focus
    // then goes to its line's control (data-focus-after).
    const active = document.activeElement;
    const focused = active && active.id;
    const after = active && active.dataset ? active.dataset.focusAfter : "";
    form.replaceChildren(...[views(), device(), raspberryPi(), displayOutput(), network(), system(), osdos()].filter(Boolean));
    preview.update(previewSettings());
    refreshWifiHelp();
    window.scrollTo(0, scroll);
    const found = (focused && document.getElementById(focused)) || (after && document.getElementById(after));
    // A line whose control is several (a list of boxes): the first of them.
    const controls = "input, select, textarea, button";
    const again = found && !found.matches(controls) ? found.querySelector(controls) : found;
    if (again)
        again.focus({ preventScroll: true });
}

// --- The file.
// What keeps it from being made, each named with the view its line is in
// when the form shows another.
function problems() {
    const out = [];
    const add = (text, part) => out.push(shows(part) ? text : `${text} (${core.VIEWS.find(v => v.id === part).name})`);
    if (state.deviceName) {
        const name = core.hostnameFor(state.deviceName);
        if (name.why)
            add(`Device Name: ${name.why}`, "advanced");
    }
    const wifi = wifiProblem();
    if (wifi)
        add(`Wi-Fi: ${wifi}`, "logins");
    const password = core.checkPassword(state.passwordPlain);
    if (password)
        add(`pi's Password: ${password}`, "logins");
    if (state.sshEnabled === true) {
        const keys = core.keyLines(state.sshKeys);
        // The card won't let a password in that this file doesn't set: the
        // one it had may be every card's.
        if (state.sshPasswordLogin && !state.passwordPlain && !state.passwordHash)
            add("SSH: password login needs pi's password, set here; or turn it off and give a key", "logins");
        if (!state.sshPasswordLogin && !keys.length)
            add("SSH: with password login off, give a key", "logins");
        for (const key of keys) {
            if (!core.checkKey(key))
                add(`SSH Keys: not a whole public key: ${key.slice(0, 32)}…`, "logins");
        }
    }
    for (const problem of core.checkRetroAchievements(state.raUser, state.raPassword, state.raKey, state.raToken))
        add(problem, "logins");
    const startup = startupModule();
    if (startup && startup !== "None" && core.getPath(state.config, ["modules", startup, "enabled"]) === false) {
        const module = schema.modules.find(m => m.id === startup);
        add(`Start On: ${module ? module.name : startup} is turned off`, "basic");
    }
    return out;
}

async function setupFile() {
    const found = problems();
    if (found.length) {
        say(found.join(" · "));
        return null;
    }
    const s = { ...state };
    s.deviceName = state.deviceName ? core.hostnameFor(state.deviceName).name : "";
    if (state.passwordPlain) {
        say("Hashing pi's password…", true);
        // A moment for the line to show: the hash takes a while.
        await new Promise(resolve => setTimeout(resolve, 30));
        s.passwordHash = await core.sha512Crypt(state.passwordPlain);
    }
    return core.buildSetup(s);
}

function save(name, data, type) {
    const url = URL.createObjectURL(new Blob([data], { type }));
    const a = el("a", { href: url, download: name });
    document.body.append(a);
    a.click();
    a.remove();
    setTimeout(() => URL.revokeObjectURL(url), 1000);
}

function counted(setup) {
    const parts = Object.keys(setup).filter(k => k !== "osdos_setup");
    return parts.length ? parts.join(", ") : "nothing yet";
}

async function exportFile() {
    const setup = await setupFile();
    if (!setup)
        return;
    save(core.SETUP_FILE, JSON.stringify(setup, null, 2) + "\n", "application/json");
    say(`Saved osdos-setup.json: ${counted(setup)}.`, true);
}

async function downloadZip() {
    const setup = await setupFile();
    if (!setup)
        return;
    const files = [{ name: core.SETUP_FILE, data: JSON.stringify(setup, null, 2) + "\n" }];
    if (state.displayPreset) {
        // One of the page's own, by its id from the schema alone.
        const preset = schema.presets.find(p => p.id === state.displayPreset);
        const reply = preset && await fetch(`presets/osdos-display-${preset.id}.txt`);
        if (!reply || !reply.ok) {
            say("The display preset couldn't be read from the page: try again.");
            return;
        }
        files.push({ name: "osdos-display.txt", data: new Uint8Array(await reply.arrayBuffer()) });
    }
    save("osdos-setup.zip", core.zip(files), "application/zip");
    say(`Saved osdos-setup.zip: ${files.map(f => f.name).join(" and ")}. Unpack it onto bootfs.`, true);
}

// The same file on the clipboard, for OSD/OS on a computer (Settings → System → Paste
// OSD/OS Setup). The clipboard is handed its text as a promise in the click
// itself, which Safari asks for, while pi's password may still be hashing.
async function copySetup() {
    const made = setupFile();
    const blob = made.then(setup => setup ? new Blob([JSON.stringify(setup, null, 2) + "\n"], { type: "text/plain" })
                                          : Promise.reject(new Error("problems() said why")));
    blob.catch(() => {});
    try {
        if (typeof ClipboardItem === "function" && navigator.clipboard.write)
            await navigator.clipboard.write([new ClipboardItem({ "text/plain": blob })]);
        else
            await navigator.clipboard.writeText(await (await blob).text());
    } catch {
        if (await made)
            say("The browser didn't let the page copy: export osdos-setup.json and put it in OSD/OS's data folder instead.");
        return;
    }
    say(`Copied: ${counted(await made)}. In OSD/OS on a computer, Settings → System → Paste OSD/OS Setup sets it.`, true);
}

async function importFile(file) {
    importText(await file.text(), file.name);
}

// A file's text read in, from a file (named) or a device's codes.
function importText(textRead, name, { codes = false } = {}) {
    try {
        const read = core.readSetup(textRead);
        const { state: values, dropped } = core.fitImport(read, schema);
        const notes = [];
        if (read.from === "setup") {
            // One of the page's own: the whole form from it.
            const { from, ...rest } = values;
            state = { ...fresh(), ...rest, passwordPlain: "" };
            const what = core.carried(state);
            notes.push(codes ? "Read the device's settings from its codes: change what you need, then download them for the card."
                             : `Read ${name}: change what you need, then download it again.`);
            if (what.length)
                notes.push(codes ? `They set ${what.join(", ")}: keep those only from a device of your own, and the file they make to yourself.`
                                 : `It sets ${what.join(", ")}: keep those only from a file of your own.`);
        } else {
            // Its Start On the file's own, whatever the device.
            state.config = values.config;
            state.autoStartup = null;
            notes.push(`Read OSD/OS's settings from ${name}.`);
        }
        if (dropped.length)
            notes.push(`Left out, not on this page: ${dropped.slice(0, 6).join(", ")}${dropped.length > 6 ? ` and ${dropped.length - 6} more` : ""}.`);
        openModules.clear();
        shownSecrets.clear();
        say(notes.join(" "), true);
        render();
    } catch (e) {
        say(`${name}: ${e.message}`);
    }
}

// The codes of OSD/OS's Export to OSD/OS Setup (Settings → System): each
// opens the page with a part of a device's settings after #s=. The parts read
// so far wait in the browser, a phone's camera opening each in a tab of its
// own, until the last of them, then the whole is read in and they are gone;
// the address loses its part at once, passwords and all. Parts left waiting
// longer than half an hour (the rest never scanned) go too.
const EXPORT_KEY = "osdos-setup-export";
const EXPORT_KEEP_MS = 30 * 60 * 1000;
async function takeExportPart() {
    const part = core.exportPart(location.hash);
    if (!part)
        return;
    history.replaceState(null, "", location.pathname + location.search);
    let kept = null;
    try {
        kept = JSON.parse(localStorage.getItem(EXPORT_KEY) || "null");
    } catch {
        kept = null;
    }
    if (kept && !(Date.now() - kept.at < EXPORT_KEEP_MS))
        kept = null;
    const next = { ...core.addExportPart(kept, part), at: Date.now() };
    if (!next.done) {
        try {
            localStorage.setItem(EXPORT_KEY, JSON.stringify(next));
        } catch {
            say("This browser can't keep the codes read so far: open each in the same browser, with its storage allowed.");
            return;
        }
        say(`Read code ${part.part} of ${part.parts} (${Object.keys(next.texts).length} so far): scan the others, in any order.`, true);
        return;
    }
    try {
        localStorage.removeItem(EXPORT_KEY);
    } catch {
        // Nothing kept.
    }
    try {
        importText(await core.exportText(next.texts, next.parts), "the device's codes", { codes: true });
    } catch (e) {
        say(`The device's codes couldn't be read: ${e.message}`);
    }
}

async function start() {
    try {
        const reply = await fetch("schema.json");
        schema = await reply.json();
    } catch (e) {
        document.getElementById("loading").textContent = "The settings couldn't be loaded: " + e.message;
        return;
    }
    THEME_PARTS = schema.app.flatMap(group => group.settings).filter(row => row.theme_part).map(row => row.key);
    preview = new Preview(schema.looks);
    const picker = document.getElementById("import-file");
    document.getElementById("import").addEventListener("click", () => picker.click());
    picker.addEventListener("change", () => {
        if (picker.files.length)
            importFile(picker.files[0]);
        picker.value = "";
    });
    document.getElementById("export").addEventListener("click", exportFile);
    document.getElementById("download-zip").addEventListener("click", downloadZip);
    document.getElementById("copy").addEventListener("click", copySetup);
    document.getElementById("reset-all").addEventListener("click", () => {
        state = fresh();
        openModules.clear();
        shownSecrets.clear();
        say("");
        render();
    });
    // The landing page's cabinet tab opens the page for a cabinet
    // (?device=arcade); setKind() draws the form.
    if (new URLSearchParams(location.search).get("device") === "arcade")
        setKind("arcade");
    else
        render();
    // Opened from a device's code, or another scanned into the same tab; parts
    // left waiting too long gone first.
    try {
        const kept = JSON.parse(localStorage.getItem(EXPORT_KEY) || "null");
        if (kept && !(Date.now() - kept.at < EXPORT_KEEP_MS))
            localStorage.removeItem(EXPORT_KEY);
    } catch {
        // Nothing kept, or nothing to keep it in.
    }
    await takeExportPart();
    window.addEventListener("hashchange", takeExportPart);
}

start();
