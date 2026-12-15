import QtQuick 2.12
import QtQuick.Layouts 1.12
import QtQuick.Controls 2.5

RowLayout {
    id: lobby
    spacing: 20
    property int tab: 0
    property var rows: []
    property var labels: !window.team ? ["Danh sách đội"] :
                         window.captain ? ["Các đội", "Đơn xin", "Thách đấu"] : ["Các đội"]
    property var commands: !window.team ? ["TEAM_LIST"] :
                           ["TEAM_LIST", "TEAM_JOIN_LIST", "CHALLENGE_LIST"]
    property bool refresh: false
    property string asking: ""          /* "team" hoặc "member": đang chờ xác nhận xóa */
    property var askMember: null
    property var team: window.team
    onTeamChanged: asking = ""

    function openTab(index) {
        tab = index
        rows = []
        refresh = session.busy
        if (!refresh) session.request(commands[index], {})
    }
    Component.onCompleted: session.changed.connect(function() {
        if (lobby.refresh && !session.busy && window.signedIn) lobby.openTab(lobby.tab)
    })
    function receive(kind, data) {
        if (kind === commands[tab]) {
            if (kind === "CHALLENGE_LIST") {
                for (var i=0; i<data.outgoing.length; i++) data.outgoing[i].sent = true
                rows = data.incoming.concat(data.outgoing)
            } else rows = data.teams || data.requests || []
            return
        }
        var notices = {
            JOIN_REQUEST:"Có phi công xin vào đội.",
            CHALLENGE:"Có lời thách đấu mới.", CHALLENGE_CANCELLED:"Đã hủy thách đấu.",
            TEAM_JOIN_REQUEST:"Đã gửi yêu cầu vào đội.", TEAM_KICK:"Đã xóa thành viên khỏi đội.",
            CHALLENGE_SEND:"Đã gửi thách đấu.", CHALLENGE_REPLY:"Đã trả lời thách đấu.",
            TEAM_CREATE:"Đã tạo đội.", TEAM_JOIN_REPLY:"Đã xử lý yêu cầu."
        }
        if (kind.indexOf("_RESULT") >= 0)
            window.feedback = data.accepted ? "Đề nghị đã được chấp nhận." : "Đề nghị đã bị từ chối."
        else if (notices[kind]) window.feedback = notices[kind]
        if (kind === "JOIN_REQUEST" && window.captain) openTab(1)
        else if (kind.indexOf("CHALLENGE") === 0 && window.captain && !window.battle) openTab(2)
        else if (kind === "TEAM_JOIN_REPLY") openTab(tab)
    }
    Rectangle {
        Layout.preferredWidth: 300
        Layout.fillHeight: true
        radius: 14; color: "#12233d"; border.color: "#2b4261"
        ColumnLayout {
            anchors.fill: parent; anchors.margins: 22; spacing: 15
            Text { text: "PHI ĐỘI CỦA BẠN"; color: "#67edce"; font.letterSpacing: 2; font.bold: true; font.pixelSize: 12 }
            Text {
                text: window.team ? window.team.team_name : "Lập đội mới"
                textFormat: Text.PlainText
                Layout.fillWidth: true; elide: Text.ElideRight
                color: "white"; font.bold: true; font.pixelSize: 25
            }
            Ship { Layout.alignment: Qt.AlignHCenter; Layout.preferredWidth: 168; Layout.preferredHeight: 105 }
            Text {
                visible: !window.team
                text: "Tạo đội riêng hoặc xin gia nhập một đội trong danh sách."
                Layout.fillWidth: true; wrapMode: Text.WordWrap; color: "#b1c6e0"
            }
            Field { id: name; visible: !window.team; Layout.fillWidth: true; placeholderText: "Tên đội"; placeholderTextColor: "#95a9bf"; maximumLength: 30 }
            Action {
                visible: !window.team; text: "Tạo đội"; primary: true; Layout.fillWidth: true
                enabled: !session.busy && name.text.trim().length > 0
                onClicked: { session.request("TEAM_CREATE", {name:name.text.trim()}); name.clear() }
            }
            Repeater {
                model: window.team ? 3 : 0
                Rectangle {
                    property var member: window.team ? window.team.members.filter(function(m){return m.slot === index})[0] : null
                    Layout.fillWidth: true; Layout.preferredHeight: 48; radius: 7; color: "#0d192e"
                    RowLayout {
                        anchors.fill: parent; anchors.margins: 10
                        Text { text: "0" + (index+1); color: "#7088ab"; font.bold: true }
                        Text { text: member ? member.username : "Còn trống"; color: member ? "white" : "#829abd"; Layout.fillWidth: true; elide: Text.ElideRight }
                        Text { text: member && member.is_captain ? "Đội trưởng" : ""; color: "#67edce"; font.pixelSize: 11 }
                        Action {
                            visible: window.captain && !!member && !member.is_captain
                            implicitHeight: 28; text: "Xóa"
                            enabled: !session.busy && lobby.asking === ""
                            onClicked: { lobby.askMember = member; lobby.asking = "member" }
                        }
                    }
                }
            }
            Text {
                visible: lobby.asking !== ""
                text: lobby.asking === "team" ? "Xóa cả đội? Mọi thành viên sẽ rời đội." :
                      "Xóa " + (lobby.askMember ? lobby.askMember.username : "") + " khỏi đội?"
                textFormat: Text.PlainText
                color: "#ffd391"; wrapMode: Text.WordWrap; Layout.fillWidth: true
            }
            RowLayout {
                visible: lobby.asking !== ""
                Layout.fillWidth: true; spacing: 8
                Action { text: "Hủy"; Layout.fillWidth: true; onClicked: lobby.asking = "" }
                Action {
                    text: "Xác nhận xóa"; primary: true; Layout.fillWidth: true; enabled: !session.busy
                    onClicked: {
                        if (lobby.asking === "team") session.request("TEAM_DELETE", {})
                        else session.request("TEAM_KICK", {user_id:lobby.askMember.user_id})
                        lobby.asking = ""
                    }
                }
            }
            Action {
                visible: window.captain && lobby.asking === ""
                text: "Xóa đội"; Layout.fillWidth: true; enabled: !session.busy
                onClicked: lobby.asking = "team"
            }
            Item { Layout.fillHeight: true }
            Text {
                text: !window.team ? "Tối đa 3 phi công mỗi đội" : window.captain ? "Thách đấu đội có cùng số người." : "Chờ đội trưởng bắt đầu trận."
                color: "#97adcb"; font.pixelSize: 13; wrapMode: Text.WordWrap; Layout.fillWidth: true
            }
        }
    }
    ColumnLayout {
        Layout.fillWidth: true; Layout.fillHeight: true; spacing: 16
        RowLayout {
            Text { text: "Sảnh chờ"; color: "white"; font.pixelSize: 30; font.bold: true; Layout.fillWidth: true }
            Action { text: "Làm mới"; enabled: !session.busy; onClicked: lobby.openTab(lobby.tab) }
        }
        RowLayout {
            spacing: 8
            Repeater {
                model: lobby.labels
                Action { text: modelData; primary: index === lobby.tab; enabled: !session.busy; onClicked: lobby.openTab(index) }
            }
        }
        ListView {
            Layout.fillHeight: true; Layout.fillWidth: true; clip: true; spacing: 9
            model: lobby.rows
            ScrollBar.vertical: ScrollBar {}
            Text { anchors.centerIn: parent; visible: parent.count === 0; text: "Danh sách trống"; color: "#91a9ca" }
            delegate: Rectangle {
                width: ListView.view.width; height: 75; radius: 10
                color: "#121f36"; border.color: "#253954"
                property string mode: lobby.commands[lobby.tab] || ""
                property bool mine: !!window.team && window.team.team_id === modelData.team_id
                property bool challenge: mode === "CHALLENGE_LIST"
                property bool reply: mode === "TEAM_JOIN_LIST" || (challenge && !modelData.sent && !modelData.accepted)
                function answer(accept) {
                    if (mode === "TEAM_JOIN_LIST") session.request("TEAM_JOIN_REPLY", {user_id:modelData.user_id, accept:accept})
                    else session.request("CHALLENGE_REPLY", {team_id:modelData.team_id, accept:accept})
                }
                RowLayout {
                    anchors.fill: parent; anchors.margins: 15; spacing: 10
                    Rectangle {
                        width: 44; height: 44; radius: 9; color: mine ? "#1c494c" : "#233553"
                        Text { anchors.centerIn: parent; text: "#" + (modelData.team_id || modelData.user_id); color: mine ? "#67edce" : "#bbd2fa"; font.bold: true; font.pixelSize: 12 }
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        Text { text: modelData.name || modelData.team_name || modelData.username || ""; textFormat: Text.PlainText; font.bold: true; font.pixelSize: 17; color: "white"; Layout.fillWidth: true; elide: Text.ElideRight }
                        Text {
                            text: modelData.captain ? modelData.size + "/3   ·   " + modelData.captain.username + (modelData.state === "IDLE" ? "   ·   Sẵn sàng" : "   ·   Đang đấu") :
                                  challenge ? (modelData.sent ? "Đã gửi" : "Đã nhận") + (modelData.accepted ? "   ·   Đã chấp nhận" : "   ·   Chờ trả lời") :
                                  "Xin vào đội"
                            color: "#9aafce"; font.pixelSize: 13; Layout.fillWidth: true; elide: Text.ElideRight
                        }
                    }
                    Text { visible: mine; text: "Đội của bạn"; color: "#67edce" }
                    Row {
                        spacing: 6; enabled: !session.busy
                        Action {
                            visible: mode === "TEAM_LIST" && !mine && (!window.team || window.captain)
                            text: window.team ? "Thách đấu" : "Xin vào"
                            enabled: modelData.state === "IDLE" && (window.team ? modelData.size === window.team.members.length : modelData.size < 3)
                            onClicked: session.request(window.team ? "CHALLENGE_SEND" : "TEAM_JOIN_REQUEST", {team_id:modelData.team_id})
                        }
                        Action { visible: reply; text: "Từ chối"; onClicked: answer(false) }
                        Action { visible: reply; text: "Chấp nhận"; primary: true; onClicked: answer(true) }
                        Action { visible: challenge && !!modelData.sent; text: "Hủy"; onClicked: session.request("CHALLENGE_CANCEL", {team_id:modelData.team_id}) }
                        Action { visible: challenge && !!modelData.sent && !!modelData.accepted; primary: true; text: "Bắt đầu"; onClicked: session.request("CHALLENGE_START", {team_id:modelData.team_id}) }
                    }
                }
            }
        }
    }
}
