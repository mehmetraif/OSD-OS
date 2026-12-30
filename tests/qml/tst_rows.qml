import QtQuick
import QtTest
import Components

// The lists the backends hand to their views (src/util/RowList.h), read by
// views/Components/Rows.js: an array of the same rows reads the same, and a
// QVariantList from C++ (all() gives one), an array to Qt 6.8 and a sequence
// of C++'s own to 6.12. rowLists.of() is the runner's (tree_browser_test.cpp).
TestCase {
    name: "Rows"

    readonly property var films: [
        { title: "ALIEN", year: 1979, viewOffset: 0 },
        { title: "BRAZIL", viewOffset: 5000, genres: ["A", "B"] },
        { title: "CLUE", year: 1985 }
    ]

    function test_anArrayReadsTheSame_data() {
        return [
            { tag: "a row", read: function(rows) { return Rows.at(rows, 1).title },
              gives: "BRAZIL" },
            { tag: "a row's list", read: function(rows) { return Rows.at(rows, 1).genres.join() },
              gives: "A,B" },
            { tag: "no such row", read: function(rows) { return [Rows.at(rows, 3), Rows.at(rows, -1)] },
              gives: [undefined, undefined] },
            { tag: "a column", read: function(rows) { return Rows.column(rows, "title") },
              gives: ["ALIEN", "BRAZIL", "CLUE"] },
            { tag: "a column a row is without", read: function(rows) { return Rows.column(rows, "year") },
              gives: [1979, undefined, 1985] },
            { tag: "every row", read: function(rows) { return Rows.all(rows).map(function(r) { return r.title }) },
              gives: ["ALIEN", "BRAZIL", "CLUE"] },
            { tag: "rows ahead", read: function(rows) {
                  return Rows.column(Rows.after([{ title: "PLAY ALL" }], rows), "title") },
              gives: ["PLAY ALL", "ALIEN", "BRAZIL", "CLUE"] },
            { tag: "none ahead", read: function(rows) { return Rows.after([], rows).length },
              gives: 3 },
            { tag: "the first with a value", read: function(rows) {
                  return [Rows.first(rows, "viewOffset"), Rows.first(rows, "genres"), Rows.first(rows, "isFolder")] },
              gives: [1, 1, -1] },
            { tag: "the first of a value", read: function(rows) {
                  return [Rows.indexOf(rows, "title", "CLUE"), Rows.indexOf(rows, "year", 1985),
                          Rows.indexOf(rows, "title", "DUNE")] },
              gives: [2, 2, -1] },
            { tag: "how many", read: function(rows) { return rows.length },
              gives: 3 }
        ]
    }
    function test_anArrayReadsTheSame(data) {
        var list = rowLists.of(films)
        verify(Rows.isRowList(list))
        verify(!Rows.isRowList(films))
        compare(data.read(films), data.gives)
        compare(data.read(list), data.gives)
        compare(data.read(list.all()), data.gives)
    }

    // No list yet, as a view's before its backend answers.
    function test_noList() {
        compare(Rows.at(undefined, 0), undefined)
        compare(Rows.column(null, "title"), [])
        compare(Rows.all(undefined), [])
        compare(Rows.after([], []), [])
        compare(Rows.after([], undefined), [])
        compare(Rows.first(undefined, "title"), -1)
        compare(Rows.indexOf(null, "title", "ALIEN"), -1)
    }

    // The episode a show's or a season's PLAY opens, and whether PLAY goes on
    // with one (Episodes.js): the first part-watched, else the first
    // unwatched, else the first.
    function test_episodes_data() {
        var seen = { id: "1", viewCount: 1 }, fresh = { id: "2" }, zero = { id: "3", viewCount: 0 }
        var partly = { id: "4", viewCount: 1, viewOffset: 5000 }
        return [
            { tag: "part-watched", episodes: [seen, fresh, partly], key: "viewCount", best: "4", started: true },
            { tag: "unwatched", episodes: [seen, zero, fresh], key: "viewCount", best: "3", started: false },
            { tag: "all watched", episodes: [seen, { id: "5", viewCount: 2 }], key: "viewCount", best: "1",
              started: false },
            { tag: "played", episodes: [{ id: "6", played: true }, { id: "7", played: false }], key: "played",
              best: "7", started: false }
        ]
    }
    function test_episodes(data) {
        var lists = [data.episodes, rowLists.of(data.episodes)]
        for (var i = 0; i < lists.length; i++) {
            compare(Episodes.best(lists[i], data.key).id, data.best)
            compare(Episodes.anyStarted(lists[i]), data.started)
        }
        compare(Episodes.best([], data.key), null)
        compare(Episodes.best(rowLists.of([]), data.key), null)
        compare(Episodes.anyStarted([]), false)
    }
}
