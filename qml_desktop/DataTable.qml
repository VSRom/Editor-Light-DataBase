import QtQuick
import QtQuick.Controls
import App
import "themed"

Item {
    id: root

    focus: true
    property int activeRow: -1
    property int activeColumn: -1

    Connections {
        target: MainController.tableModel
        function onModelReset() {
            root.activeRow = -1
            root.activeColumn = -1
        }
    }

    signal addColumnRequested()

    Timer {
        id: resizeTimer
        interval: 200
        onTriggered: MainController.pageSize = Math.max(1, Math.floor((table.height + table.rowSpacing) / 36))
    }

        Rectangle {
            anchors.fill: parent
            color: Theme.window
            border.color: Theme.border
            radius: Theme.radius
            clip: true

            HorizontalHeaderView {
                id: header
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                syncView: table
                clip: true
                delegate: Rectangle {
                    implicitWidth: 150
                    implicitHeight: 36
                    color: Theme.panel
                    border.color: Theme.border
                    Text {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                        text: display
                        color: Theme.text
                        font.bold: true
                    }
                }
            }

            TableView {
                id: table

                clip:         true
                anchors.top: header.bottom
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                columnSpacing: 1
                rowSpacing: 1
                ScrollBar.vertical: ScrollBar { }
                ScrollBar.horizontal: ScrollBar { }

                model: MainController.tableModel
                columnWidthProvider: function(column) {
                    var count = MainController.columns.length
                    return Math.max(150, Math.floor((table.width - Math.max(0, count - 1) * table.columnSpacing) / Math.max(1, count)))
                }
                onWidthChanged: forceLayout()
                onHeightChanged: resizeTimer.restart()
                Component.onCompleted: resizeTimer.restart()

                Connections {
                    target: MainController
                    function onColumnsChanged() { table.forceLayout() }
                }

                delegate: Rectangle {
                    implicitWidth:  150
                    implicitHeight: 35
                    property bool activeCell: row === root.activeRow && column === root.activeColumn
                    color: activeCell ? Theme.selection : (model.selected ? Theme.selectionMuted : (row % 2 ? Theme.tableAlt : Theme.table))

                    Text {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 10
                        verticalAlignment: Text.AlignVCenter
                        elide: Text.ElideRight
                        text:         model.isNull ? "NULL" : model.display
                        color:        activeCell ? Theme.selectionText : (model.isNull ? Theme.placeholder : Theme.text)
                    }

                    MouseArea {
                        anchors.fill:    parent
                        acceptedButtons: Qt.LeftButton | Qt.RightButton
                        onClicked: function(mouse) {
                            root.forceActiveFocus()
                            if (mouse.button === Qt.RightButton) {
                                clickToTable.popup()
                            } else {
                                root.activeRow = row
                                root.activeColumn = column
                                if (mouse.modifiers & Qt.ControlModifier)
                                    MainController.tableModel.toggleSelected(row)
                                else
                                    MainController.tableModel.selectOnly(row)
                            }
                        }
                        onDoubleClicked: function(mouse) {
                            if (mouse.button === Qt.LeftButton && !(mouse.modifiers & Qt.ControlModifier))
                                MainController.updateCellRequested(row, column)
                        }
                    }
                }
            }
        }

    Keys.onDeletePressed: MainController.deleteSelectedRowsRequested()

    Menu {
        id: clickToTable

        MenuItem {
            text: qsTr("Add row")
            onTriggered: MainController.requestAddRow()
        }

        MenuSeparator {}

        MenuItem {
            text: qsTr("Add column")
            onTriggered: root.addColumnRequested()
        }
    }
}
