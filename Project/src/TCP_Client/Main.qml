import QtQuick 2.12
import QtQuick.Window 2.12
import QtQuick.Layouts 1.12

Window {
    id: window
    width: 1060
    height: 650
    minimumWidth: 760
    minimumHeight: 520
    visible: true
    title: "Phi đội không gian"
    color: "#080a0e"
    property bool signup: false
    property string feedback: ""
    property bool signedIn: session.pilot.length > 0

    function switchMode(registering) {
        signup = registering
        password.clear()
        confirmation.clear()
        feedback = ""
    }
    function submit() {
        if (session.busy) return
        feedback = ""
        if (signup && password.text !== confirmation.text) {
            feedback = "Mật khẩu nhập lại chưa khớp."
            confirmation.forceActiveFocus()
            return
        }
        session.authenticate(signup, username.text, password.text)
    }
    onSignedInChanged: switchMode(false)
    Connections {
        target: session
        function onNotice(message) { window.feedback = message }
        function onRegistered() {
            window.switchMode(false)
            window.feedback = "Đã tạo tài khoản. Hãy đăng nhập."
            password.forceActiveFocus()
        }
    }
    Canvas {
        anchors.fill: parent
        visible: !window.signedIn
        onPaint: {
            var ctx = getContext("2d")
            ctx.clearRect(0, 0, width, height)
            ctx.fillStyle = "#263443"
            for (var i = 1; i <= 52; ++i) {
                var x = (i * 719 % 997) * width / 997
                var y = (i * i * 53 % 991) * height / 991
                ctx.fillRect(x, y, 1, 1)
            }
        }
    }
    RowLayout {
        visible: !window.signedIn
        anchors.centerIn: parent
        width: parent.width * 0.8
        spacing: 40
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 16
            Text {
                text: "PHI ĐỘI\nKHÔNG GIAN"
                color: "#e7edf4"
                font.pixelSize: window.width < 900 ? 37 : 50
                font.bold: true
                lineHeight: 0.92
            }
        }
        Rectangle {
            Layout.preferredWidth: Math.min(370, window.width * 0.36)
            implicitHeight: form.implicitHeight + 48
            color: "#0e1218"
            border.color: "#202833"
            ColumnLayout {
                id: form
                anchors.centerIn: parent
                width: parent.width - 48
                spacing: 9
                Text { text: window.signup ? "ĐĂNG KÝ" : "ĐĂNG NHẬP"; color: "#e7edf4"; font.bold: true; font.letterSpacing: 2 }
                Text { text: "TÊN PHI CÔNG"; color: "#9ba8b8" }
                Field { id: username; Layout.fillWidth: true; enabled: !session.busy; onAccepted: password.forceActiveFocus() }
                Text { text: "MẬT KHẨU"; color: "#9ba8b8" }
                Field {
                    id: password
                    Layout.fillWidth: true
                    enabled: !session.busy
                    echoMode: TextInput.Password
                    onAccepted: window.signup ? confirmation.forceActiveFocus() : window.submit()
                }
                Text { visible: window.signup; text: "NHẬP LẠI MẬT KHẨU"; color: "#9ba8b8" }
                Field {
                    id: confirmation
                    visible: window.signup
                    enabled: !session.busy
                    Layout.fillWidth: true
                    echoMode: TextInput.Password
                    onAccepted: window.submit()
                }
                Text {
                    visible: text.length > 0
                    text: window.feedback
                    Layout.fillWidth: true
                    color: "#f0c17d"
                    wrapMode: Text.WordWrap
                }
                Action {
                    id: submitButton
                    primary: true
                    Layout.fillWidth: true
                    text: window.signup ? "TẠO TÀI KHOẢN" : "ĐĂNG NHẬP"
                    enabled: !session.busy
                    onClicked: window.submit()
                }
                Action {
                    Layout.fillWidth: true
                    id: modeButton
                    text: window.signup ? "QUAY LẠI ĐĂNG NHẬP" : "TẠO TÀI KHOẢN MỚI"
                    enabled: !session.busy
                    onClicked: window.switchMode(!window.signup)
                }
            }
        }
    }
    Rectangle {
        visible: window.signedIn
        width: parent.width
        height: 56
        color: "#10151b"
        RowLayout {
            anchors.fill: parent
            anchors.margins: 8
            anchors.leftMargin: 24
            Text { text: "PHI ĐỘI KHÔNG GIAN"; color: "white"; font.bold: true; Layout.fillWidth: true }
            Action { id: logoutButton; text: "THOÁT"; enabled: !session.busy; onClicked: session.logout() }
        }
    }
    Column {
        visible: window.signedIn
        anchors.centerIn: parent
        spacing: 12
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "Trang chủ"
            font.pixelSize: 32
            font.bold: true
            color: "#e7edf4"
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: "Xin chào, " + session.pilot
            font.pixelSize: 18
            color: "#a8b8c8"
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: window.feedback.length > 0
            text: window.feedback
            color: "#f0c17d"
        }
    }
    Text {
        anchors.left: parent.left
        anchors.bottom: parent.bottom
        anchors.margins: 24
        text: "SERVER  " + session.endpoint
        font.pixelSize: 11
        color: "#798899"
    }
}
