import QtQuick 2.12
import QtQuick.Layouts 1.12

ColumnLayout {
    id: arena
    spacing: 12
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
    property var me: {
        if (window.battle)
            for (var i=0; i<2; i++) {
                var found = window.battle.teams[i].ships.filter(function(s){return s.user_id === window.uid})
                if (found.length) return found[0]
            }
        return null
    }
    readonly property var blank: ({guns:[null, null, null, null], armor:[], hp:1000, coin:0, missiles:0,
                                   ammo_boxes:0, power_packs:0, alive:false})
    property var picked: [0]            /* chỗ pháo được chọn: [0] hoặc một số chỗ trong 1-3 */
    property int rockets: 0
    property int expected: (picked.length && picked[0] === 0 ? 50 : picked.length * 100) + rockets * 800
    /* Trận mới: chọn lại pháo tự động, bỏ lựa chọn của trận trước. */
    property int matchId: window.battle ? window.battle.match_id : 0
    onMatchIdChanged: { picked = [0]; rockets = 0 }
    onMeChanged: {
        if (!me) return
        picked = picked.filter(function(i){ return !!me.guns[i] })
        rockets = Math.min(rockets, me.missiles)
    }
    function toggle(slot) {
        var list = slot === 0 ? [] : picked.filter(function(i){ return i > 0 && i !== slot })
        if (slot === 0 ? picked.indexOf(0) < 0 : picked.indexOf(slot) < 0) list.push(slot)
        picked = list
    }
    Timer { interval: 250; running: !!arena.turn; repeat: true; onTriggered: arena.now = Date.now() }
    RowLayout {
        Text {
            text: window.result ? (window.result.winner_team_id === arena.ownId ? "Victory" : "Defeat") :
                  !arena.turn ? "Waiting for a turn" : arena.myTurn ? "Your turn" : arena.turn.player.username + "'s turn"
            color: "white"; font.bold: true; font.pixelSize: 26; Layout.fillWidth: true
        }
        Text {
            text: window.result ? window.result.turns + " turns   ·   " + (window.result.reason === "FORFEIT" ? "Forfeit" : "All ships destroyed") :
                  arena.turn ? Math.min(30, Math.max(0, Math.ceil((arena.turn.deadline_ms - arena.now)/1000))) + " s" : ""
            color: "#ffd391"; font.pixelSize: 22; font.bold: true
        }
    }
    RowLayout {
        spacing: 18
        Layout.fillHeight: true
        Repeater {
            // Đội mình luôn ở bên trái.
            model: !window.battle ? [] : window.battle.teams[1].team_id === arena.ownId ?
                   [window.battle.teams[1], window.battle.teams[0]] : window.battle.teams
            Rectangle {
                id: squad
                Layout.fillWidth: true; Layout.preferredWidth: 1; Layout.fillHeight: true
                property bool duel: modelData.ships.length === 1
                property bool own: modelData.team_id === arena.ownId
                property color accent: own ? "#67edce" : "#ff957e"
                color: "#101c31"; border.color: "#293d59"; radius: 14
                ColumnLayout {
                    anchors.fill: parent; anchors.margins: 14; spacing: 8
                    Text {
                        text: (squad.own ? "YOUR TEAM    /    " : "OPPONENT    /    ") + modelData.name
                        textFormat: Text.PlainText
                        color: squad.accent; font.bold: true; font.pixelSize: 16; elide: Text.ElideRight; Layout.fillWidth: true
                    }
                    Repeater {
                        model: modelData.ships
                        ShipCard {
                            Layout.fillWidth: true; Layout.fillHeight: true; Layout.preferredHeight: 1
                            ship: modelData
                            own: squad.own
                            duel: squad.duel
                            accent: squad.accent
                            onTurn: !!arena.turn && arena.turn.player.user_id === modelData.user_id
                            showAttack: !squad.own && !window.result
                            canAttack: arena.myTurn && !session.busy && (arena.picked.length > 0 || arena.rockets > 0)
                            damage: window.result ? String(window.result.stats.filter(function(s){return s.user_id === modelData.user_id})[0].damage_dealt) : ""
                            onAttack: session.request("ATTACK", {target:modelData.user_id, indexes:arena.picked, missiles:arena.rockets})
                        }
                    }
                }
            }
        }
    }
    RowLayout {
        visible: !window.result && !!arena.me && arena.me.alive
        Layout.fillHeight: false
        spacing: 18
        Shop { Layout.fillWidth: true; Layout.preferredWidth: 3; ship: arena.me ? arena.me : arena.blank; myTurn: arena.myTurn }
        Rectangle {
            Layout.fillWidth: true; Layout.preferredWidth: 2; Layout.fillHeight: true
            implicitHeight: 1
            color: "#101c31"; border.color: "#293d59"; radius: 14
            ColumnLayout {
                anchors.fill: parent; anchors.margins: 14; spacing: 8
                Text { text: "ATTACK WITH"; color: "#67edce"; font.letterSpacing: 2; font.bold: true; font.pixelSize: 12 }
                Flow {
                    Layout.fillWidth: true; spacing: 6
                    Repeater {
                        model: 4
                        Action {
                            visible: !!arena.me && !!arena.me.guns[index]
                            implicitHeight: 32
                            text: index === 0 ? "Auto gun" : "Laser " + index
                            primary: arena.picked.indexOf(index) >= 0
                            onClicked: arena.toggle(index)
                        }
                    }
                }
                RowLayout {
                    spacing: 6
                    Text { text: "Missiles"; color: "#bed2ed" }
                    Action { implicitHeight: 28; implicitWidth: 34; text: "−"; enabled: arena.rockets > 0; onClicked: arena.rockets-- }
                    Text { text: arena.rockets + " / " + (arena.me ? arena.me.missiles : 0); color: "white"; font.bold: true }
                    Action { implicitHeight: 28; implicitWidth: 34; text: "+"; enabled: !!arena.me && arena.rockets < arena.me.missiles; onClicked: arena.rockets++ }
                }
                Text {
                    text: "Expected damage  " + arena.expected + "   ·   pick one gun type (or none) and missiles"
                    color: "#abc1df"; font.pixelSize: 12; wrapMode: Text.WordWrap; Layout.fillWidth: true
                }
                Item { Layout.fillHeight: true }
            }
        }
    }
    Action {
        visible: !!window.result; primary: true; text: "Back to lobby"; Layout.alignment: Qt.AlignHCenter
        onClicked: { window.battle = null; window.result = null; window.feedback = "" }
    }
}
