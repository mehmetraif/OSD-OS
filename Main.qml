import QtQuick
import QtQuick.Window
import OSDOS.Video
import Components
import "views/Components/Hover.js" as Hover

Window {
    id: root
    // Settings → Screen → Window Mode (app.window_mode, Off): the menus in a window on
    // the desktop in place of the whole screen, 960×720 (4:3) in the middle
    // of the screen the first time, then where the desktop last had it,
    // moved and sized as any window; F11 or Alt+Enter switches. Only where
    // there is a desktop to be a window on: Windows, and a Linux or BSD
    // desktop (xcb, wayland). The Pi's console has no windows, and a Mac
    // keeps its own fullscreen below.
    readonly property bool canWindow: Qt.platform.os === "windows" || Qt.platform.pluginName === "xcb"
                                      || Qt.platform.pluginName === "wayland"
    property bool windowed: false
    // The window's place and size under Window Mode: 960×720 in the middle
    // of the screen's free area the first time, then where the desktop last
    // had it. setWindowed() alone touches the window for it, in an order
    // the desktop takes: out of full screen first, since a desktop puts
    // back what it kept from entering it (Windows the frameless style and
    // the screen's size), then the frame, then the place and size; into it
    // the other way round. The full-screen bindings (Screen.*) are put back
    // as it leaves Window Mode, so a screen change still moves it.
    property int windowX: 0
    property int windowY: 0
    property int windowW: 960
    property int windowH: 720
    property bool windowPlaced: false
    function setWindowed(on) {
        if (on === windowed)
            return
        if (on) {
            if (!windowPlaced) {
                windowX = Screen.virtualX + Math.round((Screen.desktopAvailableWidth - windowW) / 2)
                windowY = Screen.virtualY + Math.round((Screen.desktopAvailableHeight - windowH) / 2)
                windowPlaced = true
            }
            windowed = true
            visibility = Window.Windowed
            flags = Qt.Window
            x = windowX
            y = windowY
            width = windowW
            height = windowH
        } else {
            windowX = x
            windowY = y
            windowW = width
            windowH = height
            windowed = false
            flags = Qt.FramelessWindowHint | Qt.Window
            x = Qt.binding(function() { return Screen.virtualX })
            y = Qt.binding(function() { return Screen.virtualY })
            width = Qt.binding(function() { return Screen.width })
            height = Qt.binding(function() { return Screen.height })
            visibility = Window.FullScreen
        }
    }
    flags: Qt.FramelessWindowHint | Qt.Window
    title: "OSD/OS"
    x:      Qt.platform.os === "osx" ? macScreenX      : Screen.virtualX
    y:      Qt.platform.os === "osx" ? macScreenY      : Screen.virtualY
    width:  Qt.platform.os === "osx" ? macScreenWidth  : Screen.width
    height: Qt.platform.os === "osx" ? macScreenHeight : Screen.height
    // macOS uses manual geometry (the target display chosen by the app-level
    // "display_index" setting, resolved in main.cpp) + a native fullscreen
    // call to keep the mpv-over-window layering intact. Everywhere else,
    // request true fullscreen so a desktop compositor's panel/dock (KDE on the
    // Steam Deck, labwc on the Pi) is covered rather than left stacked on top;
    // the Screen.* bindings track the window's screen, so they follow the
    // display_index move main.cpp performs after load. Headless EGLFS is
    // already fullscreen, so this is a no-op there. Under Window Mode the
    // window is a window, framed, where the desktop puts it (setWindowed()).
    // Hidden until the settings are read (Component.onCompleted, which
    // shows it: showWindow()). Shown as it is made, it would draw its first
    // frame before them, in Video 1's blue, where the platform draws a window
    // the moment it is shown (the Pi's EGLFS): a theme's boot screen would
    // come up blue for an instant, then in its own colours.
    visibility: Window.Hidden
    function showWindow() {
        if (visibility !== Window.Hidden)
            return
        visibility = Qt.platform.os === "osx" ? Window.AutomaticVisibility : Window.FullScreen
        visible = true
    }
    // Should the settings' reading fail on the way, the window still comes.
    Timer {
        interval: 0
        running: true
        onTriggered: root.showWindow()
    }
    // Under everything: what OSD BACKGROUND puts around its window (black
    // but for FULL). OsdGround draws the ground itself, over it.
    color: root.osdBackground === "Full" ? root.schemePaper : "#000000"

    // --- Color Schemes ---
    readonly property var schemes: ({
        "Video 1": {
            "primary": "#FFFFFF",
            "secondary": "#C2BFE4",
            "tertiary": "#8480C9",
            "surface": "#0110C5", // the blue of a VCR's on-screen menu
            "accent": "#AECFFF"
        },
        "Late Night": {
            "primary": "#FFFFFF",
            "secondary": "#A1A1A1",
            "tertiary": "#444444",
            "surface": "#000000",
            "accent": "#FFD900"
        },
        "Synthwave": {
            "primary": "#FFFFFF",
            "secondary": "#D48BFF",
            "tertiary": "#7836B5",
            "surface": "#12012B",
            "accent": "#00E5FF"
        },
        "Terminal": {
            "primary": "#4AF626",
            "secondary": "#32A81B",
            "tertiary": "#1A590E",
            "surface": "#000000",
            "accent": "#4AF626"
        },
        "T-120": {
            "primary": "#000000",
            "secondary": "#818181",
            "tertiary": "#df9c27",
            "surface": "#FAF5E8",
            "accent": "#EE442F"
        },
        "Amber": {
            "primary": "#FFB000",
            "secondary": "#B37B00",
            "tertiary": "#B37B00",
            "surface": "#000000",
            "accent": "#FFEE11"
        },
        "Kinescope": {
            "primary": "#FFFFFF",
            "secondary": "#9E9E9E",
            "tertiary": "#424242",
            "surface": "#121212",
            "accent": "#FFFFFF"
        },
        "SMPTE ECR 1-1978": {  // 75% max 0xFF == 0xBF, 40% max 0xFF == 0x66, 7.5% max 0xFF == 0x13; 75/7.5 targets per https://en.wikipedia.org/wiki/SMPTE_color_bars#Analog_NTSC - mixed with 40% in "off channels" to both wash out and improve contrast
            "primary": "#BFBFBF",
            "secondary": "#66BF66",
            "tertiary": "#6666BF",
            "surface": "#131313",
            "accent": "#BF6666"
        }
    })
    property var allSchemes: schemes  // may gain a "Custom" entry on startup
    // --- THE LOOK: Settings → Look → Theme, and each of its parts ---
    // Settings' THEME (app.osd_theme, a theme's folder name; none when unset):
    // AppCore::theme()'s reading of it, {} for none. A theme brings the colour
    // scheme, the skin, the effects (text, background, selector, screen and
    // the transition between windows) and the menu music together, any of
    // them. Each part has its own row in Settings, as saved here: "" (Theme,
    // the default) the theme's, "Off" none, or another of its own choosing.
    // Choosing a theme sets them all back to Theme.
    property var theme: ({})
    // Settings' COLOR SCHEME (app.color_scheme): a scheme's name.
    property string currentScheme: ""
    // Settings' SKIN (app.skin, a skin's folder name; before skins had their
    // name, app.theme), and AppCore::skin()'s reading of it.
    property string skinSetting: ""
    property var skinChosen: ({})
    // Settings' effects (app.text_effect, background_effect, selector_effect,
    // screen_effect, transition): a preset's name.
    property string textEffectSetting: ""
    property string backgroundEffectSetting: ""
    property string selectorEffectSetting: ""
    property string screenEffectSetting: ""
    property string transitionSetting: ""
    // Settings' MENU MUSIC (app.menu_music): "", "Off" or "File", the file
    // being app.menu_music_file; MUSIC VOLUME (app.menu_music_volume).
    property string musicSetting: ""
    property string musicFile: ""
    property int musicVolume: 60

    // The colours in force: Settings' scheme, else the theme's, a scheme's
    // name or its own; Video 1 for none, or a name not there.
    readonly property var scheme: {
        var colors = currentScheme !== "" ? currentScheme : theme.colors
        if (colors === undefined || colors === "Off")
            return allSchemes["Video 1"]
        if (typeof colors === "string")
            return allSchemes[colors] || allSchemes["Video 1"]
        return colors.primary ? colors : allSchemes["Video 1"]
    }
    // The skin in force, Settings' or the theme's: pictures of the window's
    // parts (its frame, the title and hint bars, the selected line) that the
    // shared components draw in the scheme's two colours (SkinImage), each in
    // place of its own drawing, and icons in place of OSD/OS's (skinIcon()).
    readonly property var skin: skinSetting === "Off" ? ({})
                              : skinSetting !== "" ? skinChosen
                              : (theme.skin || ({}))
    // An icon's URL, or the skin's icon of its name: a module's by its
    // folder's name ("youtube"), any other by its file's ("settings").
    function skinIcon(url) {
        var icons = skin.icons
        if (!icons)
            return url
        var path = String(url)
        var module = path.match(/\/modules\/([^\/]+)\//)
        var name = module ? module[1] : path.replace(/^.*\//, "").replace(/\.[^.]*$/, "")
        return icons[name.toLowerCase()] || url
    }
    // An icon drawn in one colour by OsdIconProvider: what `url` draws, in
    // `colour`.
    function iconUrl(colour, url) {
        return "image://osdicon/" + String(colour).replace("#", "") + "/" + url
    }

    // The effects there are, by name, as Settings offers them. The screen's
    // and the text's are numbers the screen's shader takes
    // (shaders/effects.frag), each 0 (none) to 1; a background is a shader of
    // its own (shaders/bg-*.frag), drawn in the window or along its foot; the
    // selector's are SelectorFx's; the transitions, changeWindow()'s.
    readonly property var screenPresets: ({
        "Scanlines": { "scanlines": 0.5 },
        "CRT":       { "scanlines": 0.35, "curvature": 0.6, "glow": 0.35, "vignette": 0.5 },
        "VHS":       { "bleed": 0.6, "noise": 0.5, "glow": 0.25, "scanlines": 0.15 }
    })
    readonly property var textPresets: ({
        "Rainbow": { "rainbow": 1.0 },
        "Shimmer": { "shimmer": 1.0 },
        "Glow":    { "glow": 0.8 },
        "Flicker": { "flicker": 0.8 }
    })
    // A background's "smooth", "heavy" (how fine it is drawn: BackgroundFx)
    // and "look" (which of a shader's looks it is).
    readonly property var backgroundPresets: ({
        "Matrix": { "shader": builtInShader("bg-matrix") },
        "Fire":   { "shader": builtInShader("bg-fire") },
        "Stars":  { "shader": builtInShader("bg-stars") },
        "Snow":   { "shader": builtInShader("bg-snow") },
        "Checkered Flag": { "shader": builtInShader("bg-flag") },
        "Plasma": { "shader": builtInShader("bg-plasma") },
        "Demo":   { "shader": builtInShader("demo-bars"), "parts": demoParts },
        "Neon Road":     { "shader": builtInShader("bg-road"), "smooth": true },
        "Honeycomb":     { "shader": builtInShader("bg-honeycomb"), "smooth": true },
        "Phosphor":      { "shader": builtInShader("bg-phosphor"), "smooth": true },
        "Glass Cubes":   { "shader": builtInShader("bg-cubes"), "heavy": true },
        "Stardust":      { "shader": builtInShader("bg-stardust"), "heavy": true },
        "Aurora":        { "shader": builtInShader("bg-aurora"), "heavy": true },
        "Clouds Sunset": { "shader": builtInShader("bg-clouds"), "heavy": true, "look": 0 },
        "Clouds Golden": { "shader": builtInShader("bg-clouds"), "heavy": true, "look": 1 },
        "Cloud Flight":  { "shader": builtInShader("bg-cloud-flight"), "heavy": true },
        "Cloud Tower":   { "shader": builtInShader("bg-cloud-tower"), "heavy": true },
        "Sea Sunset":    { "shader": builtInShader("bg-sea"), "heavy": true, "look": 0 },
        "Sea Night":     { "shader": builtInShader("bg-sea"), "heavy": true, "look": 1 },
        "Data City":     { "shader": builtInShader("bg-data-city"), "heavy": true, "code": true }
    })
    // The Demo's parts, in their order: each one's shader and seconds, 144
    // together, a whole number of times in fxTime's hour. Each ends in the
    // picture the next begins with, so nothing is needed between them.
    readonly property var demoParts: [
        { "shader": builtInShader("demo-bars"), "span": 16 },
        { "shader": builtInShader("bg-road"), "smooth": true, "span": 22 },
        { "shader": builtInShader("demo-logo"), "span": 24 },
        { "shader": builtInShader("demo-solids"), "heavy": true, "span": 36 },
        { "shader": builtInShader("bg-cubes"), "heavy": true, "span": 24 },
        { "shader": builtInShader("bg-stardust"), "heavy": true, "span": 22 }
    ]
    readonly property var selectorPresets: ["Sparkles", "Welding", "Lightning", "Rainbow", "Snow"]
    readonly property var transitionPresets: ["Fade", "Cube", "Ripple", "Wave", "Drop", "Flames", "Glitch"]
    // Cube Left, Right, Up and Down fixed the way the cube turned; it turns a
    // way of its own each time now, and those names, saved or a theme's, are
    // the cube.
    function cubeOf(name) { return /^Cube (Left|Right|Up|Down)$/.test(name) ? "Cube" : name }
    function builtInShader(name) { return appCore ? appCore.effectShader(name) : "" }

    // One effect in force: Settings' row unless it is Theme (""), else the
    // theme's; a preset's name read from `presets`, {} for none.
    function effectOf(setting, fromTheme, presets) {
        var e = setting !== "" ? setting : fromTheme
        if (e === undefined || e === "Off")
            return ({})
        return typeof e === "string" ? (presets[e] || ({})) : e
    }
    function nameOf(setting, fromTheme, names) {
        var e = setting !== "" ? setting : fromTheme
        return typeof e === "string" && names.indexOf(e) >= 0 ? e : ""
    }
    readonly property var themeEffects: theme.effects || ({})
    readonly property var screenEffect: effectOf(screenEffectSetting, themeEffects.screen, screenPresets)
    readonly property var textEffect: effectOf(textEffectSetting, themeEffects.text, textPresets)
    readonly property var backgroundEffect: effectOf(backgroundEffectSetting, themeEffects.background, backgroundPresets)
    readonly property string selectorEffect: nameOf(selectorEffectSetting, themeEffects.selector, selectorPresets)
    readonly property string transition: nameOf(transitionSetting, cubeOf(themeEffects.transition), transitionPresets)
    // The menu music in force: Settings' file (a path as it is: "file://"
    // before it would make a # or ? in its name a URL's), the theme's (a
    // URL), or none.
    readonly property string music: musicSetting === "Off" ? ""
                                  : musicSetting === "File" ? musicFile
                                  : (theme.music || "")

    // The shaders: the effects' as a URL each, "" where the build has none
    // (see CMakeLists.txt); and whether there is a GPU to run them on, the
    // software renderer drawing no shaders. Settings offers only what can be.
    readonly property string effectShader: builtInShader("effects")
    readonly property bool gpu: screen.gpu
    readonly property bool effectsUsable: effectShader !== "" && gpu
    readonly property string backgroundShader: gpu && backgroundEffect.shader ? backgroundEffect.shader : ""
    // What the GPU has for a background: 0 a Raspberry Pi 4's, 1 a Pi 5's, 2
    // a PC's or a Mac's (AppCore::effectPower()), and less once it was seen
    // not to keep up (fxPace).
    property int fxPower: appCore ? appCore.effectPower() : 0

    // --- WHEN THE EFFECTS REST ---
    // A video is never touched by an effect, nor its loading, nor its own
    // menu, nor anything of a player's: while one plays (in this window,
    // behind the menus or in an mpv process with the screen), loads
    // (LoadingScreen) or has its menu open (PlayerMenu), and while a video's
    // view is shown (a player's, a launch's: playbackView), the effects and
    // the menu music rest, and a window changes without its transition. The
    // layers say so through restFor(), the views through changeWindow().
    property var restLayers: []
    function restFor(layer, resting) {
        var layers = restLayers.filter(function(l) { return l !== layer })
        if (resting)
            layers.push(layer)
        restLayers = layers
    }
    readonly property var playbackView: /(Player|Play|Takeover|SignIn|Launch|Console)\.qml$/
    // The loaders in a module that show a video's view now. They die with
    // the module, so a new view in moduleLoader clears them.
    property var playbackLoaders: []
    // `loader` showing `source` (changeWindow()'s every change). `base`,
    // where given, is the way to the new view (frameBase), set as it comes.
    // Whether the view is in the layout's frame (viewInFrame) is held while
    // it is made, and read once it is there.
    function showView(loader, source, properties, base) {
        var loaders = loader === moduleLoader ? []
                      : playbackLoaders.filter(function(l) { return l !== loader })
        if (loader !== moduleLoader && playbackView.test(String(source)))
            loaders.push(loader)
        playbackLoaders = loaders
        if (base !== undefined)
            frameBase = base
        // No page of the last view's rows (Flat Panel's) over the next.
        frameChrome.pageTo(null)
        viewLoading++
        loader.setSource(source, properties)
        viewLoading--
        if (viewLoading === 0) {
            viewInFrame = liveInFrame
            viewTitleless = liveTitleless
        }
    }
    readonly property bool effectsRest: videoActive || screenHandedOff || restLayers.length > 0
                                        || playbackLoaders.length > 0
    // Seconds, for the effects that move; it counts only while one of them is
    // on and not resting, about thirty times a second.
    property real fxTime: 0
    // The background's and the selector's rest under the screen saver too,
    // which covers them: drawn behind it, they would cost thirty frames a
    // second for as long as the screen stood idle. A screen effect that
    // moves goes on: the saver's own picture is seen through it.
    readonly property bool fxMoving: !effectsRest && ((backgroundShader !== "" && !screenSaverActive)
        || (screen.shaded && (screenEffect.noise > 0 || screenEffect.animate === true
                              || textEffect.rainbow > 0 || textEffect.shimmer > 0 || textEffect.flicker > 0)))
    Timer {
        interval: 33
        repeat: true
        running: root.fxMoving
        onTriggered: root.fxTime = (root.fxTime + interval / 1000) % 3600
    }
    // Another background begins at its beginning: the Demo with its bars.
    onBackgroundShaderChanged: fxTime = 0
    // Frames shown while a background moves, counted four seconds at a time.
    // Under 18 a second twice in a row, the GPU has too much to draw: the
    // backgrounds are drawn a step coarser until OSD/OS starts again.
    Timer {
        id: fxPace
        property int frames: 0
        property int slow: 0
        interval: 4000
        repeat: true
        running: root.fxMoving && root.fxPower > 0 && root.active
                 && (root.backgroundEffect.smooth || root.backgroundEffect.heavy || !!root.backgroundEffect.parts)
        onRunningChanged: { frames = 0; slow = 0 }
        onTriggered: {
            slow = frames > 0 && frames < 18 * interval / 1000 ? slow + 1 : 0
            frames = 0
            if (slow < 2)
                return
            slow = 0
            root.fxPower--
            console.info("[Effect] the background is drawn coarser: this GPU doesn't keep up")
        }
    }
    Connections {
        target: fxPace.running ? root : null
        function onFrameSwapped() { fxPace.frames++ }
    }

    // --- THE SELECTOR (Settings → Look → Effects → Selector Effect) ---
    // Every selected line's box (SelectionBox) and every ground laid over a
    // view (OsdGround) say when they show, the latest last. The selector is
    // the latest box in front: inside the latest ground's layer, if any is
    // laid over the view, so a dialog's answer, not the line under it.
    property var selectors: []
    // The grounds alone, the latest last: what frameCovered reads. Not the
    // boxes with them: a box comes and goes with the frame's ink itself (in
    // a monitor layout's ink a MenuRow's line is a MonitorRow, which keeps
    // its own selected line in its SelectionBox's place), so a list the
    // boxes are in, read to say whether the frame is covered, would be
    // changed by its own answer (a binding loop, as Qt 6.8 says).
    property var covers: []
    function selectorShown(box, shown) { listShown(box, shown, false) }
    function coverShown(ground, shown) {
        listShown(ground, shown, true)
        var list = covers.filter(function(g) { return g !== ground })
        if (shown)
            list.push(ground)
        covers = list
    }
    // Whether an item is hidden under the latest ground laid over a view
    // (OsdGround's hides()): what moves there unseen, a help line's ticker
    // or a selected line's scroll (HelpLine, ScrolledText), stands still
    // while a dialog, a keyboard or an info screen is up, as it does when
    // hidden; it would redraw the window every frame for nothing. Read in
    // a binding, it is read again as grounds come and go.
    function underCover(item) {
        var list = covers
        return list.length > 0 && list[list.length - 1].hides(item)
    }
    function listShown(item, shown, cover) {
        var list = selectors.filter(function(e) { return e.item !== item })
        if (shown)
            list.push({ item: item, cover: cover })
        selectors = list
    }
    function isWithin(item, layer) {
        for (var p = item; p; p = p.parent) {
            if (p === layer)
                return true
        }
        return false
    }
    readonly property var selector: {
        var list = selectors
        var layer = null
        for (var i = list.length - 1; i >= 0 && !layer; --i) {
            if (list[i].cover)
                layer = list[i].item.parent
        }
        for (var j = list.length - 1; j >= 0; --j) {
            if (!list[j].cover && (!layer || isWithin(list[j].item, layer)))
                return list[j].item
        }
        return null
    }

    // Whether the selector is in a dialog's layer, over the view: its ground
    // would hide what plays behind the lines (the rainbow plays in front).
    readonly property bool selectorInLayer: {
        var list = selectors
        for (var i = list.length - 1; i >= 0; --i) {
            if (list[i].cover)
                return selector !== null && isWithin(selector, list[i].item.parent)
        }
        return false
    }

    // --- WINDOW CHANGES (Settings → Look → Effects → Transition, or the theme's) ---
    // A window changing, the view a loader shows (Main.qml's moduleLoader, a
    // module's own) giving way to the next, played out by the window itself
    // (windowChange, Components/WindowChange, below): Fade, Cube, Ripple,
    // Wave or Drop. The last three are shaders, "" where there are none.
    readonly property var transitionShaders: ({
        "Ripple": builtInShader("ripple"),
        "Wave":   builtInShader("wave"),
        "Drop":   builtInShader("drop"),
        "Flames": builtInShader("flames"),
        "Glitch": builtInShader("glitch")
    })
    function transitionUsable(name) {
        return !(name in transitionShaders) || (transitionShaders[name] !== "" && gpu)
    }
    // The view `loader` shows becomes `source` (with `properties`, as
    // Loader.setSource has them), as Settings → Look → Effects → Transition
    // has it, or at once (WindowChange's change()).
    function changeWindow(loader, source, properties, base) { windowChange.change(loader, source, properties, base) }
    // The old window being caught: the view leaving still has the keys, and
    // what it asks for meanwhile (a second select) is not taken.
    readonly property bool windowCatching: windowChange.capturing

    // --- MENU MUSIC (Settings → Sound → Menu Music, or the theme's) ---
    // In the menus only: not while the effects rest, a script or a module's
    // own music plays (they hold it off themselves, MenuMusic), the boot
    // screen or the screen saver shows.
    Binding { target: menuMusic; property: "source"; value: root.music; when: !!menuMusic }
    Binding { target: menuMusic; property: "volume"; value: root.musicVolume; when: !!menuMusic }
    Binding {
        target: menuMusic
        property: "wanted"
        when: !!menuMusic
        value: root.music !== "" && !root.effectsRest && !root.bootActive && !root.screenSaverActive
               && !root.startupHolding
    }
    // Settings' OSD BACKGROUND (app.osd_background), what the menus are drawn
    // on (Components/OsdGround): "Full", the default, the scheme's background
    // over the whole screen; "Window", a framed window of it behind what a
    // view shows (osdWindow), black around it; "Off", none: black, the menus
    // in whichever of the scheme's two colours is the lighter, as a deck's OSD
    // with nothing playing. A scheme's dark text (T-120's) would vanish on
    // black, so Off takes its background colour for the text instead.
    property string osdBackground: "Full"
    readonly property bool osdOff: osdBackground === "Off"
    // Settings' WINDOW FRAME (app.osd_frame), offered with Window: "On", the
    // default, a line in the scheme's colour (or the skin's window image);
    // "Off", none; "Shadow", the line and a DOS window's shadow.
    property string osdFrame: "On"
    // Settings → Look → Menu Layout (app.menu_layout), how Settings and the
    // main menu are laid out: "Standard", the default, a list a page at a
    // time; "Camcorder", a camcorder's menu, the pages (the main menu's
    // groups) as icons in a column at the left and the rows of the one the
    // cursor is on beside them (Components/IconColumn); and three after a
    // studio monitor's menus, in colours of their own (menuPalette,
    // Components/MonitorChrome and MonitorRow): "Studio Monitor", a black
    // window over the picture with a strip of the pages' icons; "Broadcast",
    // plain blue, a value changed in two steps; "Flat Panel", black, mixed
    // case, a page of rows at a time. Every view that takes its place in the
    // layout's frame (below) is laid out by it; the Arcade module's screens,
    // a player and a page with a poster keep their own. Read as the window is
    // made, before the main menu is, so that it opens laid out as it will
    // stay.
    // appCore is gone as the app shuts down, and the binding is read once
    // more then: the layout stays what it was (layoutRead), rather than
    // the read failing, or every view being laid out anew on its way out.
    readonly property var layoutRead: ({ name: "Standard" })
    property string menuLayout: {
        if (appCore)
            layoutRead.name = menuLayoutOf(appCore.get_setting("", "menu_layout"))
        return layoutRead.name
    }
    // Settings → Look → Settings in Menu (app.menu_settings), "On" (the
    // default) or "Off": whether the main menu has Settings among its rows
    // (ModuleList.qml). Read as the window is made too, for the same reason.
    property bool settingsInMenu: !appCore || appCore.get_setting("", "menu_settings") !== "Off"
    // The layouts, in the order Settings offers them, and which one is in
    // force: the views go by these flags rather than by the names.
    readonly property var menuLayouts: ["Standard", "Camcorder", "Studio Monitor", "Broadcast", "Flat Panel"]
    readonly property bool camcorderLayout: menuLayout === "Camcorder"
    readonly property bool studioLayout: menuLayout === "Studio Monitor"
    readonly property bool broadcastLayout: menuLayout === "Broadcast"
    readonly property bool flatLayout: menuLayout === "Flat Panel"
    // The monitor layouts' colours, whatever the colour scheme: the ground,
    // the text, a row that can't be used, the strips and bars (accent), the
    // text on them and the guide (soft), the cursor's mark or a value being
    // changed (mark), and Flat Panel's selected row (bar). null in Standard
    // and Camcorder, which draw in the scheme's two colours. While a monitor
    // layout's frame is up (monitorInk) the ink and the ground are the two
    // colours every view draws in, primaryColor and surfaceColor.
    readonly property var menuPalette: ({
        "Studio Monitor": { ground: "#050608", ink: "#FFFFFF", dim: "#6E7891", accent: "#2350C8",
                            soft: "#CFDDFF", mark: "#F4D21C", bar: "#050608" },
        "Broadcast":      { ground: "#3A55B4", ink: "#FFFFFF", dim: "#94A8EC", accent: "#FFFFFF",
                            soft: "#FFFFFF", mark: "#FFFFFF", bar: "#3A55B4" },
        "Flat Panel":     { ground: "#000000", ink: "#EDEDED", dim: "#7B7B7B", accent: "#7B7B7B",
                            soft: "#9A9A9A", mark: "#F6CF00", bar: "#4C4C4C" }
    })[menuLayout] || null
    // The scheme's two, as OSD BACKGROUND has them: what the screen's own
    // ground (OsdGround), the boot screen and the loading screen are in,
    // whatever the layout.
    readonly property string schemeInk:   osdOff ? lighterOf(scheme.primary, scheme.surface) : scheme.primary
    readonly property string schemePaper: osdOff ? "#000000" : scheme.surface
    property string primaryColor:   monitorInk ? menuPalette.ink : schemeInk
    property string surfaceColor:   monitorInk ? menuPalette.ground : schemePaper
    // The text effect's second two colours (Settings → Look → Effects →
    // Text Effect, shaders/effects.frag): Studio Monitor's frame, its
    // lettering on its blue, so that its tab, its icons and its key guide
    // take the effect as the rows do. Elsewhere the two again.
    readonly property string frameInk: monitorInk && studioLayout ? menuPalette.soft : primaryColor
    readonly property string framePaper: monitorInk && studioLayout ? menuPalette.accent : surfaceColor
    // A selected cell's box and what is written in it, where a view draws
    // its own (the letters beside a library's list): the two colours the
    // other way round, or in a monitor layout's frame its mark with the
    // ground's colour on it, Flat Panel's bar with its text's.
    readonly property string cursorColor: !monitorInk ? primaryColor
                                        : flatLayout ? menuPalette.bar : menuPalette.mark
    readonly property string cursorInk: !monitorInk ? surfaceColor
                                      : flatLayout ? menuPalette.ink : menuPalette.ground
    // Two colours only, like a deck's on-screen display: everything is drawn in
    // the scheme's primary colour on its surface colour. A selection is a solid
    // box with its text in the surface colour, and anything dimmed is dithered
    // (Components/Dither) rather than faded. The schemes' other three colours
    // stay in their definitions, unused.
    // Deprecated: the names the views had for them, kept for third-party
    // modules that still read them, each the primary colour and read-only.
    // OSD/OS's own views use primaryColor (or cursorColor and cursorInk for
    // a selected row's box and its text).
    readonly property alias secondaryColor: root.primaryColor
    readonly property alias tertiaryColor:  root.primaryColor
    readonly property alias accentColor:    root.primaryColor

    // A TV's tube shows the picture 4:3 whatever its mode, so a mode of
    // another shape has pixels that aren't square: a JAMMA board's 720×240
    // has them more than twice as tall as they are wide, composite's 720×480
    // a little taller. On one (screenIsTube, main.cpp) the menus are laid out
    // on a 4:3 stage of square pixels with the screen's lines, sw by sh, and
    // drawn stretched across the screen (the screen item below), so that they
    // keep their shapes. Anywhere else the stage is the window.
    readonly property bool tube: typeof screenIsTube !== "undefined" && screenIsTube === true
    // The width of the window's pixels against their height: a tube's mode
    // has them narrower or wider than square (a JAMMA board's 720×240 more
    // than twice as tall as wide), anything else square. Video drawn in the
    // window takes its picture's shape from it (VideoSurface).
    readonly property real framePixelAspect: tube && width > 0 ? Math.round(height * 4 / 3) / width : 1
    // Settings → Screen → Rotation (app.monitor, Horizontal): a monitor turned
    // on its side for vertical games (TATE), which the system doesn't know
    // of, as a cabinet's or a Pi's: Turned Right has the monitor's top on
    // the right as one faces it, Turned Left on the left. Everything OSD/OS
    // draws is turned to stand upright on it (the screen item's matrix), and
    // what it starts too: MAME, RetroArch and mpv each turn their picture
    // (ArcadeBackend, MpvController).
    property string monitor: "Horizontal"
    function monitorOf(raw) {
        return raw === "Turned Right" || raw === "Turned Left" ? raw : "Horizontal"
    }
    readonly property bool turned: monitor !== "Horizontal"
    // The screen as one sees it, in the stage's square pixels: the window
    // turned with the monitor, a tube's pixels made square across its lines.
    readonly property real canvasW: turned ? height : tube ? Math.round(height * 4 / 3) : width
    readonly property real canvasH: turned ? (tube ? Math.round(height * 4 / 3) : width) : height
    // A screen taller than it is wide (a monitor turned, or a window or
    // desktop made so): the menus keep their 4:3 design, as wide as the
    // screen, in a band across its middle (stageY down), and the Arcade
    // screen alone takes the whole of it, in a layout of its own.
    readonly property bool portrait: canvasH > canvasW
    readonly property real sw: canvasW
    readonly property real sh: portrait ? Math.round(canvasW * 3 / 4) : canvasH
    readonly property real stageY: Math.round((canvasH - sh) / 2)
    // The screen item's place on the window: turned with the monitor, and
    // stretched across a tube's lines to the window's pixels.
    readonly property matrix4x4 screenMatrix: {
        if (monitor === "Turned Right") {
            // The monitor's top went right: the stage's top lies along the
            // window's left edge, its left along the window's foot.
            var kr = canvasH > 0 ? width / canvasH : 1
            return Qt.matrix4x4(0, kr, 0, 0,
                                -1, 0, 0, height,
                                0, 0, 1, 0,
                                0, 0, 0, 1)
        }
        if (monitor === "Turned Left") {
            var kl = canvasH > 0 ? width / canvasH : 1
            return Qt.matrix4x4(0, -kl, 0, width,
                                1, 0, 0, 0,
                                0, 0, 1, 0,
                                0, 0, 0, 1)
        }
        return Qt.matrix4x4(canvasW > 0 ? width / canvasW : 1, 0, 0, 0,
                            0, 1, 0, 0,
                            0, 0, 1, 0,
                            0, 0, 0, 1)
    }
    // One pixel of a 240-line picture, in screen pixels: the unit the
    // pixel-drawn OSD elements (Components/Osd*, PixelIcon) are built on.
    readonly property int px: Math.max(1, Math.floor(sh / 240))

    // The small texts' sizes: a line under a title, a note, and the smallest
    // there are (a button's name under its number). On a screen of few lines
    // (a 15 kHz one has 240 or 288) they would be 5 to 8 pixels high, which
    // can't be read: there they are never under 12 pixels, or the rows'
    // size where that is less (9 on 240 lines).
    readonly property real noteText: readable(0.0333333) //16
    readonly property real smallText: readable(0.0291667) //14
    readonly property real tinyText: readable(0.025) //12
    // The help line's: small letters, moving, so larger still there (11 on
    // 240 lines).
    readonly property real helpText: Math.max(sh * 0.0375, Math.min(sh * 0.0458333, 12)) //18
    function readable(share) { return Math.max(sh * share, Math.min(sh * 0.0375, 12)) }

    // The area the views lay their content out in: the title bar's logo to
    // the hint bar (74 to 566 across and 57 to 430 down, of 640×480).
    readonly property rect contentBox: Qt.rect(sw * 0.115625, sh * 0.11875, sw * 0.76875, sh * 0.7770833)
    // OSD BACKGROUND's window: the content box with a margin on every side,
    // on art pixels.
    readonly property real osdMargin: sh * 0.025 //12
    readonly property rect osdWindow: {
        var left = snapPx(contentBox.x - osdMargin), right = snapPx(contentBox.x + contentBox.width + osdMargin)
        var top = snapPx(contentBox.y - osdMargin), bottom = snapPx(contentBox.y + contentBox.height + osdMargin)
        return Qt.rect(left, top, right - left, bottom - top)
    }
    function snapPx(v) { return Math.round(v / px) * px }

    // --- THE LAYOUT'S FRAME (Settings → Look → Menu Layout) ---
    // What of a layout stays on the screen from one view to the next.
    // Camcorder's is its column of icons, the top level's: Settings' pages or
    // the main menu's groups. The view that owns them hands them over
    // (setFrame(), its `ownsFrame`), and the column, drawn here under the
    // views, stays beside every view opened from it that takes its place in
    // the frame (a view's `inFrame`): the icon of the page it was opened from
    // framed, the view's rows in the pane beside the column. `tall` is the
    // main menu's column, which has no help line under it.
    // A monitor layout's (Studio Monitor, Broadcast, Flat Panel) is all that
    // is round a view's rows, drawn here once (frameChrome, a MonitorChrome:
    // root.chrome): the window or ground, the title or path, Studio
    // Monitor's strip of the same icons, the help line and the key guide. A
    // view in it draws only what is in the pane: its title bar, hint bar and
    // help line hand what they hold to the frame (AppBar, HintBar, HelpLine),
    // its rows are drawn the layout's way (MenuRow, MonitorRow), and its two
    // colours are the layout's.
    property var frameIcons: []
    property int frameIndex: 0
    property bool frameActive: false
    property bool frameTall: false
    function setFrame(icons, index, active, tall) {
        frameIcons = icons || []
        frameIndex = index || 0
        frameActive = !!active
        frameTall = !!tall
    }
    // Inside a module the column is one level on, as the main menu's is the
    // groups beside a group's modules: the modules of the open one's group,
    // by their logos, the open module's framed, its own content in the pane.
    // Worked out here from the main menu's rows (menuModules, which the main
    // menu hands on as AppCore sends them: it is always the first view), so
    // it is the same however the module was opened: from the main menu, at
    // startup, by a card.
    property var menuModules: []
    readonly property var moduleFrame: {
        var source = String(moduleLoader.source)
        var open = null
        for (var i = 0; i < menuModules.length && !open; i++) {
            var entry = menuModules[i].entry_point
            if (entry && menuModules[i].icon && source.slice(-entry.length - 1) === "/" + entry)
                open = menuModules[i]
        }
        if (!open)
            return null
        var groupOf = function(row) { return row.group === "tv" || row.group === "arcade" ? row.group : "" }
        var icons = [], seen = {}, index = 0
        for (var n = 0; n < menuModules.length; n++) {
            var row = menuModules[n]
            // A module once, whatever rows of its own it adds to the menu.
            if (!row.icon || seen[row.entry_point] || groupOf(row) !== groupOf(open))
                continue
            seen[row.entry_point] = true
            if (row.entry_point === open.entry_point)
                index = icons.length
            icons.push({ source: row.icon })
        }
        return { icons: icons, index: index }
    }
    // The frame that is up: the open module's, else the one handed over.
    readonly property var shownFrameIcons: moduleFrame ? moduleFrame.icons : frameIcons
    readonly property int shownFrameIndex: moduleFrame ? moduleFrame.index : frameIndex
    // Whether the view shown takes its place in the frame (its `inFrame`, a
    // module's router handing on its own view's). Held while a view is being
    // made (showView()): the view open until then says nothing of the next,
    // and a view laid out for no frame, then for one, would be laid out
    // twice.
    readonly property bool liveInFrame: !!moduleLoader.item && moduleLoader.item.inFrame === true
    property bool viewInFrame: false
    property int viewLoading: 0
    onLiveInFrameChanged: if (viewLoading === 0) viewInFrame = liveInFrame
    // Whether the view shown goes without its title bar while Settings' Title
    // Bar is off (titleBar): one in the frame does, and one that says so (its
    // `titleless`: a list no layout frames, the Arcade's tree). Held with
    // viewInFrame while a view is being made.
    readonly property bool liveTitleless: !!moduleLoader.item && moduleLoader.item.titleless === true
    property bool viewTitleless: false
    onLiveTitlelessChanged: if (viewLoading === 0) viewTitleless = liveTitleless
    readonly property bool framed: camcorderLayout && shownFrameIcons.length > 0 && viewInFrame
    // A monitor layout's frame is up: its chrome drawn, the view's rows in
    // its pane.
    readonly property bool monitorFramed: menuPalette !== null && viewInFrame
    // A value changed in two steps there, as Broadcast's and Flat Panel's
    // menus change one (Settings', a module's settings): select, ▲ ▼, then
    // select again, back leaving it as it was; ◄ ► change nothing.
    readonly property bool twoStep: monitorFramed && (broadcastLayout || flatLayout)
    // A layer that takes the whole screen over the view, in the scheme's
    // colours (the on-screen keyboard, an info screen: an OsdGround that is
    // not laid `inLayout`), is outside the frame, and so is whatever rests
    // the effects (a loading screen, a player's menu) and the screens that
    // come before the menus.
    readonly property bool frameCovered: covers.some(function(g) { return g.inLayout !== true })
    // The frame's colours and chrome are in force: the views draw in the
    // layout's ink on its ground, and their bars are the frame's to write.
    readonly property bool monitorInk: monitorFramed && !frameCovered && restLayers.length === 0
                                       && !bootActive && !startupHolding
    // The monitor layouts' frame itself (Components/MonitorChrome), which
    // the views' bars speak to.
    readonly property alias chrome: frameChrome
    // The way to the view that is open, from the top level down to the view
    // it was opened from: what the frame's path starts with. The main menu
    // is above the top level, so a view opened from it starts the way. Kept
    // with each level of the nav stack, and set as its view comes
    // (showView()).
    property var frameBase: []
    // Where the column stands, in a view's own coordinates, for whatever
    // draws it: the shell, under the views, and a question window, which
    // draws it again over its own ground (PromptScreen), so that a question
    // is asked in the layout, its answers in the pane.
    readonly property rect frameColumn: Qt.rect(sw * 0.115625, sh * 0.25 - titleRoom, sw * 0.084375, //74, 120, 54
        frameTall || moduleFrame ? tallListHeight : listHeight)
    // The pane: where a view's rows go, beside the frame's column, where a
    // monitor layout's frame has its rows or, with no frame, where every
    // view has its list. Across, paneX and paneWidth. Down, a menu's rows
    // start at listY and take listHeight, one row short of the help line, or
    // tallListHeight where the view has none (the main menu, a module's
    // list); anything else (a tree, a question) has from paneTop to
    // paneBottom.
    readonly property real paneX: monitorFramed ? frameChrome.listX : framed ? sw * 0.209375 : sw * 0.115625 //134 : 74
    readonly property real paneWidth: monitorFramed ? frameChrome.listWidth : framed ? sw * 0.675 : sw * 0.76875 //432 : 492
    readonly property real listY: monitorFramed ? frameChrome.listY : sh * 0.25 - titleRoom //120
    readonly property real listHeight: monitorFramed ? frameChrome.listHeight
                                                     : sh * 0.4666667 + titleRoom + helpRoom + hintRoom //224
    readonly property real tallListHeight: monitorFramed ? frameChrome.tallHeight
                                                         : sh * 0.525 + titleRoom + hintRoom //252
    // A menu's rows over a help line that shows whatever Settings' Help
    // Line is (About's, System Information's): its room is never the rows'.
    readonly property real helpedListHeight: monitorFramed ? frameChrome.helpedHeight
                                                           : sh * 0.4666667 + titleRoom + hintRoom //224
    readonly property real paneTop: monitorFramed ? frameChrome.listY : bodyTop //100
    readonly property real paneBottom: monitorFramed ? frameChrome.tallBottom
                                     : hintBar ? sh * 0.8333333 : contentBox.y + contentBox.height //400, 430
    // The room Settings' Title Bar, Hint Bar and Help Line leave when they are
    // off, which the content takes; the window stays as it is. A menu's list
    // grows two rows (menuRowHeight) up into the title bar's place (titleRoom),
    // a row for the hint bar (hintRoom) and, over a help line, a row for it
    // (helpRoom): twelve rows at most, its ▼ inside the content box. A help
    // line moves down into the hint bar's place (helpLineMargin), a tree
    // reaches the content box's top and foot (TreeBrowser's treeTop and
    // areaBottom), a dialog centres in the taller space (PromptScreen).
    readonly property real menuRowHeight: sh * 0.0583333 //28
    readonly property real titleRoom: titleBar ? 0 : 2 * menuRowHeight
    readonly property real hintRoom: hintBar ? 0 : menuRowHeight
    readonly property real helpRoom: helpLine ? 0 : menuRowHeight
    // Under the title bar, or without it at the content box's top: where what
    // is no list starts (a tree, a layer over the view), and where a layer
    // that hides the view under the bar has its ground from (barFoot), all of
    // the screen's without it.
    readonly property real bodyTop: titleBar ? sh * 0.2083333 : contentBox.y //100, 57
    readonly property real barFoot: titleBar ? sh * 0.1916667 : 0 //92
    readonly property real helpLineMargin: hintBar ? sh * 0.1583333 : sh * 0.1041667 //76, or the hint bar's 50

    // A time as the players show it: h:mm:ss, or m:ss under an hour.
    function formatTime(ms) {
        var s = Math.floor(ms / 1000)
        var h = Math.floor(s / 3600)
        var m = Math.floor((s % 3600) / 60)
        var sec = s % 60
        return (h > 0 ? h + ":" + pad(m) : m) + ":" + pad(sec)
    }
    function pad(n) { return n < 10 ? "0" + n : "" + n }

    // The lighter of two colours, by how bright the eye finds them.
    function lighterOf(a, b) {
        function luma(c) { var k = Qt.color(c); return 0.2126 * k.r + 0.7152 * k.g + 0.0722 * k.b }
        return luma(a) >= luma(b) ? a : b
    }

    // An app setting saved (onAppSettingChanged), or read at start (atStart,
    // for each of settingKeys): kept in its property, or acted on. A key
    // that isn't one of the shell's does nothing.
    function applySetting(key, value, atStart) {
        var text = value === undefined || value === null ? "" : String(value)
        switch (key) {
        // The look (Settings → Look, and Sound's menu music).
        case "osd_theme":
            theme = appCore.theme(text)
            break
        case "color_scheme":
            currentScheme = text
            break
        case "skin":
            skinSetting = text
            skinChosen = text !== "" && text !== "Off" ? appCore.skin(text) : ({})
            break
        case "text_effect":       textEffectSetting = text; break
        case "background_effect": backgroundEffectSetting = text; break
        case "selector_effect":   selectorEffectSetting = text; break
        case "screen_effect":     screenEffectSetting = text; break
        case "transition":        transitionSetting = text; break
        case "menu_music":        musicSetting = text; break
        case "menu_music_file":   musicFile = text; break
        case "menu_music_volume":
            var volume = parseInt(text)
            musicVolume = isNaN(volume) ? 60 : Math.max(0, Math.min(100, volume))
            break
        // The screens, each as its property reads it.
        case "osd_frame":              osdFrame = osdFrameOf(value); break
        case "transparent_background": backdropSolidity = solidityOf(value); break
        case "loading_effect":         loadingEffect = value !== "Off"; break
        case "orb_fog":                orbFogLive = value === "Live"; break
        case "boot_colors":            bootThemed = value !== "Default"; break
        case "loading_colors":         loadingThemed = value !== "Default"; break
        case "title_bar":              titleBarSetting = value !== "Off"; break
        case "hint_bar":               hintBarSetting = value !== "Off"; break
        case "help_line":              helpLineSetting = value !== "Off"; break
        case "status_icons":           statusIconsSetting = value !== "Off"; break
        case "osd_background":         osdBackground = osdBackgroundOf(value); break
        case "monitor":                monitor = monitorOf(value); break
        case "window_mode":            setWindowed(canWindow && value === "On"); break
        // Read as the window is made (menuLayout's and settingsInMenu's
        // bindings), so not among settingKeys: only a change comes here.
        case "menu_layout":            menuLayout = menuLayoutOf(value); break
        case "menu_settings":          settingsInMenu = value !== "Off"; break
        case "cabinet_lock":
            // At start the lock is only noted: the startup module opens as at
            // any start (openStartupModule()), the lock in force from there.
            if (atStart)
                cabinetLockOn = value === "On"
            else
                setCabinetLock(value === "On")
            break
        case "mouse_pointer":
            // "off", "always" or seconds; 5 when unset (MOUSE POINTER, below).
            pointerSetting = String(value || "5")
            if (pointerShown)
                pointerTimer.restart()
            break
        case "screensaver_timeout":
            // Seconds, or "OFF" (parseInt's NaN): the tracker starts disabled.
            // Never saved: five minutes (SettingsPages.js's Screen Saver).
            var seconds = value === undefined || value === null || value === "" ? 300 : parseInt(value)
            if (seconds > 0) {
                idleTracker.threshold = seconds
                idleTracker.enabled = true
            } else {
                idleTracker.enabled = false
                if (screenSaverActive)
                    screenSaverActive = false
            }
            break
        }
    }
    // The settings read at start, in this order (Component.onCompleted).
    readonly property var settingKeys: ["osd_theme", "color_scheme", "skin", "text_effect", "background_effect",
                                        "selector_effect", "screen_effect", "transition", "menu_music",
                                        "menu_music_file", "menu_music_volume",
                                        "osd_frame", "transparent_background", "mouse_pointer", "loading_effect",
                                        "orb_fog", "cabinet_lock", "boot_colors", "loading_colors",
                                        "title_bar", "hint_bar",
                                        "help_line", "status_icons", "osd_background", "monitor", "window_mode",
                                        "screensaver_timeout"]

    Connections {
        target: appCore
        function onAppSettingChanged(key, value) {
            root.applySetting(key, value, false)
        }
    }

    // Window Mode switched from the keyboard, where there is a desktop: the
    // setting changes, and the window with it (onAppSettingChanged).
    Shortcut {
        enabled: root.canWindow
        sequences: ["F11", "Alt+Return"]
        context: Qt.ApplicationShortcut
        onActivated: appCore.save_setting("", "window_mode", root.windowed ? "Off" : "On")
    }

    Component.onCompleted: {
        var cfg = appCore.get_settings()

        // The custom schemes after the built-in ones, "Custom" (the single
        // one) last, over one of that name among them: those whole, with all
        // five colours.
        var cSchemes = Object.assign({}, appCore.getCustomColorSchemes())
        var single = appCore.getCustomColorScheme()
        if (Object.keys(single).length === 5)
            cSchemes["Custom"] = single
        var s = Object.assign({}, schemes)
        for (var cScheme in cSchemes) {
            if (Object.keys(cSchemes[cScheme]).length === 5)
                s[cScheme] = cSchemes[cScheme]
        }
        root.allSchemes = s

        var app = cfg.app || {}
        if (app.color_scheme === "Custom" && !root.allSchemes["Custom"]) {
            appCore.save_setting("", "color_scheme", "")
            app.color_scheme = ""
        }
        // A theme or a skin gone from its folder reads as none. A skin chosen
        // before skins had their name was saved as app.theme.
        if (app.skin === undefined && app.theme)
            app.skin = app.theme
        var cube = root.cubeOf(app.transition)
        if (cube !== app.transition) {
            appCore.save_setting("", "transition", cube)
            app.transition = cube
        }
        for (var k = 0; k < root.settingKeys.length; ++k)
            root.applySetting(root.settingKeys[k], app[root.settingKeys[k]], true)

        // Break declarative bindings on macOS so the C++ NSWindow override
        // in forceWindowFullScreenOnScreen() isn't immediately re-fought by QML.
        if (Qt.platform.os === "osx") {
            root.x = macScreenX
            root.y = macScreenY
            root.width = macScreenWidth
            root.height = macScreenHeight
        }
        // Its first frame is drawn with all of the above (Window Mode has
        // shown it already).
        root.showWindow()
    }
    
    FontLoader {
        id: font; source: "assets/fonts/VCR_OSD_MONO_1.001.ttf"
    }
    // Unifont fills in glyphs VCR OSD Mono doesn't have (CJK, Hangul, etc.),
    // it's a bitmap-style font so it actually matches the retro CRT look
    // instead of a mismatched serif/sans fallback. This Qt build's font value
    // type has no font.families (checked plugins.qmltypes: family only), so
    // loading it here just registers it with Qt's fontconfig-backed font
    // database; Qt's own missing-glyph fallback then picks it up for every
    // existing font.family: root.globalFont binding with no further changes.
    FontLoader {
        id: unifontLoader; source: "assets/fonts/unifont.otf"
    }
    property string globalFont: font.name;

    // --- INPUT / APP INFO MIRRORS ---
    // Views must bind these via `root.*`, never the appCore/inputManager
    // context properties directly: when the module Loader swaps views, the
    // dying view's context properties resolve to null and any binding on them
    // throws a TypeError during teardown. id-resolved `root.*` stays valid
    // (root lives as long as the app), so these mirrors are teardown-safe.
    // The null guards absorb the same nulling here at app shutdown, when the
    // engine invalidates the root context itself.
    readonly property var hints: inputManager ? inputManager.hints : ({})
    // Whether a key event is back, as every view takes it: Esc, Backspace or
    // a remote's Back (Components/Hints.js).
    function isBack(event) { return Hints.isBack(event) }
    // A hint bar's line from its parts, each "key:WHAT", "" for none:
    // root.hintLine(["back:BACK", "select:SELECT"]) is "[ESC]:BACK
    // [ENTER]:SELECT" from the keyboard, and a binding on it follows the
    // hints to a pad's and back (Components/Hints.js).
    function hintLine(parts) { return Hints.line(hints, parts) }
    // A toggle's setting, on or off, whichever form it is saved in, else
    // `fallback`, its manifest default (AppCore::setting_on()).
    function settingOn(moduleId, key, fallback) { return appCore ? appCore.setting_on(moduleId, key, !!fallback) : !!fallback }
    readonly property string appVersion: appCore ? appCore.appVersion : ""
    // A build made from source rather than a release (CMake's APP_VERSION).
    readonly property bool devBuild: appVersion === "dev"
    readonly property string appBuild: appCore ? appCore.appBuild : ""

    // --- BOOT SCREEN (OSD/OS image only, see os/README.md) ---
    // bootProgress mirrors, for the same teardown-safety reason as above.
    readonly property bool   bootActive: bootProgress ? bootProgress.active : false
    readonly property real   bootValue:  bootProgress ? bootProgress.progress : 0
    readonly property var    bootSteps:  bootProgress ? bootProgress.steps : []
    readonly property string bootLabel:  bootProgress ? bootProgress.currentLabel : ""

    // The startup module waits for the boot screen: most modules need the
    // network the boot screen is waiting on.
    onBootActiveChanged: startViews()

    // --- DISPLAY OUTPUT (Settings → Screen → Display Output) ---
    // displayOutput mirrored, as bootProgress is, for the same teardown-safety.
    readonly property bool   displayConfirmPending: displayOutput ? displayOutput.confirmPending : false
    readonly property int    displayKeepSeconds:    displayOutput ? displayOutput.keepSeconds : 30
    readonly property string displayNotice:         displayOutput ? displayOutput.notice : ""
    readonly property string displayNoticeDetail:   displayOutput ? displayOutput.noticeDetail : ""
    readonly property string displayCurrentLabel:   displayOutput ? displayOutput.currentLabel : ""
    readonly property string displayPreviousLabel:  displayOutput ? displayOutput.previousLabel : ""
    // On a new output, the window asking to keep it (views/DisplayKeep.qml)
    // comes first, over the boot screen.
    readonly property bool   displayHolding: displayConfirmPending || displayNotice !== ""

    // --- OSD/OS SETUP (src/util/SetupFile) ---
    // What became of OSD/OS Setup's file, taken as the app started: a notice
    // after the display output's window (views/SetupNotice.qml).
    readonly property string setupNotice:       appCore ? appCore.setupNotice : ""
    readonly property string setupNoticeDetail: appCore ? appCore.setupNoticeDetail : ""
    // Either window first: the startup module waits for them, a favourite
    // played at startup with it.
    readonly property bool   startupHolding: displayHolding || setupNotice !== ""
    onStartupHoldingChanged: {
        // Gone with appCore as the app shuts down: nothing to open then.
        if (startupHolding || !appCore) return
        // Under the boot screen, it has the keys back.
        if (bootActive && bootScreenLoader.item) bootScreenLoader.item.forceActiveFocus()
        startViews()
    }

    // --- THE ISO (os/pc/iso.sh) ---
    // Started from it, OSD/OS asks whether to be put on a disk before
    // anything opens (views/DiscWelcome.qml), after the boot screen and the
    // windows above. Not where one is on its way already: the app was started
    // again meanwhile.
    property bool discWelcomed: false
    readonly property bool discWelcome: !discWelcomed && !!diskInstall && diskInstall.live && diskInstall.state === "idle"
    readonly property bool discWelcoming: discWelcome && !bootActive && !startupHolding
    function leaveDiscWelcome(install) {
        if (install) {
            root._startupNavigated = true
            openDiskInstall()
        }
        discWelcomed = true
        startViews()
    }
    // Over the main menu, as from Settings: back there leads to it.
    function openDiskInstall() {
        appNavStack = [{ source: Qt.resolvedUrl("views/ModuleList.qml"), params: {}, listState: {}, base: [] }]
        appCurrentParams = {}
        changeWindow(moduleLoader, Qt.resolvedUrl("views/DiskInstall.qml"), { "navParams": {} }, [])
    }

    // --- SCREEN SAVER STATE ---
    property bool screenSaverActive: false

    // Playback counts as user activity even when no key started it (an NFC
    // card tap launches mpv directly), so the saver is cleared on playback
    // windowChange too, not only by a key. As it goes, the saver hands the
    // keys to whoever has them under it (ScreenSaver's keysTo, below).
    function dismissScreenSaver() {
        screenSaverActive = false
    }

    // --- APP-LEVEL NAV STACK ---
    property var appNavStack: []
    property var appCurrentParams: ({})
    property bool _startupNavigated: false

    // The views' turn: once the boot screen and the windows before the menus
    // (startupHolding) are done, and as each view comes after that, the view
    // shown takes the keys and the startup module opens (once). While they
    // are up they keep the keys: QML gives no order between a view's
    // onLoaded and the boot screen's, so a view doesn't race it. Nothing
    // once appCore is gone, as the app shuts down.
    function startViews() {
        if (bootActive || startupHolding || discWelcome || !appCore)
            return
        if (moduleLoader.item)
            moduleLoader.item.forceActiveFocus()
        openStartupModule()
    }

    // Opens the configured startup module, once per run. A favourite chosen to
    // PLAY AT STARTUP (EntryOptions) comes first: its module opens and plays
    // it straight away (navParams.startupPlay), as long as it is still one of
    // that module's favourites.
    function openStartupModule() {
        if (root._startupNavigated || root.startupHolding) return
        root._startupNavigated = true
        // Started again since an installation to a disk was asked for (the
        // system's own question before it stops the app): on its page.
        if (diskInstall && diskInstall.state !== "idle") {
            openDiskInstall()
            return
        }
        var params = { fromAppStartup: true }
        var entryPoint = ""
        var startup = appCore.get_setting("", "startup_favorite")
        if (startup && startup.module && startup.path) {
            var favorites = appCore.get_list(startup.module, "favorites")
            for (var i = 0; i < favorites.length; ++i) {
                if (favorites[i].path === startup.path) {
                    entryPoint = appCore.moduleEntryPoint(startup.module)
                    params.startupPlay = favorites[i]
                    break
                }
            }
        }
        if (!entryPoint) {
            delete params.startupPlay
            entryPoint = appCore.startupModuleEntryPoint()
        }
        if (entryPoint) {
            root.appNavStack.push({
                source: moduleLoader.source,
                params: root.appCurrentParams,
                listState: {},
                base: []
            })
            root.showView(moduleLoader, entryPoint, { "navParams": params }, [])
        }
    }

    // --- CABINET LOCK (Settings → Startup → Cabinet Lock, views/CabinetLock.qml) ---
    // On, OSD/OS stays on its Start On module, a cabinet's Arcade screen:
    // back there goes nowhere, and back from anywhere else comes to it, so
    // the main menu, Settings and Quit are out of reach, as is Ctrl+Q. The
    // unlock buttons held together for three seconds
    // (InputManager::unlockRequested) open the main menu, which stays open
    // until OSD/OS starts again or they are held again; turned on in
    // Settings, the lock is in force at once.
    property bool cabinetLockOn: false
    property bool cabinetUnlocked: false
    // In force: on, not unlocked, with a module to stay on and buttons to
    // unlock it (a config.json set by hand may have none: no lock then).
    function cabinetLocked() {
        return cabinetLockOn && !cabinetUnlocked && inputManager.unlockButtons !== ""
               && appCore.startupModuleEntryPoint() !== ""
    }
    // The start module open under the lock, where back at its first view
    // goes nowhere (onGoBack): that view leaves BACK out of its hints.
    readonly property bool leavingBarred: cabinetLocked() && appCore.moduleIdForSource(moduleLoader.source.toString())
                                          === appCore.get_setting("", "startup_module")
    // The Start On module alone above the main menu, as at startup.
    function openHome() {
        var entry = appCore.startupModuleEntryPoint()
        if (!entry)
            return
        dismissScreenSaver()
        appNavStack = [{ source: Qt.resolvedUrl("views/ModuleList.qml"), params: {}, listState: {}, base: [] }]
        appCurrentParams = {}
        changeWindow(moduleLoader, entry, { "navParams": {} }, [])
    }
    function openMainMenu() {
        dismissScreenSaver()
        appNavStack = []
        appCurrentParams = {}
        changeWindow(moduleLoader, Qt.resolvedUrl("views/ModuleList.qml"), { "navParams": {} }, [])
    }
    function setCabinetLock(on) {
        cabinetLockOn = on
        cabinetUnlocked = false
        if (cabinetLocked())
            openHome()
    }
    Connections {
        target: inputManager
        ignoreUnknownSignals: true
        function onArrowPressed() { pointer.arrowPressed() }
        // A pad's button with nothing to do here, which sends no key: a hand
        // on the pad, and the screen saver goes as at any key.
        function onPressedForNothing() {
            idleTracker.resetActivity()
            root.dismissScreenSaver()
        }
        function onUnlockRequested() {
            // Not while a game or a video has the screen (an mpv process
            // holding the hand-off, or a video played inside the window and
            // full screen: its player's view would go, the picture staying
            // over the menus with no one to take it back), nor before the
            // start module has opened. A video behind the menus is no bar.
            // Nor while a script runs in its console: it would run on with
            // no view of it, and nothing to stop it with.
            if (!root.cabinetLockOn || root.screenHandedOff || scriptsBackend.scriptBusy
                    || (root.videoActive && !root.videoBehind)
                    || root.bootActive || root.startupHolding
                    || !root._startupNavigated || appCore.startupModuleEntryPoint() === "")
                return
            root.cabinetUnlocked = !root.cabinetUnlocked
            if (root.cabinetUnlocked)
                root.openMainMenu()
            else
                root.openHome()
        }
    }

    // --- MPV PLAYBACK TRACKING ---
    // Block the screen saver while mpv is playing so it never flashes during or
    // immediately after playback. The core guard is in IdleTracker (mpvActive
    // property), which also resets the idle timer on windowChange.
    // A video left playing behind the menus (Transparent Background) has the
    // screen no longer: the menus do, and left alone the saver comes over
    // them as over any menu, the video playing on under it, sound and all.
    // Taken back full screen, it holds the saver off again.
    function videoHoldsSaver() {
        return mpvController.videoActive && !mpvController.background
    }
    Connections {
        target: mpvController
        function onPositionChanged(ms) {
            if (ms > 0 && !idleTracker.mpvActive && !mpvController.background) {
                idleTracker.mpvActive = true
                idleTracker.resetActivity()
                root.dismissScreenSaver()
            }
        }
        function onPlaybackEnded(finalPositionMs, finalDurationMs, reason) {
            idleTracker.mpvActive = root.videoHoldsSaver()
            idleTracker.resetActivity()
            root.dismissScreenSaver()
        }
        function onVideoActiveChanged() {
            idleTracker.mpvActive = root.videoHoldsSaver()
            idleTracker.resetActivity()
        }
        function onBackgroundChanged() {
            idleTracker.mpvActive = root.videoHoldsSaver()
            idleTracker.resetActivity()
            // Full screen again without a key (a card tapped): no saver
            // stays up over its player.
            if (!mpvController.background)
                root.dismissScreenSaver()
        }
    }

    // --- VIDEO PLAYED INSIDE THIS WINDOW (Transparent Background) ---
    // MpvController plays it here rather than in an mpv window of its own
    // while the setting is on: its picture lies over everything while it
    // plays full screen, and under the menus once back has returned to them,
    // where it goes on playing (videoBehind). The menus draw no background of
    // their own, so the picture is theirs then; full-screen dialogs keep
    // theirs. The setting's slider says how solid their ground is over it.
    readonly property bool videoActive: mpvController ? mpvController.videoActive : false
    readonly property bool videoBehind: mpvController ? mpvController.background : false
    // What its player noted of the video behind the menus ({ module, title,
    // params }, see MpvController::noteSession): the main menu offers it
    // back as its first row. Empty for a player that notes nothing.
    readonly property var behindNote: mpvController ? mpvController.backgroundNote : ({})
    // A video its menu's Browse left while an mpv process had the screen
    // (Transparent Background off): stopped where its player saved it.
    readonly property var leftNote: mpvController ? mpvController.leftNote : ({})
    // The video the main menu's first row takes back: the one behind the
    // menus, or one left with Browse, which its player starts again where it
    // was, without asking.
    readonly property var takeBackNote: videoBehind ? behindNote : leftNote
    property int backdropSolidity: 100
    // Another process has the screen: mpv, or a script, on the Pi's console
    // (see DisplayHandoff). Nothing drawn here reaches it until it is back,
    // so what animates rests meanwhile (LoadingScreen).
    readonly property bool screenHandedOff: displayHandoff ? displayHandoff.held : false
    // "loading_effect": the tape's noise and bands on the screen a video
    // loads behind (LoadingScreen), "On" (the default, when unset) or "Off".
    property bool loadingEffect: true
    // "orb_fog": the fog behind the Arcade screen's Orb look (OrbLook.qml),
    // "Picture" (the default, when unset), a picture drifting, or "Live",
    // worked out as it drifts.
    property bool orbFogLive: false
    // "title_bar": the bar at the top of the menus and lists, with where one
    // is (AppBar), "On" (the default, when unset) or "Off".
    property bool titleBarSetting: true
    // Whether the view shown has one. Off, the menus, lists and trees go
    // without, their rows in its room (titleRoom), and a question asked over
    // one says what it asks in its window (PromptScreen); a page about one
    // thing (a film, a game, a room), a player and the Arcade screen keep
    // theirs, which names it.
    readonly property bool titleBar: titleBarSetting || !(viewInFrame || viewTitleless)
    // "hint_bar": the key hints on the bar at the foot of every screen
    // (HintBar), "On" (the default, when unset) or "Off".
    property bool hintBarSetting: true
    // "help_line": the line about the selected row in the box under a menu
    // (HelpLine), "On" (the default, when unset) or "Off".
    property bool helpLineSetting: true
    // What the screens go by: those two, unless the module open has its own
    // for its screens (its Root.qml's hintBarShown and helpLineShown, true or
    // false: the Arcade module's Arcade screen), dialogs and all.
    readonly property bool hintBar: {
        var own = moduleLoader.item ? moduleLoader.item.hintBarShown : undefined
        return typeof own === "boolean" ? own : hintBarSetting
    }
    readonly property bool helpLine: {
        var own = moduleLoader.item ? moduleLoader.item.helpLineShown : undefined
        return typeof own === "boolean" ? own : helpLineSetting
    }
    // "status_icons": what is on, at the title bar's top right and the Arcade
    // screen's bottom right (Components/StatusIcons), "On" (the default,
    // when unset) or "Off".
    property bool statusIconsSetting: true
    // The status icons, PixelIcon's names, left to right, while that is on:
    // the modules' (AppCore's statusIcons: the Arcade's HI, trophy and
    // globe), Bluetooth's while it is on (with a dot either side while a
    // device is connected) and Wi-Fi's bars while it is on, the signal of
    // the network it has joined, or their feet alone while it has none.
    readonly property var statusIcons: {
        if (!statusIconsSetting)
            return []
        // Context properties read null as the app quits, hence the guards.
        var icons = appCore ? appCore.statusIcons.slice() : []
        if (bluetoothManager && bluetoothManager.supported && bluetoothManager.powered) {
            var linked = bluetoothManager.devices.some(function(device) { return !!device.connected })
            icons.push(linked ? "bluetoothLinked" : "bluetooth")
        }
        if (wifiManager && wifiManager.supported && wifiManager.enabled
            && wifiManager.state !== "" && wifiManager.state !== "off" && wifiManager.state !== "blocked") {
            icons.push(wifiManager.state === "connected"
                       ? "signal" + Math.max(1, Math.min(4, wifiManager.current.bars || 0)) : "signal0")
        }
        return icons
    }
    // "boot_colors", "loading_colors": the boot screen's and the loading
    // screen's colours, the ones in force like every screen's ("Theme", the
    // default, when unset) or OSD/OS's own, Video 1's white on a VCR's blue
    // ("Default"), whatever the theme or colour scheme.
    property bool bootThemed: true
    property bool loadingThemed: true
    readonly property string bootInk: bootThemed ? schemeInk : schemes["Video 1"].primary
    readonly property string bootPaper: bootThemed ? schemePaper : schemes["Video 1"].surface
    readonly property string loadingInk: loadingThemed ? schemeInk : schemes["Video 1"].primary
    readonly property string loadingPaper: loadingThemed ? schemePaper : schemes["Video 1"].surface
    // The loading screen's letters bleed to the right in the colours' second
    // ink: the secondary colour of the scheme in force, or of Video 1 with
    // Default; the ink itself for a theme's colours that have none.
    readonly property string loadingBleed: loadingThemed ? (scheme.secondary || schemeInk) : schemes["Video 1"].secondary

    // "transparent_background": how solid the menus' ground is over a video
    // behind them, 0 (TRANSPARENT) to 100 (SOLID: none of it shows, but it
    // plays on, sound and all), or "Off", the default when unset (back stops
    // the video, as it always has). Its first values were words: On (0) and
    // Dim (60). Whether it is on, as the app plays by it, is the controller's
    // to say.
    function backgroundOn(raw) {
        return mpvController.asksForTransparentBackground(raw)
    }
    function menuLayoutOf(raw) {
        return menuLayouts.indexOf(raw) >= 0 ? raw : "Standard"
    }
    function osdBackgroundOf(raw) {
        return raw === "Window" || raw === "Off" ? raw : "Full"
    }
    function osdFrameOf(raw) {
        return raw === "Off" || raw === "Shadow" ? raw : "On"
    }
    function solidityOf(raw) {
        var s = String(raw === undefined || raw === null ? "" : raw).toLowerCase()
        if (s === "on") return 0
        if (s === "dim") return 60
        var n = parseInt(s)
        return isNaN(n) ? 100 : Math.max(0, Math.min(100, n))
    }

    // --- A VIDEO PLAYED INSIDE THIS WINDOW (Transparent Background) ---
    // Its picture is never touched by an effect: it lies outside the screen's
    // layer below, over the menus while it plays full screen, under them while
    // it plays on behind them. On a tube, drawn in the stage's square pixels
    // and stretched as the menus are. Behind a ground that hides all of it
    // (SOLID, the ground all over the screen) it isn't drawn at all, and the
    // session draws its pictures small meanwhile (VideoSurface): the video
    // plays on, sound and all, for nothing on the screen.
    // On a monitor turned on its side it is drawn on the screen as one sees
    // it and turned with the menus (root.screenMatrix), so that mpv lays out
    // the picture, its subtitles and its own displays upright on it.
    Item {
        width: root.turned ? root.canvasW : root.width
        height: root.turned ? root.canvasH : root.height
        transform: Matrix4x4 { matrix: root.turned ? root.screenMatrix : Qt.matrix4x4() }
        visible: root.videoActive
                 && (!root.videoBehind || root.backdropSolidity < 100 || root.osdBackground === "Window")
        z: root.videoBehind ? -1 : 1
        VideoSurface {
            anchors.fill: parent
            controller: mpvController
            pixelAspect: root.turned ? 1 : root.framePixelAspect
        }
    }

    // --- THE SCREEN, AND ITS EFFECTS ---
    // All the screen shows but a video is drawn in here: the window (the menus
    // on their ground, the selector's effect), the boot screen, the screen
    // saver, the pointer. With a screen or text effect in force (Settings →
    // Look → Effects → Screen Effect and Text Effect, or the theme's), it is drawn into one
    // texture first, and that through one shader on the GPU on its way to the
    // screen (shaders/effects.frag, or a theme's own): scanlines, a picture
    // tube's curve, glow, colour bleed, noise, a vignette, and the ink in the
    // rainbow, glinting, flickering or glowing. With none, or while the
    // effects rest (root.effectsRest), neither the texture nor the shader is
    // there.
    // It is the screen as one sees it, canvasW by canvasH, laid on the window
    // by root.screenMatrix: stretched across a tube's lines, turned with the
    // monitor. Its textures (the effects', the window changes') then have
    // the window's pixels, the effects counting in the stage's. The views
    // lie on the stage, sw by sh: the whole of it, or on a screen taller
    // than wide a band across its middle (root.stageY down).
    Item {
        id: screen
        width: root.canvasW
        height: root.canvasH
        transform: Matrix4x4 { matrix: root.screenMatrix }
        readonly property size texturePixels: !root.tube ? Qt.size(0, 0)
                                               : root.turned ? Qt.size(root.height, root.width)
                                                             : Qt.size(root.width, root.height)

        // The software renderer draws no shaders.
        readonly property bool gpu: GraphicsInfo.api !== GraphicsInfo.Software
        // The shader: the theme's own, unless it won't compile, else the
        // built-in one; none once that won't either. A theme's own that
        // wouldn't is tried again once it is chosen again.
        readonly property string ownShader: root.screenEffect.shader || ""
        property bool ownShaderFailed: false
        onOwnShaderChanged: ownShaderFailed = false
        property bool shaderFailed: false
        readonly property string shader: ownShader !== "" && !ownShaderFailed ? ownShader : root.effectShader
        readonly property bool shaded: gpu && shader !== "" && !shaderFailed && !root.effectsRest
            && (ownShader !== ""
                || ["scanlines", "curvature", "glow", "bleed", "noise", "vignette"]
                       .some(function(knob) { return root.screenEffect[knob] > 0 })
                || ["rainbow", "shimmer", "flicker", "glow"]
                       .some(function(knob) { return root.textEffect[knob] > 0 }))

        layer.enabled: shaded
        layer.smooth: true
        layer.textureSize: texturePixels
        layer.effect: ShaderEffect {
            fragmentShader: screen.shader
            property size resolution: Qt.size(root.canvasW, root.canvasH)
            property real px: root.px
            property real time: root.fxTime
            property real scanlines: root.screenEffect.scanlines || 0
            property real curvature: root.screenEffect.curvature || 0
            property real glow: root.screenEffect.glow || 0
            property real bleed: root.screenEffect.bleed || 0
            property real noise: root.screenEffect.noise || 0
            property real vignette: root.screenEffect.vignette || 0
            property real rainbow: root.textEffect.rainbow || 0
            property real shimmer: root.textEffect.shimmer || 0
            property real flicker: root.textEffect.flicker || 0
            property real inkGlow: root.textEffect.glow || 0
            property color ink: root.primaryColor
            property color paper: root.surfaceColor
            property color frameInk: root.frameInk
            property color framePaper: root.framePaper
            onStatusChanged: {
                if (status !== ShaderEffect.Error)
                    return
                var own = screen.shader !== root.effectShader
                console.warn("[Effect] " + fragmentShader + " can't be used" + (log ? ": " + log : "")
                             + (own ? ", OSD/OS's own in its place" : ", none"))
                // Once the shader is set: it is being set now.
                Qt.callLater(function() {
                    if (own)
                        screen.ownShaderFailed = true
                    else
                        screen.shaderFailed = true
                })
            }
        }

        // The window's colour, under everything, in the texture with the rest.
        Rectangle {
            anchors.fill: parent
            z: -3
            visible: screen.shaded
            color: root.color
        }

        // --- THE WINDOW ---
        // What a view shows, on its ground (OSD BACKGROUND), with the
        // selector's effect round the selected line, laid in the window that
        // changes from one view to the next (Components/WindowChange: it
        // turns this away and keeps a picture of it as it was).
        WindowChange {
            id: windowChange
            anchors.fill: parent
            textureSize: screen.texturePixels

            // What the menus are drawn on (OSD BACKGROUND), under every view.
            // Over a video behind them, as solid as Transparent Background
            // says, and in WINDOW only the window, the picture showing whole
            // around it.
            OsdGround {
                anchors.fill: parent
                // The whole screen, the stage a band of it on a tall one.
                bandY: root.stageY
                wholeArea: Qt.rect(0, -root.stageY, root.canvasW, root.canvasH)
                z: -1
                cover: false
                visible: !root.videoBehind || root.backdropSolidity > 0
                opacity: root.videoBehind ? root.backdropSolidity / 100 : 1
                surround: !root.videoBehind
            }

            // The selector's effect (Settings → Look → Effects → Selector Effect, or the
            // theme's): the rainbow runs down from under the selected line,
            // behind the lines below it (in front, in a dialog, whose ground
            // would hide it), over a monitor layout's frame, whose ground
            // would hide it too; the rest play in front of everything.
            SelectorFx {
                anchors.fill: parent
                z: root.monitorInk ? -0.1 : -0.5
                target: root.selector
                effect: root.selectorEffect === "Rainbow" && !root.selectorInLayer ? "Rainbow" : ""
                ink: root.primaryColor
                pixel: root.px
                running: !root.effectsRest && !root.screenSaverActive
            }

            // A running user script suppresses the screen saver too — a takeover script
            // owns the display, and even a console one is legitimately silent for as long
            // as it takes. Its own flag rather than reusing mpvActive, so ending one
            // session can't unblock the saver while the other is still going.
            Connections {
                target: scriptsBackend
                function onScriptRunningChanged() {
                    idleTracker.scriptActive = scriptsBackend.scriptBusy
                    idleTracker.resetActivity()
                    if (!scriptsBackend.scriptBusy)
                        root.dismissScreenSaver()
                }
            }

            // The layout's frame: Camcorder's column of icons, under the
            // views, so that a view's dialog covers it as it covers the view.
            // Boxed while the keys are in it, which only the view that owns
            // it says; framed beside the views opened from it.
            IconColumn {
                z: -0.25
                visible: root.framed
                model: root.shownFrameIcons
                currentIndex: root.shownFrameIndex
                active: root.frameActive && !!moduleLoader.item && moduleLoader.item.ownsFrame === true
                // A menu's list beside it: a row more for each bar that is off.
                x: root.frameColumn.x
                y: root.stageY + root.frameColumn.y
                width: root.frameColumn.width
                height: root.frameColumn.height
            }

            // A monitor layout's frame (Studio Monitor, Broadcast, Flat
            // Panel): its window or ground, title, strip, help line and key
            // guide, under the views as Camcorder's column is, and kept up
            // from one view in the frame to the next. The views' bars tell
            // it what to write (MonitorChrome's shown()).
            MonitorChrome {
                id: frameChrome
                z: -0.25
                y: root.stageY
                width: root.sw
                height: root.sh
                // Not under a layer that takes the whole screen in the
                // scheme's colours (the on-screen keyboard, an info screen):
                // such a layer's ground is the stage's, narrower than the
                // chrome, whose tab and corners would show round it.
                visible: root.monitorInk
                screen: Qt.rect(0, -root.stageY, root.canvasW, root.canvasH)
                // Studio Monitor's strip: the icons Camcorder's column has.
                icons: root.studioLayout ? root.shownFrameIcons : []
                iconIndex: root.shownFrameIndex
                iconsActive: root.frameActive && !root.moduleFrame
                             && !!moduleLoader.item && moduleLoader.item.ownsFrame === true
                basePath: root.frameBase
            }

            // --- MODULE LOADER ---
            Loader {
                id: moduleLoader;
                // The stage (the Arcade screen alone draws outside it, on a
                // tall screen: ArcadeScreen.qml's portrait).
                y: root.stageY
                width: root.sw
                height: root.sh
                focus: true;
                source: "views/ModuleList.qml";

                // Playback follows the open module's own settings where it has them
                // (its Scaling).
                onSourceChanged: mpvController.setActiveModule(appCore.moduleIdForSource(source.toString()))

                Keys.onPressed: (event) => {
                    // Not a program's Ctrl+Q, typed in it while it has the
                    // screen: on a console the keys reach the app as well.
                    if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_Q && !root.cabinetLocked()
                            && !(displayHandoff && displayHandoff.programHasKeys)) {
                        Qt.quit()
                    }
                }

                // While the boot screen is up it keeps the focus, and so do
                // the window asking to keep a new display output and Setup's.
                onLoaded: root.startViews()

                Connections {
                    target: moduleLoader.item
                    ignoreUnknownSignals: true

                    function onNavigateTo(path, params, listState) {
                        if (root.windowCatching) return
                        // The way to the view opened: this view's own, as
                        // the frame has it; kept, for the way back.
                        root.appNavStack.push({ source: moduleLoader.source, params: root.appCurrentParams,
                                                listState: listState || {}, base: root.frameBase })
                        root.appCurrentParams = params || {}
                        root.changeWindow(moduleLoader, path, { "navParams": params || {} }, frameChrome.viewPath)
                    }

                    function onGoBack() {
                        if (root.appNavStack.length === 0 || root.windowCatching) return
                        // Locked: the start module in the main menu's place,
                        // and nothing behind it.
                        if (root.appNavStack.length === 1 && root.cabinetLocked()) {
                            if (appCore.moduleIdForSource(moduleLoader.source.toString())
                                    !== appCore.get_setting("", "startup_module"))
                                root.openHome()
                            return
                        }
                        var prev = root.appNavStack.pop()
                        root.appCurrentParams = prev.params
                        // Where its list was, in its params as the routers
                        // hand it back: a module's Root reached here (an NFC
                        // card's hand-off) has no property of its own for it.
                        var restored = Object.assign({}, prev.params)
                        restored.navListState = prev.listState || {}
                        root.changeWindow(moduleLoader, prev.source, { "navParams": restored }, prev.base || [])
                    }

                }
            }

            SelectorFx {
                anchors.fill: parent
                z: 1
                target: root.selector
                effect: root.selectorEffect !== "Rainbow" || root.selectorInLayer ? root.selectorEffect : ""
                ink: root.primaryColor
                paper: root.surfaceColor
                pixel: root.px
                running: !root.effectsRest && !root.screenSaverActive
            }
        }

        // --- SCREEN SAVER (Idle Tracker integration) ---
        Connections {
            target: idleTracker
            function onActiveChanged() {
                // Only show on active → true; never hide here — the overlay's
                // key handler owns dismissal, preventing the C++ event filter's
                // synchronous reset from stealing the key from QML. Never over the
                // boot screen, which would lose focus to it. The overlay takes
                // the keys as it shows.
                if (idleTracker.active && idleTracker.enabled && !root.bootActive)
                    screenSaverActive = true
            }
        }

        // Above the module views, below the screen saver. Declared after
        // moduleLoader so its focus grab wins over the first view's.
        Loader {
            id: bootScreenLoader
            y: root.stageY
            width: root.sw
            height: root.sh
            z: 9000
            active: root.bootActive
            source: "views/BootScreen.qml"
            onLoaded: if (!root.startupHolding) item.forceActiveFocus()
        }

        // Above the boot screen: on a new display output, keep it or go back.
        Loader {
            id: displayKeepLoader
            y: root.stageY
            width: root.sw
            height: root.sh
            z: 9500
            active: root.displayHolding
            source: "views/DisplayKeep.qml"
            onLoaded: item.forceActiveFocus()
        }

        // Then what became of OSD/OS Setup's file, once that window is done.
        Loader {
            id: setupNoticeLoader
            y: root.stageY
            width: root.sw
            height: root.sh
            z: 9400
            active: root.setupNotice !== "" && !root.displayHolding
            source: "views/SetupNotice.qml"
            onLoaded: item.forceActiveFocus()
        }

        // Then, from the ISO, whether to put OSD/OS on a disk.
        Loader {
            id: discWelcomeLoader
            y: root.stageY
            width: root.sw
            height: root.sh
            z: 9300
            active: root.discWelcoming
            source: "views/DiscWelcome.qml"
            onLoaded: item.forceActiveFocus()
        }

        // The screen saver (Components/ScreenSaver.qml), over all of them. The
        // keys are its own while it is up, whatever opens under it, and as
        // it goes it hands them to whoever has them there, the top-most
        // first: the window asking to keep a display output, OSD/OS Setup's
        // notice, the boot screen, the ISO's question, else the views, and
        // through their loader the question open in one. A key only wakes it.
        ScreenSaver {
            id: screenSaverOverlay
            anchors.fill: parent
            z: 9999
            shown: root.screenSaverActive
            keysTo: [displayKeepLoader.item, setupNoticeLoader.item, bootScreenLoader.item, discWelcomeLoader.item,
                     moduleLoader]
            onWoken: root.dismissScreenSaver()
            // Ctrl+Q quits from here too; under Cabinet Lock it is a key
            // like any other.
            onQuitAsked: {
                if (root.cabinetLocked())
                    root.dismissScreenSaver()
                else
                    Qt.quit()
            }
        }

        // The mouse pointer (MOUSE POINTER, below), over everything.
        MousePointer {
            id: pointer
            z: 20001
            visible: root.pointerShown && root.pointerSetting !== "off"
        }
    }

    // --- MOUSE POINTER ---
    // Qt's own pointer stays hidden (main.cpp: on a headless screen it is a
    // hardware cursor that wouldn't stay hidden). This one is drawn in the
    // OSD's pixels, over everything: it shows as the mouse moves and goes
    // again after Settings' MOUSE POINTER seconds without moving
    // (app.mouse_pointer: "off", "always" or seconds; 5 when unset). Moving
    // the mouse counts as being there, for the screen saver too. The menus
    // take the mouse as they take the keys: the selection follows the
    // pointer over a list (followPointer(), Hover.js), once it is moved on
    // purpose where an arrow was pressed last (MousePointer's leads), and
    // InputManager makes a left click Select, a right click Back and the
    // wheel ▲ ▼.
    property string pointerSetting: "5"
    property bool pointerShown: false

    // The selection follows the mouse (Hover.js), given the pointer's place
    // on the stage: the row under it becomes the current one of the list the
    // keys go to, as the keys would make it.
    function followPointer(x, y) {
        var at = screen.mapFromItem(null, x, y)
        Hover.follow(screen, root.activeFocusItem, at.x, at.y)
    }

    MouseArea {
        anchors.fill: parent
        z: 20000
        enabled: root.pointerSetting !== "off"
        hoverEnabled: true
        // Only follows the mouse: clicks and the wheel go on to what is under it.
        acceptedButtons: Qt.NoButton
        onPositionChanged: function(mouse) {
            // On the screen as one sees it: stretched back off a tube's
            // lines, turned back with the monitor.
            var at = screen.mapFromItem(null, mouse.x, mouse.y)
            pointer.moveTo(at.x, at.y)
            root.pointerShown = true
            pointerTimer.restart()
            idleTracker.resetActivity()
            root.dismissScreenSaver()
            if (pointer.leads)
                root.followPointer(mouse.x, mouse.y)
        }
    }

    Timer {
        id: pointerTimer
        interval: (parseInt(root.pointerSetting) || 5) * 1000
        onTriggered: {
            if (root.pointerSetting !== "always")
                root.pointerShown = false
        }
    }
}
