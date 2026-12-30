// Leaving a page of Netflix's, Prime Video's or Google's without being asked
// whether to: Chromium's "Leave site?" window stood in the way of holding BACK
// to close the browser, and of going a page back, until OK was pressed on it.
// web-player.sh puts this into the page itself (its own world, before its own
// scripts), as a page asks for the window with what it does with its
// beforeunload event. The page still has the event, which is when it saves
// how far the video has got.
(() => {
    const leaving = BeforeUnloadEvent.prototype
    Object.defineProperty(leaving, "returnValue", { configurable: true, enumerable: true, get: () => "", set() {} })
    Object.defineProperty(leaving, "preventDefault", { configurable: true, writable: true, value() {} })
    // What the page's own handler returns asks for it too.
    const own = Object.getOwnPropertyDescriptor(window, "onbeforeunload")
    if (!own || !own.set)
        return
    let handler = null
    Object.defineProperty(window, "onbeforeunload", {
        configurable: true,
        enumerable: true,
        get: () => handler,
        set(call) {
            handler = typeof call === "function" ? call : null
            own.set.call(window, handler && (event => { handler.call(window, event) }))
        },
    })
})()
