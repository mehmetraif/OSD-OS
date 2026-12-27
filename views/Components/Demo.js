.pragma library
// The Demo (Settings → Look → Effects → Background Effect), read from the
// clock alone, so every ground that draws it (BackgroundFx) draws the same
// picture. `parts` is Main.qml's demoParts, each { shader, span }: how many
// seconds it lasts. Each ends in the picture the next begins with.

// What there is at `time`: { index, clock }, the part and the seconds into it.
function at(parts, time) {
    var length = 0
    for (var i = 0; i < parts.length; i++)
        length += parts[i].span
    if (length <= 0)
        return { index: -1, clock: 0 }
    var clock = time % length
    var index = 0
    while (clock >= parts[index].span)
        clock -= parts[index++].span
    return { index: index, clock: clock }
}
