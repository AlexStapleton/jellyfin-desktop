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

QByteArray castResponse(quint32 ttl, const QString& friendlyName = QStringLiteral("Den TV"),
                        quint32 ipv4 = 0xC0A80132, quint16 port = 8009)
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
  appendU16(srv, port);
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
  appendU32(a, ipv4); // 192.168.1.50 by default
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
        m_reader = CastFrameReader();
        connections++;
        connect(m_socket, &QSslSocket::readyRead, this, &FakeCastReceiver::onReadyRead);
      }
    });
    return m_server.listen(QHostAddress::LocalHost);
  }

  quint16 port() const { return m_server.serverPort(); }

  // Drops the sender's connection without a CLOSE, as a network loss would.
  void dropConnection()
  {
    if (m_socket)
      m_socket->abort();
    m_reader = CastFrameReader();
  }

  int connections = 0;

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
  void testGoodbyeKeptOneSecond();
  void testKnownAnswers();
  void testMultipacketQuery();
  void testRefreshSchedule();
  void testLegacyAnswersKept();
  void testCoversOurQuery();

  // Session against the fake receiver
  void testLaunchesAndRelays();
  void testJoinsRunningApp();
  void testLaunchError();
  void testAppClosedRemotely();
  void testSendBeforeConnectFails();
  void testJoinOnlyDoesNotLaunch();
  void testJoinOnlyChecksSession();
  void testConnectionLossIsRecoverable();

  // Component
  void testAppIdValidation_data();
  void testAppIdValidation();
  void testConnectUnknownDevice();
  void testComponentReconnects();
  void testComponentResumes();
  void testComponentDisconnectWhileReconnecting();

private:
  // Makes the fake receiver known to the component's discovery as "abc123".
  void announce(const FakeCastReceiver& receiver)
  {
    CastComponent::Get().discovery().ingestForTesting(
      castResponse(120, QStringLiteral("Fake TV"), 0x7F000001, receiver.port()));
  }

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

void TestCast::testGoodbyeKeptOneSecond()
{
  // RFC 6762 section 10.1: a goodbye hides the device at once and the record
  // is deleted a second later; a new announcement brings it back.
  MdnsCastCache cache;
  QDateTime now = QDateTime::currentDateTimeUtc();
  QVERIFY(cache.ingest(castResponse(120), now));
  QVERIFY(cache.ingest(castResponse(0), now));
  QVERIFY(cache.devices().isEmpty());
  QVERIFY(cache.knownAnswers(now).isEmpty());
  QVERIFY(!cache.nextRefresh(QDateTime()).isValid());
  cache.expire(now.addSecs(2));
  QVERIFY(cache.ingest(castResponse(120), now.addSecs(3)));
  QCOMPARE(cache.devices().size(), 1);
}

void TestCast::testKnownAnswers()
{
  // Section 7.1: list a record only while more than half its TTL is left.
  MdnsCastCache cache;
  QDateTime now = QDateTime::currentDateTimeUtc();
  QVERIFY(cache.ingest(castResponse(120), now));
  QList<MdnsCastCache::KnownAnswer> known = cache.knownAnswers(now.addSecs(10));
  QCOMPARE(known.size(), 1);
  QCOMPARE(known[0].instance, QStringLiteral("chromecast-abc123._googlecast._tcp.local"));
  QCOMPARE(known[0].remainingTtl, quint32(110));
  QVERIFY(cache.knownAnswers(now.addSecs(61)).isEmpty());

  // The query carries it in the answer section.
  QList<QByteArray> packets = MdnsCastCache::buildQueries(false, known);
  QCOMPARE(packets.size(), 1);
  QCOMPARE(qFromBigEndian<quint16>(packets[0].constData() + 4), quint16(1));
  QCOMPARE(qFromBigEndian<quint16>(packets[0].constData() + 6), quint16(1));
  QVERIFY(packets[0].contains("chromecast-abc123"));
}

void TestCast::testMultipacketQuery()
{
  // Section 7.2: answers that do not fit continue in packets without the
  // question; every packet but the last has the TC bit.
  QList<MdnsCastCache::KnownAnswer> known;
  for (int i = 0; i < 40; i++)
    known << MdnsCastCache::KnownAnswer{QStringLiteral("Receiver-%1._googlecast._tcp.local").arg(i), 100};

  const int maxSize = 400;
  QList<QByteArray> packets = MdnsCastCache::buildQueries(true, known, maxSize);
  QVERIFY(packets.size() > 2);
  int answers = 0;
  for (int i = 0; i < packets.size(); i++)
  {
    const QByteArray& packet = packets[i];
    QVERIFY(packet.size() <= maxSize);
    const quint16 flags = qFromBigEndian<quint16>(packet.constData() + 2);
    QCOMPARE(bool(flags & 0x0200), i < packets.size() - 1);
    QCOMPARE(qFromBigEndian<quint16>(packet.constData() + 4), quint16(i == 0 ? 1 : 0));
    answers += qFromBigEndian<quint16>(packet.constData() + 6);

    // Each packet parses as a query and caches nothing (section 7.1).
    MdnsCastCache cache;
    QVERIFY(cache.ingest(packet));
    QVERIFY(cache.devices().isEmpty());
  }
  QCOMPARE(answers, 40);
  // The QU bit is on the question in the first packet.
  QVERIFY(MdnsCastCache::buildQueries(true, {}).first().endsWith(QByteArray("\x00\x0c\x80\x01", 4)));
}

void TestCast::testRefreshSchedule()
{
  // Section 5.2: refresh at 80, 85, 90 and 95 % of the TTL, plus 0-2 %.
  MdnsCastCache cache;
  QDateTime now = QDateTime::currentDateTimeUtc();
  QVERIFY(cache.ingest(castResponse(100), now));

  QDateTime first = cache.nextRefresh(QDateTime());
  QVERIFY(first >= now.addSecs(80) && first <= now.addSecs(82));
  QDateTime second = cache.nextRefresh(first);
  QVERIFY(second >= now.addSecs(85) && second <= now.addSecs(87));
  QDateTime third = cache.nextRefresh(second);
  QVERIFY(third >= now.addSecs(90) && third <= now.addSecs(92));
  QDateTime fourth = cache.nextRefresh(third);
  QVERIFY(fourth >= now.addSecs(95) && fourth <= now.addSecs(97));
  QVERIFY(!cache.nextRefresh(fourth).isValid());

  // An answer renews the record and its refresh points.
  QVERIFY(cache.ingest(castResponse(100), now.addSecs(81)));
  QVERIFY(cache.nextRefresh(now.addSecs(82)) >= now.addSecs(161));
}

void TestCast::testLegacyAnswersKept()
{
  // Answers to a one-shot query carry TTLs of at most 10 s (section 6.7);
  // they are kept long enough to be refreshed instead of dropping out.
  MdnsCastCache cache;
  QDateTime now = QDateTime::currentDateTimeUtc();
  QVERIFY(cache.ingest(castResponse(10), now, true));
  cache.expire(now.addSecs(60));
  QCOMPARE(cache.devices().size(), 1);

  MdnsCastCache multicast;
  QVERIFY(multicast.ingest(castResponse(10), now));
  multicast.expire(now.addSecs(11));
  QVERIFY(multicast.devices().isEmpty());
}

void TestCast::testCoversOurQuery()
{
  // Section 7.3: another host's QM query stands in for ours when every known
  // answer in it is one we would list too.
  MdnsCastCache cache;
  QDateTime now = QDateTime::currentDateTimeUtc();
  const MdnsCastCache::KnownAnswer ours{QStringLiteral("chromecast-abc123._googlecast._tcp.local"), 100};
  const MdnsCastCache::KnownAnswer other{QStringLiteral("other._googlecast._tcp.local"), 100};

  QVERIFY(cache.coversOurQuery(MdnsCastCache::buildQuery(false), now));
  QVERIFY(!cache.coversOurQuery(MdnsCastCache::buildQuery(true), now)); // QU
  QVERIFY(!cache.coversOurQuery(MdnsCastCache::buildQueries(false, {other}).first(), now));
  QVERIFY(!cache.coversOurQuery(castResponse(120), now)); // a response

  QVERIFY(cache.ingest(castResponse(120), now));
  QVERIFY(cache.coversOurQuery(MdnsCastCache::buildQueries(false, {ours}).first(), now));
  QVERIFY(cache.coversOurQuery(MdnsCastCache::buildQuery(false), now));
  QVERIFY(!cache.coversOurQuery(MdnsCastCache::buildQueries(false, {ours, other}).first(), now));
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
  QVERIFY(!session.isRecoverable());
}

void TestCast::testSendBeforeConnectFails()
{
  CastDevice device;
  device.address = QHostAddress::LocalHost;
  device.port = 1;
  CastSession session(device, AppId);
  QVERIFY(!session.sendToApp("{}"));
}

void TestCast::testJoinOnlyDoesNotLaunch()
{
  FakeCastReceiver receiver;
  QVERIFY(receiver.listen());

  CastSession session(fakeDevice(receiver), AppId);
  session.setJoinOnly(QStringLiteral("session-1"));
  QSignalSpy ended(&session, &CastSession::ended);
  session.start();
  QVERIFY(ended.wait(10000));
  QVERIFY(!session.isRecoverable());
  QVERIFY(!receiver.appRunning);
  for (const QString& line : receiver.received)
    QVERIFY2(!line.contains(" LAUNCH "), qPrintable(line));
}

void TestCast::testJoinOnlyChecksSession()
{
  FakeCastReceiver receiver;
  receiver.appRunning = true;
  QVERIFY(receiver.listen());

  {
    CastSession session(fakeDevice(receiver), AppId);
    session.setJoinOnly(QStringLiteral("some-other-session"));
    QSignalSpy ended(&session, &CastSession::ended);
    session.start();
    QVERIFY(ended.wait(10000));
    QVERIFY(ended.first().at(0).toString().contains("replaced"));
    QVERIFY(!session.isRecoverable());
  }

  CastSession session(fakeDevice(receiver), AppId);
  session.setJoinOnly(QStringLiteral("session-1"));
  QSignalSpy connected(&session, &CastSession::connected);
  session.start();
  QVERIFY(connected.wait(10000));
  QCOMPARE(session.sessionId(), QStringLiteral("session-1"));
}

void TestCast::testConnectionLossIsRecoverable()
{
  FakeCastReceiver receiver;
  QVERIFY(receiver.listen());

  CastSession session(fakeDevice(receiver), AppId);
  QSignalSpy connected(&session, &CastSession::connected);
  QSignalSpy ended(&session, &CastSession::ended);
  session.start();
  QVERIFY(connected.wait(10000));

  receiver.dropConnection();
  QVERIFY(ended.wait(5000));
  QVERIFY(session.isRecoverable());
  QVERIFY(session.wasConnected());
  QCOMPARE(session.sessionId(), QStringLiteral("session-1"));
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

void TestCast::testComponentReconnects()
{
  FakeCastReceiver receiver;
  QVERIFY(receiver.listen());
  announce(receiver);

  CastComponent& component = CastComponent::Get();
  QSignalSpy states(&component, &CastComponent::sessionStateChanged);
  QVERIFY(component.connectDevice("abc123", AppId));
  QTRY_COMPARE_WITH_TIMEOUT(component.sessionState().value("state").toString(), QStringLiteral("connected"), 10000);
  QCOMPARE(component.sessionState().value("sessionId").toString(), QStringLiteral("session-1"));

  // The network drops: the component rejoins the same session, without
  // launching the app again.
  states.clear();
  receiver.received.clear();
  receiver.dropConnection();
  QTRY_VERIFY_WITH_TIMEOUT(!states.isEmpty(), 5000);
  QCOMPARE(states.first().at(0).toString(), QStringLiteral("reconnecting"));
  QTRY_COMPARE_WITH_TIMEOUT(component.sessionState().value("state").toString(), QStringLiteral("connected"), 15000);
  QCOMPARE(receiver.connections, 2);
  for (const QString& line : receiver.received)
    QVERIFY2(!line.contains(" LAUNCH "), qPrintable(line));
  QVERIFY(component.sendMessage(compact(QJsonObject{{"command", "Identify"}})));

  component.endSession(false);
  QCOMPARE(component.sessionState().value("state").toString(), QStringLiteral("idle"));
}

void TestCast::testComponentResumes()
{
  FakeCastReceiver receiver;
  receiver.appRunning = true;
  QVERIFY(receiver.listen());
  announce(receiver);

  CastComponent& component = CastComponent::Get();
  QVERIFY(!component.resumeSession("abc123", "bad", "session-1"));
  QVERIFY(component.resumeSession("abc123", AppId, "session-1"));
  QVERIFY(!component.resumeSession("abc123", AppId, "session-1")); // already busy
  QTRY_COMPARE_WITH_TIMEOUT(component.sessionState().value("state").toString(), QStringLiteral("connected"), 15000);
  for (const QString& line : receiver.received)
    QVERIFY2(!line.contains(" LAUNCH "), qPrintable(line));
  component.endSession(false);

  // A session that has ended is not resumed, and nothing is launched.
  receiver.appRunning = false;
  receiver.received.clear();
  QSignalSpy states(&component, &CastComponent::sessionStateChanged);
  QVERIFY(component.resumeSession("abc123", AppId, "session-1"));
  QTRY_COMPARE_WITH_TIMEOUT(component.sessionState().value("state").toString(), QStringLiteral("idle"), 15000);
  QVERIFY(!states.last().at(3).toString().isEmpty());
  for (const QString& line : receiver.received)
    QVERIFY2(!line.contains(" LAUNCH "), qPrintable(line));
}

void TestCast::testComponentDisconnectWhileReconnecting()
{
  FakeCastReceiver receiver;
  QVERIFY(receiver.listen());
  announce(receiver);

  CastComponent& component = CastComponent::Get();
  QVERIFY(component.connectDevice("abc123", AppId));
  QTRY_COMPARE_WITH_TIMEOUT(component.sessionState().value("state").toString(), QStringLiteral("connected"), 10000);

  // The receiver goes away for good; the user disconnects while Desktop is
  // still trying to reach it.
  receiver.dropConnection();
  QTRY_COMPARE_WITH_TIMEOUT(component.sessionState().value("state").toString(), QStringLiteral("reconnecting"), 5000);
  QSignalSpy states(&component, &CastComponent::sessionStateChanged);
  component.endSession(true);
  QCOMPARE(component.sessionState().value("state").toString(), QStringLiteral("idle"));
  QCOMPARE(states.size(), 1);
  QCOMPARE(states.first().at(3).toString(), QString());
  QTest::qWait(2500); // no further attempts
  QCOMPARE(component.sessionState().value("state").toString(), QStringLiteral("idle"));
}

QTEST_GUILESS_MAIN(TestCast)
#include "test_cast.moc"
