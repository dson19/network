#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSocketNotifier>
#include <QTimer>
#include <csignal>
#include "net.h"
extern "C" {
#include "protocol.h"
}

class Session : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString pilot READ pilot NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString endpoint READ endpoint CONSTANT)
    QString address, name, pending;
    quint16 port;
    int fd = -1;
    QSocketNotifier *reader = nullptr, *writer = nullptr;
    QByteArray incoming, outgoing;
    QTimer deadline, retry;
    QString loginName;
    QByteArray loginSecret, newSecret;
    int retryDelay = 1000;
    bool resuming = false;

    void forgetLogin() {
        retry.stop();
        resuming = false;
        retryDelay = 1000;
        loginName.clear();
        loginSecret.fill(0);
        loginSecret.clear();
    }

    void reset(const QString &message, bool allowRetry = true) {
        bool reconnect = allowRetry && pending != "LOGOUT" && !loginSecret.isEmpty() &&
                         (resuming || !name.isEmpty());
        for (auto notifier : {reader, writer}) {
            if (notifier) {
                notifier->setEnabled(false);
                notifier->deleteLater();
            }
        }
        reader = writer = nullptr;
        if (fd >= 0) net_close(fd);
        fd = -1;
        deadline.stop();
        outgoing.fill(0);
        outgoing.clear();
        incoming.clear();
        name.clear();
        pending.clear();
        newSecret.fill(0);
        newSecret.clear();
        if (reconnect) {
            resuming = true;
            retry.start(retryDelay);
            retryDelay = qMin(30000, retryDelay * 2);
        } else {
            forgetLogin();
        }
        emit changed();
        emit notice(reconnect ? message + " Đang kết nối lại…" : message);
    }

    void receive() {
        char bytes[4096];
        int n = net_read(fd, bytes, sizeof bytes);
        if (n < 0) return reset("Đã mất kết nối đến máy chủ.");
        incoming.append(bytes, n);
        int end;
        while ((end = incoming.indexOf('\n')) >= 0) {
            if (end >= MAX_LINE_BYTES) return reset("Phản hồi quá dài.");
            auto reply = QJsonDocument::fromJson(incoming.left(end)).object();
            incoming.remove(0, end + 1);
            if (reply["type"] == "evt") {
                if (reply["evt"] == "FORCE_LOGOUT") return reset("Phiên đăng nhập đã kết thúc.", false);
                emit message(reply["evt"].toString(), reply["data"].toObject().toVariantMap());
                continue;
            }
            if (reply["type"] != "res" || pending.isEmpty()) return reset("Phản hồi không hợp lệ.");
            deadline.stop();
            auto cmd = pending;
            pending.clear();
            int code = reply["code"].toInt();
            if (code == RC_OK) {
                if (cmd == "LOGIN") {
                    name = reply["data"].toObject()["username"].toString();
                    if (name.isEmpty()) return reset("Thiếu thông tin phi công.", false);
                    resuming = false;
                    retryDelay = 1000;
                }
                if (cmd == "CHANGE_PASSWORD") loginSecret = newSecret;
                if (cmd == "REGISTER") emit registered();
                if (cmd == "LOGOUT") {
                    forgetLogin();
                    name.clear();
                }
            } else {
                if (cmd == "LOGIN") forgetLogin();
                emit notice(cmd == "REGISTER" && code == RC_WRONG_CREDENTIALS ? "Không thể đăng ký với tên phi công này." :
                            code == RC_WRONG_CREDENTIALS ? "Tên phi công hoặc mật khẩu không hợp lệ." :
                            QString("%1 (%2)").arg(reply["msg"].toString()).arg(code));
            }
            newSecret.fill(0);
            newSecret.clear();
            emit changed();
            if (code == RC_OK) emit message(cmd, reply["data"].toObject().toVariantMap());
        }
        if (incoming.size() >= MAX_LINE_BYTES) reset("Phản hồi quá dài.");
    }

    void sendRequest(QString cmd, QJsonObject fields = {}) {
        if (busy()) return;
        if (fd < 0) {
            fd = net_open(address.toLatin1().constData(), port);
            if (fd < 0) return reset("Không thể kết nối đến máy chủ.");
            reader = new QSocketNotifier(fd, QSocketNotifier::Read, this);
            writer = new QSocketNotifier(fd, QSocketNotifier::Write, this);
            connect(reader, &QSocketNotifier::activated, this, [this] { receive(); });
            connect(writer, &QSocketNotifier::activated, this, [this] {
                if (!net_ready(fd)) return reset("Không thể kết nối đến máy chủ.");
                int n = net_write(fd, outgoing.constData(), outgoing.size());
                if (n < 0) return reset("Không gửi được yêu cầu.");
                outgoing.remove(0, n);
                writer->setEnabled(!outgoing.isEmpty());
            });
        }
        fields["cmd"] = cmd;
        pending = cmd;
        outgoing = QJsonDocument(fields).toJson(QJsonDocument::Compact) + "\r\n";
        writer->setEnabled(true);
        deadline.start(15000);
        emit changed();
    }

public:
    Session(QString host, quint16 p) : address(host), port(p) {
        retry.setSingleShot(true);
        connect(&retry, &QTimer::timeout, this, [this] {
            sendRequest("LOGIN", {{"username", loginName}, {"password", QString::fromUtf8(loginSecret)}});
        });
        deadline.setSingleShot(true);
        connect(&deadline, &QTimer::timeout, this, [this] { reset("Máy chủ không phản hồi."); });
    }
    ~Session() { forgetLogin(); if (fd >= 0) net_close(fd); }
    QString pilot() const { return name; }
    QString endpoint() const { return address + ":" + QString::number(port); }
    bool busy() const { return !pending.isEmpty(); }
    Q_INVOKABLE void authenticate(bool signup, QString username, QString password) {
        if (!proto_valid_username(username.toUtf8().constData()) || username.contains(QChar::Null))
            return emit notice("Tên phi công cần 3–20 chữ cái Latin, chữ số hoặc dấu gạch dưới.");
        if (!proto_valid_password(password.toUtf8().constData()) || password.contains(QChar::Null))
            return emit notice("Mật khẩu cần 6–64 byte.");
        if (busy()) return;
        forgetLogin();
        if (!signup) {
            loginName = username;
            loginSecret = password.toUtf8();
        }
        sendRequest(signup ? "REGISTER" : "LOGIN", {{"username", username}, {"password", password}});
    }
    Q_INVOKABLE void request(QString cmd, QVariantMap fields) {
        if (busy() || name.isEmpty()) return;
        if (cmd == "CHANGE_PASSWORD") newSecret = fields.value("new_password").toString().toUtf8();
        sendRequest(cmd, QJsonObject::fromVariantMap(fields));
    }
    Q_INVOKABLE void logout() { sendRequest("LOGOUT"); }
signals:
    void changed();
    void message(QString kind, QVariantMap data);
    void registered();
    void notice(QString message);
};

int main(int argc, char **argv) {
    std::signal(SIGPIPE, SIG_IGN);
    QGuiApplication app(argc, argv);
    auto args = app.arguments();
    quint16 port = args.value(2, "5500").toUShort();
    if (!port || args.size() > 3) return 2;
    Session session(args.value(1, "127.0.0.1"), port);
    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("session", &session);
    engine.load(QUrl("qrc:/Main.qml"));
    return engine.rootObjects().isEmpty() ? 1 : app.exec();
}
#include "main.moc"
