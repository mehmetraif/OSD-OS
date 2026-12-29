.pragma library
.import "Rows.js" as Rows

// The episode a show's or a season's PLAY opens, of its episodes in order:
// the first one part-watched, else the first unwatched, else the first.
// seen is the key an episode's server says it has been seen by (Plex's
// viewCount, Jellyfin's and Emby's played); the episodes are an array or a
// backend's RowList (Rows.js). Plex's backend picks a card's episode the same
// way (PlexBackend::pickOnDeckEpisode).
function best(episodes, seen) {
    if (!episodes || episodes.length === 0)
        return null
    var at = firstWith(episodes, "viewOffset", function(offset) { return offset > 0 })
    if (at < 0)
        at = firstWith(episodes, seen, function(value) { return !value })
    return Rows.at(episodes, Math.max(at, 0))
}

// Whether any of them is part-watched: PLAY goes on with it (RSUM).
function anyStarted(episodes) {
    return firstWith(episodes, "viewOffset", function(offset) { return offset > 0 }) >= 0
}

// The first whose value of a key passes, or -1.
function firstWith(episodes, key, passes) {
    var values = Rows.column(episodes, key)
    for (var i = 0; i < values.length; i++)
        if (passes(values[i]))
            return i
    return -1
}
