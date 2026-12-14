import QtQuick
import QtQuick.Window
import QtQuick.Controls
import QtQuick.Layouts 
import App
import "themed"  

ApplicationWindow {
    id: app

    visible: true
    width:   pageLoader.item ? pageLoader.item.implicitWidth : 851
    height:  pageLoader.item ? pageLoader.item.implicitHeight: 576
    title:   qsTr("Manager DataBase")
    color:   Theme.window

    property bool connected: false
    property bool forceClose: false

    onClosing: function(event) {
        if (app.forceClose) {
            app.forceClose = false
            return
        }

        if (MainController.noteDirty) {
            event.ignore()
            noteClose.open()
        }
    }

    Loader {
        id: pageLoader

        anchors.centerIn: parent
        width: app.connected ? parent.width : (item ? item.implicitWidth : 0)
        height: app.connected ? parent.height : (item ? item.implicitHeight : 0)
        sourceComponent: app.connected ? mainComponent : connectionComponent


    }

    Component {
        id: connectionComponent

        ConnectionWindow { }
    }

    Component {
        id: mainComponent

        ShellWindows { }
    }

    Connections {
        target: ConnectionController

        function onConnectionFailed(error) { app.connected = false; }
    }

    Connections {
        target: MainController

        function onSessionFailed(error) {
            app.connected = false
            ConnectionController.appendLogMessage(qsTr("Error worker: ") + error)
        }

        function onSessionOpened() {
            app.connected = true
        }
    }

    Popup {
        id: noteClose

        modal: true
        focus: true
        closePolicy: Popup.NoAutoClose
        anchors.centerIn: Overlay.overlay
        width: 420
        padding: 20

        background: Rectangle {
            radius: Theme.radius
            color: Theme.panel
            border.width: 1
            border.color: Theme.border
        }
        contentItem: ColumnLayout {
            spacing: 16

            ThemedLabel {
                text: qsTr("Notes modified")
                font.bold: true
            }

            ThemedLabel {
                text: qsTr("Save changes to the notes before exiting?");
                wrapMode: Text.WordWrap
                Layout.fillWidth: true
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                Item {
                    Layout.fillWidth: true
                }
                ThemedButton {
                    text: qsTr("Cancel")
                    onClicked: noteClose.close()
                }

                ThemedButton {
                    text: qsTr("Do not save")
                    danger: true

                    onClicked: {
                        noteClose.close()
                        app.forceClose = true
                        app.close() }
                }

                ThemedButton {
                    text: qsTr("Save")
                    onClicked: {
                        MainController.saveNote()
                        noteClose.close()
                        app.forceClose = true
                        app.close()
                    }
                }
            }
        }
    }
}
