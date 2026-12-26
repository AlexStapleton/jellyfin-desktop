#ifndef CASTSESSION_H
#define CASTSESSION_H

#include <QJsonObject>
#include <QObject>
#include <QSslSocket>
#include <QTimer>

#include "CastDiscovery.h"
#include "CastMessage.h"

// One sender connection to a Cast receiver running a receiver app.
//
// The session connects over TLS, launches `appId` (or joins it if it is
// already running), connects to the app's transport, and relays string
// messages on one custom namespace. It also forwards the receiver volume.
class CastSession : public QObject
{
  Q_OBJECT
public:
  static const QString AppNamespace; // urn:x-cast:com.connectsdk

  CastSession(const CastDevice& device, const QString& appId, QObject* parent = nullptr);

  // Rejoins a running receiver app instead of launching one. With
  // `sessionId`, joins only that session. Call before start().
  void setJoinOnly(const QString& sessionId);
  ~CastSession() override;

  void start();

  // For tests: how long the session waits for any message before it gives
  // up on the receiver (normally 30 s).
  void setLivenessTimeoutForTesting(int ms) { m_liveness.setInterval(ms); }

  // Sends a JSON document to the receiver app. Returns false before the app is
  // connected, or when the message is too large.
  bool sendToApp(const QString& payload);

  void setVolume(double level);
  void setMuted(bool muted);

  // Ends the session. With `stopApp`, also closes the receiver app.
  void close(bool stopApp);

  const CastDevice& device() const { return m_device; }
  bool isConnected() const { return m_appConnected; }
  bool wasConnected() const { return m_everConnected; }
  QString sessionId() const { return m_sessionId; }
  QString appId() const { return m_appId; }
  // True when this session launched the receiver app; false when it joined one
  // that was already running.
  bool wasLaunched() const { return m_launchRequested; }

  // After ended(): true when the connection was lost (network, socket error,
  // silence) while the receiver app may still be running, so rejoining it can
  // work. False when the app closed, was replaced, or the session was closed
  // on purpose.
  bool isRecoverable() const { return m_recoverable; }

Q_SIGNALS:
  void connected();
  void appMessage(const QString& payload);
  void volumeChanged(double level, bool muted);
  // Emitted once when the session ends. `error` is empty for a requested close.
  void ended(const QString& error);

private:
  void onEncrypted();
  void onReadyRead();
  void handle(const CastMessage& message);
  void handleReceiverStatus(const QJsonObject& status);
  void send(const QString& destination, const QString& nameSpace, const QJsonObject& payload);
  void finish(const QString& error, bool recoverable = false);

  CastDevice m_device;
  QString m_appId;
  QSslSocket m_socket;
  CastFrameReader m_reader;
  QTimer m_heartbeat;
  QTimer m_liveness;
  QTimer m_startTimeout;
  QTimer m_statusPoll;
  QString m_transportId;
  QString m_sessionId;
  int m_requestId = 0;
  bool m_launchRequested = false;
  bool m_joinOnly = false;
  QString m_expectedSessionId;
  bool m_everConnected = false;
  bool m_recoverable = false;
  bool m_appConnected = false;
  bool m_finished = false;
};

#endif // CASTSESSION_H
