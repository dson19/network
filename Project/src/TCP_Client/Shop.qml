import QtQuick 2.12
import QtQuick.Layouts 1.12

/* Cửa hàng, sửa tàu và nạp đạn của tàu mình. Mua và sửa chỉ trong lượt; nạp đạn lúc nào cũng được. */
Rectangle {
    id: shop
    property var ship
    property bool myTurn: false
    property var items: [
        {item:"AMMO_BOX", label:"Ammo box", price:100},
        {item:"POWER_PACK", label:"Power pack", price:100},
        {item:"LASER", label:"Laser", price:1000},
        {item:"MISSILE", label:"Missile", price:2000},
        {item:"ARMOR_BASIC", label:"Basic armor", price:1000},
        {item:"ARMOR_ADVANCED", label:"Advanced armor", price:2000}
    ]
    function lasers() { return (ship.guns[1] ? 1 : 0) + (ship.guns[2] ? 1 : 0) + (ship.guns[3] ? 1 : 0) }
    function armorFull() {
        return ship.armor.length === 2 && ship.armor.every(function(l){ return l.amor === (l.type === "ADVANCED" ? 1500 : 500) })
    }
    function maxed(item) {
        return (item === "LASER" && lasers() >= 3) || (item === "MISSILE" && ship.missiles >= 4) ||
               (item.indexOf("ARMOR") === 0 && armorFull())
    }
    function reserve(slot) { return slot === 0 ? ship.ammo_boxes : ship.power_packs }

    color: "#101c31"; border.color: "#293d59"; radius: 14
    implicitHeight: content.implicitHeight + 28
    ColumnLayout {
        id: content
        anchors.fill: parent; anchors.margins: 14; spacing: 8
        RowLayout {
            Text { text: "SHOP"; color: "#67edce"; font.letterSpacing: 2; font.bold: true; font.pixelSize: 12; Layout.fillWidth: true }
            Text { text: ship.coin + " coin"; color: "#ffd391"; font.bold: true }
        }
        GridLayout {
            columns: 3; columnSpacing: 6; rowSpacing: 6
            Repeater {
                model: shop.items
                Action {
                    Layout.fillWidth: true; implicitHeight: 34
                    text: modelData.label + "  " + modelData.price
                    enabled: shop.myTurn && !session.busy && ship.coin >= modelData.price && !shop.maxed(modelData.item)
                    onClicked: session.request("BUY", {item:modelData.item, qty:1})
                }
            }
        }
        RowLayout {
            spacing: 6
            Text { text: "Repair"; color: "#bed2ed" }
            Field {
                id: amount
                Layout.preferredWidth: 70
                leftPadding: 8; rightPadding: 8; topPadding: 4; bottomPadding: 4
                font.pointSize: Qt.application.font.pointSize
                text: String(1000 - ship.hp)
                validator: IntValidator { bottom: 1; top: 1000 }
                inputMethodHints: Qt.ImhDigitsOnly
            }
            Text { text: "HP (1 coin/HP)"; color: "#9aafce"; font.pixelSize: 12; Layout.fillWidth: true }
            Action {
                implicitHeight: 30; text: "Repair"
                enabled: shop.myTurn && !session.busy && ship.hp < 1000 && amount.acceptableInput
                onClicked: session.request("REPAIR", {hp:parseInt(amount.text)})
            }
        }
        RowLayout {
            spacing: 6
            Text { text: "Reload"; color: "#bed2ed" }
            Repeater {
                model: 4
                Action {
                    visible: !!ship.guns[index]
                    implicitHeight: 30
                    text: index === 0 ? "Auto" : "Laser " + index
                    enabled: !session.busy && ship.alive && shop.reserve(index) > 0
                    onClicked: session.request("RELOAD", {index:index})
                }
            }
            Item { Layout.fillWidth: true }
        }
    }
}
