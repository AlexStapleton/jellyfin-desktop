#ifndef CASTCOMPONENT_H
#define CASTCOMPONENT_H

#include <QPointer>
#include <QVariantList>

#include "ComponentManager.h"
#include "CastDiscovery.h"

class CastSession;

// Exposes Chromecast discovery and one sender session to the web client as
// `window.api.cast`. The web side (castPlayer.js) speaks the Jellyfin cast
// receiver protocol; this component only moves its JSON messages.
class CastComponent : public ComponentBase
{
  Q_OBJECT
  DEFINE_SINGLETON(CastComponent);

public:
  bool componentExport() override { return true; }
  const char* componentName() override { return "cast"; }
  bool componentInitialize() override;

  // Discovery runs only while the web client wants targets.
  Q_INVOKABLE void startDiscovery();
  Q_INVOKABLE void stopDiscovery();
  Q_INVOKABLE void refresh();
  Q_INVOKABLE QVariantList devices() const;

  // Connects to a discovered device and launches `appId` (8 hex digits).
  // Ends any current session first. Returns false for an unknown device or
  // an invalid app id.
  Q_INVOKABLE bool connectDevice(const QString& deviceId, const QString& appId);

  // Sends a JSON object to the receiver app on urn:x-cast:com.connectsdk.
  Q_INVOKABLE bool sendMessage(const QString& json);

  Q_INVOKABLE void setVolume(double level);
  Q_INVOKABLE void setMuted(bool muted);

  // Ends the session; with `stopApp` the receiver app is closed too.
  Q_INVOKABLE void endSession(bool stopApp);

  // {state, deviceId, deviceName}; state is idle, connecting or connected.
  Q_INVOKABLE QVariantMap sessionState() const;

  static bool isValidAppId(const QString& appId);

Q_SIGNALS:
  void devicesChanged(const QVariantList& devices);
  void sessionStateChanged(const QString& state, const QString& deviceId,
                           const QString& deviceName, const QString& error);
  void messageReceived(const QString& json);
  void receiverVolumeChanged(double level, bool muted);

private:
  CastComponent(QObject* parent = nullptr);
  void setState(const QString& state, const QString& error = QString());

  CastDiscovery m_discovery;
  QPointer<CastSession> m_session;
  QString m_state = QStringLiteral("idle");
};

#endif // CASTCOMPONENT_H
