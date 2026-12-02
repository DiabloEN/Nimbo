#include "window.h"
#include <QtTest>
#include <QtWidgets>
#include <QTcpServer>
#include <QTcpSocket>

namespace {
class RestoreServer final : public QTcpServer {
public:
    RestoreServer() {
        connect(this, &QTcpServer::newConnection, this, [this] {
            while (auto* socket = nextPendingConnection()) {
                connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QTcpSocket::readyRead, socket, [this, socket, buffer = QByteArray{}]() mutable {
                    buffer += socket->readAll();
                    const auto boundary = buffer.indexOf("\r\n\r\n");
                    if (boundary < 0) return;
                    const auto header = buffer.first(boundary);
                    qsizetype size = 0;
                    for (const auto& line : header.split('\n')) {
                        if (line.toLower().startsWith("content-length:")) size = line.sliced(15).trimmed().toInt();
                    }
                    if (buffer.size() < boundary + 4 + size) return;
                    const auto path = header.split(' ').value(1);
                    if (path == "/api/join?annotations=1") {
                        joined.append(QJsonDocument::fromJson(buffer.mid(boundary + 4, size)).object());
                        joinReply = socket;
                        return;
                    }
                    if (path == "/api/profile-session") {
                        ++authRequests;
                        if (authAvailable) respond(socket, 200, {{"member", member}, {"session", "synthetic-session"}});
                        else respond(socket, 503, {{"error", "Synthetic unavailable"}});
                    } else if (path.startsWith("/api/workspace")) {
                        respond(socket, 200, {{"selfId", "synthetic-member"}, {"members", QJsonArray{member}},
                            {"name", "Fixture"}, {"channels", QJsonArray{
                                QJsonObject{{"id", "text-first"}, {"name", "First chat"}, {"kind", "text"}},
                                QJsonObject{{"id", "text-second"}, {"name", "Second chat"}, {"kind", "text"}},
                                QJsonObject{{"id", "voice-first"}, {"name", "First call"}, {"kind", "voice"}},
                                QJsonObject{{"id", "voice-second"}, {"name", "Second call"}, {"kind", "voice"}}
                            }}});
                    } else respond(socket, 200, {});
                });
            }
        });
    }

    QString origin() const { return QString("http://127.0.0.1:%1").arg(serverPort()); }
    void rejectJoin() {
        QVERIFY(joinReply);
        respond(joinReply, 403, {{"error", "Synthetic join rejected"}});
    }

    bool authAvailable = true;
    int authRequests = 0;
    QList<QJsonObject> joined;

private:
    const QJsonObject member{{"id", "synthetic-member"}, {"name", "Synthetic member"}, {"role", "member"}};
    QPointer<QTcpSocket> joinReply;

    static void respond(QTcpSocket* socket, int status, const QJsonObject& body) {
        const auto json = QJsonDocument(body).toJson(QJsonDocument::Compact);
        socket->write("HTTP/1.1 " + QByteArray::number(status) + " Fixture\r\nContent-Type: application/json\r\n"
            "Connection: close\r\nContent-Length: " + QByteArray::number(json.size()) + "\r\n\r\n" + json);
        socket->disconnectFromHost();
    }
};
} // namespace

// Reuse the production test friendship without opening a stored profile or Keychain.
class NativeDesktopTests final : public QObject {
    Q_OBJECT

    static void setProfile(DesktopWindow& window, const QString& origin) {
        window.localId = "synthetic-profile";
        window.profile = {{"name", "Fixture profile"}, {"servers", QJsonArray{
            QJsonObject{{"url", origin}, {"name", "Fixture"}, {"profileKey", "synthetic-profile-key"}}
        }}};
    }

    static QJsonObject route(const QString& origin) {
        return {{"profile", "synthetic-profile"}, {"server", origin}, {"channel", "text-second"}, {"view", "room"},
            {"voice", QJsonObject{{"room", "voice-second"}, {"muted", true}}}};
    }

private slots:
    void captureView() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        DesktopWindow window(directory.path(), true);
        const QString origin = "http://127.0.0.1:8080";
        setProfile(window, origin);
        window.pages->setCurrentIndex(1);
        window.api.server = QUrl(origin);
        window.api.token = "synthetic-session";
        window.selected = "text-second";
        window.inCall = true;
        window.activeVoice = "voice-second";
        window.callOrigin = origin;
        window.muted = true;
        window.cameraMode = 2;
        window.screenMode = 3;
        window.sharingSound = true;
        // Full equality asserts that no session, key, or active video/audio sharing is serialized.
        QCOMPARE(window.captureUpdateView(), route(origin));

        const QString otherOrigin = "http://127.0.0.1:8090";
        window.callOrigin = otherOrigin;
        auto other = route(otherOrigin);
        other["channel"] = "voice-second";
        QCOMPARE(window.captureUpdateView(), other);

        window.callOrigin = origin;
        window.api.token.clear();
        window.openLocalHome();
        QCOMPARE(window.pages->currentWidget(), window.localHome);
        auto callOnly = route(origin);
        callOnly["channel"] = "voice-second";
        QCOMPARE(window.captureUpdateView(), callOnly);

        window.leavingVoice = true;
        QVERIFY(window.captureUpdateView().isEmpty());
        window.pages->setCurrentIndex(1);
        window.api.token = "synthetic-session";
        auto withoutVoice = route(origin);
        withoutVoice.remove("voice");
        QCOMPARE(window.captureUpdateView(), withoutVoice);
    }

    void authenticationAndVoiceJoin() {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        RestoreServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        DesktopWindow window(directory.path(), true);
        setProfile(window, server.origin());
        server.authAvailable = false;
        window.restoreUpdateServer(route(server.origin()));
        QTRY_VERIFY(window.authRestoreTimer && window.authRestoreTimer->isActive());
        QCOMPARE(server.authRequests, 1);
        QVERIFY(server.joined.isEmpty());

        server.authAvailable = true;
        QTRY_COMPARE(server.joined.size(), 1);
        QCOMPARE(server.authRequests, 2);
        QCOMPARE(window.api.server, QUrl(server.origin()));
        QCOMPARE(window.selected, QString("text-second"));
        QCOMPARE(window.activeVoice, QString("voice-second"));
        QCOMPARE(window.voiceRoomName, QString("Second call"));
        QCOMPARE(server.joined.first().value("room").toString(), QString("voice-second"));
        QVERIFY(window.joining && window.joiningMuted);
        QVERIFY(window.pendingUpdateView.isEmpty());
        QVERIFY(window.authRestoreRoute.isEmpty());
        QVERIFY(!window.media && !window.cameraMode && !window.screenMode);
        QVERIFY(!QFileInfo::exists(directory.filePath("profiles.dpapi")));

        server.rejectJoin();
        QTRY_VERIFY(!window.joining);
        QVERIFY(!window.inCall && !window.joiningMuted);
        window.refresh();
        QTRY_VERIFY(!window.refreshing);
        QCOMPARE(server.joined.size(), 1);
    }

    void unsafeRestoreRoute_data() {
        QTest::addColumn<QString>("room");
        QTest::addColumn<QJsonValue>("muted");
        QTest::newRow("deleted room") << QString("voice-deleted") << QJsonValue(true);
        QTest::newRow("not a voice room") << QString("text-second") << QJsonValue(true);
        QTest::newRow("invalid mute flag") << QString("voice-second") << QJsonValue("yes");
    }

    void unsafeRestoreRoute() {
        QFETCH(QString, room);
        QFETCH(QJsonValue, muted);
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        RestoreServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost));
        DesktopWindow window(directory.path(), true);
        setProfile(window, server.origin());
        auto restartRoute = route(server.origin());
        restartRoute["voice"] = QJsonObject{{"room", room}, {"muted", muted}};
        window.restoreUpdateServer(restartRoute);
        QTRY_COMPARE(window.api.server, QUrl(server.origin()));
        QCOMPARE(window.selected, QString("text-second"));
        QVERIFY(window.pendingUpdateView.isEmpty() && window.authRestoreRoute.isEmpty());
        QVERIFY(!window.joining && !window.inCall);
        QVERIFY(server.joined.isEmpty());
    }
};

QTEST_MAIN(NativeDesktopTests)
#include "mac_update_restore_tests.moc"
