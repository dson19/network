#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSocketNotifier>
#include <QFontDatabase>
#include <QHash>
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
        emit notice(reconnect ? message + " Reconnecting…" : message);
    }

    static QString errorMessage(const QString &cmd, int code, const QString &message) {
        if (code == RC_INVALID_CREDENTIALS) {
            if (cmd == "REGISTER") return "This username is not available.";
            return "Invalid username or password.";
        }
        static const QHash<int, QString> friendly = {
            {RC_NOT_CAPTAIN, "Only the captain can do that."},
            {RC_TEAM_NOT_FOUND, "Team not found."},
            {RC_TEAM_NAME_TAKEN, "That team name is already taken."},
            {RC_ALREADY_IN_TEAM, "You are already in a team."},
            {RC_TEAM_UNAVAILABLE, "That team is not available right now."},
            {RC_NOT_A_MEMBER, "That pilot is not in your team."},
            {RC_REQUEST_NOT_FOUND, "That request no longer exists."},
            {RC_ALREADY_PENDING, "You already have a pending request."},
            {RC_CHALLENGE_NOT_FOUND, "That challenge is no longer available."},
            {RC_SAME_TEAM, "You cannot challenge your own team."},
            {RC_INVALID_TURN, "It is not your turn."},
            {RC_NOT_ENOUGH_COIN, "Not enough coin."},
            {RC_CAPACITY_FULL, "No free slot for that item."},
            {RC_INVALID_ATTACK, "Invalid target or weapon."},
            {RC_NO_RESERVE, "No reserve ammo left."},
            {RC_HP_FULL, "HP is already full."}
        };
        return friendly.value(code, QString("%1 (%2)").arg(message).arg(code));
    }

    void handleResponse(const QJsonObject &reply) {
        deadline.stop();
        auto cmd = pending;
        pending.clear();
        int code = reply["code"].toInt();
        if (code == RC_OK) {
            if (cmd == "LOGIN") {
                name = reply["data"].toObject()["username"].toString();
                if (name.isEmpty()) return reset("Missing account information.", false);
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
            emit notice(errorMessage(cmd, code, reply["msg"].toString()));
        }
        newSecret.fill(0);
        newSecret.clear();
        emit changed();
        if (code == RC_OK) emit message(cmd, reply["data"].toObject().toVariantMap());
    }

    void receive() {
        char bytes[4096];
        int n = net_read(fd, bytes, sizeof bytes);
        if (n < 0) return reset("Lost connection to the server.");
        incoming.append(bytes, n);
        int end;
        while ((end = incoming.indexOf('\n')) >= 0) {
            if (end >= MAX_LINE_BYTES) return reset("Response too long.");
            if (end == 0 || incoming.at(end - 1) != '\r') return reset("Invalid message terminator.");
            auto reply = QJsonDocument::fromJson(incoming.left(end - 1)).object();
            incoming.remove(0, end + 1);
            if (reply["type"] == "evt") {
                if (reply["evt"] == "FORCE_LOGOUT") return reset("Your session has ended.", false);
                emit message(reply["evt"].toString(), reply["data"].toObject().toVariantMap());
                continue;
            }
            if (reply["type"] != "res" || pending.isEmpty()) return reset("Invalid response.");
            handleResponse(reply);
            if (fd < 0) return;
        }
        if (incoming.size() >= MAX_LINE_BYTES) reset("Response too long.");
    }

    void sendRequest(QString cmd, QJsonObject fields = {}) {
        if (busy()) return;
        if (fd < 0) {
            fd = net_open(address.toLatin1().constData(), port);
            if (fd < 0) return reset("Cannot connect to the server.");
            reader = new QSocketNotifier(fd, QSocketNotifier::Read, this);
            writer = new QSocketNotifier(fd, QSocketNotifier::Write, this);
            connect(reader, &QSocketNotifier::activated, this, [this] { receive(); });
            connect(writer, &QSocketNotifier::activated, this, [this] {
                if (!net_ready(fd)) return reset("Cannot connect to the server.");
                int n = net_write(fd, outgoing.constData(), outgoing.size());
                if (n < 0) return reset("Could not send the request.");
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
        connect(&deadline, &QTimer::timeout, this, [this] { reset("The server is not responding."); });
    }
    ~Session() { forgetLogin(); if (fd >= 0) net_close(fd); }
    QString pilot() const { return name; }
    QString endpoint() const { return address + ":" + QString::number(port); }
    bool busy() const { return !pending.isEmpty(); }
    static bool validPassword(const QString &password) {
        return !password.contains(QChar::Null) && proto_valid_password(password.toUtf8().constData());
    }
    Q_INVOKABLE void authenticate(bool signup, QString username, QString password) {
        if (!proto_valid_username(username.toUtf8().constData()) || username.contains(QChar::Null))
            return emit notice("Username needs 3–20 Latin letters, digits or underscores.");
        if (!validPassword(password))
            return emit notice("Use 6–64 printable ASCII characters without spaces.");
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
        if (cmd == "CHANGE_PASSWORD") {
            QString next = fields.value("new_password").toString();
            if (!validPassword(fields.value("old_password").toString()) || !validPassword(next))
                return emit notice("Use 6–64 printable ASCII characters without spaces.");
            newSecret = next.toUtf8();
        }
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
    // Scale pixel and point sizes alike on 150–200% displays.
    QCoreApplication::setAttribute(Qt::AA_EnableHighDpiScaling);
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
    QGuiApplication::setHighDpiScaleFactorRoundingPolicy(Qt::HighDpiScaleFactorRoundingPolicy::PassThrough);
#endif
    QGuiApplication app(argc, argv);
    // Bundle Noto Sans so text looks the same on every machine.
    for (auto file : {":/fonts/NotoSans-Regular.ttf", ":/fonts/NotoSans-Bold.ttf"})
        QFontDatabase::addApplicationFont(file);
    QFont font("Noto Sans");
    font.setPointSizeF(app.font().pointSizeF());
    app.setFont(font);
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
