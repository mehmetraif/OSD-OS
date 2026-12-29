// A title opened from Prime Video's search (scripts/web-title.js), run on its
// own against a stand-in for the results' page: the results' names, kinds and
// years as the service's page has them, and the clock moved by hand.
//   node --test tests/web_title_test.mjs
import { test } from "node:test"
import assert from "node:assert/strict"
import { readFileSync } from "node:fs"
import { fileURLToPath } from "node:url"
import vm from "node:vm"

const script = readFileSync(fileURLToPath(new URL("../scripts/web-title.js", import.meta.url)), "utf8")
const SEARCH = "/search/ref=atv_nb_sr"
const film = (title, more = {}) => ({ title, kind: "Movie", ...more })

// The page for `wanted` (the mark after its address; a string as it is), its
// results those of `cards`, there after `late` ms.
function page(wanted, cards, { late = 0, topmost = true, folder = "/detail/" } = {}) {
    const mark = typeof wanted === "string" ? wanted : "#osdos-title=" + encodeURIComponent(JSON.stringify(wanted))
    let now = 0
    let tick = null
    const heard = new Map()
    const articles = cards.map((card, i) => ({
        dataset: { cardTitle: card.title, cardEntityType: card.kind, cardEntitlement: card.mine ? "Entitled" : "Unentitled" },
        querySelector: () => card.noLink ? null
            : { href: `https://www.primevideo.com${folder}ID${i}?ref_=atv_sr_1_${i}` },
    }))
    const data = { textContent: JSON.stringify(cards.filter(card => card.year).map(card => (
        { refMarker: `atv_sr_1_${cards.indexOf(card)}`, releaseYear: String(card.year) }))) }
    const result = { address: SEARCH + "?phrase=x" + mark, opened: [], listening: heard }
    const context = {
        URL,
        location: { hash: mark, pathname: SEARCH, search: "?phrase=x", assign: to => result.opened.push(String(to)) },
        history: { state: null, replaceState: (state, title, address) => { result.address = address } },
        document: {
            readyState: "interactive",
            querySelectorAll: what => what === "[data-card-title]" ? (now >= late ? articles : []) : [data],
        },
        setInterval: call => { tick = call; return 1 },
        clearInterval: () => { tick = null },
        addEventListener: (name, call) => heard.set(name, call),
        removeEventListener: name => heard.delete(name),
        Date: { now: () => now },
    }
    context.window = context
    context.top = topmost ? context : {}
    vm.runInNewContext(script, context)
    result.wait = ms => { for (const end = now + ms; tick && now < end;) { now += 200; tick() } }
    result.looking = () => tick !== null
    return result
}
// Which result it opened, by its place; -1 for none.
function opened(wanted, cards, how) {
    const search = page(wanted, cards, how)
    search.wait(20000)
    assert.ok(!search.looking())
    assert.ok(search.opened.length <= 1)
    return search.opened.length ? Number(/ID(\d+)/.exec(search.opened[0])[1]) : -1
}

const HOBBIT = { names: ["The Hobbit: An Unexpected Journey", "Hobbit: Beklenmedik Yolculuk"], type: "movie", year: 2012 }

test("the film of the name, whatever stands before it, starting on its own", () => {
    const search = page(HOBBIT, [film("The Hobbit: An Unexpected Journey (Extended Edition)", { year: 2012 }),
                                 film("The Hobbit: The Desolation of Smaug", { year: 2013 }),
                                 film("The Hobbit: An Unexpected Journey", { year: 2012 })])
    search.wait(1000)
    assert.deepEqual(search.opened, ["https://www.primevideo.com/detail/ID2?autoplay=1"])
})

test("in the account's language, its accents, case and signs aside", () => {
    assert.equal(opened(HOBBIT, [film("HOBBİT - Beklenmedik Yolculuk")]), 0)
    assert.equal(opened({ names: ["Jack Reacher: Kein Weg zurück"], type: "movie" }, [film("Jack Reacher: kein Weg zuruck")]), 0)
    assert.equal(opened({ names: ["Fast & Furious"], type: "movie" }, [film("Fast and Furious")]), 0)
    assert.equal(opened({ names: ["기생충"], type: "movie" }, [film("寄生虫"), film("기생충")]), 1)
    // The service's address in a language of its own.
    const german = page(HOBBIT, [film("The Hobbit: An Unexpected Journey")], { folder: "/-/de/detail/" })
    german.wait(1000)
    assert.deepEqual(german.opened, ["https://www.primevideo.com/-/de/detail/ID0?autoplay=1"])
})

test("one the account plays before one it would buy, an edition of it too", () => {
    const dune = { names: ["Dune"], type: "movie", year: 2021 }
    assert.equal(opened(dune, [film("Dune"), film("Dune", { mine: true })]), 1)
    assert.equal(opened(dune, [film("Dune"), film("Dune (4K UHD)", { mine: true })]), 1)
    assert.equal(opened(dune, [film("Dune (4K UHD)"), film("Dune")]), 1)
    assert.equal(opened(dune, [film("Dune Drifter", { mine: true }), film("Dune: Part Two", { mine: true })]), -1)
    assert.equal(opened({ names: ["Saw"], type: "movie" }, [film("Saw: The Final Chapter"), film("Saw Overkill"),
                                                            film("Saw - The Director's Cut [OV]")]), 2)
})

test("a film for a film and a series for a series", () => {
    const cards = [film("The Boys", { mine: true }), { title: "The Boys", kind: "TV Show", year: 2024 }]
    assert.equal(opened({ names: ["The Boys"], type: "tv", year: 2019 }, cards), 1)
    assert.equal(opened({ names: ["The Boys"], type: "movie" }, cards), 0)
    assert.equal(opened({ names: ["The Boys"], type: "movie" }, [{ title: "The Boys", kind: "Collection" }]), -1)
})

test("the film of the year, by the page's data or the name", () => {
    const cards = [film("The Hobbit (1977)"), film("The Hobbit", { year: 2012 })]
    assert.equal(opened({ names: ["The Hobbit"], type: "movie", year: 1977 }, cards), 0)
    assert.equal(opened({ names: ["The Hobbit"], type: "movie", year: 2011 }, cards), 1)
    assert.equal(opened({ names: ["The Hobbit"], type: "movie", year: 1995 }, cards), -1)
    assert.equal(opened({ names: ["1917"], type: "movie", year: 2019 }, [film("1917", { year: 2019 })]), 0)
})

test("the search stays where no result has the name, or none comes", () => {
    assert.equal(opened(HOBBIT, [film("King Kong", { mine: true }), film("Hobbit")]), -1)
    assert.equal(opened(HOBBIT, [film("The Hobbit: An Unexpected Journey", { noLink: true })]), -1)
    assert.equal(opened(HOBBIT, []), -1)
    assert.equal(opened({ names: ["…", ""], type: "movie" }, [film("?!")]), -1)
})

test("results that come late are waited for, and no longer than the patience", () => {
    assert.equal(opened(HOBBIT, [film("The Hobbit: An Unexpected Journey")], { late: 6000 }), 0)
    assert.equal(opened(HOBBIT, [film("The Hobbit: An Unexpected Journey")], { late: 18000 }), -1)
})

test("once: Back comes to a search without the title in its address", () => {
    assert.equal(page(HOBBIT, []).address, SEARCH + "?phrase=x")
})

test("a key, a click or the wheel stops it", () => {
    for (const name of ["keydown", "pointerdown", "wheel"]) {
        const search = page(HOBBIT, [film("The Hobbit: An Unexpected Journey")], { late: 2000 })
        search.wait(1000)
        // Not one of the page's own making.
        search.listening.get(name)({ isTrusted: false })
        assert.ok(search.looking())
        search.listening.get(name)({ isTrusted: true })
        assert.ok(!search.looking())
        assert.equal(search.listening.size, 0)
        assert.deepEqual(search.opened, [])
    }
})

test("nothing on any other page, in a frame, or for a mark that can't be read", () => {
    for (const [wanted, how] of [["", {}], ["#top", {}], ["#osdos-title=%7B", {}], ["#osdos-title=%", {}],
                                 [HOBBIT, { topmost: false }]]) {
        const search = page(wanted, [film("The Hobbit: An Unexpected Journey")], how)
        assert.ok(!search.looking())
        assert.equal(search.listening.size, 0)
    }
    // Read, but not a title.
    for (const wanted of ["#osdos-title=null", "#osdos-title=7", '#osdos-title=%7B%22names%22%3A7%7D'])
        assert.equal(opened(wanted, [film("7")]), -1)
})
