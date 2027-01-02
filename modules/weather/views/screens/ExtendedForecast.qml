import QtQuick

// Three-day forecast: centred title, then one column per day.
//
// Condition text wraps to a second line on its own (SHOWERS / T'STORMS in the
// original), which is why each column is a fixed-width Column rather than a row
// of single labels — the LO/HI block has to stay aligned across columns even
// when one condition wraps and the others don't. The icon is anchored the same
// way and for the same reason.
Item {
    id: screen

    property var days: []

    readonly property real lineSize: root.sh * 0.05 //24
    readonly property real colWidth: width / 3
    readonly property real iconSize: root.sh * 0.1125 //54

    Text {
        id: title
        textFormat: Text.PlainText
        anchors.top: parent.top
        anchors.horizontalCenter: parent.horizontalCenter
        text: "EXTENDED FORECAST"
        color: root.primaryColor
        font.family: root.globalFont
        font.pixelSize: screen.lineSize
    }

    Row {
        id: columns
        anchors.top: title.bottom
        anchors.topMargin: root.sh * 0.0854167 //41
        anchors.left: parent.left
        anchors.right: parent.right
        // A Row has no implicit height from anchors alone: the columns get
        // the space between the title and the bottom of the screen area.
        height: screen.height - title.height - (root.sh * 0.13125) //64.125

        Repeater {
            model: screen.days

            Item {
                width: screen.colWidth
                height: columns.height

                Column {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    spacing: root.sh * 0.0138021 //6.625

                    Text {
                        textFormat: Text.PlainText
                        text: modelData.name || ""
                        color: root.primaryColor
                        font.family: root.globalFont
                        font.pixelSize: screen.lineSize
                        width: parent.width
                        horizontalAlignment: Text.AlignHCenter
                    }
                    Rectangle {
                        height: screen.lineSize
                        width: parent.width
                        color: "transparent"
                        Text {
                            textFormat: Text.PlainText
                            text: modelData.condition || ""
                            color: root.primaryColor
                            font.family: root.globalFont
                            font.pixelSize: root.sh * 0.0375 //18
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            anchors.verticalCenter: parent.verticalCenter
                            wrapMode: Text.WordWrap
                        }
                    }
                }

                // Anchored above LO/HI rather than centred in the gap below the
                // condition: PARTLY CLOUDY wraps to two lines where RAIN does
                // not, so that gap differs per column and centring in it would
                // leave the three icons at different heights.
                // In the scheme's colour through the app's icon provider, as
                // the title bar's icon is (AppBar).
                Image {
                    id: dayIcon
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: temps.top
                    anchors.bottomMargin: root.sh * 0.045
                    height: screen.iconSize
                    sourceSize.height: height
                    fillMode: Image.PreserveAspectFit
                    visible: source != ""
                    source: modelData.iconName
                        ? root.iconUrl(root.primaryColor, Qt.resolvedUrl("../../assets/images/wx/" + modelData.iconName + ".svg"))
                        : ""
                }

                // Anchored to the bottom of the column rather than flowing after
                // the condition, so LO/HI line up across all three days
                // regardless of how many lines the condition took.
                //
                // Centred as a *block*: the Column takes the width of its wider
                // line, so LO and HI stay left-aligned with each other and the
                // numbers still stack, rather than each line centring
                // independently and leaving the digits ragged.
                Column {
                    id: temps
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    spacing: root.sh * 0.0138021 //6.625

                    Text {
                        textFormat: Text.PlainText
                        text: "LO: " + (modelData.lo || "")
                        color: root.primaryColor
                        font.family: root.globalFont
                        font.pixelSize: screen.lineSize
                    }
                    Text {
                        textFormat: Text.PlainText
                        text: "HI: " + (modelData.hi || "")
                        color: root.primaryColor
                        font.family: root.globalFont
                        font.pixelSize: screen.lineSize
                    }
                }

                // Between columns, not after the last one. Same rule and colour
                // as the status bar's horizontal divider, inset top and bottom
                // rather than running the full height.
                Rectangle {
                    anchors.right: parent.right
                    anchors.top: parent.top
                    anchors.bottom: parent.bottom
                    width: Math.max(1, root.sh * 0.003125) //2
                    color: root.primaryColor
                    visible: index < screen.days.length - 1
                }
            }
        }
    }
}
