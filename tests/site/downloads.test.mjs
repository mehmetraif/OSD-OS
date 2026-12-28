// The landing page's download buttons as scripts/build-site.py makes them:
// each led to its file in the latest release, given GitHub's record of the
// release, with the file's name and size under it, and to the releases page
// without the record, or for a file the release hasn't. Every button names a
// file the release workflow publishes. And the page's count of downloads,
// given every release's record.
//   node --test tests/site/*.test.mjs
import { test, after } from "node:test";
import assert from "node:assert/strict";
import { execFileSync } from "node:child_process";
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { fileURLToPath } from "node:url";

const root = fileURLToPath(new URL("../..", import.meta.url));
const work = mkdtempSync(join(tmpdir(), "osdos-downloads-"));
after(() => rmSync(work, { recursive: true, force: true }));

const LATEST = "https://github.com/mehmetraif/OSD-OS/releases/latest";

// The landing page as the script builds it, with the release's record, and
// every release's, or without.
function landing(name, ...records) {
    const out = join(work, name);
    const args = ["-I", join(root, "scripts/build-site.py"), out];
    for (const [i, record] of records.entries()) {
        writeFileSync(join(work, `${name}-${i}.json`), JSON.stringify(record));
        args.push(join(work, `${name}-${i}.json`));
    }
    execFileSync("python3", args, { stdio: "ignore" });
    return readFileSync(join(out, "index.html"), "utf8");
}

const links = html => [...html.matchAll(/<a\b[^>]*?\bhref="([^"]*)"[^>]*?\bdata-asset="([^"]+)"/g)]
    .map(([, href, suffix]) => ({ href, suffix }));
const lines = html => [...html.matchAll(/<span class="download-meta" data-asset="([^"]+)">([^<]*)<\/span>/g)]
    .map(([, suffix, text]) => ({ suffix, text }));

const source = readFileSync(join(root, "site/index.html"), "utf8");
const suffixes = [...new Set(links(source).map(l => l.suffix))];

test("each download button is a file the release workflow publishes", () => {
    // The files of the release notes' Downloads table, for a made-up tag.
    const workflow = readFileSync(join(root, ".github/workflows/release.yml"), "utf8");
    const published = [...workflow.matchAll(/^ +echo "\| \*\*[^|]*\| \\`([^`\\]+)\\` \|/gm)]
        .map(([, file]) => file.replaceAll("${TAG}", "v1.2.3").replaceAll("${OPENBSD_PACKAGE}", "OSD-OS-1.2.3-openbsd-amd64.tgz"));
    assert.ok(published.length >= 7, `the Downloads table's files: ${published.join(" ")}`);
    assert.ok(suffixes.length >= 6, `the buttons' files: ${suffixes.join(" ")}`);
    for (const suffix of suffixes)
        assert.equal(published.filter(f => f.endsWith(suffix)).length, 1, `${suffix} among ${published.join(" ")}`);
    // The PC's images and ISOs are there for both processors.
    for (const suffix of ["-pc-x86_64.img.xz", "-pc-arm64.img.xz", "-pc-x86_64.iso", "-pc-arm64.iso"])
        assert.ok(suffixes.includes(suffix), suffix);
    // Each line under a button is about a button's file.
    for (const { suffix } of lines(source))
        assert.ok(suffixes.includes(suffix), suffix);
});

test("with the release's record, each button leads to its file, named with its size", () => {
    const sizes = { "-raspberry-pi.img.xz": 1192510000, "-macOS-arm64.dmg": 61078313, "-linux-x86_64.AppImage": 131258872,
                    "-windows-x64.zip": 66787209, "-freebsd-amd64.pkg": 19151243,
                    "-pc-x86_64.img.xz": 1610612736, "-pc-arm64.img.xz": 1288490189,
                    "-pc-x86_64.iso": 1932735283, "-pc-arm64.iso": 1503238554 };
    const shown = { "-raspberry-pi.img.xz": "1.11 GB", "-macOS-arm64.dmg": "58.2 MB", "-linux-x86_64.AppImage": "125 MB",
                    "-windows-x64.zip": "63.7 MB", "-freebsd-amd64.pkg": "18.3 MB",
                    "-pc-x86_64.img.xz": "1.50 GB", "-pc-arm64.img.xz": "1.20 GB",
                    "-pc-x86_64.iso": "1.80 GB", "-pc-arm64.iso": "1.40 GB" };
    // OpenBSD's package left out: a file the release hasn't.
    const assets = Object.entries(sizes).map(([suffix, size]) => {
        const name = suffix === "-linux-x86_64.AppImage" ? "OSD-OS-linux-x86_64.AppImage" : `OSD-OS-v9.8.7${suffix}`;
        return { name, size, browser_download_url: `https://github.com/mehmetraif/OSD-OS/releases/download/v9.8.7/${name}` };
    });
    assets.push({ name: "install.sh", size: 39704, browser_download_url: "https://example.invalid/install.sh" });
    const html = landing("with", { tag_name: "v9.8.7", assets });
    for (const { href, suffix } of links(html)) {
        const asset = assets.find(a => a.name.endsWith(suffix));
        assert.equal(href, asset ? asset.browser_download_url : LATEST, suffix);
    }
    const original = Object.fromEntries(lines(source).map(l => [l.suffix, l.text]));
    for (const { suffix, text } of lines(html)) {
        const asset = assets.find(a => a.name.endsWith(suffix));
        assert.equal(text, asset ? `${asset.name} · ${shown[suffix]}` : original[suffix], suffix);
    }
    assert.ok(links(html).some(l => l.suffix === "-openbsd-amd64.tgz" && l.href === LATEST), "OpenBSD's left as it was");
    // The record beside the page, for when GitHub's API doesn't answer: what a
    // download needs of it, and nothing else.
    const copy = JSON.parse(readFileSync(join(work, "with/release.json"), "utf8"));
    assert.deepEqual(copy, { tag_name: "v9.8.7", body: "", assets: assets.map(a => ({ ...a, digest: null })) });
});

test("without the release's record, every button leads to the releases page", () => {
    const html = landing("without");
    assert.ok(links(html).length >= suffixes.length);
    for (const { href, suffix } of links(html))
        assert.equal(href, LATEST, suffix);
    assert.deepEqual(lines(html), lines(source));
    assert.ok(!existsSync(join(work, "without/release.json")));
});

test("the tape counter adds up every release's files, by system", () => {
    const file = (name, count) => ({ name, size: 1, browser_download_url: `https://example.invalid/${name}`, download_count: count });
    const releases = [
        { tag_name: "v0.0.3", assets: [file("OSD-OS-v0.0.3-raspberry-pi.img.xz", 700), file("OSD-OS-v0.0.3-linux-arm64.tar.gz", 300),
                                       file("OSD-OS-v0.0.3-pc-arm64.img.xz", 2), file("OSD-OS-linux-x86_64.AppImage", 250),
                                       file("SHA256SUMS", 5000), file("install.sh", 5000)] },
        { tag_name: "v0.0.2", assets: [file("OSD-OS-v0.0.2-raspberry-pi.img.xz", 234), file("OSD-OS-0.0.2-openbsd-amd64.tgz", 3),
                                       file("OSD-OS-v0.0.2-freebsd-amd64.pkg", 4), file("OSD-OS-v0.0.2-macOS-arm64.dmg", 0)] },
        { tag_name: "v0.0.1", assets: [] },
    ];
    const html = landing("counted", releases[0], releases);
    const section = html.match(/<section class="counter-section[^]*?<\/section>/)[0];
    assert.match(section, /aria-label="1,493 downloads"/);
    assert.equal([...section.matchAll(/<span>(\d)<\/span>/g)].map(m => m[1]).join(""), "1493");
    const [images, apps] = section.split('<p class="kind app">')
        .map(part => [...part.matchAll(/<dt>([^<]*)<\/dt>.*?width: ([\d.]+)%.*?<dd>([^<]*)<\/dd>/g)].map(m => m.slice(1)));
    // As the operating system and as an app, the most first in each, every
    // line against the most of all.
    assert.deepEqual(images, [["Raspberry Pi", "100.0", "934"], ["PC", "0.2", "2"]]);
    assert.deepEqual(apps, [["Raspberry Pi OS", "32.1", "300"], ["Linux / Steam Deck", "26.8", "250"],
                            ["FreeBSD / OpenBSD", "0.7", "7"], ["Windows", "0.0", "0"], ["macOS", "0.0", "0"]]);
    assert.match(section, /Read on \d{1,2} [A-Z][a-z]+ \d{4}\./);
    assert.doesNotMatch(html, /<!-- \/?counts|TOTAL|DIGITS|SYSTEMS/);
    // Every system's files are ones the release workflow publishes.
    const counted = [...readFileSync(join(root, "scripts/build-site.py"), "utf8").match(/^IMAGES_FOR = \([^]*?^\)\nAPPS_FOR = \([^]*?^\)/m)[0].matchAll(/"(-[^"]+)"/g)];
    for (const suffix of suffixes)
        assert.ok(counted.some(([, end]) => end === suffix), `${suffix} is counted`);
});

test("without every release's record, or a download, the page has no count", () => {
    const release = { tag_name: "v9.8.7", assets: [] };
    for (const html of [landing("uncounted", release), landing("none", release, [release])])
        assert.doesNotMatch(html, /counter-section|counts -->/);
});

test("the images are offered as the operating system, the rest as the app", () => {
    // Each panel by its tab's group, and what it says it is.
    const kinds = {};
    for (const [, kind, tabs] of source.matchAll(/<div class="tab-group (os|app)">([^]*?)<\/div>\s*<\/div>/g))
        for (const [, panel] of tabs.matchAll(/aria-controls="([^"]+)"/g))
            kinds[panel] = kind;
    const panels = [...source.matchAll(/<div class="hardware-panel"[^>]* id="([^"]+)"[^]*?(?=<div class="hardware-panel"|<p class="hardware-note">)/g)];
    assert.ok(panels.length >= 7, `${panels.length} panels`);
    for (const [html, id] of panels) {
        const image = links(html).map(l => /\.(img\.xz|iso)$/.test(l.suffix));
        assert.ok(image.length && image.every(i => i === (kinds[id] === "os")), `${id} as ${kinds[id]}`);
        assert.match(html, kinds[id] === "os" ? /<b>OPERATING SYSTEM<\/b>/ : /<b>APP<\/b>/, id);
    }
    for (const [, id, html] of source.matchAll(/<div class="install-panel"[^>]* id="([^"]+)"([^]*?)<\/p>/g))
        assert.equal(/ (image|pc)(<|")/.test(html), kinds[id] === "os", id);
});
