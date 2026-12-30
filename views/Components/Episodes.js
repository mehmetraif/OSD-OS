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
    var at = Rows.first(episodes, "viewOffset")
    if (at < 0)
        at = Rows.column(episodes, seen).findIndex(function(value) { return !value })
    return Rows.at(episodes, Math.max(at, 0))
}

// Whether any of them is part-watched: PLAY goes on with it (RSUM).
function anyStarted(episodes) {
    return Rows.first(episodes, "viewOffset") >= 0
}
