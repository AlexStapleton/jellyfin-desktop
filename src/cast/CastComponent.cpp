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

  if (m_session)
  {
    // Switching devices: drop the old session quietly. The app on the old
    // receiver keeps running, as with the Chrome sender.
    CastSession* old = m_session;
    m_session = nullptr;
    old->disconnect(this);
    old->close(false);
    old->deleteLater();
  }

  auto* session = new CastSession(*device, appId.toUpper(), this);
  m_session = session;

  connect(session, &CastSession::connected, this, [this, session]() {
    if (session == m_session)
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
    if (session != m_session)
      return;
    m_session = nullptr;
    session->deleteLater();
    m_state = QStringLiteral("idle");
    emit sessionStateChanged(m_state, session->device().id, session->device().name, error);
  });

  setState(QStringLiteral("connecting"));
  session->start();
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
    m_session->close(stopApp); // emits ended(), which resets the state
}

QVariantMap CastComponent::sessionState() const
{
  QVariantMap state{{"state", m_state}};
  if (m_session)
  {
    state.insert("deviceId", m_session->device().id);
    state.insert("deviceName", m_session->device().name);
  }
  return state;
}

void CastComponent::setState(const QString& state, const QString& error)
{
  m_state = state;
  QString deviceId, deviceName;
  if (m_session)
  {
    deviceId = m_session->device().id;
    deviceName = m_session->device().name;
  }
  emit sessionStateChanged(state, deviceId, deviceName, error);
}
