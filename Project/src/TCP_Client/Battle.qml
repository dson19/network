import QtQuick 2.12
import QtQuick.Layouts 1.12

ColumnLayout {
    id: arena
    spacing: 20
    property var turn: window.battle && window.battle.turn
    property bool myTurn: !!turn && turn.player.user_id === window.uid
    onTurnChanged: now = Date.now()
    property double now: Date.now()
    property int ownId: {
        if (window.battle)
            for (var i=0; i<2; i++)
                if (window.battle.teams[i].ships.some(function(s){return s.user_id === window.uid}))
                    return window.battle.teams[i].team_id
        return 0
    }
    Timer { interval: 250; running: !!arena.turn; repeat: true; onTriggered: arena.now = Date.now() }
    RowLayout {
        Text {
            text: window.result ? (window.result.winner_team_id === arena.ownId ? "Chiến thắng" : "Thất bại") :
                  !arena.turn ? "Chờ lượt" : arena.myTurn ? "Lượt của bạn" : "Lượt của " + arena.turn.player.username
            color: "white"; font.bold: true; font.pixelSize: 30; Layout.fillWidth: true
        }
        Text {
            text: window.result ? window.result.turns + " lượt   ·   " + (window.result.reason === "FORFEIT" ? "Bỏ cuộc" : "Hạ toàn bộ tàu") :
                  arena.turn ? Math.min(30, Math.max(0, Math.ceil((arena.turn.deadline_ms - arena.now)/1000))) + " giây" : ""
            color: "#ffd391"; font.pixelSize: 22; font.bold: true
        }
    }
    RowLayout {
        spacing: 18
        Repeater {
            model: window.battle ? window.battle.teams : []
            Rectangle {
                id: squad
                Layout.fillWidth: true; Layout.preferredWidth: 1; Layout.fillHeight: true
                property bool duel: modelData.ships.length === 1
                property bool own: modelData.team_id === arena.ownId
                property color accent: own ? "#67edce" : "#ff957e"
                color: "#101c31"; border.color: "#293d59"; radius: 14
                ColumnLayout {
                    anchors.fill: parent; anchors.margins: 18; spacing: 12
                    Text {
                        text: (squad.own ? "ĐỘI BẠN    /    " : "ĐỐI THỦ    /    ") + modelData.name
                        textFormat: Text.PlainText
                        color: squad.accent; font.bold: true; font.pixelSize: 17; elide: Text.ElideRight; Layout.fillWidth: true
                    }
                    Repeater {
                        model: modelData.ships
                        Rectangle {
                            Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredHeight: 1
                            color: "#192b45"; radius: 9
                            border.color: arena.turn && arena.turn.player.user_id === modelData.user_id ? squad.accent : "transparent"
                            opacity: modelData.alive ? 1 : 0.52
                            GridLayout {
                                columns: squad.duel ? 1 : 3
                                columnSpacing: 12
                                anchors.fill: parent; anchors.margins: squad.duel ? 28 : 12
                                Ship {
                                    Layout.alignment: Qt.AlignCenter
                                    Layout.preferredWidth: squad.duel ? 200 : 84
                                    Layout.preferredHeight: squad.duel ? 125 : 54
                                    rotation: squad.own ? 0 : 180
                                    accent: squad.accent
                                }
                                ColumnLayout {
                                    Layout.fillWidth: true; spacing: 6
                                    Text {
                                        text: modelData.username + (modelData.online ? "" : " · Offline")
                                        font.bold: true; color: "white"; elide: Text.ElideRight; Layout.fillWidth: true
                                    }
                                    Rectangle {
                                        Layout.fillWidth: true; height: 7; radius: 4; color: "#091427"
                                        Rectangle { width: parent.width * modelData.hp/1000; height: parent.height; radius: 4; color: squad.accent }
                                    }
                                    Text {
                                        text: window.result ? "Sát thương  " + window.result.stats.filter(function(s){return s.user_id === modelData.user_id})[0].damage_dealt :
                                              !modelData.alive ? "Đã bị hạ" : modelData.hp + " HP" + (squad.own ? "    ·    " + modelData.guns[0].mag + " viên" : "")
                                        color: "#bed2ed"; font.pixelSize: 13
                                    }
                                }
                                Action {
                                    Layout.fillWidth: squad.duel
                                    visible: !squad.own && modelData.alive && !window.result
                                    enabled: arena.myTurn && !session.busy
                                    text: "Tấn công"; primary: true; accent: squad.accent
                                    onClicked: session.request("ATTACK", {target:modelData.user_id, indexes:[0], missiles:0})
                                }
                            }
                        }
                    }
                }
            }
        }
    }
    Text { visible: !window.result; text: "Chọn một tàu đối thủ để bắn   ·   100 sát thương mỗi lượt"; color: "#abc1df" }
    Action {
        visible: !!window.result; primary: true; text: "Về sảnh chờ"; Layout.alignment: Qt.AlignHCenter
        onClicked: { window.battle = null; window.result = null; window.feedback = "" }
    }
}
