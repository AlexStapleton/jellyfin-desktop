#ifndef CASTCOMPONENT_H
#define CASTCOMPONENT_H

#include <QDateTime>
#include <QPointer>
#include <QTimer>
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

  // Discovery starts when the web client first asks for targets, and then
  // keeps running for the life of the app.
  Q_INVOKABLE void startDiscovery();
  Q_INVOKABLE void stopDiscovery();
  Q_INVOKABLE void refresh();
  Q_INVOKABLE QVariantList devices() const;

  // Connects to a discovered device and launches `appId` (8 hex digits).
  // Ends any current session first. Returns false for an unknown device or
  // an invalid app id.
  Q_INVOKABLE bool connectDevice(const QString& deviceId, const QString& appId);

  // Rejoins a receiver app session that is still running, for example one
  // started before Desktop restarted. Never launches the app. Waits up to
  // ResumeWaitMs for the device to be found. Returns false for an invalid app
  // id or when a session is already active.
  Q_INVOKABLE bool resumeSession(const QString& deviceId, const QString& appId, const QString& sessionId);

  // Sends a JSON object to the receiver app on urn:x-cast:com.connectsdk.
  Q_INVOKABLE bool sendMessage(const QString& json);

  Q_INVOKABLE void setVolume(double level);
  Q_INVOKABLE void setMuted(bool muted);

  // Ends the session; with `stopApp` the receiver app is closed too.
  Q_INVOKABLE void endSession(bool stopApp);

  // {state, deviceId, deviceName, appId, sessionId, launched}; state is idle,
  // connecting, connected or reconnecting. While reconnecting, messages are
  // not sent; the state returns to connected, or to idle with an error.
  Q_INVOKABLE QVariantMap sessionState() const;

  static bool isValidAppId(const QString& appId);

  CastDiscovery& discovery() { return m_discovery; }

  static constexpr int ResumeWaitMs = 30000;
  static constexpr int ReconnectGiveUpMs = 10 * 60 * 1000;
  static constexpr int ReconnectMaxDelayMs = 30000;
  // A rejoined connection must hold this long before a later loss gets a new
  // give-up window. Until then the window of the first loss still applies.
  static constexpr int ReconnectStableMs = 60000;

  // For tests: shortens the give-up window and the stability period.
  void setReconnectTimingForTesting(int giveUpMs, int stableMs)
  {
    m_giveUpMs = giveUpMs;
    m_stableMs = stableMs;
  }

Q_SIGNALS:
  void devicesChanged(const QVariantList& devices);
  void sessionStateChanged(const QString& state, const QString& deviceId,
                           const QString& deviceName, const QString& error);
  void messageReceived(const QString& json);
  void receiverVolumeChanged(double level, bool muted);

private:
  CastComponent(QObject* parent = nullptr);
  void setState(const QString& state, const QString& error = QString());
  CastSession* startSession(const CastDevice& device, const QString& appId, bool joinOnly,
                            const QString& sessionId);
  void dropSession();
  void onSessionEnded(CastSession* session, const QString& error);
  void scheduleReconnect();
  void tryReconnect();
  void stopReconnecting();

  // The session being kept or rejoined.
  struct Target
  {
    QString deviceId;
    QString deviceName;
    QString appId;
    QString sessionId;
    bool launched = false; // Desktop launched this app session, not joined it
  };

  CastDiscovery m_discovery;
  QPointer<CastSession> m_session;
  QString m_state = QStringLiteral("idle");
  Target m_target;
  QTimer m_reconnectTimer;
  QTimer m_stableTimer;     // ends the give-up window once a rejoin has held
  QDateTime m_reconnectDeadline;
  int m_giveUpMs = ReconnectGiveUpMs;
  int m_stableMs = ReconnectStableMs;
  int m_reconnectDelayMs = 0;
  bool m_resuming = false;  // resumeSession(): quiet failure, no retries
};

#endif // CASTCOMPONENT_H
