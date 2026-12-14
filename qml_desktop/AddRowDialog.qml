import QtQuick
import QtQuick.Layouts
import QtQuick.Controls
import App
import "themed"

Popup {
    id: control

    property var columns: []
    readonly property var formColumns: columns

    modal: true
    focus: true
    closePolicy: Popup.CloseOnEscape
    anchors.centerIn: Overlay.overlay
    width: 480
    padding: 20
    background: Rectangle {
        radius: Theme.radius
        color: Theme.panel
        border.width: 1
        border.color: Theme.border
    }

    contentItem: ColumnLayout {
        spacing: 10
        ThemedLabel {
            text: qsTr("Add row")
            font.bold: true
        }

        Flickable {
            Layout.fillWidth: true
            Layout.preferredHeight: 360
            contentHeight: col.implicitHeight
            clip: true

            ColumnLayout {
                id: col
                width: parent.width
                spacing: 6

                Repeater {
                    id: fields
                    model: control.formColumns
                    delegate: RowLayout {
                        property alias value: val.text
                        spacing: 6
                        ThemedLabel {
                            Layout.preferredWidth: 140
                            text: modelData.name
                            elide: Text.ElideRight
                        }

                        ThemedTextField {
                            id: val
                            Layout.fillWidth: true
                            placeholderText: modelData.isPrimaryKey ? qsTr("%1 (optional if generated)").arg(modelData.type) : modelData.type
                        }

                        Component.onDestruction: {}
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            spacing: 8
            Item {
                Layout.fillWidth: true
            }

            ThemedButton {
                text: "Отмена"
                onClicked: control.close()
            }

            ThemedButton { text: qsTr("OK")
                onClicked: control.submit()
            }
        }
    }

    function submit() {
        var map = {}

        for (var i = 0; i < fields.count; ++i) {
            var column = control.formColumns[i]
            var value = fields.itemAt(i).value
            if (!column.isPrimaryKey || value.length > 0)
                map[column.name] = value
        }

        MainController.addRowFromDraft(map)
        control.close()
    }
}
