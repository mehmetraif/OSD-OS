import QtQuick
import "Demo.js" as Demo

// Settings → Look → Effects → Background Effect, or the theme's (root.backgroundEffect):
// something going on behind the menus, over the window's ground and under
// what a view shows: matrix rain, fire, stars, clouds, a sea. It fills the
// window inside its frame (the whole screen without one). A theme may bring a
// shader of its own, and draw it from the window's top down to the screen's
// foot ("area": "foot").
//
// Drawn in art pixels and scaled up, so it is as blocky as the menus, and on
// the screen's grid: the ground every dialog lays (OsdGround) draws the same
// picture there as the window's, which carries on under it. Those of ours that
// are a picture rather than pixels ("smooth") are drawn finer where the GPU
// has the power, and one that asks much of it ("heavy") in bigger pixels where
// it hasn't (root.fxPower), smoothed. Hidden while the effects rest (a video
// playing or loading, root.effectsRest): nothing of it ever lies over a video.
//
// The Demo is several of them, one after another (`parts`, Demo.js), each
// ending in the picture the next begins with.
//
// OsdGround places it, in screen coordinates: `area` is where it draws; and
// a monitor layout's frame on its own ground (MonitorChrome), in the
// layout's colours.
Item {
    id: fx

    // Where it draws, on the screen.
    property rect area
    // Its two colours: the ground's (OsdGround, MonitorChrome).
    property color ink: root.primaryColor
    property color paper: root.surfaceColor

    visible: root.backgroundShader !== "" && !root.effectsRest && !root.screenSaverActive

    readonly property var effect: root.backgroundEffect
    readonly property var parts: effect.parts || []
    // The part of the Demo there is now, and the seconds into it.
    readonly property var now: visible && parts.length > 0 ? Demo.at(parts, root.fxTime) : null

    // How many art pixels one of the effect's is.
    function grain(effect) {
        if (!effect.smooth && !effect.heavy)
            return 1
        if (root.fxPower >= 2 && root.px >= 2)
            return 0.5
        return effect.heavy && root.fxPower < 1 ? 2 : 1
    }

    // One effect, drawn at its own pixels' size, then scaled up.
    component Picture: ShaderEffect {
        // The preset, or the Demo's part.
        property var effect: ({})
        readonly property real cell: fx.grain(effect)
        // The area's corner, in art pixels, and the effect's pixel it is in:
        // the same one whichever ground draws it.
        readonly property int column: Math.round(fx.area.x / root.px)
        readonly property int row: Math.round(fx.area.y / root.px)
        property point origin: Qt.point(Math.floor(column / cell), Math.floor(row / cell))
        x: (origin.x * cell - column) * root.px
        y: (origin.y * cell - row) * root.px
        // (A hair off: a size worked out in fractions drew a line too many.)
        readonly property int columns: Math.ceil((column + fx.width / root.px) / cell - 0.01) - origin.x
        readonly property int rows: Math.ceil((row + fx.height / root.px) / cell - 0.01) - origin.y
        width: columns
        height: rows
        scale: root.px * cell
        transformOrigin: Item.TopLeft
        layer.enabled: true
        layer.textureSize: Qt.size(width, height)
        layer.smooth: cell !== 1
        property size size: Qt.size(width, height)
        // The whole screen's, in the effect's pixels.
        property size stage: Qt.size(root.sw / root.px / cell, root.sh / root.px / cell)
        property real time: root.fxTime
        property color ink: fx.ink
        property color paper: fx.paper
        property real look: effect.look || 0
        property var noiseMap: noisePicture
        property var codeMap: codePicture
        // The Demo's part: the seconds into it, and how many it lasts (0 for
        // an effect on its own, whose clock runs on).
        property real clock: root.fxTime
        property real span: effect.span || 0
        onStatusChanged: {
            if (status === ShaderEffect.Error)
                console.warn("[Effect] " + fragmentShader + " can't be used" + (log ? ": " + log : ""))
        }
    }

    // What the clouds and the seas are made of
    // (scripts/make-fx-noise.py), side by side with itself without a seam.
    ShaderEffectSource {
        id: noisePicture
        visible: false
        sourceItem: Image {
            source: "../../assets/images/fx-noise.png"
        }
        textureSize: Qt.size(128, 128)
        wrapMode: ShaderEffectSource.Repeat
    }

    // The assembly listings running up Data City's towers
    // (scripts/make-fx-code.py): read only while it shows.
    ShaderEffectSource {
        id: codePicture
        visible: false
        smooth: true
        sourceItem: Image {
            source: fx.visible && fx.effect.code ? "../../assets/images/fx-code.png" : ""
        }
    }

    // Bigger pixels than the area's end reach over its edge.
    clip: grain(effect) > 1 || parts.length > 0

    // Made only while it shows: a shader effect without its shader would
    // draw the default one, which wants a picture this has none of.
    Loader {
        active: fx.visible && !root.backgroundEffect.parts
        sourceComponent: Picture {
            effect: fx.effect
            fragmentShader: root.backgroundShader
        }
    }

    // The Demo's parts, only the one there is now made; and in its last
    // seconds the next, out of sight and as small as can be, so that its
    // shader is ready and the change never waits for it.
    Repeater {
        model: fx.visible ? fx.parts.length : 0
        Loader {
            id: part
            required property int index
            readonly property bool now: fx.now !== null && fx.now.index === index
            readonly property bool next: fx.now !== null && (fx.now.index + 1) % fx.parts.length === index
                                         && fx.now.clock > fx.parts[fx.now.index].span - 4
            active: now || next
            sourceComponent: Picture {
                effect: fx.parts[part.index]
                fragmentShader: effect.shader
                clock: part.now ? fx.now.clock : 0
                transform: Translate { x: part.now ? 0 : -4 * root.px * fx.width }
                width: part.now ? columns : 1
                height: part.now ? rows : 1
            }
        }
    }
}
