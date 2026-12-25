// Counts a visit to the website, and a press on a download button, with
// GoatCounter (goatcounter.com), which keeps no cookie and nothing that names
// a visitor. The site's own script, in place of GoatCounter's, so that no one
// else's code runs on the pages, OSD/OS Setup's above all, and only what is
// here is sent: which of the pages it is, never the rest of its address
// (Setup's may hold a device's settings after its #), its title, the site the
// visitor came from and the screen's width. scripts/build-site.py puts it on
// the pages where the website's workflow names the GoatCounter site it
// counts for (data-count); it counts on the website itself alone, not on a
// copy built or served elsewhere.
"use strict";
(() => {
    const count = document.currentScript.dataset.count;
    // In no browser a program drives, and not in another page's frame.
    if (location.hostname !== "osdos.tv" || window.top !== window || navigator.webdriver)
        return;

    function send(path, title, event) {
        const data = new URLSearchParams({ p: path, t: title, s: screen.width, rnd: Math.random().toString(36).slice(2, 7) });
        if (event) {
            data.set("e", "true");
        } else if (document.referrer) {
            // The site alone, not the address there; none for the website's own.
            const from = new URL(document.referrer);
            if (from.hostname !== location.hostname)
                data.set("r", from.origin);
        }
        const url = `${count}?${data}`;
        if (!navigator.sendBeacon?.(url))
            new Image().src = url;
    }

    // Once the page is looked at: one opened in a tab behind isn't yet.
    function visit() {
        if (document.visibilityState !== "visible")
            return;
        document.removeEventListener("visibilitychange", visit);
        send(location.pathname.replace(/index\.html$/, ""), document.title);
    }
    document.addEventListener("visibilitychange", visit);
    visit();

    // A download button, by the file it leads to: "download-windows-x64.zip".
    // The middle button opens one too.
    for (const type of ["click", "auxclick"])
        document.addEventListener(type, event => {
            const link = event.target.closest?.("a[data-asset]");
            if (link && event.button < 2)
                send(`download${link.dataset.asset}`, `Download ${link.dataset.asset.slice(1)}`, true);
        });
})();
