#include <QtTest/QtTest>

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSslKey>
#include <QSslServer>
#include <QSslSocket>
#include <QtEndian>

#include "cast/CastComponent.h"
#include "cast/CastDiscovery.h"
#include "cast/CastMessage.h"
#include "cast/CastSession.h"

#include "fake_cast_identity.h"

namespace
{
const QString ConnectionNs = QStringLiteral("urn:x-cast:com.google.cast.tp.connection");
const QString HeartbeatNs = QStringLiteral("urn:x-cast:com.google.cast.tp.heartbeat");
const QString ReceiverNs = QStringLiteral("urn:x-cast:com.google.cast.receiver");
const QString AppId = QStringLiteral("F007D354");

QJsonObject parse(const QString& json)
{
  return QJsonDocument::fromJson(json.toUtf8()).object();
}

QString compact(const QJsonObject& object)
{
  return QString::fromUtf8(QJsonDocument(object).toJson(QJsonDocument::Compact));
}

// ---- mDNS packet builder -------------------------------------------------

void appendName(QByteArray& out, const QString& name)
{
  for (const QString& label : name.split('.'))
  {
    QByteArray bytes = label.toUtf8();
    out.append(char(bytes.size()));
    out.append(bytes);
  }
  out.append('\0');
}

void appendU16(QByteArray& out, quint16 value)
{
  char buffer[2];
  qToBigEndian(value, buffer);
  out.append(buffer, 2);
}

void appendU32(QByteArray& out, quint32 value)
{
  char buffer[4];
  qToBigEndian(value, buffer);
  out.append(buffer, 4);
}

void appendRecord(QByteArray& out, const QString& name, quint16 type, quint32 ttl, const QByteArray& data)
{
  appendName(out, name);
  appendU16(out, type);
  appendU16(out, 0x8001); // IN, cache-flush
  appendU32(out, ttl);
  appendU16(out, quint16(data.size()));
  out.append(data);
}

QByteArray castResponse(quint32 ttl, const QString& friendlyName = QStringLiteral("Den TV"))
{
  const QString instance = QStringLiteral("Chromecast-abc123._googlecast._tcp.local");
  const QString host = QStringLiteral("abc123.local");

  QByteArray packet;
  appendU16(packet, 0);      // id
  appendU16(packet, 0x8400); // response, authoritative
  appendU16(packet, 0);      // questions
  appendU16(packet, 1);      // answers
  appendU16(packet, 0);
  appendU16(packet, 3);      // additionals

  QByteArray ptr;
  appendName(ptr, instance);
  appendRecord(packet, MdnsCastCache::ServiceName, 12, ttl, ptr);

  QByteArray srv;
  appendU16(srv, 0);
  appendU16(srv, 0);
  appendU16(srv, 8009);
  appendName(srv, host);
  appendRecord(packet, instance, 33, ttl, srv);

  QByteArray txt;
  for (const QString& entry : {QStringLiteral("id=abc123"), QStringLiteral("md=Chromecast"),
                               QStringLiteral("fn=") + friendlyName})
  {
    QByteArray bytes = entry.toUtf8();
    txt.append(char(bytes.size()));
    txt.append(bytes);
  }
  appendRecord(packet, instance, 16, ttl, txt);

  QByteArray a;
  appendU32(a, 0xC0A80132); // 192.168.1.50
  appendRecord(packet, host, 1, ttl, a);
  return packet;
}
}

// ---- fake Cast receiver ----------------------------------------------------

// Speaks enough of the Cast V2 receiver protocol to exercise CastSession:
// CONNECT, PING, GET_STATUS, LAUNCH, STOP, SET_VOLUME, and an echo app.
class FakeCastReceiver : public QObject
{
  Q_OBJECT
public:
  enum class LaunchMode { Launch, Fail };

  bool appRunning = false;
  LaunchMode launchMode = LaunchMode::Launch;
  QStringList received;          // "namespace type" for every message
  QList<QJsonObject> appMessages; // messages on the app namespace
  QString transportId = QStringLiteral("transport-1");

  bool listen()
  {
    QSslConfiguration config = QSslConfiguration::defaultConfiguration();
    config.setLocalCertificate(QSslCertificate(QByteArray(FakeReceiverCertificate)));
    config.setPrivateKey(QSslKey(QByteArray(FakeReceiverKey), QSsl::Rsa));
    config.setPeerVerifyMode(QSslSocket::VerifyNone);
    m_server.setSslConfiguration(config);
    connect(&m_server, &QSslServer::pendingConnectionAvailable, this, [this]() {
      while (QTcpSocket* socket = m_server.nextPendingConnection())
      {
        m_socket = qobject_cast<QSslSocket*>(socket);
        connect(m_socket, &QSslSocket::readyRead, this, &FakeCastReceiver::onReadyRead);
      }
    });
    return m_server.listen(QHostAddress::LocalHost);
  }

  quint16 port() const { return m_server.serverPort(); }

  void send(const QString& source, const QString& nameSpace, const QJsonObject& payload)
  {
    CastMessage message{source, QStringLiteral("sender-0"), nameSpace, compact(payload)};
    m_socket->write(message.toFrame());
  }

  void sendStatus(int requestId = 0)
  {
    QJsonArray applications;
    if (appRunning)
    {
      applications.append(QJsonObject{
        {"appId", AppId},
        {"sessionId", "session-1"},
        {"transportId", transportId},
        {"namespaces", QJsonArray{QJsonObject{{"name", CastSession::AppNamespace}}}},
      });
    }
    QJsonObject status{
      {"applications", applications},
      {"volume", QJsonObject{{"level", m_volume}, {"muted", m_muted}}},
    };
    send("receiver-0", ReceiverNs, QJsonObject{{"type", "RECEIVER_STATUS"}, {"requestId", requestId}, {"status", status}});
  }

private:
  void onReadyRead()
  {
    m_reader.append(m_socket->readAll());
    bool error = false;
    while (std::optional<QByteArray> body = m_reader.next(error))
    {
      std::optional<CastMessage> message = CastMessage::fromBody(*body);
      if (message)
        handle(*message);
    }
  }

  void handle(const CastMessage& message)
  {
    QJsonObject payload = parse(message.payload);
    const QString type = payload.value("type").toString();
    received << message.nameSpace + " " + type + " " + message.destinationId;
    const int requestId = payload.value("requestId").toInt();

    if (message.nameSpace == HeartbeatNs && type == "PING")
      send(message.destinationId, HeartbeatNs, QJsonObject{{"type", "PONG"}});
    else if (message.nameSpace == ReceiverNs && type == "GET_STATUS")
      sendStatus(requestId);
    else if (message.nameSpace == ReceiverNs && type == "LAUNCH")
    {
      if (launchMode == LaunchMode::Fail)
      {
        send("receiver-0", ReceiverNs, QJsonObject{{"type", "LAUNCH_ERROR"}, {"requestId", requestId}, {"reason", "NOT_FOUND"}});
        return;
      }
      appRunning = true;
      sendStatus(requestId);
    }
    else if (message.nameSpace == ReceiverNs && type == "STOP")
    {
      appRunning = false;
      sendStatus(requestId);
    }
    else if (message.nameSpace == ReceiverNs && type == "SET_VOLUME")
    {
      QJsonObject volume = payload.value("volume").toObject();
      if (volume.contains("level"))
        m_volume = volume.value("level").toDouble();
      if (volume.contains("muted"))
        m_muted = volume.value("muted").toBool();
      sendStatus(requestId);
    }
    else if (message.nameSpace == CastSession::AppNamespace && message.destinationId == transportId)
    {
      appMessages << payload;
      send(transportId, CastSession::AppNamespace,
           QJsonObject{{"type", "playbackstart"}, {"data", QJsonObject{{"ItemId", payload.value("command")}}}});
    }
  }

  QSslServer m_server;
  QSslSocket* m_socket = nullptr;
  CastFrameReader m_reader;
  double m_volume = 0.4;
  bool m_muted = false;
};

class TestCast : public QObject
{
  Q_OBJECT

private slots:
  void initTestCase();

  // Framing
  void testMessageRoundTrip();
  void testFrameReaderSplitsChunks();
  void testFrameReaderRejectsOversizedFrame();
  void testRejectsBinaryPayload();
  void testRejectsTruncatedBody();

  // mDNS
  void testQueryPacket();
  void testResolvesDevice();
  void testGoodbyeRemovesDevice();
  void testExpiry();
  void testMalformedPacket();
  void testIgnoresQueries();

  // Session against the fake receiver
  void testLaunchesAndRelays();
  void testJoinsRunningApp();
  void testLaunchError();
  void testAppClosedRemotely();
  void testSendBeforeConnectFails();

  // Component
  void testAppIdValidation_data();
  void testAppIdValidation();
  void testConnectUnknownDevice();

private:
  CastDevice fakeDevice(const FakeCastReceiver& receiver)
  {
    CastDevice device;
    device.id = "fake";
    device.name = "Fake TV";
    device.address = QHostAddress::LocalHost;
    device.port = receiver.port();
    return device;
  }
};

void TestCast::initTestCase()
{
  if (!QSslSocket::supportsSsl())
    QSKIP("No TLS backend available");
}

///////////////////////////////////////////////////////////////////////////////
// Framing
///////////////////////////////////////////////////////////////////////////////

void TestCast::testMessageRoundTrip()
{
  CastMessage message{"sender-0", "receiver-0", ReceiverNs, QStringLiteral("{\"type\":\"GET_STATUS\",\"x\":\"é\"}")};
  QByteArray frame = message.toFrame();
  QCOMPARE(qFromBigEndian<quint32>(frame.constData()), quint32(frame.size() - 4));

  std::optional<CastMessage> decoded = CastMessage::fromBody(frame.mid(4));
  QVERIFY(decoded);
  QCOMPARE(decoded->sourceId, message.sourceId);
  QCOMPARE(decoded->destinationId, message.destinationId);
  QCOMPARE(decoded->nameSpace, message.nameSpace);
  QCOMPARE(decoded->payload, message.payload);
}

void TestCast::testFrameReaderSplitsChunks()
{
  QByteArray stream = CastMessage{"a", "b", "ns", "one"}.toFrame() + CastMessage{"a", "b", "ns", "two"}.toFrame();
  CastFrameReader reader;
  QStringList payloads;
  bool error = false;
  for (char byte : stream)
  {
    reader.append(QByteArray(1, byte));
    while (std::optional<QByteArray> body = reader.next(error))
      payloads << CastMessage::fromBody(*body)->payload;
    QVERIFY(!error);
  }
  QCOMPARE(payloads, QStringList({"one", "two"}));
}

void TestCast::testFrameReaderRejectsOversizedFrame()
{
  QByteArray header(4, '\0');
  qToBigEndian<quint32>(CastMessage::MaxFrameSize + 1, header.data());
  CastFrameReader reader;
  reader.append(header);
  bool error = false;
  QVERIFY(!reader.next(error));
  QVERIFY(error);
}

void TestCast::testRejectsBinaryPayload()
{
  // protocol_version=0, source, destination, namespace, payload_type=BINARY, payload_binary
  QByteArray body;
  body.append(char(0x08)).append(char(0));
  body.append(char(0x12)).append(char(1)).append('a');
  body.append(char(0x1a)).append(char(1)).append('b');
  body.append(char(0x22)).append(char(2)).append("ns");
  body.append(char(0x28)).append(char(1));
  body.append(char(0x3a)).append(char(1)).append('x');
  QVERIFY(!CastMessage::fromBody(body));
}

void TestCast::testRejectsTruncatedBody()
{
  QByteArray body = CastMessage{"a", "b", "ns", "payload"}.toFrame().mid(4);
  QVERIFY(!CastMessage::fromBody(body.left(body.size() - 3)));
}

///////////////////////////////////////////////////////////////////////////////
// mDNS
///////////////////////////////////////////////////////////////////////////////

void TestCast::testQueryPacket()
{
  QByteArray query = MdnsCastCache::buildQuery(true);
  QCOMPARE(qFromBigEndian<quint16>(query.constData() + 4), quint16(1));
  QVERIFY(query.contains("\x0b_googlecast\x04_tcp\x05local"));
  QCOMPARE(qFromBigEndian<quint16>(query.constData() + query.size() - 4), quint16(12));
  QCOMPARE(qFromBigEndian<quint16>(query.constData() + query.size() - 2), quint16(0x8001));
  QCOMPARE(qFromBigEndian<quint16>(MdnsCastCache::buildQuery(false).constData() + query.size() - 2), quint16(1));
}

void TestCast::testResolvesDevice()
{
  MdnsCastCache cache;
  QVERIFY(cache.ingest(castResponse(120)));
  QList<CastDevice> devices = cache.devices();
  QCOMPARE(devices.size(), 1);
  QCOMPARE(devices[0].id, QStringLiteral("abc123"));
  QCOMPARE(devices[0].name, QStringLiteral("Den TV"));
  QCOMPARE(devices[0].model, QStringLiteral("Chromecast"));
  QCOMPARE(devices[0].address, QHostAddress("192.168.1.50"));
  QCOMPARE(devices[0].port, quint16(8009));
}

void TestCast::testGoodbyeRemovesDevice()
{
  MdnsCastCache cache;
  QVERIFY(cache.ingest(castResponse(120)));
  QVERIFY(cache.ingest(castResponse(0)));
  QVERIFY(cache.devices().isEmpty());
}

void TestCast::testExpiry()
{
  MdnsCastCache cache;
  QDateTime now = QDateTime::currentDateTimeUtc();
  QVERIFY(cache.ingest(castResponse(120), now));
  cache.expire(now.addSecs(60));
  QCOMPARE(cache.devices().size(), 1);
  cache.expire(now.addSecs(121));
  QVERIFY(cache.devices().isEmpty());
}

void TestCast::testMalformedPacket()
{
  MdnsCastCache cache;
  QByteArray packet = castResponse(120);
  QVERIFY(!cache.ingest(packet.left(packet.size() - 2)));
  QVERIFY(!cache.ingest(QByteArray(5, '\0')));

  // A compression pointer that points at itself must not loop forever.
  QByteArray loop;
  appendU16(loop, 0);
  appendU16(loop, 0x8400);
  appendU16(loop, 0);
  appendU16(loop, 1);
  appendU16(loop, 0);
  appendU16(loop, 0);
  loop.append(char(0xc0)).append(char(12));
  QVERIFY(!cache.ingest(loop));
}

void TestCast::testIgnoresQueries()
{
  MdnsCastCache cache;
  QVERIFY(cache.ingest(MdnsCastCache::buildQuery(false)));
  QVERIFY(cache.devices().isEmpty());
}

///////////////////////////////////////////////////////////////////////////////
// Session
///////////////////////////////////////////////////////////////////////////////

void TestCast::testLaunchesAndRelays()
{
  FakeCastReceiver receiver;
  QVERIFY(receiver.listen());

  CastSession session(fakeDevice(receiver), AppId);
  QSignalSpy connected(&session, &CastSession::connected);
  QSignalSpy messages(&session, &CastSession::appMessage);
  QSignalSpy volume(&session, &CastSession::volumeChanged);
  QSignalSpy ended(&session, &CastSession::ended);

  session.start();
  QVERIFY(connected.wait(10000));
  QVERIFY(session.isConnected());
  QVERIFY(receiver.received.contains(ConnectionNs + " CONNECT receiver-0"));
  QVERIFY(receiver.received.contains(ReceiverNs + " LAUNCH receiver-0"));
  QTRY_VERIFY(receiver.received.contains(ConnectionNs + " CONNECT transport-1"));
  QVERIFY(volume.size() >= 1);
  QCOMPARE(volume.first().at(0).toDouble(), 0.4);

  QVERIFY(session.sendToApp(compact(QJsonObject{{"command", "Identify"}})));
  QVERIFY(messages.wait(5000));
  QJsonObject reply = parse(messages.first().at(0).toString());
  QCOMPARE(reply.value("type").toString(), QStringLiteral("playbackstart"));
  QCOMPARE(reply.value("data").toObject().value("ItemId").toString(), QStringLiteral("Identify"));

  volume.clear();
  session.setVolume(0.75);
  QTRY_VERIFY(!volume.isEmpty());
  QCOMPARE(volume.last().at(0).toDouble(), 0.75);

  session.close(true);
  QCOMPARE(ended.size(), 1);
  QCOMPARE(ended.first().at(0).toString(), QString());
  QTRY_VERIFY(receiver.received.contains(ReceiverNs + " STOP receiver-0"));
  QTRY_VERIFY(receiver.received.contains(ConnectionNs + " CLOSE transport-1"));
  QVERIFY(!session.sendToApp("{}"));
}

void TestCast::testJoinsRunningApp()
{
  FakeCastReceiver receiver;
  receiver.appRunning = true;
  QVERIFY(receiver.listen());

  CastSession session(fakeDevice(receiver), AppId.toLower());
  QSignalSpy connected(&session, &CastSession::connected);
  session.start();
  QVERIFY(connected.wait(10000));
  for (const QString& line : receiver.received)
    QVERIFY2(!line.contains(" LAUNCH "), qPrintable(line));

  session.close(false);
  QTRY_VERIFY(receiver.received.contains(ConnectionNs + " CLOSE receiver-0"));
  QVERIFY(receiver.appRunning);
}

void TestCast::testLaunchError()
{
  FakeCastReceiver receiver;
  receiver.launchMode = FakeCastReceiver::LaunchMode::Fail;
  QVERIFY(receiver.listen());

  CastSession session(fakeDevice(receiver), AppId);
  QSignalSpy connected(&session, &CastSession::connected);
  QSignalSpy ended(&session, &CastSession::ended);
  session.start();
  QVERIFY(ended.wait(10000));
  QVERIFY(ended.first().at(0).toString().contains("NOT_FOUND"));
  QCOMPARE(connected.size(), 0);
}

void TestCast::testAppClosedRemotely()
{
  FakeCastReceiver receiver;
  QVERIFY(receiver.listen());

  CastSession session(fakeDevice(receiver), AppId);
  QSignalSpy connected(&session, &CastSession::connected);
  QSignalSpy ended(&session, &CastSession::ended);
  session.start();
  QVERIFY(connected.wait(10000));

  // Someone stopped the app from the TV remote.
  receiver.appRunning = false;
  receiver.sendStatus();
  QVERIFY(ended.wait(5000));
  QVERIFY(!ended.first().at(0).toString().isEmpty());
  QVERIFY(!session.isConnected());
}

void TestCast::testSendBeforeConnectFails()
{
  CastDevice device;
  device.address = QHostAddress::LocalHost;
  device.port = 1;
  CastSession session(device, AppId);
  QVERIFY(!session.sendToApp("{}"));
}

///////////////////////////////////////////////////////////////////////////////
// Component
///////////////////////////////////////////////////////////////////////////////

void TestCast::testAppIdValidation_data()
{
  QTest::addColumn<QString>("appId");
  QTest::addColumn<bool>("valid");
  QTest::newRow("stable") << "F007D354" << true;
  QTest::newRow("unstable") << "6F511C87" << true;
  QTest::newRow("lowercase") << "f007d354" << true;
  QTest::newRow("short") << "F007D35" << false;
  QTest::newRow("long") << "F007D3541" << false;
  QTest::newRow("non-hex") << "F007D35Z" << false;
  QTest::newRow("empty") << "" << false;
  QTest::newRow("injection") << "F007D354\"}" << false;
}

void TestCast::testAppIdValidation()
{
  QFETCH(QString, appId);
  QFETCH(bool, valid);
  QCOMPARE(CastComponent::isValidAppId(appId), valid);
}

void TestCast::testConnectUnknownDevice()
{
  CastComponent& component = CastComponent::Get();
  QVERIFY(component.componentInitialize());
  QVERIFY(!component.connectDevice("no-such-device", AppId));
  QVERIFY(!component.connectDevice("no-such-device", "bad"));
  QVERIFY(!component.sendMessage("{}"));
  QCOMPARE(component.sessionState().value("state").toString(), QStringLiteral("idle"));
}

QTEST_GUILESS_MAIN(TestCast)
#include "test_cast.moc"
