import QtQuick 2.12
import QtQuick.Layouts 1.12
import QtQuick.Controls 2.5

RowLayout {
    id: lobby
    spacing: 20
    property int tab: 0
    property var rows: []
    property int page: 0
    readonly property int pageSize: 10
    property var labels: !window.team ? ["Teams"] :
                         window.captain ? ["Teams", "Requests", "Challenges"] : ["Teams"]
    property var commands: !window.team ? ["TEAM_LIST"] :
                           ["TEAM_LIST", "TEAM_JOIN_LIST", "CHALLENGE_LIST"]
    property bool refresh: false
    property string asking: ""          /* "team" or "member": waiting for delete confirmation */
    property var askMember: null
    property var team: window.team
    onTeamChanged: asking = ""

    function openTab(index) {
        tab = index
        page = 0
        rows = []
        refresh = session.busy
        if (!refresh) session.request(commands[index], {})
    }
    Component.onCompleted: session.changed.connect(function() {
        if (lobby.refresh && !session.busy && window.signedIn) lobby.openTab(lobby.tab)
    })
    function receive(kind, data) {
        if (kind === commands[tab]) {
            // An event may already have started a fresh list request.
            if (session.busy) return
            if (kind === "CHALLENGE_LIST") {
                for (var i=0; i<data.outgoing.length; i++) data.outgoing[i].sent = true
                rows = data.incoming.concat(data.outgoing)
            } else rows = data.teams || data.requests || []
            return
        }
        var notices = {
            JOIN_REQUEST:"A pilot asked to join your team.",
            CHALLENGE:"New challenge received.", CHALLENGE_CANCELLED:"Challenge cancelled.",
            TEAM_JOIN_REQUEST:"Join request sent.", TEAM_KICK:"Member removed from the team.",
            CHALLENGE_SEND:"Challenge sent.", CHALLENGE_REPLY:"Challenge answered.",
            TEAM_CREATE:"Team created.", TEAM_JOIN_REPLY:"Request answered."
        }
        if (kind.indexOf("_RESULT") >= 0)
            window.notify(data.accepted ? "Your request was accepted." : "Your request was declined.", data.accepted ? "success" : "info")
        else if (notices[kind])
            window.notify(notices[kind], kind === "JOIN_REQUEST" || kind.indexOf("CHALLENGE") === 0 && kind !== "CHALLENGE_SEND" && kind !== "CHALLENGE_REPLY" ? "info" : "success")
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
            Text { text: "YOUR SQUADRON"; color: "#67edce"; font.letterSpacing: 2; font.bold: true; font.pixelSize: 12 }
            Text {
                text: window.team ? window.team.team_name : "New team"
                textFormat: Text.PlainText
                Layout.fillWidth: true; elide: Text.ElideRight
                color: "white"; font.bold: true; font.pixelSize: 25
            }
            Ship { Layout.alignment: Qt.AlignHCenter; Layout.preferredWidth: 168; Layout.preferredHeight: 105 }
            Text {
                visible: !window.team
                text: "Create your own team or ask to join one from the list."
                Layout.fillWidth: true; wrapMode: Text.WordWrap; color: "#b1c6e0"
            }
            Field { id: name; visible: !window.team; Layout.fillWidth: true; placeholderText: "Team name"; onAccepted: create.clicked() }
            Action {
                id: create
                visible: !window.team; text: "Create team"; primary: true; Layout.fillWidth: true
                enabled: !session.busy && name.typed.trim().length > 0
                onClicked: {
                    var team = name.value()
                    if (!team || session.busy) return
                    session.request("TEAM_CREATE", {name:team})
                    name.clear()
                }
            }
            Repeater {
                model: window.team ? 3 : 0
                Rectangle {
                    property var member: window.team ? window.team.members.filter(function(m){return m.slot === index})[0] : null
                    Layout.fillWidth: true; Layout.preferredHeight: 48; radius: 7; color: "#0d192e"
                    RowLayout {
                        anchors.fill: parent; anchors.margins: 10
                        Text { text: "0" + (index+1); color: "#7088ab"; font.bold: true }
                        Text { text: member ? member.username : "Empty slot"; color: member ? "white" : "#829abd"; Layout.fillWidth: true; elide: Text.ElideRight }
                        Text { text: member && member.is_captain ? "Captain" : ""; color: "#67edce"; font.pixelSize: 11 }
                        Action {
                            visible: window.captain && !!member && !member.is_captain
                            implicitHeight: 28; text: "Remove"
                            enabled: !session.busy && lobby.asking === ""
                            onClicked: { lobby.askMember = member; lobby.asking = "member" }
                        }
                    }
                }
            }
            Text {
                visible: lobby.asking !== ""
                text: lobby.asking === "team" ? "Delete the team? All members will leave." :
                      "Remove " + (lobby.askMember ? lobby.askMember.username : "") + " from the team?"
                textFormat: Text.PlainText
                color: "#ffd391"; wrapMode: Text.WordWrap; Layout.fillWidth: true
            }
            RowLayout {
                visible: lobby.asking !== ""
                Layout.fillWidth: true; spacing: 8
                Action { text: "Cancel"; Layout.fillWidth: true; onClicked: lobby.asking = "" }
                Action {
                    text: "Confirm"; primary: true; Layout.fillWidth: true; enabled: !session.busy
                    onClicked: {
                        if (lobby.asking === "team") session.request("TEAM_DELETE", {})
                        else session.request("TEAM_KICK", {user_id:lobby.askMember.user_id})
                        lobby.asking = ""
                    }
                }
            }
            Action {
                visible: window.captain && lobby.asking === ""
                text: "Delete team"; Layout.fillWidth: true; enabled: !session.busy
                onClicked: lobby.asking = "team"
            }
            Item { Layout.fillHeight: true }
            Text {
                text: !window.team ? "Up to 3 pilots per team" : window.captain ? "Challenge a team of the same size." : "Waiting for the captain to start a match."
                color: "#97adcb"; font.pixelSize: 13; wrapMode: Text.WordWrap; Layout.fillWidth: true
            }
        }
    }
    ColumnLayout {
        Layout.fillWidth: true; Layout.fillHeight: true; spacing: 16
        RowLayout {
            Text { text: "Lobby"; color: "white"; font.pixelSize: 30; font.bold: true; Layout.fillWidth: true }
            Action { text: "Refresh"; enabled: !session.busy; onClicked: lobby.openTab(lobby.tab) }
        }
        RowLayout {
            spacing: 8
            Repeater {
                model: lobby.labels
                Action { text: modelData; primary: index === lobby.tab; enabled: !session.busy; onClicked: lobby.openTab(index) }
            }
        }
        RowLayout {
            visible: lobby.rows.length > lobby.pageSize
            Action { text: "Previous"; enabled: lobby.page > 0; onClicked: lobby.page-- }
            Text { color: "white"; text: (lobby.page + 1) + " / " + Math.ceil(lobby.rows.length / lobby.pageSize) }
            Action { text: "Next"; enabled: (lobby.page + 1) * lobby.pageSize < lobby.rows.length; onClicked: lobby.page++ }
        }
        ListView {
            Layout.fillHeight: true; Layout.fillWidth: true; clip: true; spacing: 9
            model: lobby.rows.slice(lobby.page * lobby.pageSize, (lobby.page + 1) * lobby.pageSize)
            ScrollBar.vertical: ScrollBar {}
            Text { anchors.centerIn: parent; visible: parent.count === 0; text: "Nothing here"; color: "#91a9ca" }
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
                            text: modelData.captain ? modelData.size + "/3   ·   " + modelData.captain.username + (modelData.state === "IDLE" ? "   ·   Ready" : "   ·   In match") :
                                  challenge ? (modelData.sent ? "Sent" : "Received") + (modelData.accepted ? "   ·   Accepted" : "   ·   Waiting") :
                                  "Wants to join"
                            color: "#9aafce"; font.pixelSize: 13; Layout.fillWidth: true; elide: Text.ElideRight
                        }
                    }
                    Text { visible: mine; text: "Your team"; color: "#67edce" }
                    Row {
                        spacing: 6; enabled: !session.busy
                        Action {
                            visible: mode === "TEAM_LIST" && !mine && (!window.team || window.captain)
                            text: window.team ? "Challenge" : "Join"
                            enabled: modelData.state === "IDLE" && (window.team ? modelData.size === window.team.members.length : modelData.size < 3)
                            onClicked: session.request(window.team ? "CHALLENGE_SEND" : "TEAM_JOIN_REQUEST", {team_id:modelData.team_id})
                        }
                        Action { visible: reply; text: "Decline"; onClicked: answer(false) }
                        Action { visible: reply; text: "Accept"; primary: true; onClicked: answer(true) }
                        Action { visible: challenge && !!modelData.sent; text: "Cancel"; onClicked: session.request("CHALLENGE_CANCEL", {team_id:modelData.team_id}) }
                        Action { visible: challenge && !!modelData.sent && !!modelData.accepted; primary: true; text: "Start"; onClicked: session.request("CHALLENGE_START", {team_id:modelData.team_id}) }
                    }
                }
            }
        }
    }
}
