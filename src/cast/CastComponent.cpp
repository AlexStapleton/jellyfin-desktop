#include "CastComponent.h"
#include "CastSession.h"

#include <QJsonDocument>
#include <QLoggingCategory>
#include <QRegularExpression>

Q_LOGGING_CATEGORY(castComponent, "jellyfin.cast")

namespace
{
QVariantMap deviceToVariant(const CastDevice& device)
{
  // The address stays native: the web client has no use for it.
  return QVariantMap{
    {"id", device.id},
    {"name", device.name},
    {"model", device.model},
  };
}
}

CastComponent::CastComponent(QObject* parent) : ComponentBase(parent)
{
  m_reconnectTimer.setSingleShot(true);
  connect(&m_reconnectTimer, &QTimer::timeout, this, &CastComponent::tryReconnect);

  m_stableTimer.setSingleShot(true);
  connect(&m_stableTimer, &QTimer::timeout, this, [this]() {
    // The rejoined connection held: a later loss starts a new window.
    if (m_session && m_session->isConnected())
      stopReconnecting();
  });
}

bool CastComponent::componentInitialize()
{
  connect(&m_discovery, &CastDiscovery::devicesChanged, this, [this]() {
    emit devicesChanged(devices());
  });
  return true;
}

void CastComponent::startDiscovery()
{
  if (!m_discovery.isRunning())
    m_discovery.start();
  else
    m_discovery.refresh();
}

void CastComponent::stopDiscovery()
{
  m_discovery.stop();
}

void CastComponent::refresh()
{
  if (m_discovery.isRunning())
    m_discovery.refresh();
  else
    m_discovery.start();
}

QVariantList CastComponent::devices() const
{
  QVariantList list;
  for (const CastDevice& device : m_discovery.devices())
    list.append(deviceToVariant(device));
  return list;
}

bool CastComponent::isValidAppId(const QString& appId)
{
  static const QRegularExpression pattern(QStringLiteral("^[0-9A-Fa-f]{8}$"));
  return pattern.match(appId).hasMatch();
}

void CastComponent::dropSession()
{
  if (!m_session)
    return;
  // Drop the old session quietly. The app on the receiver keeps running, as
  // with the Chrome sender.
  CastSession* old = m_session;
  m_session = nullptr;
  old->disconnect(this);
  old->close(false);
  old->deleteLater();
}

CastSession* CastComponent::startSession(const CastDevice& device, const QString& appId, bool joinOnly,
                                         const QString& sessionId)
{
  dropSession();

  auto* session = new CastSession(device, appId.toUpper(), this);
  if (joinOnly)
    session->setJoinOnly(sessionId);
  m_session = session;

  connect(session, &CastSession::connected, this, [this, session, joinOnly]() {
    if (session != m_session)
      return;
    if (m_reconnectDeadline.isValid() && !m_resuming)
    {
      // Rejoined after a loss. Keep the give-up deadline until the connection
      // has held for a while, so a receiver that drops right after every
      // rejoin is not retried forever.
      m_reconnectTimer.stop();
      m_stableTimer.start(m_stableMs);
    }
    else
      stopReconnecting();
    m_resuming = false;
    // Rejoining after a loss keeps what is known about the same app session.
    const bool launched = session->wasLaunched() ||
                          (m_target.launched && m_target.sessionId == session->sessionId());
    m_target = Target{session->device().id, session->device().name, session->appId(), session->sessionId(), launched};
    qCInfo(castComponent) << "Cast session connected" << (joinOnly ? "(rejoined)" : "");
    setState(QStringLiteral("connected"));
  });
  connect(session, &CastSession::appMessage, this, [this, session](const QString& json) {
    if (session == m_session)
      emit messageReceived(json);
  });
  connect(session, &CastSession::volumeChanged, this, [this, session](double level, bool muted) {
    if (session == m_session)
      emit receiverVolumeChanged(level, muted);
  });
  connect(session, &CastSession::ended, this, [this, session](const QString& error) {
    if (session == m_session)
      onSessionEnded(session, error);
  });

  session->start();
  return session;
}

void CastComponent::onSessionEnded(CastSession* session, const QString& error)
{
  m_session = nullptr;
  session->deleteLater();
  m_stableTimer.stop();
  if (!session->sessionId().isEmpty())
    m_target.sessionId = session->sessionId();

  // A lost connection, or a failed rejoin attempt: keep trying while the
  // receiver may just be out of reach. A rejoin that drops again before it
  // has held for ReconnectStableMs stays in the window of the first loss.
  const QDateTime now = QDateTime::currentDateTimeUtc();
  const bool retrying = m_reconnectDeadline.isValid() || m_resuming;
  if (session->isRecoverable() && (retrying || session->wasConnected()))
  {
    if (!m_reconnectDeadline.isValid())
    {
      m_reconnectDeadline = now.addMSecs(m_giveUpMs);
      m_reconnectDelayMs = 0;
    }
    if (now < m_reconnectDeadline)
    {
      if (session->wasConnected())
      {
        // An implicit disconnect: the TV may still be playing. Rejoin it.
        qCWarning(castComponent) << "Lost the cast connection, reconnecting:" << error;
        m_target = Target{session->device().id, session->device().name, session->appId(), session->sessionId(),
                          m_target.launched};
        m_state = QStringLiteral("reconnecting");
        emit sessionStateChanged(m_state, m_target.deviceId, m_target.deviceName, error);
        m_discovery.refresh();
      }
      scheduleReconnect();
      return;
    }
  }

  stopReconnecting();
  m_resuming = false;
  const Target target = m_target;
  m_target = Target();
  m_state = QStringLiteral("idle");
  emit sessionStateChanged(m_state, target.deviceId.isEmpty() ? session->device().id : target.deviceId,
                           target.deviceName.isEmpty() ? session->device().name : target.deviceName, error);
}

void CastComponent::scheduleReconnect()
{
  // 1 s, then doubling up to 30 s between attempts.
  m_reconnectDelayMs = m_reconnectDelayMs == 0 ? 1000 : std::min(m_reconnectDelayMs * 2, ReconnectMaxDelayMs);
  m_reconnectTimer.start(m_reconnectDelayMs);
}

void CastComponent::tryReconnect()
{
  if (m_session)
    return;

  if (QDateTime::currentDateTimeUtc() >= m_reconnectDeadline)
  {
    qCWarning(castComponent) << "Giving up on the cast session";
    const Target target = m_target;
    const bool resuming = m_resuming;
    stopReconnecting();
    m_resuming = false;
    m_target = Target();
    m_state = QStringLiteral("idle");
    emit sessionStateChanged(m_state, target.deviceId, target.deviceName,
                             resuming ? QStringLiteral("the cast device was not found")
                                      : QStringLiteral("lost the connection to the cast device"));
    return;
  }

  std::optional<CastDevice> device = m_discovery.device(m_target.deviceId);
  if (!device)
  {
    scheduleReconnect();
    return;
  }
  startSession(*device, m_target.appId, true, m_target.sessionId);
}

void CastComponent::stopReconnecting()
{
  m_reconnectTimer.stop();
  m_stableTimer.stop();
  m_reconnectDeadline = QDateTime();
  m_reconnectDelayMs = 0;
}

bool CastComponent::connectDevice(const QString& deviceId, const QString& appId)
{
  if (!isValidAppId(appId))
  {
    qCWarning(castComponent) << "Refusing to launch an invalid receiver app id";
    return false;
  }

  std::optional<CastDevice> device = m_discovery.device(deviceId);
  if (!device)
  {
    qCWarning(castComponent) << "Cast device is not known:" << deviceId;
    return false;
  }

  stopReconnecting();
  m_resuming = false;
  m_target = Target{device->id, device->name, appId.toUpper(), QString(), false};
  setState(QStringLiteral("connecting"));
  startSession(*device, appId, false, QString());
  return true;
}

bool CastComponent::resumeSession(const QString& deviceId, const QString& appId, const QString& sessionId)
{
  if (!isValidAppId(appId) || deviceId.isEmpty() || m_session || m_state != QStringLiteral("idle"))
    return false;

  qCInfo(castComponent) << "Looking for a cast session to rejoin";
  m_resuming = true;
  m_target = Target{deviceId, QString(), appId.toUpper(), sessionId, false};
  m_reconnectDeadline = QDateTime::currentDateTimeUtc().addMSecs(ResumeWaitMs);
  m_reconnectDelayMs = 0;
  m_state = QStringLiteral("connecting");
  emit sessionStateChanged(m_state, deviceId, QString(), QString());
  if (m_discovery.isRunning())
    m_discovery.refresh();
  else
    m_discovery.start();
  scheduleReconnect();
  return true;
}

bool CastComponent::sendMessage(const QString& json)
{
  if (!m_session || !m_session->isConnected())
    return false;

  QJsonParseError error;
  QJsonDocument document = QJsonDocument::fromJson(json.toUtf8(), &error);
  if (error.error != QJsonParseError::NoError || !document.isObject())
  {
    qCWarning(castComponent) << "Not sending a cast message that is not a JSON object";
    return false;
  }
  return m_session->sendToApp(json);
}

void CastComponent::setVolume(double level)
{
  if (m_session)
    m_session->setVolume(level);
}

void CastComponent::setMuted(bool muted)
{
  if (m_session)
    m_session->setMuted(muted);
}

void CastComponent::endSession(bool stopApp)
{
  if (m_session)
  {
    stopReconnecting();
    m_resuming = false;
    m_session->close(stopApp); // emits ended(), which resets the state
    return;
  }

  // Disconnecting while the receiver is out of reach: stop trying.
  if (m_state != QStringLiteral("idle"))
  {
    const Target target = m_target;
    stopReconnecting();
    m_resuming = false;
    m_target = Target();
    m_state = QStringLiteral("idle");
    emit sessionStateChanged(m_state, target.deviceId, target.deviceName, QString());
  }
}

QVariantMap CastComponent::sessionState() const
{
  QVariantMap state{{"state", m_state}};
  if (m_state != QStringLiteral("idle"))
  {
    state.insert("deviceId", m_target.deviceId);
    state.insert("deviceName", m_target.deviceName);
    state.insert("appId", m_target.appId);
    state.insert("sessionId", m_target.sessionId);
    state.insert("launched", m_target.launched);
  }
  return state;
}

void CastComponent::setState(const QString& state, const QString& error)
{
  m_state = state;
  emit sessionStateChanged(state, m_target.deviceId, m_target.deviceName, error);
}
