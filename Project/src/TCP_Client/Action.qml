import QtQuick 2.12
import QtQuick.Controls 2.5

Button {
    id: button
    property bool primary: false
    implicitHeight: 40
    opacity: enabled ? 1 : 0.55
    contentItem: Text {
        text: button.text
        color: button.primary ? "#08131c" : "#d4e0e8"
        font.bold: true
        font.letterSpacing: 1
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
    }
    background: Rectangle {
        color: button.primary ? "#7bcaff" : "#10151c"
        border.color: button.activeFocus ? "white" : button.primary ? "#7bcaff" : "#293442"
    }
}
