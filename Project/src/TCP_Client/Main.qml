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
    title: "Phi đội không gian"
    color: "#090f20"
    property bool signup: false
    property string feedback: ""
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
    function submit() {
        if (session.busy) return
        if (signup && password.text !== confirmation.text) {
            feedback = "Mật khẩu nhập lại chưa khớp."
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
        session.notice.connect(function(message) { window.feedback = message })
        session.registered.connect(function() {
            window.switchMode(false)
            window.feedback = "Đã tạo tài khoản. Hãy đăng nhập."
            password.forceActiveFocus()
        })
        session.message.connect(function(kind, data) {
            if (kind === "LOGIN") {
                window.uid = data.user_id
                if (!data.team_id) lobby.openTab(0)
            } else if (kind === "CHANGE_PASSWORD") {
                window.changing = false
                window.feedback = "Đã đổi mật khẩu."
            } else if (kind === "TEAM_UPDATE") {
                window.team = data
                for (var i=0; i<data.members.length; ++i)
                    if (data.members[i].user_id === window.uid) window.captain = data.members[i].is_captain
                lobby.openTab(0)
            } else if (kind === "KICKED" || kind === "TEAM_DELETED" || kind === "TEAM_DELETE") {
                window.team = null
                window.captain = false
                window.feedback = kind === "KICKED" ? "Bạn đã bị đội trưởng " + data.by.username + " xóa khỏi đội." :
                                  kind === "TEAM_DELETED" ? "Đội trưởng " + data.by.username + " đã xóa đội." : "Đã xóa đội."
                lobby.openTab(0)
            } else if (data.state) {
                window.changing = false
                window.battle = data.state
                if (kind === "MATCH_START" || kind === "MATCH_RESUME") {
                    window.result = null
                    window.feedback = "Trận #" + data.state.match_id
                }
                if (kind === "MATCH_END") window.result = data
                if (data.action === "ATTACK")
                    window.feedback = data.attacker.username + "  →  " + data.target.username + "    −" + data.damage +
                                      (data.armor_lost ? "  (giáp −" + data.armor_lost + ", HP −" + data.hp_lost + ")" : " HP")
                else if (data.player && data.action) {
                    var actions = {TURN_SKIPPED:"bị bỏ lượt", SHIP_DESTROYED:"đã bị hạ", DISCONNECTED:"mất kết nối", RECONNECTED:"đã trở lại",
                                   PURCHASE:"đã mua " + data.item + " ×" + data.qty, REPAIR:"đã sửa tàu +" + data.hp + " HP",
                                   RELOAD:"đã nạp đạn khẩu " + data.index}
                    window.feedback = data.player.username + " " + (actions[data.action] || data.action)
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
                Text { anchors.horizontalCenter: parent.horizontalCenter; text: "PHI ĐỘI"; color: "#67edce"; font.bold: true; font.letterSpacing: 9; font.pixelSize: 22 }
                Text { anchors.horizontalCenter: parent.horizontalCenter; text: "KHÔNG GIAN"; color: "white"; font.bold: true; font.pixelSize: 48 }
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
            Text { text: window.changing ? "Đổi mật khẩu" : window.signup ? "Tạo tài khoản" : "Đăng nhập"; color: "white"; font.bold: true; font.pixelSize: 25; Layout.bottomMargin: 10 }
            Text { text: window.changing ? "Mật khẩu hiện tại" : "Tên phi công"; color: "#adc3dd" }
            Field { id: username; visible: !window.changing; Layout.fillWidth: true; onAccepted: password.forceActiveFocus() }
            Field { id: oldPassword; visible: window.changing; Layout.fillWidth: true; echoMode: TextInput.Password; onAccepted: newPassword.forceActiveFocus() }
            Text { text: window.changing ? "Mật khẩu mới" : "Mật khẩu"; color: "#adc3dd" }
            Field { id: newPassword; visible: window.changing; Layout.fillWidth: true; echoMode: TextInput.Password }
            Field {
                id: password
                visible: !window.changing
                Layout.fillWidth: true
                echoMode: TextInput.Password
                onAccepted: window.signup ? confirmation.forceActiveFocus() : window.submit()
            }
            Text { visible: window.signup; text: "Nhập lại mật khẩu"; color: "#adc3dd" }
            Field { id: confirmation; visible: window.signup; Layout.fillWidth: true; echoMode: TextInput.Password; onAccepted: window.submit() }
            Text { visible: !window.signedIn && text.length > 0; text: window.feedback; Layout.fillWidth: true; color: "#ffd391"; wrapMode: Text.WordWrap }
            Action {
                primary: true
                Layout.topMargin: 10
                Layout.fillWidth: true
                text: window.changing ? "Lưu mật khẩu" : window.signup ? "Tạo tài khoản" : "Đăng nhập"
                enabled: !session.busy
                onClicked: window.changing ? session.request("CHANGE_PASSWORD", {old_password:oldPassword.text, new_password:newPassword.text}) : window.submit()
            }
            Action {
                Layout.fillWidth: true
                text: window.changing ? "Quay lại" : window.signup ? "Đã có tài khoản" : "Tạo tài khoản mới"
                enabled: !session.busy
                onClicked: window.changing ? window.changing = false : window.switchMode(!window.signup)
            }
        }
    }
    onChangingChanged: { oldPassword.clear(); newPassword.clear() }
    RowLayout {
        visible: window.signedIn
        x: 32; y: 19; width: parent.width-64
        spacing: 14
        Ship { Layout.preferredWidth: 58; Layout.preferredHeight: 36 }
        Text { text: "PHI ĐỘI KHÔNG GIAN"; color: "white"; font.letterSpacing: 2; font.bold: true; Layout.fillWidth: true }
        Text { text: session.pilot; color: "#67edce"; font.bold: true }
        Action { visible: !window.battle && !window.changing; text: "Đổi mật khẩu"; onClicked: { window.feedback = ""; window.changing = true } }
        Action { text: "Đăng xuất"; enabled: !session.busy; onClicked: session.logout() }
    }
    Item {
        x: 32; y: 90; width: parent.width-64; height: parent.height-150
        visible: window.signedIn && !window.changing
        Lobby { id: lobby; anchors.fill: parent; visible: !window.battle }
        Battle { anchors.fill: parent; visible: !!window.battle }
    }
    Text { x: 32; y: parent.height-38; visible: window.signedIn; text: window.feedback; color: "#ffd391"; font.pixelSize: 15 }
    Text { anchors.right: parent.right; anchors.rightMargin: 32; y: parent.height-36; text: "TCP   " + session.endpoint; font.pixelSize: 12; color: "#8ca2bf" }
}
