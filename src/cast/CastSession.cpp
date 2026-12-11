#include "CastSession.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QLoggingCategory>
#include <QSslConfiguration>

Q_LOGGING_CATEGORY(castSession, "jellyfin.cast.session")

namespace
{
const QString SenderId = QStringLiteral("sender-0");
const QString ReceiverId = QStringLiteral("receiver-0");
const QString ConnectionNs = QStringLiteral("urn:x-cast:com.google.cast.tp.connection");
const QString HeartbeatNs = QStringLiteral("urn:x-cast:com.google.cast.tp.heartbeat");
const QString ReceiverNs = QStringLiteral("urn:x-cast:com.google.cast.receiver");

constexpr int HeartbeatMs = 5000;
constexpr int LivenessMs = 30000;
constexpr int StartTimeoutMs = 30000;
// While the app is up but has not registered its namespace yet.
constexpr int StatusPollMs = 1000;

// The same sender description that PyChromecast sends; receivers accept it and
// the Jellyfin receiver launched with it in field testing.
QJsonObject connectPayload()
{
  QJsonObject senderInfo{
    {"sdkType", 2},
    {"version", "15.605.1.3"},
    {"browserVersion", "44.0.2403.30"},
    {"platform", 4},
    {"systemVersion", "Macintosh; Intel Mac OS X10_10_3"},
    {"connectionType", 1},
  };
  return QJsonObject{
    {"type", "CONNECT"},
    {"origin", QJsonObject()},
    {"userAgent", "JellyfinDesktop"},
    {"senderInfo", senderInfo},
  };
}

bool hasAppNamespace(const QJsonArray& namespaces)
{
  for (const QJsonValue& value : namespaces)
  {
    if (value.toObject().value("name").toString() == CastSession::AppNamespace)
      return true;
  }
  return false;
}
}

const QString CastSession::AppNamespace = QStringLiteral("urn:x-cast:com.connectsdk");

CastSession::CastSession(const CastDevice& device, const QString& appId, QObject* parent)
  : QObject(parent), m_device(device), m_appId(appId)
{
  // Cast devices present certificates signed by Google's device CA, which is
  // not a web PKI root. Every Cast sender connects without verification.
  QSslConfiguration config = m_socket.sslConfiguration();
  config.setPeerVerifyMode(QSslSocket::VerifyNone);
  m_socket.setSslConfiguration(config);

  connect(&m_socket, &QSslSocket::encrypted, this, &CastSession::onEncrypted);
  connect(&m_socket, &QSslSocket::readyRead, this, &CastSession::onReadyRead);
  connect(&m_socket, &QSslSocket::disconnected, this, [this]() {
    finish(QStringLiteral("connection closed"), true);
  });
  connect(&m_socket, &QSslSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
    finish(m_socket.errorString(), true);
  });

  m_heartbeat.setInterval(HeartbeatMs);
  connect(&m_heartbeat, &QTimer::timeout, this, [this]() {
    send(ReceiverId, HeartbeatNs, QJsonObject{{"type", "PING"}});
  });

  m_liveness.setSingleShot(true);
  m_liveness.setInterval(LivenessMs);
  connect(&m_liveness, &QTimer::timeout, this, [this]() {
    finish(QStringLiteral("the receiver stopped responding"), true);
  });

  // Some receivers list the app before it has registered its message
  // namespace; messages sent before then are dropped. Ask again until it is
  // there (the start timeout bounds this).
  m_statusPoll.setInterval(StatusPollMs);
  connect(&m_statusPoll, &QTimer::timeout, this, [this]() {
    send(ReceiverId, ReceiverNs, QJsonObject{{"type", "GET_STATUS"}});
  });

  m_startTimeout.setSingleShot(true);
  m_startTimeout.setInterval(StartTimeoutMs);
  connect(&m_startTimeout, &QTimer::timeout, this, [this]() {
    // While rejoining, the receiver may simply be unreachable for now.
    finish(QStringLiteral("the receiver app did not start"), m_joinOnly);
  });
}

void CastSession::setJoinOnly(const QString& sessionId)
{
  m_joinOnly = true;
  m_expectedSessionId = sessionId;
}

CastSession::~CastSession()
{
  m_finished = true; // no signals from a destructor
  m_socket.abort();
}

void CastSession::start()
{
  qCInfo(castSession) << "Connecting to cast device" << m_device.name;
  m_startTimeout.start();
  m_socket.connectToHostEncrypted(m_device.address.toString(), m_device.port);
}

void CastSession::onEncrypted()
{
  send(ReceiverId, ConnectionNs, connectPayload());
  send(ReceiverId, ReceiverNs, QJsonObject{{"type", "GET_STATUS"}});
  m_heartbeat.start();
  m_liveness.start();
}

void CastSession::onReadyRead()
{
  m_reader.append(m_socket.readAll());
  while (!m_finished)
  {
    bool error = false;
    std::optional<QByteArray> body = m_reader.next(error);
    if (error)
    {
      finish(QStringLiteral("the receiver sent an oversized message"));
      return;
    }
    if (!body)
      return;

    std::optional<CastMessage> message = CastMessage::fromBody(*body);
    if (!message)
    {
      qCDebug(castSession) << "Ignoring a cast message that could not be decoded";
      continue;
    }
    m_liveness.start();
    handle(*message);
  }
}

void CastSession::handle(const CastMessage& message)
{
  if (message.nameSpace == AppNamespace)
  {
    if (m_appConnected && message.sourceId == m_transportId)
      emit appMessage(message.payload);
    return;
  }

  QJsonObject payload = QJsonDocument::fromJson(message.payload.toUtf8()).object();
  QString type = payload.value("type").toString();

  if (message.nameSpace == HeartbeatNs)
  {
    if (type == "PING")
      send(message.sourceId, HeartbeatNs, QJsonObject{{"type", "PONG"}});
    return;
  }

  if (message.nameSpace == ConnectionNs)
  {
    if (type == "CLOSE")
    {
      // The platform closing our connection does not mean the app stopped.
      if (message.sourceId == ReceiverId)
        finish(QStringLiteral("the receiver closed the connection"), true);
      else if (!m_transportId.isEmpty() && message.sourceId == m_transportId)
        finish(QStringLiteral("the receiver app closed"));
    }
    return;
  }

  if (message.nameSpace == ReceiverNs)
  {
    if (type == "RECEIVER_STATUS")
      handleReceiverStatus(payload.value("status").toObject());
    else if (type == "LAUNCH_ERROR")
      finish(QStringLiteral("the receiver could not launch the app (%1)")
               .arg(payload.value("reason").toString(QStringLiteral("unknown reason"))));
    else if (type == "INVALID_REQUEST")
      finish(QStringLiteral("the receiver rejected a request (%1)")
               .arg(payload.value("reason").toString(QStringLiteral("unknown reason"))));
  }
}

void CastSession::handleReceiverStatus(const QJsonObject& status)
{
  QJsonObject volume = status.value("volume").toObject();
  if (volume.contains("level"))
    emit volumeChanged(volume.value("level").toDouble(), volume.value("muted").toBool());

  QJsonObject app;
  const QJsonArray applications = status.value("applications").toArray();
  for (const QJsonValue& value : applications)
  {
    QJsonObject candidate = value.toObject();
    if (candidate.value("appId").toString().compare(m_appId, Qt::CaseInsensitive) == 0)
    {
      app = candidate;
      break;
    }
  }

  if (app.isEmpty())
  {
    if (m_appConnected)
    {
      finish(QStringLiteral("the receiver app closed"));
      return;
    }
    if (m_joinOnly)
    {
      finish(QStringLiteral("the cast session is no longer running"));
      return;
    }
    if (!m_launchRequested)
    {
      m_launchRequested = true;
      qCInfo(castSession) << "Launching receiver app" << m_appId;
      send(ReceiverId, ReceiverNs, QJsonObject{{"type", "LAUNCH"}, {"appId", m_appId}});
    }
    return;
  }

  QString transportId = app.value("transportId").toString();
  if (transportId.isEmpty())
    return;

  if (m_appConnected && transportId != m_transportId)
  {
    // Another sender relaunched the app; this session's channel is gone.
    finish(QStringLiteral("the receiver app was restarted by another sender"));
    return;
  }

  const QString sessionId = app.value("sessionId").toString();
  if (!m_appConnected && m_joinOnly && !m_expectedSessionId.isEmpty() && sessionId != m_expectedSessionId)
  {
    finish(QStringLiteral("the cast session was replaced by a new one"));
    return;
  }

  m_sessionId = sessionId;
  if (!m_appConnected)
  {
    if (transportId != m_transportId)
    {
      // Connect to the transport right away; the receiver app may need the
      // virtual connection before it reports itself ready.
      m_transportId = transportId;
      send(m_transportId, ConnectionNs, connectPayload());
    }

    // Wait until the app lists our namespace. A receiver that does not report
    // namespaces at all is taken as ready.
    if (app.contains("namespaces") && !hasAppNamespace(app.value("namespaces").toArray()))
    {
      if (!m_statusPoll.isActive())
      {
        qCInfo(castSession) << "Waiting for the receiver app to become ready";
        m_statusPoll.start();
      }
      return;
    }

    m_statusPoll.stop();
    m_appConnected = true;
    m_everConnected = true;
    m_startTimeout.stop();
    qCInfo(castSession) << "Connected to receiver app on" << m_device.name;
    emit connected();
  }
}

bool CastSession::sendToApp(const QString& payload)
{
  if (!m_appConnected || m_finished)
    return false;

  CastMessage message{SenderId, m_transportId, AppNamespace, payload};
  QByteArray frame = message.toFrame();
  if (frame.size() > CastMessage::MaxFrameSize)
  {
    qCWarning(castSession) << "Not sending a cast message of" << frame.size() << "bytes";
    return false;
  }
  m_socket.write(frame);
  return true;
}

void CastSession::setVolume(double level)
{
  level = qBound(0.0, level, 1.0);
  send(ReceiverId, ReceiverNs, QJsonObject{{"type", "SET_VOLUME"}, {"volume", QJsonObject{{"level", level}}}});
}

void CastSession::setMuted(bool muted)
{
  send(ReceiverId, ReceiverNs, QJsonObject{{"type", "SET_VOLUME"}, {"volume", QJsonObject{{"muted", muted}}}});
}

void CastSession::close(bool stopApp)
{
  if (m_finished)
    return;

  if (m_socket.isEncrypted())
  {
    if (stopApp && !m_sessionId.isEmpty())
      send(ReceiverId, ReceiverNs, QJsonObject{{"type", "STOP"}, {"sessionId", m_sessionId}});
    if (!m_transportId.isEmpty())
      send(m_transportId, ConnectionNs, QJsonObject{{"type", "CLOSE"}});
    send(ReceiverId, ConnectionNs, QJsonObject{{"type", "CLOSE"}});
    m_socket.flush();
  }
  finish(QString());
}

void CastSession::send(const QString& destination, const QString& nameSpace, const QJsonObject& payload)
{
  if (m_finished || !m_socket.isEncrypted())
    return;

  QJsonObject body = payload;
  if (nameSpace == ReceiverNs)
    body.insert("requestId", ++m_requestId);

  CastMessage message{SenderId, destination, nameSpace,
                      QString::fromUtf8(QJsonDocument(body).toJson(QJsonDocument::Compact))};
  QByteArray frame = message.toFrame();
  if (frame.size() <= CastMessage::MaxFrameSize)
    m_socket.write(frame);
}

void CastSession::finish(const QString& error, bool recoverable)
{
  if (m_finished)
    return;
  m_finished = true;
  m_recoverable = recoverable && !error.isEmpty();
  m_appConnected = false;
  m_heartbeat.stop();
  m_liveness.stop();
  m_startTimeout.stop();
  m_statusPoll.stop();
  if (error.isEmpty())
    qCInfo(castSession) << "Cast session closed";
  else
    qCWarning(castSession) << "Cast session ended:" << error;
  m_socket.disconnectFromHost();
  emit ended(error);
}
