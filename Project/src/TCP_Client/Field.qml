import QtQuick 2.12
import QtQuick.Controls 2.5

TextField {
    id: field
    // Chữ đang soạn bằng bộ gõ (Telex, VNI) chưa nằm trong `text`.
    readonly property string typed: text + preeditText
    function value() {
        Qt.inputMethod.commit()
        return text
    }
    color: "#f4f8ff"
    font.pointSize: Qt.application.font.pointSize + 1
    topPadding: 10
    bottomPadding: 10
    selectByMouse: true
    leftPadding: 14
    rightPadding: 14
    placeholderTextColor: "#8fa6c4"
    selectionColor: "#67edce"
    selectedTextColor: "#061921"
    background: Rectangle {
        radius: 7
        color: field.enabled ? "#1c2f4c" : "#152338"
        border.width: field.activeFocus ? 2 : 1
        border.color: field.activeFocus ? "#67edce" : field.hovered ? "#6b84a8" : "#40597d"
    }
}
