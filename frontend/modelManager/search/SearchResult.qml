pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts

// One search result: name, an "uncensored?" mark, description, details and its best download for
// this machine. Opened, it lists the
// variants (tags or quants) as model rows with fit and Install, or why one cannot be installed.
Rectangle {
    id: root
    required property ModelManagerWrap manager
    property string name
    property string description
    property string details
    property bool uncensored
    property bool expanded
    property bool loading
    property string best
    property string note
    property var variants: []
    signal toggled()

    implicitHeight: layout.implicitHeight + 2 * Theme.spaceSm
    radius: Theme.controlRadius
    color: hover.hovered && !expanded ? Theme.cardBgAlt : Theme.cardBg

    HoverHandler { id: hover }

    ColumnLayout {
        id: layout
        anchors.fill: parent
        anchors.margins: Theme.spaceSm
        anchors.leftMargin: Theme.spaceMd
        spacing: Theme.spaceXs

        Item {
            Layout.fillWidth: true
            implicitHeight: head.implicitHeight
            ColumnLayout {
                id: head
                width: parent.width
                spacing: 2
                RowLayout {
                    spacing: Theme.spaceSm
                    Text {
                        text: (root.expanded ? "▾ " : "▸ ") + root.name
                        color: Theme.textStrong
                        font.family: Theme.monospaceFontFamily
                        font.pixelSize: Theme.bodySize
                        font.bold: true
                    }
                    Text {
                        visible: root.uncensored
                        text: "uncensored?"
                        color: Theme.warning
                        font.family: Theme.monospaceFontFamily
                        font.pixelSize: Theme.captionSize
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: root.description
                    color: Theme.textMuted
                    wrapMode: root.expanded ? Text.Wrap : Text.NoWrap
                    elide: root.expanded ? Text.ElideNone : Text.ElideRight
                    font.family: Theme.monospaceFontFamily
                    font.pixelSize: Theme.smallSize
                }
                Text {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: root.details
                    color: Theme.textDisabled
                    elide: Text.ElideRight
                    font.family: Theme.monospaceFontFamily
                    font.pixelSize: Theme.captionSize
                }
                Text {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: root.best
                    color: root.best.endsWith("Fits GPU") ? Theme.ok
                         : root.best.endsWith("Too big") ? Theme.danger
                         : root.best.startsWith("best:") ? Theme.warning : Theme.textDisabled
                    elide: Text.ElideRight
                    font.family: Theme.monospaceFontFamily
                    font.pixelSize: Theme.captionSize
                }
            }
            HoverHandler { cursorShape: Qt.PointingHandCursor }
            TapHandler { onTapped: root.toggled() }
        }

        Text {
            visible: root.expanded && root.loading
            text: "Reading the list…"
            color: Theme.textMuted
            font.family: Theme.monospaceFontFamily
            font.pixelSize: Theme.smallSize
        }

        Repeater {
            model: root.expanded ? root.variants : []
            ModelRow {
                id: row
                required property var modelData
                Layout.fillWidth: true
                title: modelData.label
                note: modelData.blocked
                details: modelData.details
                badgeText: modelData.badge
                badgeColor: modelData.badgeLevel === 0 ? Theme.ok : modelData.badgeLevel === 1 ? Theme.warning : Theme.danger
                current: modelData.current
                primaryText: modelData.blocked.length > 0 ? "" : !modelData.installed ? "Install" : modelData.current ? "" : "Use"
                progress: modelData.name.length > 0 && root.manager.installingName === modelData.name ? root.manager.installProgress : -1
                progressText: root.manager.installText
                onPrimaryClicked: modelData.installed ? root.manager.use(modelData.name) : root.manager.install(modelData.name)
                onCancelClicked: root.manager.cancelInstall()
            }
        }

        Text {
            Layout.fillWidth: true
            visible: root.expanded && root.note.length > 0
            text: "⎿  " + root.note
            color: Theme.textMuted
            wrapMode: Text.Wrap
            font.family: Theme.monospaceFontFamily
            font.pixelSize: Theme.smallSize
        }
    }
}
