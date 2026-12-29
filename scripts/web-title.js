// Opens the title chosen in OSD/OS from Prime Video's search for its name.
// Prime Video has no address made of a name, and Wikidata knows its own id for
// few titles, so a title opens at the search: this goes on from there to the
// title's page, which starts it. web-player.sh puts it in the extension it
// makes for each run, and the title comes after the search's address
// (TmdbCatalog::resolveTitleUrl()):
//
//   #osdos-title={ "names": ["Dune", "Çöl Gezegeni"], "type": "movie",
//                  "year": 2021 }
//
// its name in every language TMDB has it in, as the page is in the account's
// own. A result is only taken for the title by its name; where none has it the
// search stays, as it does once a key or a click says that someone is choosing
// there, and for Back from the title's page.
(() => {
    "use strict"

    const MARK = "#osdos-title="
    if (window !== top || !location.hash.startsWith(MARK))
        return
    let wanted
    try {
        wanted = JSON.parse(decodeURIComponent(location.hash.slice(MARK.length))) || {}
    } catch {
        return
    }
    // Once: Back comes to the search as it is.
    history.replaceState(history.state, "", location.pathname + location.search)

    // How long the results may take to come, once the page is there.
    const PATIENCE = 15000
    const EVERY = 200

    // A name by its letters and digits alone, without accents: services and
    // TMDB differ in the rest.
    function plain(name) {
        return String(name).normalize("NFKD").replace(/\p{M}/gu, "").toLowerCase()
            .replace(/ı/g, "i").replace(/&/g, "and").replace(/[^\p{L}\p{N}]+/gu, "")
    }
    const names = new Set((Array.isArray(wanted.names) ? wanted.names : []).map(plain).filter(name => name))
    // What may follow the name of the same film: its edition, and nothing else
    // ("Saw: The Final Chapter" is no edition of "Saw").
    const EDITION = new RegExp("^(the|extended|theatrical|unrated|uncut|remastered|restored|directors|edition|version|cut"
        + "|(special|ultimate|final|original|collectors)(edition|version|cut)|imax|4k|uhd|hdr|dtov|ov|omu)+$")

    // The year a result says, in the data the page was made from, by the mark
    // its link carries there. 0 where it says none.
    function yearOf(link) {
        const mark = new URL(link.href).searchParams.get("ref_")
        if (!mark || !/^\w+$/.test(mark))
            return 0
        const said = new RegExp(`"refMarker":"${mark}","releaseYear":"?(\\d{4})`)
        for (const data of document.querySelectorAll('script[type="application/json"]')) {
            const found = said.exec(data.textContent)
            if (found)
                return Number(found[1])
        }
        return 0
    }

    // How well a result fits: 0 not at all; the name itself over an edition of
    // it, and what the account plays over what it would have to buy.
    function fit(card, link) {
        const kind = card.dataset.cardEntityType
        if (kind && (kind === "Movie") !== (wanted.type === "movie"))
            return 0
        // "The Hobbit (1977)": the year of a film that shares its name.
        const [, title, inName] = /^(.*?)\s*(?:\((\d{4})\))?\s*$/s.exec(card.dataset.cardTitle)
        const year = Number(inName) || yearOf(link)
        // A series' result may be its latest season's.
        if (year && wanted.year && (year < wanted.year - 1 || (wanted.type === "movie" && year > wanted.year + 1)))
            return 0
        const name = plain(title)
        const same = names.has(name)
        if (!same && !Array.from(names).some(one => name.startsWith(one) && EDITION.test(name.slice(one.length))))
            return 0
        return (card.dataset.cardEntitlement === "Entitled" ? 3 : 1) + (same ? 1 : 0)
    }

    function find() {
        let best = null
        let most = 0
        for (const card of document.querySelectorAll("[data-card-title]")) {
            const link = card.querySelector('a[href*="/detail/"]')
            const fits = link ? fit(card, link) : 0
            if (fits > most) {
                best = link
                most = fits
            }
        }
        return best
    }

    function open(link) {
        const page = new URL(link.href)
        // As the service's own links that play do: from where the title was
        // left, a series its next episode. One the account can't play stays
        // on its page, with what it costs.
        page.search = "?autoplay=1"
        location.assign(page)
    }

    let results = 0
    let until = 0
    const looking = setInterval(() => {
        if (document.readyState === "loading")
            return
        until = until || Date.now() + PATIENCE
        // Once they have all come.
        const now = document.querySelectorAll("[data-card-title]").length
        if (now && now === results) {
            stop()
            const link = find()
            if (link)
                open(link)
        } else if (Date.now() > until) {
            stop()
        }
        results = now
    }, EVERY)

    const CHOOSING = ["keydown", "pointerdown", "wheel"]
    function stop() {
        clearInterval(looking)
        for (const name of CHOOSING)
            removeEventListener(name, chosen, true)
    }
    function chosen(event) {
        if (event.isTrusted)
            stop()
    }
    for (const name of CHOOSING)
        addEventListener(name, chosen, true)
})()
