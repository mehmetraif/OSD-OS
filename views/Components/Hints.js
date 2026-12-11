.pragma library

// The keys as every view takes them and names them, for Main.qml's
// root.isBack() and root.hintLine(), which the views call.
//
//     Keys.onPressed: function(event) {
//         if (root.isBack(event)) { goBack(); event.accepted = true }
//     }
//     HintBar { text: root.hintLine(["back:BACK", "navigate:NAVIGATE", "select:SELECT"]) }

// Whether a key event is back: Esc (a pad's back comes as Esc, by
// InputManager), Backspace, or a remote's Back. Not a held Backspace's
// repeats (InputManager lets Backspace repeat, for the on-screen
// keyboard): held, it goes back once, not up through every view.
function isBack(event) {
    return event.key === Qt.Key_Escape || event.key === Qt.Key_Back
        || (event.key === Qt.Key_Backspace && !event.isAutoRepeat)
}

// A hint bar's line from its parts, each "key:WHAT": the key's hint as
// `hints` has it (InputManager's, for the keyboard or a pad), then what it
// does, the parts a space apart ("[ESC]:BACK [ENTER]:SELECT"). A part that
// is "" is left out, so a part that comes and goes is written in place:
// cond ? "change:CHANGE" : "".
function line(hints, parts) {
    return parts.filter(function(part) { return !!part }).map(function(part) {
        var colon = part.indexOf(":")
        return hints[part.slice(0, colon)] + part.slice(colon)
    }).join(" ")
}

// A settings page's key guide in a monitor layout (HintBar's `guide`, as
// Settings and a module's settings page give it): Studio Monitor's
// MENU/ITEM, the row's own keys (rowParts, as line() takes them) and BACK;
// Broadcast's three lines, a value's second step (editing) its own; Flat
// Panel's the same in its own words. layout: "studio", "broadcast" or
// "flat".
function settingsGuide(hints, layout, editing, rowParts) {
    var h = hints
    if (layout === "studio")
        return [h.navigate + ":MENU/ITEM"].concat(rowParts.map(function(part) { return line(h, [part]) }),
                                                 [h.back + ":BACK"])
    if (layout === "broadcast")
        return editing ? ["TO CHANGE  :" + h.navigate, "TO CONFIRM :" + h.select, "TO CANCEL  :" + h.back]
                       : ["TO SELECT  :" + h.navigate, "TO ENTER   :" + h.select, "TO CANCEL  :" + h.back]
    return editing ? [h.navigate + " Change", h.select + " Confirm", h.back + " Cancel"]
                   : [h.navigate + " Select", h.browse + "/" + h.select + " Open", h.left + "/" + h.back + " Back"]
}
