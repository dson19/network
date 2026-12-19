import QtQuick 2.12
import QtQuick.Window 2.12
import QtQuick.Layouts 1.12
import QtQuick.Controls 2.5

Window {
    id: window
    width: 1080
    height: 760
    minimumWidth: 960
    minimumHeight: 700
    visible: true
    title: "Space Squadron"
    color: "#090f20"
    property bool signup: false
    property string feedback: ""
    property string feedbackKind: "info"
    property bool signedIn: session.pilot.length > 0
    property int uid: 0
    property var team: null
    property var battle: null
    property var result: null
    property bool captain: false
    property bool changing: false

    function switchMode(registering) {
        signup = registering
        password.clear()
        confirmation.clear()
        feedback = ""
    }
    // kind: "error" | "success" | "info"; thông báo mới thay thông báo cũ.
    function notify(text, kind) {
        feedback = text
        feedbackKind = kind
        toastTimer.interval = kind === "error" ? 6000 : 3000
        toastTimer.restart()
    }
    function submit() {
        Qt.inputMethod.commit()
        if (session.busy) return
        if (signup && password.text !== confirmation.text) {
            notify("Passwords do not match.", "error")
            return
        }
        session.authenticate(signup, username.text, password.text)
    }
    onSignedInChanged: {
        switchMode(false)
        team = battle = result = null
        changing = captain = false
        oldPassword.clear()
        newPassword.clear()
    }
    Component.onCompleted: {
        session.notice.connect(function(message) { window.notify(message, "error") })
        session.registered.connect(function() {
            window.switchMode(false)
            window.notify("Account created. Please sign in.", "success")
            password.forceActiveFocus()
        })
        session.message.connect(function(kind, data) {
            if (kind === "LOGIN") {
                window.uid = data.user_id
                if (!data.team_id) lobby.openTab(0)
            } else if (kind === "CHANGE_PASSWORD") {
                window.changing = false
                window.notify("Password changed.", "success")
            } else if (kind === "TEAM_UPDATE") {
                window.team = data
                for (var i=0; i<data.members.length; ++i)
                    if (data.members[i].user_id === window.uid) window.captain = data.members[i].is_captain
                lobby.openTab(0)
            } else if (kind === "KICKED" || kind === "TEAM_DELETED" || kind === "TEAM_DELETE") {
                window.team = null
                window.captain = false
                window.notify(kind === "KICKED" ? "Captain " + data.by.username + " removed you from the team." :
                              kind === "TEAM_DELETED" ? "Captain " + data.by.username + " deleted the team." : "Team deleted.",
                              kind === "TEAM_DELETE" ? "success" : "info")
                lobby.openTab(0)
            } else if (data.state) {
                window.changing = false
                window.battle = data.state
                if (kind === "MATCH_START" || kind === "MATCH_RESUME") {
                    window.result = null
                    window.notify("Match #" + data.state.match_id, "info")
                }
                if (kind === "MATCH_END") window.result = data
                if (data.action === "ATTACK")
                    window.notify(data.attacker.username + "  →  " + data.target.username + "    −" + data.damage +
                                  (data.armor_lost ? "  (armor −" + data.armor_lost + ", HP −" + data.hp_lost + ")" : " HP"), "info")
                else if (data.player && data.action) {
                    var actions = {TURN_SKIPPED:"skipped a turn", SHIP_DESTROYED:data.reason === "DISCONNECTED" ? "left the match" : "was destroyed", DISCONNECTED:"disconnected", RECONNECTED:"reconnected",
                                   PURCHASE:"bought " + data.item + " ×" + data.qty, REPAIR:"repaired +" + data.hp + " HP",
                                   RELOAD:"reloaded gun " + data.index}
                    window.notify(data.player.username + " " + (actions[data.action] || data.action), "info")
                }
            } else lobby.receive(kind, data)
        })
    }
    Canvas {
        anchors.fill: parent
        onPaint: {
            var ctx = getContext("2d")
            ctx.reset()
            var glow = ctx.createRadialGradient(width*.29,height*.5,1,width*.29,height*.5,width*.53)
            glow.addColorStop(0,"#172f52")
            glow.addColorStop(1,"#090f20")
            ctx.fillStyle = glow
            ctx.fillRect(0,0,width,height)
            for (var i=1; i<=310; i++) {
                ctx.fillStyle = i%5 ? "#364b70" : "#92accc"
                ctx.fillRect((719*i%997)*width/997,(i*i*53%991)*height/991,i%7 ? 1 : 2,1.5)
            }
        }
    }
    Item {
        visible: !window.signedIn
        anchors.fill: parent
        Item {
            width: parent.width*.53
            height: 470
            anchors.verticalCenter: parent.verticalCenter
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: 12
                width: 275; height: width; radius: width/2
                gradient: Gradient {
                    GradientStop { position: 0; color: "#388697" }
                    GradientStop { position: 0.7; color: "#162d50" }
                    GradientStop { position: 1; color: "#12213d" }
                }
            }
            Ship { anchors.horizontalCenter: parent.horizontalCenter; y: 42; width: 335; height: 210; rotation: -14 }
            Column {
                width: parent.width
                y: 290
                spacing: 4
                Text { anchors.horizontalCenter: parent.horizontalCenter; text: "SPACE"; color: "#67edce"; font.bold: true; font.letterSpacing: 9; font.pixelSize: 22 }
                Text { anchors.horizontalCenter: parent.horizontalCenter; text: "SQUADRON"; color: "white"; font.bold: true; font.pixelSize: 48 }
                Text { anchors.horizontalCenter: parent.horizontalCenter; text: "1 vs 1     /     2 vs 2     /     3 vs 3"; color: "#adc3dd"; font.pixelSize: 16 }
            }
        }
    }
    Rectangle {
        visible: !window.signedIn || window.changing
        anchors.centerIn: parent
        anchors.horizontalCenterOffset: window.signedIn ? 0 : window.width*.235
        width: 390
        height: form.implicitHeight + 64
        color: "#111d32"; radius: 16; border.color: "#293d59"
        ColumnLayout {
            id: form
            anchors.centerIn: parent
            width: parent.width - 64
            spacing: 12
            Text { text: window.changing ? "Change password" : window.signup ? "Create account" : "Sign in"; color: "white"; font.bold: true; font.pixelSize: 25; Layout.bottomMargin: 10 }
            Text { text: window.changing ? "Current password" : "Username"; color: "#adc3dd" }
            Field { id: username; visible: !window.changing; Layout.fillWidth: true; onAccepted: password.forceActiveFocus() }
            Field { id: oldPassword; visible: window.changing; Layout.fillWidth: true; echoMode: TextInput.Password; onAccepted: newPassword.forceActiveFocus() }
            Text { text: window.changing ? "New password" : "Password"; color: "#adc3dd" }
            Field { id: newPassword; visible: window.changing; Layout.fillWidth: true; echoMode: TextInput.Password }
            Field {
                id: password
                visible: !window.changing
                Layout.fillWidth: true
                echoMode: TextInput.Password
                onAccepted: window.signup ? confirmation.forceActiveFocus() : window.submit()
            }
            Text { visible: window.signup; text: "Confirm password"; color: "#adc3dd" }
            Field { id: confirmation; visible: window.signup; Layout.fillWidth: true; echoMode: TextInput.Password; onAccepted: window.submit() }
            Rectangle {
                visible: window.feedback.length > 0
                Layout.fillWidth: true
                implicitHeight: formNote.implicitHeight + 20
                radius: 7
                color: window.feedbackKind === "error" ? "#3a1620" : "#0f3330"
                border.color: window.feedbackKind === "error" ? "#ff6b7d" : "#67edce"
                Text {
                    id: formNote
                    anchors.fill: parent; anchors.margins: 10
                    verticalAlignment: Text.AlignVCenter
                    text: (window.feedbackKind === "error" ? "✕  " : "✓  ") + window.feedback
                    color: window.feedbackKind === "error" ? "#ffb3bd" : "#b8fff0"
                    wrapMode: Text.WordWrap
                }
            }
            Action {
                primary: true
                Layout.topMargin: 10
                Layout.fillWidth: true
                text: window.changing ? "Save password" : window.signup ? "Create account" : "Sign in"
                enabled: !session.busy
                onClicked: window.changing ? (Qt.inputMethod.commit(), session.request("CHANGE_PASSWORD", {old_password:oldPassword.text, new_password:newPassword.text})) : window.submit()
            }
            Action {
                Layout.fillWidth: true
                text: window.changing ? "Back" : window.signup ? "I have an account" : "Create new account"
                enabled: !session.busy
                onClicked: window.changing ? window.changing = false : window.switchMode(!window.signup)
            }
        }
    }
    RowLayout {
        visible: window.signedIn
        x: 32; y: 19; width: parent.width-64
        spacing: 14
        Ship { Layout.preferredWidth: 58; Layout.preferredHeight: 36 }
        Text { text: "SPACE SQUADRON"; color: "white"; font.letterSpacing: 2; font.bold: true; Layout.fillWidth: true }
        Text { text: session.pilot; color: "#67edce"; font.bold: true }
        Action { visible: !window.battle && !window.changing; text: "Change password"; onClicked: { window.feedback = ""; window.changing = true } }
        Action { text: "Sign out"; enabled: !session.busy; onClicked: session.logout() }
    }
    Item {
        x: 32; y: 90; width: parent.width-64; height: parent.height-150
        visible: window.signedIn && !window.changing
        Lobby { id: lobby; anchors.fill: parent; visible: !window.battle }
        Battle { anchors.fill: parent; visible: !!window.battle }
    }
    Timer {
        id: toastTimer
        // Lỗi trong form đăng nhập/đổi mật khẩu ở lại tới lần thao tác sau.
        onTriggered: if (window.signedIn && !window.changing) window.feedback = ""
    }
    onChangingChanged: { oldPassword.clear(); newPassword.clear(); if (changing) feedback = "" }
    Rectangle {
        id: toast
        property var look: ({error: ["#3a1620", "#ff6b7d", "#ffb3bd", "✕"],
                            success: ["#0f3330", "#67edce", "#b8fff0", "✓"],
                            info: ["#13284a", "#6fb4ff", "#d4e8ff", "ℹ"]})[window.feedbackKind]
        anchors.horizontalCenter: parent.horizontalCenter
        y: 70
        z: 10
        width: Math.min(toastText.implicitWidth + 48, parent.width - 160)
        height: toastText.implicitHeight + 22
        radius: 10
        color: look[0]
        border.color: look[1]
        border.width: 1.5
        opacity: window.signedIn && !window.changing && window.feedback.length > 0 ? 1 : 0
        visible: opacity > 0
        Behavior on opacity { NumberAnimation { duration: 180 } }
        Text {
            id: toastText
            anchors.centerIn: parent
            width: Math.min(implicitWidth, toast.parent.width - 208)
            text: toast.look[3] + "   " + window.feedback
            color: toast.look[2]
            font.bold: true
            wrapMode: Text.WordWrap
        }
        MouseArea { anchors.fill: parent; cursorShape: Qt.PointingHandCursor; onClicked: window.feedback = "" }
    }
    Text { anchors.right: parent.right; anchors.rightMargin: 32; y: parent.height-36; text: "TCP   " + session.endpoint; font.pixelSize: 12; color: "#8ca2bf" }
}
