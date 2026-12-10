#ifndef CASTDISCOVERY_H
#define CASTDISCOVERY_H

#include <QDateTime>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QString>
#include <QTimer>

#include <optional>

class QUdpSocket;

struct CastDevice
{
  QString id;        // The receiver's stable id (TXT "id"), or the service instance name.
  QString name;      // Friendly name shown to the user (TXT "fn").
  QString model;     // Model name (TXT "md").
  QHostAddress address;
  quint16 port = 0;
};

// Collects mDNS records for _googlecast._tcp across packets and resolves
// complete devices. It has no network code so it can be tested directly.
class MdnsCastCache
{
public:
  static const QString ServiceName; // "_googlecast._tcp.local"

  // Builds a one-question PTR query for the Cast service. `unicastResponse`
  // sets the QU bit so responders can answer this socket directly.
  static QByteArray buildQuery(bool unicastResponse);

  // Reads one mDNS packet. Returns false if the packet is malformed.
  bool ingest(const QByteArray& packet, const QDateTime& now = QDateTime::currentDateTimeUtc());

  // Devices with a known address and port, sorted by name.
  QList<CastDevice> devices() const;

  // Drops records whose TTL has passed.
  void expire(const QDateTime& now = QDateTime::currentDateTimeUtc());

private:
  struct Srv { QString target; quint16 port = 0; QDateTime expires; };
  struct Txt { QHash<QString, QString> values; QDateTime expires; };
  struct Address { QHostAddress address; QDateTime expires; };

  QHash<QString, QDateTime> m_instances;    // PTR targets -> expiry
  QHash<QString, Srv> m_srv;                // instance -> SRV
  QHash<QString, Txt> m_txt;                // instance -> TXT
  QHash<QString, Address> m_addresses;      // host name -> IPv4 address
};

// Discovers Cast receivers on the local network with mDNS.
class CastDiscovery : public QObject
{
  Q_OBJECT
public:
  explicit CastDiscovery(QObject* parent = nullptr);
  ~CastDiscovery() override;

  void start();
  void stop();
  bool isRunning() const { return m_running; }

  // Sends a query now, for example when the user opens the cast menu.
  void refresh();

  QList<CastDevice> devices() const { return m_cache.devices(); }
  std::optional<CastDevice> device(const QString& id) const;

Q_SIGNALS:
  void devicesChanged();

private:
  void readPending(QUdpSocket* socket);
  void sendQuery();
  void openSockets();
  void closeSockets();
  void publishIfChanged();

  MdnsCastCache m_cache;
  QList<QUdpSocket*> m_sockets;
  QTimer m_queryTimer;
  QTimer m_expireTimer;
  int m_burst = 0;
  bool m_running = false;
  QString m_lastPublished;
};

#endif // CASTDISCOVERY_H
