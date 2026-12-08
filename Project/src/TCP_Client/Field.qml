import QtQuick 2.12
import QtQuick.Controls 2.5

TextField {
    id: field
    implicitHeight: 38
    color: "#eff5fa"
    selectByMouse: true
    leftPadding: 12
    background: Rectangle {
        color: "#0d1117"
        border.color: field.activeFocus ? "#7bcaff" : "#26303c"
    }
}
