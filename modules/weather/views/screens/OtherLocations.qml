import QtQuick

// Current conditions for the extra places listed in weather_location.txt.
// Open-Meteo has no station data and no "places near me" lookup, so this is a user-chosen
// list instead so it allows the places can be local, regional or on the other side of the world.
Item {
    id: screen

    property var rows: []
    property string tempUnit: "°F"

    readonly property real lineSize: root.sh * 0.05 //24
    readonly property real headerSize: root.noteText //16

    // Fixed fractions rather than content-driven widths, so the columns stay put
    // as values change length through the day.
    readonly property real nameWidth: width * 0.4
    readonly property real wxWidth:   width * 0.4375
    readonly property real tempWidth: width * 0.125

    // More places than the screen holds (Other Locations takes up to twelve)
    // go round in pages of what fits, as the status bar's lines do, rather
    // than running down over it.
    readonly property real rowSpacing: root.sh * 0.0138021 //6.625
    readonly property int perPage: {
        var room = height - rowsArea.y + rowSpacing
        return Math.max(1, Math.floor(room / (rowFont.height + rowSpacing)))
    }
    readonly property int pages: Math.max(1, Math.ceil(rows.length / perPage))
    property int page: 0
    onPagesChanged: if (page >= pages) page = 0

    FontMetrics {
        id: rowFont
        font.family: root.globalFont
        font.pixelSize: screen.lineSize
    }

    Timer {
        interval: 5000
        running: screen.pages > 1 && screen.visible
        repeat: true
        onTriggered: screen.page = (screen.page + 1) % screen.pages
    }

    Text {
        id: title
        textFormat: Text.PlainText
        anchors.top: parent.top
        anchors.horizontalCenter: parent.horizontalCenter
        text: "OTHER LOCATIONS"
        color: root.primaryColor
        font.family: root.globalFont
        font.pixelSize: screen.lineSize
    }

    Row {
        id: header
        anchors.top: title.bottom
        anchors.topMargin: root.sh * 0.0854167 //41
        anchors.left: parent.left
        anchors.right: parent.right
        height: screen.lineSize

        Text {
            textFormat: Text.PlainText
            width: screen.nameWidth; text: "LOCATION"
            color: root.primaryColor
            font.family: root.globalFont
            font.pixelSize: screen.headerSize
        }
        Item { width: root.sw * 0.0140625; height: 1 }
        Text {
            textFormat: Text.PlainText
            width: screen.wxWidth; text: "CONDITIONS"
            color: root.primaryColor
            font.family: root.globalFont
            font.pixelSize: screen.headerSize
        }
        Item { width: root.sw * 0.0140625; height: 1 }
        Text {
            textFormat: Text.PlainText
            width: screen.tempWidth; text: screen.tempUnit
            color: root.primaryColor
            font.family: root.globalFont
            font.pixelSize: screen.headerSize
            horizontalAlignment: Text.AlignRight
        }
    }

    // Which page is up, while there is more than one.
    Text {
        textFormat: Text.PlainText
        objectName: "otherLocationsPage"
        anchors.verticalCenter: title.verticalCenter
        anchors.right: parent.right
        visible: screen.pages > 1
        text: (screen.page + 1) + "/" + screen.pages
        color: root.primaryColor
        font.family: root.globalFont
        font.pixelSize: screen.headerSize
    }

    Column {
        id: rowsArea
        objectName: "otherLocationsRows"
        anchors.top: header.bottom
        anchors.topMargin: root.sh * 0.0085 // 4.08
        anchors.left: parent.left
        anchors.right: parent.right
        spacing: screen.rowSpacing

        Repeater {
            model: screen.rows.slice(screen.page * screen.perPage,
                                     (screen.page + 1) * screen.perPage)

            Row {
                Text {
                    textFormat: Text.PlainText
                    width: screen.nameWidth
                    // Long place names are truncated rather than allowed to push
                    // the numeric columns out of alignment.
                    text: modelData.name || ""
                    elide: Text.ElideRight
                    color: root.primaryColor; font.family: root.globalFont
                    font.pixelSize: screen.lineSize
                }
                Item { width: root.sw * 0.0140625; height: 1 }
                Text {
                    textFormat: Text.PlainText
                    width: screen.wxWidth; text: modelData.condition || ""
                    elide: Text.ElideRight
                    color: root.primaryColor; font.family: root.globalFont
                    font.pixelSize: screen.lineSize
                }
                Item { width: root.sw * 0.0140625; height: 1 }
                Text {
                    textFormat: Text.PlainText
                    width: screen.tempWidth; text: modelData.temp || ""
                    color: root.primaryColor; font.family: root.globalFont
                    font.pixelSize: screen.lineSize
                    horizontalAlignment: Text.AlignRight
                }
            }
        }
    }
}
