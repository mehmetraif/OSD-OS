.pragma library

// An entry on its module's FAVORITES, and the favourite the app plays
// straight after the boot screen (PLAY AT STARTUP), for every place that
// offers them: an entry's options (EntryOptions) and a video's own menu
// (Local Files' and YouTube's players). FAVORITES is one of the module's
// lists in AppCore (get_list(moduleId, "favorites")), keeping the entry as
// it is given; the startup favourite is the app setting "startup_favorite":
// { module, path, name }. `core` is appCore; `entry` is the entry as the
// module keeps it ({ path, name, title… }).
//
//     var favorite = EntryFavorites.isFavorite(appCore, moduleId, entry)
//     var atStartup = EntryFavorites.isAtStartup(appCore, moduleId, entry)
//     choices = EntryFavorites.choices(favorite, atStartup)
//     var refused = EntryFavorites.toggle(appCore, moduleId, entry, action)
//     if (refused) … say refused.title and refused.text

// As many as FAVORITES holds, in every module.
var most = 100

function isFavorite(core, moduleId, entry) {
    return core.list_contains(moduleId, "favorites", entry.path)
}

// Whether the entry is the startup favourite.
function isAtStartup(core, moduleId, entry) {
    var startup = core.get_setting("", "startup_favorite")
    return !!startup && startup.module === moduleId && startup.path === entry.path
}

// The two lines, as they read for the entry now: action "favorite" and
// action "startup".
function choices(favorite, atStartup) {
    return [{ label: favorite ? "Remove from Favorites" : "Add to Favorites", action: "favorite" },
            { label: atStartup ? "Don't Play at Startup" : "Play at Startup", action: "startup" }]
}

// One of the two lines' action done. null once it is; else nothing has
// changed and this is why, as a notice says it ({ title, text }): FAVORITES
// is full (the entry put on it would have pushed the oldest one off, without
// a word), or the list couldn't be written.
function toggle(core, moduleId, entry, action) {
    return action === "startup" ? toggleStartup(core, moduleId, entry) : toggleFavorite(core, moduleId, entry)
}

// The entry put on FAVORITES. null once it is on it, else as toggle() says.
function add(core, moduleId, entry) {
    if (core.get_list(moduleId, "favorites").length >= most)
        return { title: "Favorites are full", text: most + " at most: take one off to add another" }
    return core.add_to_list(moduleId, "favorites", entry, most) ? null : notSaved
}
var notSaved = { title: "Not saved", text: "The favorites can't be written: the card may be full" }

// "favorite": on FAVORITES, or off it. The startup favourite is one of the
// favourites, so it stops being that too.
function toggleFavorite(core, moduleId, entry) {
    if (!isFavorite(core, moduleId, entry))
        return add(core, moduleId, entry)
    var atStartup = isAtStartup(core, moduleId, entry)
    if (!core.remove_from_list(moduleId, "favorites", entry.path))
        return notSaved
    if (atStartup)
        core.save_setting("", "startup_favorite", "")
    return null
}

// "startup": the startup favourite, or no longer. Played at startup from
// FAVORITES, it goes there too.
function toggleStartup(core, moduleId, entry) {
    if (isAtStartup(core, moduleId, entry)) {
        core.save_setting("", "startup_favorite", "")
        return null
    }
    var refused = isFavorite(core, moduleId, entry) ? null : add(core, moduleId, entry)
    if (!refused)
        core.save_setting("", "startup_favorite",
                          { module: moduleId, path: entry.path, name: entry.title || entry.name || "" })
    return refused
}
