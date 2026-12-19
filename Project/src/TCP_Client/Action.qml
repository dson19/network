import QtQuick 2.12
import QtQuick.Controls 2.5

Button {
    id: button
    property bool primary: false
    property color accent: "#67edce"
    implicitHeight: 40
    implicitWidth: contentItem.implicitWidth + 30
    opacity: enabled ? 1 : 0.45
    hoverEnabled: true
    contentItem: Text {
        text: button.text
        color: button.primary ? "#061921" : "#dce7fa"
        font.pixelSize: 13
        font.bold: true
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    background: Rectangle {
        radius: 7
        color: button.down ? "#58899d" : button.primary ? button.accent : button.hovered ? "#29405b" : "#18273e"
        border.color: button.activeFocus || button.hovered ? "white" : button.primary ? button.accent : "#2a3a54"
    }
}
