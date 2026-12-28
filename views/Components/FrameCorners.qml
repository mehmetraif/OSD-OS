import QtQuick

// The frame's colour in the round corners of what it holds, laid over a
// background effect, which is drawn in a rectangle: Studio Monitor's inside
// (MonitorChrome) and a question's ground over it (OsdGround). Without it the
// effect either ran square into the corners or stopped short of them, a black
// strip along the top and the foot.
//
//     FrameCorners { anchors.fill: inside; corner: inside.radius; color: … }
Item {
    id: corners

    property real corner: 0
    property color color: "transparent"
    // A line round the whole, thick enough to fill a corner out to its tip,
    // of which each corner shows its own part.
    readonly property real line: corner / 2

    Repeater {
        model: corners.visible && corners.corner > 0 ? 4 : 0
        Item {
            id: part
            required property int index
            x: index % 2 ? corners.width - width : 0
            y: index > 1 ? corners.height - height : 0
            width: corners.corner
            height: corners.corner
            clip: true

            Rectangle {
                x: -part.x - corners.line
                y: -part.y - corners.line
                width: corners.width + 2 * corners.line
                height: corners.height + 2 * corners.line
                radius: corners.corner + corners.line
                color: "transparent"
                border.color: corners.color
                border.width: corners.line
                antialiasing: true
            }
        }
    }
}
