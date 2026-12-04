pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// A model search tab (ollama.com or Hugging Face): the hardware line, the search box with the
// censorship filter and the sort, the category chips, then the results; a result opens to its variants with fit and Install.
ColumnLayout {
    id: root
    required property ModelManagerWrap manager
    property alias source: search.source
    property string placeholder
    property bool started: false

    spacing: Theme.spaceMd

    // The first search runs when the tab is first shown, not at app start.
    function startOnce() {
        if (visible && !started) {
            started = true
            search.search()
        }
    }
    onVisibleChanged: startOnce()
    Component.onCompleted: startOnce()

    SearchWrap {
        id: search
        manager: root.manager
    }

    RowLayout {
        Layout.fillWidth: true
        Text {
            Layout.fillWidth: true
            text: root.manager.hardwareText
            color: Theme.text
            font.family: Theme.monospaceFontFamily
            font.pixelSize: Theme.smallSize
        }
        CheckBox {
            id: showAllBox
            checked: root.manager.showAll
            onToggled: root.manager.showAll = checked
            text: "show all"
            font.family: Theme.monospaceFontFamily
            font.pixelSize: Theme.smallSize
            indicator: Rectangle {
                x: showAllBox.leftPadding
                anchors.verticalCenter: parent.verticalCenter
                implicitWidth: 14
                implicitHeight: 14
                radius: 3
                color: showAllBox.checked ? Theme.accentBg : Theme.field
                border.color: showAllBox.checked ? Theme.accent : Theme.fieldBorder
                Text {
                    anchors.centerIn: parent
                    visible: showAllBox.checked
                    text: "✓"
                    color: Theme.accent
                    font.pixelSize: Theme.smallSize
                }
            }
            contentItem: Text {
                leftPadding: showAllBox.indicator.width + Theme.spaceXs
                text: showAllBox.text
                font: showAllBox.font
                color: Theme.textMuted
                verticalAlignment: Text.AlignVCenter
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.spaceSm
        ThemedField {
            id: queryField
            Layout.fillWidth: true
            placeholderText: root.placeholder
            text: search.query
            onTextEdited: search.query = text
            onAccepted: search.search()
        }
        ThemedComboBox {
            Layout.preferredWidth: 130
            tip: "Guessed from words in the name, description and tags\n(uncensored, abliterated, dolphin, ...): not a fact"
            model: ["all", "censored", "uncensored"]
            currentIndex: search.censorship
            onActivated: index => search.censorship = index
        }
        ThemedComboBox {
            Layout.preferredWidth: 190
            tip: "Sort by download size, or by how well the best download fits\nthis machine's scanned graphics card and memory"
            model: ["relevance", "smallest first", "largest first", "best fit for this PC"]
            currentIndex: search.sortOrder
            onActivated: index => search.sortOrder = index
        }
        ThemedButton {
            text: "Search"
            accent: true
            onClicked: search.search()
        }
    }

    Flow {
        Layout.fillWidth: true
        spacing: Theme.spaceSm
        Repeater {
            model: search.categories
            Rectangle {
                id: chip
                required property var modelData
                required property int index
                readonly property bool selected: search.category === index
                implicitWidth: chipText.implicitWidth + 2 * Theme.spaceMd
                implicitHeight: 24
                radius: 12
                color: selected ? Theme.accentBg : chipHover.hovered ? Theme.controlBgHover : Theme.controlBg
                border.color: selected ? Theme.accent : Theme.controlBorder
                ToolTip.visible: chipHover.hovered
                ToolTip.text: chip.modelData.tip
                ToolTip.delay: 450
                Text {
                    id: chipText
                    anchors.centerIn: parent
                    text: chip.modelData.name
                    color: chip.selected ? Theme.accent : Theme.text
                    font.family: Theme.monospaceFontFamily
                    font.pixelSize: Theme.smallSize
                }
                HoverHandler { id: chipHover; cursorShape: Qt.PointingHandCursor }
                TapHandler { onTapped: search.category = chip.index }
            }
        }
    }

    Text {
        Layout.fillWidth: true
        visible: text.length > 0
        text: search.status
        color: search.status.startsWith("Could not") ? Theme.warning : Theme.textMuted
        wrapMode: Text.Wrap
        font.family: Theme.monospaceFontFamily
        font.pixelSize: Theme.smallSize
    }

    ListView {
        id: list
        Layout.fillWidth: true
        Layout.fillHeight: true
        clip: true
        spacing: Theme.spaceXs
        model: search.results
        boundsBehavior: Flickable.StopAtBounds
        ScrollBar.vertical: ScrollBar {}
        delegate: SearchResult {
            required property var model
            width: ListView.view.width
            manager: root.manager
            name: model.name
            description: model.description
            details: model.details
            uncensored: model.uncensored
            expanded: model.expanded
            loading: model.loading
            best: model.best
            note: model.note
            variants: model.variants
            onToggled: search.toggle(model.name)
        }
        footer: Item {
            width: list.width
            height: search.hasMore ? moreButton.implicitHeight + 2 * Theme.spaceSm : 0
            visible: search.hasMore
            ThemedButton {
                id: moreButton
                anchors.centerIn: parent
                text: search.loading ? "Loading…" : "More"
                enabled: !search.loading
                onClicked: search.more()
            }
        }
    }

    Text {
        Layout.fillWidth: true
        text: "Fit is an estimate from download size and memory, not a speed promise. Search needs the internet."
        color: Theme.textDisabled
        wrapMode: Text.Wrap
        font.family: Theme.monospaceFontFamily
        font.pixelSize: Theme.captionSize
    }
}
