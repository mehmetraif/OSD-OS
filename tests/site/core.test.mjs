// OSD/OS Setup's workings (site/setup/js/core.mjs), under Node's own test runner:
// pi's password hashed as openssl passwd -6 hashes it, the device's name, the
// Wi-Fi, SSH keys and the password checked as the card checks them, the
// setup file made and read back, a file of someone else's taken only as far
// as the page has it, OSD/OS's config.json read for its settings, and a zip
// that Python's zipfile opens. Every name, key and password is an invented
// one.
//   node --test tests/site
import { test } from "node:test";
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { mkdtempSync, readFileSync, writeFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import * as core from "../../site/setup/js/core.mjs";

test("pi's password as openssl passwd -6 hashes it", async () => {
    const openssl = (salt, password) => execFileSync("openssl", ["passwd", "-6", "-salt", salt, password]).toString().trim();
    // Every length of a block and either side of one, SHA-512's own included.
    for (const password of ["secret", "şifre-ğüç", "x".repeat(70), "a", "y".repeat(111), "z".repeat(112), "w".repeat(250)]) {
        const salt = "saltsaltsaltsalt";
        assert.equal(await core.sha512Crypt(password, salt, 5000), openssl(salt, password), password);
    }
    assert.equal(await core.sha512Crypt("pi", "ab", 5000), openssl("ab", "pi"));
    // The page's own: many more rounds, said in the hash.
    assert.equal(await core.sha512Crypt("correct horse", "saltsaltsaltsalt"),
                 openssl(`rounds=${core.PASSWORD_ROUNDS}$saltsaltsaltsalt`, "correct horse"));
    assert.ok(core.PASSWORD_ROUNDS >= 100000);
    const salt = core.randomSalt();
    assert.match(salt, /^[./0-9A-Za-z]{16}$/);
    assert.match(await core.sha512Crypt("secret", core.randomSalt(), 1000), /^\$6\$rounds=1000\$[./0-9A-Za-z]{16}\$[./0-9A-Za-z]{86}$/);
    // What the system takes: 511 bytes at most.
    assert.equal(core.checkPassword("x".repeat(511)), "");
    assert.equal(core.checkPassword("x".repeat(512)), "A password has 511 bytes at most");
    assert.equal(core.checkPassword("ş".repeat(256)), "A password has 511 bytes at most");
    // None: the card's password left as it is.
    assert.equal(core.checkPassword(""), "");
    // One a guess finds at once: too short, or among the first anyone tries,
    // in any case, or the user's own name; the page says the rule.
    assert.equal(core.checkPassword("short12"), "A password has 8 characters at least");
    assert.equal(core.checkPassword("şifreğüç"), "", "eight characters, more bytes");
    for (const obvious of ["raspberry", "RaspBerry", "password", "12345678", "OSDOS-OS", "osdos123"])
        assert.equal(core.checkPassword(obvious), "Too easy to guess: one of the first passwords anyone tries", obvious);
    assert.equal(core.checkPassword("arcadeplayer", "arcadeplayer"), "Too easy to guess: one of the first passwords anyone tries");
    assert.equal(core.checkPassword("correct horse"), "");
    assert.ok(core.OBVIOUS_PASSWORDS.every(p => p.length >= core.PASSWORD_MIN_LENGTH && p === p.toLowerCase()),
              "the list holds only what the length alone lets through");
    assert.match(core.PASSWORD_RULE, /^8 characters at least, /);
});

test("an SSH key whole, as sshd takes it", () => {
    // An invented ed25519 key: its type, then 32 made-up bytes.
    const key = "ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIAABAgMEBQYHCAkKCwwNDg8QERITFBUWFxgZGhscHR4f den@laptop";
    assert.equal(core.checkKey(key), true);
    assert.equal(core.checkKey(key.split(" ").slice(0, 2).join(" ")), true, "without a comment");
    assert.equal(core.checkKey("ssh-ed25519 AAAAC3NzaC1lZDI1NTE5AAAAIAABAgMEBQYHCAkKCwwNDg8Q den@laptop"), false, "cut short");
    assert.equal(core.checkKey(key.replace("ssh-ed25519 ", "ssh-rsa ")), false, "another type's blob");
    assert.equal(core.checkKey(key + "\u000bcommand=\"/bin/sh\" ssh-ed25519 AAAA"), false, "a line in its comment");
    assert.equal(core.checkKey("ssh-ed25519 AAAA den@laptop"), false);
    assert.equal(core.checkKey("ssh-ed25519 !!!! den"), false);
    assert.equal(core.checkKey("not a key"), false);
    assert.deepEqual(core.keyLines("ssh-ed25519 A\r\n\n# a comment\n  ssh-rsa B  "), ["ssh-ed25519 A", "ssh-rsa B"]);
});

test("a list typed a line each, as the app keeps it", () => {
    assert.deepEqual(core.listLines("  UCone \r\n\nUCtwo\nUCone\n"), ["UCone", "UCtwo"]);
    assert.deepEqual(core.listLines(""), []);
    assert.deepEqual(core.listLines(undefined), []);
    // No longer, and no more, than the row takes.
    assert.deepEqual(core.listLines("abcdefgh\nb\nc\nd", { max_length: 5, max_lines: 3 }), ["abcde", "b", "c"]);
});

test("the device's name, as System Information makes one", () => {
    assert.deepEqual(core.hostnameFor("  Den TV "), { name: "den-tv" });
    assert.deepEqual(core.hostnameFor("Attic_TV 2"), { name: "attic-tv-2" });
    assert.equal(core.hostnameFor("").why, "No name typed");
    assert.equal(core.hostnameFor("x".repeat(64)).why, "A name has 63 letters at most");
    assert.equal(core.hostnameFor("-den").why, "Letters, digits and hyphens only, and no hyphen first or last");
    assert.equal(core.hostnameFor("çay").why, "Letters, digits and hyphens only, and no hyphen first or last");
    assert.equal(core.hostnameFor("den.local").name, "");
});

test("Wi-Fi as NetworkManager takes it", () => {
    assert.equal(core.checkWifi("Home", "correct battery"), "");
    assert.equal(core.checkWifi("Home", ""), "");
    assert.equal(core.checkWifi("Home", "a".repeat(64).replace(/a/g, "f")), "");
    assert.equal(core.checkWifi("", "correct battery"), "No network name");
    assert.equal(core.checkWifi("ü".repeat(17), ""), "A network name has 32 bytes at most");
    assert.equal(core.checkWifi("Home", "short"), "A Wi-Fi password has 8 to 63 characters");
    assert.equal(core.checkWifi("Home", "şifreşifre"), "A Wi-Fi password is plain ASCII letters, digits and signs");
});

test("what a file leaves out stays as it is", () => {
    const into = { app: { theme: "Trinitron", hint_bar: "On" }, modules: { "com.osdos.arcade": { lan_play: "Off" } } };
    const merged = core.deepMerge(into, { app: { hint_bar: "Off" }, modules: { "com.osdos.arcade": { online_name: "den" } } });
    assert.deepEqual(merged, { app: { theme: "Trinitron", hint_bar: "Off" },
                               modules: { "com.osdos.arcade": { lan_play: "Off", online_name: "den" } } });
    assert.deepEqual(into.app.hint_bar, "On", "the original isn't changed");
    assert.deepEqual(core.deepMerge({ a: [1, 2] }, { a: [3] }), { a: [3] });
    // No key that is an object's own machinery.
    const polluted = {};
    core.setPath(polluted, ["modules", "__proto__", "enabled"], true);
    assert.equal({}.enabled, undefined);
    assert.deepEqual(polluted, {});
    assert.equal(core.getPath({}, ["constructor"]), undefined);
    const config = {};
    core.setPath(config, ["modules", "com.osdos.arcade", "lan_play"], "On");
    assert.equal(core.getPath(config, ["modules", "com.osdos.arcade", "lan_play"]), "On");
    assert.equal(core.getPath(config, ["modules", "com.osdos.plex", "server"]), undefined);
    core.setPath(config, ["app", "hint_bar"], "Off");
    core.deletePath(config, ["modules", "com.osdos.arcade", "lan_play"]);
    assert.deepEqual(config, { app: { hint_bar: "Off" } }, "the emptied objects go with it");
    // A row's key in dot-notation is a part of an object, as the app saves it.
    assert.deepEqual(core.keyPath("lan_play"), ["lan_play"]);
    const engine = ["modules", "com.osdos.arcade", ...core.keyPath("recomp_on.cps2recomp")];
    core.setPath(config, engine, true);
    assert.deepEqual(config.modules, { "com.osdos.arcade": { recomp_on: { cps2recomp: true } } });
    core.deletePath(config, engine);
    assert.deepEqual(config, { app: { hint_bar: "Off" } });
});

test("a row shows as the app shows it", () => {
    const values = { screen: "Arcade", online_play: "Off", lan_play: "On", menu_music: "Off" };
    const valueOf = key => values[key];
    assert.equal(core.shown({}, valueOf), true);
    assert.equal(core.shown({ shown_with: { key: "screen", value: "Arcade" } }, valueOf), true);
    assert.equal(core.shown({ shown_with: { key: "screen", value: "Original" } }, valueOf), false);
    assert.equal(core.shown({ shown_with: [{ key: "online_play", value: "On" }, { key: "lan_play", value: "On" }] }, valueOf), true);
    assert.equal(core.shown({ shown_with: [{ key: "online_play", value: "On" }] }, valueOf), false);
    assert.equal(core.shown({ shown_unless: { key: "menu_music", value: "Off" } }, valueOf), false);
    assert.equal(core.shown({ shown_unless: { key: "menu_music", value: "File" } }, valueOf), true);
});

test("the page's three views: Basic and Logins their own lines, Advanced every one", () => {
    assert.deepEqual(core.VIEWS.map(v => v.id), ["basic", "logins", "advanced"]);
    assert.ok(core.VIEWS.every(v => v.name && v.about));
    for (const part of ["basic", "logins", "advanced", undefined])
        assert.equal(core.inView("advanced", part), true, String(part));
    assert.equal(core.inView("basic", "basic"), true);
    assert.equal(core.inView("logins", "logins"), true);
    // A line of no view is Advanced's alone.
    for (const [view, part] of [["basic", "logins"], ["logins", "basic"], ["basic", undefined], ["logins", "advanced"]])
        assert.equal(core.inView(view, part), false, `${view} ${part}`);
});

test("the setup file made and read back", () => {
    const state = {
        deviceName: "den-tv", model: "pi5", displayPreset: "scart-rgb-pal",
        wifiCountry: "TR", wifiSsid: "Home \"5G\"", wifiPassword: "correct battery", wifiHidden: true,
        passwordHash: "$6$ab$x", sshEnabled: true, sshPasswordLogin: false,
        sshKeys: "ssh-ed25519 AAAA den@laptop\n\n# a comment\nssh-rsa BBBB attic",
        timezone: "Europe/Istanbul", keyboard: "tr",
        raUser: "denplayer", raPassword: "hunter22", raKey: "0123456789abcdef",
        config: { app: { theme: "Trinitron" }, modules: { "com.osdos.arcade": { lan_play: "On" } } },
    };
    const setup = core.buildSetup(state);
    assert.deepEqual(setup, {
        osdos_setup: 1,
        device: { name: "den-tv", model: "pi5" },
        display: { preset: "scart-rgb-pal" },
        wifi: { country: "TR", ssid: "Home \"5G\"", password: "correct battery", hidden: true },
        system: { password_hash: "$6$ab$x",
                  ssh: { enabled: true, password_login: false,
                         authorized_keys: ["ssh-ed25519 AAAA den@laptop", "ssh-rsa BBBB attic"] },
                  timezone: "Europe/Istanbul", keyboard: "tr" },
        retroachievements: { user: "denplayer", password: "hunter22", key: "0123456789abcdef" },
        config: { app: { theme: "Trinitron" }, modules: { "com.osdos.arcade": { lan_play: "On" } } },
    });
    const back = core.readSetup(JSON.stringify(setup));
    assert.equal(back.from, "setup");
    assert.equal(back.deviceName, "den-tv");
    assert.equal(back.displayPreset, "scart-rgb-pal");
    assert.equal(back.wifiSsid, "Home \"5G\"");
    assert.equal(back.wifiPassword, "correct battery");
    assert.equal(back.wifiHidden, true);
    assert.equal(back.passwordHash, "$6$ab$x");
    assert.equal(back.sshEnabled, true);
    assert.equal(back.sshPasswordLogin, false);
    assert.equal(back.sshKeys, "ssh-ed25519 AAAA den@laptop\nssh-rsa BBBB attic");
    assert.equal(back.keyboard, "tr");
    assert.equal(back.raUser, "denplayer");
    assert.equal(back.raPassword, "hunter22");
    assert.equal(back.raKey, "0123456789abcdef");
    assert.deepEqual(core.buildSetup(back), setup, "made again, the same file");
    // Nothing chosen: a file that changes nothing.
    assert.deepEqual(core.buildSetup({}), { osdos_setup: 1 });
    assert.deepEqual(core.buildSetup({ model: "pi4" }), { osdos_setup: 1 }, "the board only with an output");
});

test("a cabinet's file: its kind, and the Arcade it starts on turned on", () => {
    const setup = core.buildSetup({ kind: "arcade", config: { app: { startup_module: core.ARCADE_MODULE } } });
    assert.deepEqual(setup, { osdos_setup: 1, device: { kind: "arcade" },
                              config: { app: { startup_module: core.ARCADE_MODULE },
                                        modules: { [core.ARCADE_MODULE]: { enabled: true } } } });
    assert.equal(core.readSetup(JSON.stringify(setup)).kind, "arcade");
    assert.equal(core.readSetup(JSON.stringify({ osdos_setup: 1 })).kind, undefined);
    // A module turned on or off on purpose stays so.
    const off = { app: { startup_module: "com.osdos.plex" }, modules: { "com.osdos.plex": { enabled: false } } };
    assert.deepEqual(core.withStartupModule(off), off);
    assert.deepEqual(core.withStartupModule({ app: { startup_module: "None" } }), { app: { startup_module: "None" } });
    // SSH's keys with SSH on alone.
    assert.deepEqual(core.buildSetup({ sshEnabled: false, sshKeys: "ssh-ed25519 AAAA" }).system,
                     { ssh: { enabled: false, password_login: false } });
    // Password login only when turned on; a key given leaves it off.
    assert.deepEqual(core.buildSetup({ sshEnabled: true, sshKeys: "ssh-ed25519 AAAA" }).system.ssh.password_login, false);
    assert.deepEqual(core.buildSetup({ sshEnabled: true, sshPasswordLogin: true, passwordHash: "$6$ab$x" }).system,
                     { password_hash: "$6$ab$x", ssh: { enabled: true, password_login: true } });
});

test("the firewall: in the file only when set, and read back the same way", () => {
    // Unset (the page's own start) leaves the card's as it is.
    for (const unset of [null, undefined])
        assert.deepEqual(core.buildSetup({ firewallEnabled: unset }), { osdos_setup: 1 }, String(unset));
    for (const enabled of [true, false]) {
        const setup = core.buildSetup({ firewallEnabled: enabled, sshEnabled: true, sshKeys: "ssh-ed25519 AAAA" });
        assert.deepEqual(setup.system.firewall, { enabled });
        assert.deepEqual(Object.keys(setup.system), ["ssh", "firewall"], "after SSH");
        const back = core.readSetup(JSON.stringify(setup));
        assert.equal(back.firewallEnabled, enabled);
        assert.deepEqual(core.buildSetup(back), setup, "made again, the same file");
    }
    // For every home network, by its one word; off has no networks.
    const home = core.buildSetup({ firewallEnabled: true, firewallHome: true });
    assert.deepEqual(home.system.firewall, { enabled: true, networks: "home" });
    assert.deepEqual(core.buildSetup(core.readSetup(JSON.stringify(home))), home, "made again, the same file");
    assert.deepEqual(core.buildSetup({ firewallEnabled: false, firewallHome: true }).system.firewall, { enabled: false });
    for (const firewall of [{ enabled: true, networks: "10.0.0.0/8" }, { enabled: false, networks: "home" }])
        assert.equal(core.readSetup(JSON.stringify({ osdos_setup: 1, system: { firewall } })).firewallHome, false);
    // As the card takes it: an object with a true or a false, nothing else.
    for (const firewall of [true, "off", { enabled: "false" }, { enabled: 0 }, {}, null])
        assert.equal(core.readSetup(JSON.stringify({ osdos_setup: 1, system: { firewall } })).firewallEnabled, undefined,
                     JSON.stringify(firewall));
    assert.equal(core.readSetup(JSON.stringify({ osdos_setup: 1 })).firewallEnabled, undefined);
});

test("the security updates: in the file only when set, and read back the same way", () => {
    for (const unset of [null, undefined])
        assert.deepEqual(core.buildSetup({ securityUpdates: unset }), { osdos_setup: 1 }, String(unset));
    for (const enabled of [true, false]) {
        const setup = core.buildSetup({ securityUpdates: enabled, firewallEnabled: true });
        assert.deepEqual(setup.system, { firewall: { enabled: true }, security_updates: { enabled } });
        const back = core.readSetup(JSON.stringify(setup));
        assert.equal(back.securityUpdates, enabled);
        assert.deepEqual(core.buildSetup(back), setup, "made again, the same file");
    }
    for (const security_updates of [true, "off", { enabled: "false" }, { enabled: 0 }, {}, null])
        assert.equal(core.readSetup(JSON.stringify({ osdos_setup: 1, system: { security_updates } })).securityUpdates, undefined,
                     JSON.stringify(security_updates));
});

test("what a setup of someone else's brings is named", () => {
    assert.deepEqual(core.carried({ config: {} }), []);
    assert.deepEqual(core.carried({
        passwordHash: "$6$ab$x", sshEnabled: true, sshPasswordLogin: true, sshKeys: "# a note\nssh-ed25519 AAAA",
        firewallEnabled: false, securityUpdates: false, wifiPassword: "x", raPassword: "x", raToken: "x",
        config: { app: { mpv_video_args: " --vo=gpu " },
                  modules: { "com.osdos.jellyfin": { server_url: "https://nas.lan:8920", server_certificate: "Any" },
                             "com.osdos.emby": { server_url: "", server_certificate: "Remembered" } } },
    }), ["pi's password", "SSH on, with password login", "SSH keys", "the firewall off", "security updates off", "a Wi-Fi password",
         "a RetroAchievements password", "a RetroAchievements sign-in", "Video Arguments (--vo=gpu)",
         "Jellyfin's server address (https://nas.lan:8920)", "Jellyfin's server certificate not checked"]);
    assert.deepEqual(core.carried({ securityUpdates: true }), []);
    assert.deepEqual(core.carried({ firewallEnabled: true, firewallHome: true }), ["the firewall open to every home network"]);
});

test("a file read back as the card would read it", () => {
    const read = core.readSetup(JSON.stringify({
        osdos_setup: 1,
        wifi: { ssid: "Home", hidden: "true" },
        system: { ssh: { enabled: "false", authorized_keys: "ssh-ed25519 AAAA" } },
    }));
    assert.equal(read.wifiHidden, false, "hidden as a true alone");
    assert.equal(read.sshEnabled, undefined, "SSH as a true or a false alone");
    const keys = core.readSetup(JSON.stringify({ osdos_setup: 1, system: { ssh: { enabled: true, authorized_keys: "x" } } }));
    assert.equal(keys.sshKeys, "", "keys as a list alone");
    for (const version of ["1", 0, 2])
        assert.throws(() => core.readSetup(JSON.stringify({ osdos_setup: version })), /a version this page doesn't know/);
});

test("a file of someone else's, as far as this page has it", () => {
    const schema = {
        presets: [{ id: "hdmi", models: ["pi3", "pi4", "pi5"] }, { id: "jamma-480i", models: ["pi4"] }],
        countries: [["Türkiye", "TR"]], zones: ["Europe/Istanbul", "UTC"], keyboards: [["Turkish (Q)", "tr"]],
        app: [{ title: "General", settings: [{ key: "osd_theme" }, { key: "hint_bar" }] }],
        modules: [{ id: "com.osdos.arcade", settings: [{ key: "lan_play" }, { type: "heading", label: "Look" }] }],
    };
    const { state, dropped } = core.fitImport({
        model: "pi5", displayPreset: "jamma-480i",
        config: { app: { osd_theme: "matrix", window: { x: 1 } },
                  modules: { "com.osdos.arcade": { enabled: true, lan_play: "On", secret: 1 }, "com.example.x": {} } },
    }, schema);
    assert.equal(state.displayPreset, undefined, "an output that Pi hasn't");
    assert.deepEqual(state.config, { app: { osd_theme: "matrix" },
                                     modules: { "com.osdos.arcade": { enabled: true, lan_play: "On" } } });
    assert.deepEqual(dropped, ["display.preset", "app.window", "modules.com.osdos.arcade.secret", "modules.com.example.x"]);
    assert.equal(core.fitImport({ model: "pi4", displayPreset: "jamma-480i", config: {} }, schema).state.displayPreset,
                 "jamma-480i");
    assert.deepEqual(core.fitImport({ displayPreset: "../../x/y?", config: {} }, schema).dropped, ["display.preset"]);
    // A country, a time zone or a keyboard the page doesn't offer.
    const far = core.fitImport({ wifiCountry: "XX", timezone: "Mars/Olympus_Mons", keyboard: "tr", config: {} }, schema);
    assert.deepEqual(far.dropped, ["wifi.country", "system.timezone"]);
    assert.equal(far.state.wifiCountry, undefined);
    assert.equal(far.state.keyboard, "tr");
});

// Screen Saver saved as a time no longer offered (an older OSD/OS's 30
// seconds) reads as the device shows it, the nearest time it offers, 1 min;
// what it offers stays as it is, and what is no time at all is Off.
test("a Screen Saver saved before its times were these reads as the device shows it", () => {
    const saver = { key: "screensaver_timeout", type: "choice", default: "300", nearest: true,
                    options: [["Off", "OFF"], ["1 min", "60"], ["2 min", "120"], ["5 min", "300"], ["10 min", "600"]] };
    const read = value => core.fitImport({ config: { app: { screensaver_timeout: value } } },
                                         { presets: [], countries: [], zones: [], keyboards: [],
                                           app: [{ title: "General", settings: [saver] }], modules: [] })
                             .state.config.app.screensaver_timeout;
    assert.equal(read("30"), "60");
    assert.equal(read(30), "60");
    assert.equal(read("90"), "60", "as near 1 min as 2 min: the earlier");
    assert.equal(read("200"), "120");
    assert.equal(read("1800"), "600");
    assert.equal(read("300"), "300");
    assert.equal(read("OFF"), "OFF");
    assert.equal(read("0"), "OFF");
    assert.equal(read("never"), "OFF");
    // The site's own row is marked so.
    const extra = JSON.parse(readFileSync(new URL("../../site/setup/schema-extra.json", import.meta.url), "utf8"));
    const row = extra.app.flatMap(group => group.settings).find(r => r.key === "screensaver_timeout");
    assert.equal(row.nearest, true);
    assert.equal(core.nearestChoice(row, "30"), "60");
});

test("the RetroAchievements account as the card takes it", () => {
    const both = "RetroAchievements: both the user name and the password, to sign in";
    assert.deepEqual(core.checkRetroAchievements("", "", ""), []);
    assert.deepEqual(core.checkRetroAchievements(" player ", "pw", " abc123 "), []);
    assert.deepEqual(core.checkRetroAchievements("player", "", ""), [both]);
    assert.deepEqual(core.checkRetroAchievements("", "pw", ""), [both]);
    assert.deepEqual(core.checkRetroAchievements("  ", "pw", ""), [both], "a name of spaces is none");
    assert.equal(core.checkRetroAchievements("x".repeat(65), "pw", "").length, 1);
    assert.equal(core.checkRetroAchievements("x", "p".repeat(257), "").length, 1);
    assert.equal(core.checkRetroAchievements("", "", "key-with-dash").length, 1);
    assert.equal(core.checkRetroAchievements("", "", "k".repeat(65)).length, 1);
    // The name and the key go in the file with nothing round them.
    assert.deepEqual(core.buildSetup({ raUser: " player ", raPassword: " pw ", raKey: " abc " }).retroachievements,
                     { user: "player", password: " pw ", key: "abc" });
});

test("a device's sign-in carried in place of the password", () => {
    // Read from a device's export: the user, the token and the key.
    const read = core.readSetup(JSON.stringify({ osdos_setup: 1, retroachievements: { user: "denplayer", token: "tok123", key: "abc" } }));
    assert.equal(read.raUser, "denplayer");
    assert.equal(read.raToken, "tok123");
    assert.equal(read.raPassword, undefined);
    assert.deepEqual(core.buildSetup(read).retroachievements, { user: "denplayer", key: "abc", token: "tok123" });
    assert.deepEqual(core.checkRetroAchievements(read.raUser, "", read.raKey, read.raToken), []);
    // A password typed goes in its place; no token without the name.
    assert.deepEqual(core.buildSetup({ ...read, raPassword: "hunter22" }).retroachievements,
                     { user: "denplayer", password: "hunter22", key: "abc" });
    assert.deepEqual(core.buildSetup({ raToken: "tok123" }), { osdos_setup: 1 });
});

test("a device's settings from its codes, in any order", async () => {
    const { deflateSync } = await import("node:zlib");
    const setup = { osdos_setup: 1, wifi: { ssid: "Home", password: "correct battery" },
                    config: { app: { monitor: "Turned Right" } } };
    // As the app writes them (src/util/SetupExport): zlib, base64url, cut.
    const text = deflateSync(Buffer.from(JSON.stringify(setup))).toString("base64url");
    const cut = Math.ceil(text.length / 3);
    const links = [0, 1, 2].map(i => `https://osdos.tv/setup/#s=${i + 1}.3.0a1b2c.${text.slice(i * cut, (i + 1) * cut)}`);
    let kept = null;
    for (const link of [links[2], links[0], links[0], links[1]]) {
        const part = core.exportPart(new URL(link).hash);
        assert.ok(part, link);
        kept = core.addExportPart(kept, part);
    }
    assert.equal(kept.done, true);
    const back = core.readSetup(await core.exportText(kept.texts, kept.parts));
    assert.equal(back.wifiPassword, "correct battery");
    assert.deepEqual(back.config, setup.config);
    // Another export's part starts again; one missing is said.
    const other = core.addExportPart(kept, { part: 1, parts: 2, id: "ffffff", text: "x" });
    assert.deepEqual(other, { id: "ffffff", parts: 2, texts: { 1: "x" }, done: false });
    await assert.rejects(core.exportText({ 1: "x" }, 2), /Code 2 of 2/);
    // Not a part.
    for (const hash of ["", "#s=", "#s=0.1.0a1b2c.x", "#s=3.2.0a1b2c.x", "#s=1.1.0A1B2C.x", "#s=1.1.0a1b2c.a+b", "#other"])
        assert.equal(core.exportPart(hash), null, hash);
});

test("the Arcade's favorites carried, read back and fitted", () => {
    const read = core.readSetup(JSON.stringify({ osdos_setup: 1,
        favorites: { "com.osdos.arcade": ["SF2", "1942", "sf2", "../x", 3, "Cabal-Hack-1.2", "cabal-a/b"],
                     "com.osdos.plex": ["a"] } }));
    assert.deepEqual(read.favorites, { "com.osdos.arcade": ["sf2", "1942", "cabal-hack-1.2"], "com.osdos.plex": ["a"] });
    const schema = { presets: [], countries: [], zones: [], keyboards: [], app: [],
                     modules: [{ id: "com.osdos.arcade", settings: [] }, { id: "com.osdos.plex", settings: [] }] };
    const { state, dropped } = core.fitImport(read, schema);
    assert.deepEqual(state.favorites, { "com.osdos.arcade": ["sf2", "1942", "cabal-hack-1.2"] });
    assert.ok(dropped.includes("favorites.com.osdos.plex"));
    assert.deepEqual(core.buildSetup(state).favorites, { "com.osdos.arcade": ["sf2", "1942", "cabal-hack-1.2"] });
    assert.equal(core.buildSetup({ favorites: { "com.osdos.arcade": [] } }).favorites, undefined);
});

test("a toggle's value read as on", () => {
    const words = { on: "On", off: "Off" }, bool = { on: true, off: false };
    assert.equal(core.toggleOn(words, "ON"), true, "the on-word in any case");
    assert.equal(core.toggleOn(words, "off"), false);
    assert.equal(core.toggleOn(bool, true), true);
    assert.equal(core.toggleOn(bool, false), false);
    assert.equal(core.toggleOn(bool, "ON"), true, "an older config.json's ON");
    assert.equal(core.toggleOn(bool, "On"), false, "which the app takes in that spelling alone");
    assert.equal(core.isOn("On"), true, "the preview's reading, whatever the row");
    assert.equal(core.isOn("OFF"), false);
    assert.equal(core.isOn(undefined), false);
});

test("OSD/OS's config.json read for its settings, anything else refused", () => {
    const config = { app: { theme: "Arcade" }, modules: { "com.osdos.plex": { enabled: true } }, window: { x: 1 } };
    assert.deepEqual(core.readSetup(JSON.stringify(config)),
                     { from: "config", config: { app: { theme: "Arcade" }, modules: { "com.osdos.plex": { enabled: true } } } });
    assert.throws(() => core.readSetup("{ not json"), /Not a JSON file/);
    assert.throws(() => core.readSetup("[1, 2]"), /Not a settings file/);
    assert.throws(() => core.readSetup("{\"a\": 1}"), /Neither an OSD\/OS Setup file nor/);
    assert.throws(() => core.readSetup("{\"osdos_setup\": 2}"), /a version this page doesn't know/);
});

test("a zip Python's zipfile opens", () => {
    const files = [{ name: "osdos-setup.json", data: "{\"osdos_setup\": 1}\n" },
                   { name: "osdos-display.txt", data: new TextEncoder().encode("display_auto_detect=1\n") },
                   { name: "çay.txt", data: "" }];
    const bytes = core.zip(files, new Date(2026, 9, 21, 12, 30, 10));
    const dir = mkdtempSync(join(tmpdir(), "osdos-site-"));
    try {
        const path = join(dir, "setup.zip");
        writeFileSync(path, bytes);
        const listing = execFileSync("python3", ["-I", "-c", `
import sys, zipfile
with zipfile.ZipFile(sys.argv[1]) as z:
    assert z.testzip() is None
    for info in z.infolist():
        print(info.filename, info.file_size, info.date_time, z.read(info).decode())
`, path]).toString();
        assert.equal(listing,
                     "osdos-setup.json 19 (2026, 10, 21, 12, 30, 10) {\"osdos_setup\": 1}\n\n" +
                     "osdos-display.txt 22 (2026, 10, 21, 12, 30, 10) display_auto_detect=1\n\n" +
                     "çay.txt 0 (2026, 10, 21, 12, 30, 10) \n");
    } finally {
        rmSync(dir, { recursive: true, force: true });
    }
    assert.equal(core.crc32(new TextEncoder().encode("123456789")), 0xcbf43926);
});
