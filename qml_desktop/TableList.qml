import QtQuick
import QtQuick.Controls
import App
import "themed"

ThemedScrollView {
    id: root

    property var tm: MainController.tablesModel
    property string currentName: MainController.currentTable

    function selectedNames() { return tm.selectedStrings() }

    ListView {
        model: tm
        clip: true

        delegate: ItemDelegate {
            id: tableItem
            width: ListView.view.width
            height: 36
            property int r: index
            property bool current: MainController.currentTable === model.display
            leftPadding: 20
            rightPadding: 12
            contentItem: ThemedLabel {
                text: model.display
                elide: Text.ElideRight
                verticalAlignment: Text.AlignVCenter
                font.bold: tableItem.current
                color: (tableItem.current || model.selected) ? Theme.selectionText : Theme.text
            }

            background: Item {
                Rectangle {
                    anchors.fill: parent
                    anchors.leftMargin: 5
                    anchors.rightMargin: 5
                    anchors.topMargin: 2
                    anchors.bottomMargin: 2
                    radius: Theme.radius
                    color: model.selected ? Theme.selectionMuted
                           : (tableMouse.containsMouse ? Theme.panel : "transparent")
                    border.color: tableItem.current ? Theme.border : "transparent"
                }
                Rectangle {
                    anchors.left: parent.left
                    anchors.leftMargin: 7
                    anchors.verticalCenter: parent.verticalCenter
                    width: 3
                    height: 18
                    radius: 1.5
                    visible: tableItem.current || model.selected
                    color: tableItem.current ? Theme.accent : Theme.placeholder
                }
            }
            MouseArea {
                id: tableMouse
                anchors.fill: parent
                hoverEnabled: true
                onClicked: function(mo) {
                    if (mo.modifiers & Qt.ControlModifier)
                        tm.toggleSelected(r)
                    else {
                        tm.selectOnly(r)
                        MainController.selectTable(model.display)
                    }
                }
            }
        }
    }
}
