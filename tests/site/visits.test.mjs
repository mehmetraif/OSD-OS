// The website's counting of its visits (site/js/visits.js), against a
// stand-in browser: what a visit and a press on a download button send, and
// where nothing is sent; and scripts/build-site.py, which puts the script on
// the pages only when it is given a GoatCounter site's code.
//   node --test tests/site/*.test.mjs
import { test, after } from "node:test";
import assert from "node:assert/strict";
import { execFileSync, spawnSync } from "node:child_process";
import { existsSync, mkdtempSync, readFileSync, rmSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { fileURLToPath } from "node:url";
import vm from "node:vm";

const root = fileURLToPath(new URL("../..", import.meta.url));
const work = mkdtempSync(join(tmpdir(), "osdos-visits-"));
after(() => rmSync(work, { recursive: true, force: true }));

const source = readFileSync(join(root, "site/js/visits.js"), "utf8");
const COUNT = "https://example-code.goatcounter.com/count";

// The script in a browser at an address, with what it sent: each beacon's
// parameters, the random one that keeps it out of a cache aside.
function browse(address, { referrer = "", visible = true, framed = false, webdriver = false, beacon = true } = {}) {
    const listeners = {}, sent = [];
    const keep = url => {
        assert.equal(url.split("?")[0], COUNT);
        const data = Object.fromEntries(new URL(url).searchParams);
        assert.match(data.rnd, /^[a-z0-9]+$/);
        delete data.rnd;
        sent.push(data);
    };
    const document = {
        currentScript: { dataset: { count: COUNT } }, title: "OSD/OS", referrer,
        visibilityState: visible ? "visible" : "hidden",
        addEventListener: (type, f) => (listeners[type] ??= new Set()).add(f),
        removeEventListener: (type, f) => listeners[type]?.delete(f),
    };
    const window = {};
    window.top = framed ? {} : window;
    const navigator = { webdriver, sendBeacon: url => beacon && (keep(url), true) };
    class Image { set src(url) { keep(url); } }
    vm.runInNewContext(source, { document, window, navigator, location: new URL(address), screen: { width: 640 },
                                 URL, URLSearchParams, Image });
    const fire = (type, event) => [...listeners[type] ?? []].forEach(f => f(event));
    return { sent, fire, document };
}

const press = (asset, button = 0) => ({ button, target: { closest: selector => {
    assert.equal(selector, "a[data-asset]");
    return asset ? { dataset: { asset } } : null;
} } });

test("a visit sends the page, and the site before it, and nothing else of either address", () => {
    const { sent } = browse("https://osdos.tv/setup/?from=a-friend#s=wifi-and-passwords",
                            { referrer: "https://forum.example/thread/12?user=someone" });
    assert.deepEqual(sent, [{ p: "/setup/", t: "OSD/OS", s: "640", r: "https://forum.example" }]);
    // From a page of the website's own, no site before it.
    assert.deepEqual(browse("https://osdos.tv/index.html", { referrer: "https://osdos.tv/setup/" }).sent,
                     [{ p: "/", t: "OSD/OS", s: "640" }]);
    // By a picture where a beacon isn't let through.
    assert.deepEqual(browse("https://osdos.tv/", { beacon: false }).sent, [{ p: "/", t: "OSD/OS", s: "640" }]);
});

test("a page opened behind is counted once it is looked at, and once", () => {
    const { sent, fire, document } = browse("https://osdos.tv/", { visible: false });
    assert.equal(sent.length, 0);
    document.visibilityState = "visible";
    for (let i = 0; i < 3; i++)
        fire("visibilitychange");
    assert.equal(sent.length, 1);
});

test("a press on a download button is counted by its file", () => {
    const { sent, fire } = browse("https://osdos.tv/");
    fire("click", press("-windows-x64.zip"));
    fire("auxclick", press("-pc-arm64.img.xz", 1));
    // Not the right button's menu, nor a press beside a download.
    fire("auxclick", press("-pc-arm64.img.xz", 2));
    fire("click", press(null));
    assert.deepEqual(sent.slice(1), [
        { p: "download-windows-x64.zip", t: "Download windows-x64.zip", s: "640", e: "true" },
        { p: "download-pc-arm64.img.xz", t: "Download pc-arm64.img.xz", s: "640", e: "true" },
    ]);
});

test("nothing is counted off the website, in a frame, or in a browser a program drives", () => {
    for (const [address, how] of [["http://localhost:8000/", {}], ["https://someone.github.io/OSD-OS/", {}],
                                  ["https://osdos.tv/", { framed: true }], ["https://osdos.tv/", { webdriver: true }]]) {
        const { sent, fire } = browse(address, how);
        fire("click", press("-windows-x64.zip"));
        assert.equal(sent.length, 0, `${address} ${JSON.stringify(how)}`);
    }
});

test("the pages count, and say so, only for a GoatCounter site's code", () => {
    const build = (name, code) => {
        const out = join(work, name);
        execFileSync("python3", ["-I", join(root, "scripts/build-site.py"), out],
                     { stdio: "ignore", env: { ...process.env, GOATCOUNTER: code } });
        return out;
    };
    const page = (out, name) => readFileSync(join(out, name), "utf8");
    const none = build("none", ""), counted = build("counted", "example-code");
    for (const name of ["index.html", "setup/index.html"]) {
        assert.doesNotMatch(page(none, name), /visits|goatcounter/i, name);
        const [, src, count] = page(counted, name).match(/<script src="([^"]*visits\.js)" data-count="([^"]*)" defer>/);
        assert.equal(count, COUNT);
        assert.ok(existsSync(join(counted, name, "..", src)), src);
        assert.match(page(counted, name), /counted with <a href="https:\/\/www\.goatcounter\.com\/">GoatCounter<\/a>/);
        assert.doesNotMatch(page(counted, name), /<!-- \/?visits/);
        // No script but the site's own.
        for (const [, from] of page(counted, name).matchAll(/<script\b[^>]*\bsrc="([^"]*)"/g))
            assert.doesNotMatch(from, /^(https?:)?\/\//);
    }
    assert.ok(!existsSync(join(none, "js/visits.js")));
    const bad = spawnSync("python3", ["-I", join(root, "scripts/build-site.py"), join(work, "bad")],
                          { encoding: "utf8", env: { ...process.env, GOATCOUNTER: "https://example.com/" } });
    assert.notEqual(bad.status, 0);
    assert.match(bad.stderr, /no goatcounter\.com site's code/);
});
