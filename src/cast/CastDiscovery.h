#ifndef CASTDISCOVERY_H
#define CASTDISCOVERY_H

#include <QDateTime>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QNetworkInterface>
#include <QObject>
#include <QSet>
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
//
// RFC 6762 rules implemented here: goodbye records are kept for one second
// (section 10.1), known answers list only records with more than half their
// TTL left (7.1) and are split over several packets with the TC bit when they
// do not fit (7.2), records are refreshed at 80, 85, 90 and 95 % of their TTL
// plus up to 2 % (5.2), and another host's identical query can stand in for
// ours (7.3).
class MdnsCastCache
{
public:
  static const QString ServiceName; // "_googlecast._tcp.local"
  // Largest query packet we build: fits a 1500-byte Ethernet MTU after the
  // IPv4 and UDP headers.
  static constexpr int MaxQuerySize = 1472;
  // Answers to a query from a port other than 5353 carry TTLs of at most
  // 10 s (RFC 6762 section 6.7). We keep such records this long instead and
  // refresh them like any other, so a receiver reachable only that way does
  // not drop out of the list between queries.
  static constexpr quint32 LegacyMinimumTtl = 120;

  struct KnownAnswer
  {
    QString instance;
    quint32 remainingTtl = 0;
  };

  // Builds a one-question PTR query for the Cast service. `unicastResponse`
  // sets the QU bit so responders can answer this socket directly.
  static QByteArray buildQuery(bool unicastResponse);

  // Builds the query with `known` in its answer section, split over as many
  // packets as needed. Every packet but the last has the TC bit set.
  static QList<QByteArray> buildQueries(bool unicastResponse, const QList<KnownAnswer>& known,
                                        int maxSize = MaxQuerySize);

  // Reads one mDNS packet. `legacy` marks answers to a query sent from a
  // port other than 5353. Returns false if the packet is malformed.
  bool ingest(const QByteArray& packet, const QDateTime& now = QDateTime::currentDateTimeUtc(),
              bool legacy = false);

  // Devices with a known address and port, sorted by name.
  QList<CastDevice> devices() const;

  // Drops records whose TTL has passed.
  void expire(const QDateTime& now = QDateTime::currentDateTimeUtc());

  // PTR records to list as known answers in our next query.
  QList<KnownAnswer> knownAnswers(const QDateTime& now = QDateTime::currentDateTimeUtc()) const;

  // The earliest refresh point after `lastQuery` of any record we hold, or an
  // invalid time when there is none.
  QDateTime nextRefresh(const QDateTime& lastQuery) const;

  // True when `packet` is another host's query for the Cast service, without
  // the QU bit, whose known answers are all ones we would list too.
  bool coversOurQuery(const QByteArray& packet, const QDateTime& now = QDateTime::currentDateTimeUtc()) const;

private:
  struct Record
  {
    QDateTime received;
    quint32 ttl = 0;      // as received, or 1 for a goodbye
    double jitter = 0;    // 0 to 0.02, shared by the records of one packet
    bool goodbye = false;

    QDateTime expires() const { return received.addMSecs(qint64(ttl) * 1000); }
  };
  struct Srv : Record { QString target; quint16 port = 0; };
  struct Txt : Record { QHash<QString, QString> values; };
  struct Address : Record { QHostAddress address; };

  static Record makeRecord(const QDateTime& now, quint32 ttl, bool legacy, double jitter);
  QList<const Record*> allRecords() const;

  QHash<QString, Record> m_instances;    // PTR targets
  QHash<QString, Srv> m_srv;             // instance -> SRV
  QHash<QString, Txt> m_txt;             // instance -> TXT
  QHash<QString, Address> m_addresses;   // host name -> IPv4 address
};

// Discovers Cast receivers on the local network with mDNS, as a continuous
// querier (RFC 6762 section 5.2). Once started it keeps listening for as long
// as it runs: receivers announce themselves when they start, and every record
// we hold is refreshed before it expires. Queries back off from 1 s, doubling
// up to 60 minutes; opening the cast menu or a change in the network
// interfaces starts a new round at 1 s.
class CastDiscovery : public QObject
{
  Q_OBJECT
public:
  static constexpr int FirstIntervalMs = 1000;
  static constexpr int MaxIntervalMs = 60 * 60 * 1000;

  explicit CastDiscovery(QObject* parent = nullptr);
  ~CastDiscovery() override;

  void start();
  void stop();
  bool isRunning() const { return m_running; }

  // Starts a new round of queries, for example when the user opens the cast
  // menu.
  void refresh();

  QList<CastDevice> devices() const { return m_cache.devices(); }
  std::optional<CastDevice> device(const QString& id) const;

  // For tests: handles `packet` as if it had arrived on the mDNS socket.
  void ingestForTesting(const QByteArray& packet);

Q_SIGNALS:
  void devicesChanged();

private:
  void readPending(QUdpSocket* socket);
  void startRound();
  void onTimer();
  void schedule();
  void sendQuery(bool firstOfRound);
  void openSockets();
  void closeSockets();
  void checkInterfaces();
  void publishIfChanged();
  QList<QNetworkInterface> multicastInterfaces() const;

  MdnsCastCache m_cache;
  QUdpSocket* m_mdnsSocket = nullptr;    // bound to port 5353: a full querier
  QUdpSocket* m_oneShotSocket = nullptr; // private port: one-shot queries
  QTimer m_queryTimer;
  QTimer m_housekeeping;
  QDateTime m_lastQuery;
  QDateTime m_nextContinuous;
  qint64 m_intervalMs = FirstIntervalMs;
  bool m_firstOfRound = true;
  bool m_running = false;
  QSet<QHostAddress> m_localAddresses;
  QString m_interfaceSignature;
  QString m_lastPublished;
  int m_ticks = 0;
};

#endif // CASTDISCOVERY_H
