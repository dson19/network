import QtQuick 2.12
import QtQuick.Layouts 1.12

/* Thẻ một tàu: HP, giáp, tên lửa, các khẩu pháo. Tàu của mình có thêm coin và đạn từng khẩu. */
Rectangle {
    id: card
    property var ship
    property bool own: false
    property bool duel: false
    property bool onTurn: false
    property bool canAttack: false
    property bool showAttack: false
    property color accent: "#67edce"
    property string damage: ""          /* khác rỗng: thay dòng thông tin bằng sát thương cuối trận */
    signal attack()

    function gunText() {
        var names = ["Auto", "Laser 1", "Laser 2", "Laser 3"], out = [], mags = []
        for (var i=0; i<4; i++) {
            var g = ship.guns[i]
            if (!g) continue
            if (own && i > 0) mags.push(g.mag)
            else out.push(names[i] + (own ? " " + g.mag : ""))
        }
        if (mags.length) out.push("Laser " + mags.join("/"))
        if (own) out.push(ship.ammo_boxes + " ammo boxes", ship.power_packs + " power packs")
        return out.join("  ·  ")
    }

    color: "#192b45"; radius: 9
    border.color: onTurn ? accent : "transparent"
    opacity: ship.alive ? 1 : 0.52
    GridLayout {
        columns: 3
        columnSpacing: 12
        anchors.fill: parent; anchors.margins: duel ? 22 : 6
        Ship {
            Layout.alignment: Qt.AlignCenter
            Layout.preferredWidth: duel ? 150 : 62
            Layout.preferredHeight: duel ? 94 : 39
            rotation: own ? 0 : 180
            accent: card.accent
        }
        ColumnLayout {
            Layout.fillWidth: true; spacing: 1
            Text {
                text: ship.username + (ship.online ? "" : " · Offline")
                textFormat: Text.PlainText
                font.bold: true; color: "white"; elide: Text.ElideRight; Layout.fillWidth: true
            }
            Rectangle {
                Layout.fillWidth: true; height: 7; radius: 4; color: "#091427"
                Rectangle { width: parent.width * ship.hp/1000; height: parent.height; radius: 4; color: card.accent }
            }
            Row {
                spacing: 4; visible: ship.armor.length > 0
                Repeater {
                    model: ship.armor
                    Rectangle {
                        width: 70; height: 6; radius: 3; color: "#091427"
                        Rectangle {
                            width: parent.width * modelData.amor / (modelData.type === "ADVANCED" ? 1500 : 500)
                            height: parent.height; radius: 3
                            color: modelData.type === "ADVANCED" ? "#c79bff" : "#7fb4ff"
                        }
                    }
                }
                Text {
                    text: "Armor " + ship.armor.map(function(l){return l.amor}).join(" + ")
                    color: "#bed2ed"; font.pixelSize: 11
                }
            }
            Text {
                text: card.damage !== "" ? "Damage  " + card.damage :
                      !ship.alive ? "Destroyed" :
                      ship.hp + " HP    ·    " + ship.missiles + " missiles" + (own ? "    ·    " + ship.coin + " coin" : "")
                color: own && card.damage === "" && ship.alive ? "#ffd391" : "#bed2ed"; font.pixelSize: 12
            }
            Text {
                visible: ship.alive && card.damage === ""
                text: gunText()
                color: "#9aafce"; font.pixelSize: 11; elide: Text.ElideRight; Layout.fillWidth: true
                wrapMode: duel ? Text.WordWrap : Text.NoWrap; maximumLineCount: 2
            }
        }
        Action {
            visible: showAttack && ship.alive
            enabled: canAttack
            text: "Attack"; primary: true; accent: card.accent
            onClicked: card.attack()
        }
    }
}
