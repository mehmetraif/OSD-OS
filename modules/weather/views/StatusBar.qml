import QtQuick

// The two-row strip along the bottom of every WeatherStar screen.
//
// Row 1 is fixed: abbreviated day/date on the left, running clock on the right.
// Row 2 rotates through short data lines independently of the main screen —
// that independent rotation is a lot of the character of the original.
//
// The clock runs on the *location's* UTC offset, not the device's, so a forecast
// for somewhere else shows that place's time.
Item {
    id: statusBar

    property int    utcOffsetSeconds: 0
    property bool   twelveHour: false
    // Short strings to cycle through on the second row.
    property var    lines: []
    property int    lineIntervalMs: 5000
    // The screens' loop is held (Enter, or a step with ◄ / ►): PAUSED in
    // the middle of the first row says so, and select carries it on.
    property bool   paused: false

    property int _lineIndex: 0
    property string _date: ""
    property string _time: ""

    implicitHeight: dateRow.height + dataRow.height + (root.sh * 0.012)

    function _tick() {
        // Real UTC shifted by the location's offset, read back with the UTC
        // getters: the device's own time zone never comes into it. Shifted
        // with the device's offset and read in its zone, the time was an
        // hour out around the device's daylight-saving changes, its offset
        // at the shifted moment not the one taken off.
        var loc = new Date(Date.now() + utcOffsetSeconds * 1000)

        var days   = ["SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"]
        var months = ["JAN", "FEB", "MAR", "APR", "MAY", "JUN",
                      "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"]
        _date = days[loc.getUTCDay()] + " " + months[loc.getUTCMonth()] + " " + loc.getUTCDate()

        var h = loc.getUTCHours()
        var suffix = ""
        if (twelveHour) {
            suffix = h < 12 ? " AM" : " PM"
            h = h % 12
            if (h === 0) h = 12
            _time = h + ":" + root.pad(loc.getUTCMinutes()) + ":" + root.pad(loc.getUTCSeconds()) + suffix
        } else {
            _time = root.pad(h) + ":" + root.pad(loc.getUTCMinutes()) + ":" + root.pad(loc.getUTCSeconds())
        }
    }

    Component.onCompleted: _tick()

    Timer {
        interval: 1000; running: true; repeat: true
        onTriggered: statusBar._tick()
    }

    Timer {
        interval: statusBar.lineIntervalMs
        running: statusBar.lines.length > 1
        repeat: true
        onTriggered: statusBar._lineIndex = (statusBar._lineIndex + 1) % statusBar.lines.length
    }

    Rectangle {
        id: divider
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: Math.max(1, root.sh * 0.0041667)//2
        color: root.primaryColor
    }

    Item {
        id: dateRow
        anchors.top: divider.bottom
        anchors.topMargin: root.sh * 0.008
        anchors.left: parent.left
        anchors.right: parent.right
        height: root.sh * 0.05//24

        Text {
            textFormat: Text.PlainText
            anchors.left: parent.left
            anchors.verticalCenter: parent.verticalCenter
            text: statusBar._date
            color: root.primaryColor
            font.family: root.globalFont
            font.pixelSize: root.sh * 0.0375//18
        }
        Text {
            textFormat: Text.PlainText
            objectName: "weatherPaused"
            anchors.centerIn: parent
            visible: statusBar.paused
            text: "PAUSED"
            color: root.primaryColor
            font.family: root.globalFont
            font.pixelSize: root.sh * 0.0375//18
        }
        Text {
            textFormat: Text.PlainText
            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: statusBar._time
            color: root.primaryColor
            font.family: root.globalFont
            font.pixelSize: root.sh * 0.0375//18
        }
    }

    Text {
        id: dataRow
        textFormat: Text.PlainText
        objectName: "weatherReading"
        anchors.top: dateRow.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        height: root.sh * 0.0583333//28
        verticalAlignment: Text.AlignVCenter
        elide: Text.ElideRight
        text: statusBar.lines.length > 0
              ? statusBar.lines[statusBar._lineIndex % statusBar.lines.length] : ""
        color: root.primaryColor
        font.family: root.globalFont
        font.pixelSize: root.sh * 0.05//24
    }
}
