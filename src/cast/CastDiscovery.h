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
//
// Only records of Cast receivers are kept: PTRs for the Cast service, the SRV
// and TXT records of those instances, and the A records of their SRV targets.
// Everything else on the LAN is ignored, so it cannot drive refresh queries.
//
// Names are kept in DNS presentation form: a dot or backslash inside a label
// is escaped with a backslash, so an instance label such as "Mr. TV" survives
// being written back into a query.
class MdnsCastCache
{
public:
  static const QString ServiceName; // "_googlecast._tcp.local"
  // TTLs above this are cut down to it: RFC 6762 section 10 recommends 75
  // minutes for records other than host addresses. A record that claimed a
  // day would otherwise outlive its receiver by that long.
  static constexpr quint32 MaxTtl = 4500;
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

  // An extra question asked next to the PTR question, for a record of a
  // known receiver that is due for refresh or missing.
  struct Question
  {
    QString name;
    quint16 type = 0;
    bool operator==(const Question& other) const { return name == other.name && type == other.type; }
  };

  // Builds a one-question PTR query for the Cast service. `unicastResponse`
  // sets the QU bit so responders can answer this socket directly.
  static QByteArray buildQuery(bool unicastResponse);

  // Builds the query with `known` in its answer section, split over as many
  // packets as needed. Every packet but the last has the TC bit set. The
  // first packet asks the PTR question followed by `extraQuestions`.
  static QList<QByteArray> buildQueries(bool unicastResponse, const QList<KnownAnswer>& known,
                                        int maxSize = MaxQuerySize,
                                        const QList<Question>& extraQuestions = {});

  // Reads one mDNS packet. `legacy` marks answers to a query sent from a
  // port other than 5353. Returns false if the packet is malformed. When
  // given, `changed` is set to whether a Cast record was stored or dropped.
  bool ingest(const QByteArray& packet, const QDateTime& now = QDateTime::currentDateTimeUtc(),
              bool legacy = false, bool* changed = nullptr);

  // Devices with a known address and port, sorted by name.
  QList<CastDevice> devices() const;

  // Drops records whose TTL has passed. Returns true if anything was dropped.
  bool expire(const QDateTime& now = QDateTime::currentDateTimeUtc());

  // When the first record we hold expires (a goodbye one second after it
  // arrived), or an invalid time when we hold none.
  QDateTime nextExpiry() const;

  // PTR records to list as known answers in our next query. An instance is
  // left out while any of its SRV, TXT or A records is missing or has half
  // its TTL or less left, so that responders send the whole set again
  // (RFC 6762 sections 5.2 and 7.1).
  QList<KnownAnswer> knownAnswers(const QDateTime& now = QDateTime::currentDateTimeUtc()) const;

  // SRV, TXT and A questions for records of known receivers that are missing
  // or have half their TTL or less left. Asked next to the PTR question, so
  // a record with a shorter TTL than its PTR is refreshed in time.
  QList<Question> refreshQuestions(const QDateTime& now = QDateTime::currentDateTimeUtc()) const;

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
  // Drops SRV and TXT records of instances we no longer hold, and addresses
  // no SRV record points at. Returns true if anything was dropped.
  bool pruneUnreferenced();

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
//
// Nothing runs on a fixed tick: records are dropped by a timer set to the
// earliest expiry, and the network interfaces are checked every 30 s and
// when the menu opens.
class CastDiscovery : public QObject
{
  Q_OBJECT
public:
  static constexpr int FirstIntervalMs = 1000;
  static constexpr int MaxIntervalMs = 60 * 60 * 1000;
  static constexpr int InterfaceCheckMs = 30000;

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
  // For tests: milliseconds until the next expiry check, or -1 if none is
  // scheduled.
  int expiryCheckInForTesting() const { return m_expiryTimer.isActive() ? m_expiryTimer.remainingTime() : -1; }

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
  bool checkInterfaces();
  void onExpiryTimer();
  void scheduleExpiry();
  void publishIfChanged();
  QList<QNetworkInterface> multicastInterfaces() const;

  MdnsCastCache m_cache;
  QUdpSocket* m_mdnsSocket = nullptr;    // bound to port 5353: a full querier
  QUdpSocket* m_oneShotSocket = nullptr; // private port: one-shot queries
  QTimer m_queryTimer;
  QTimer m_expiryTimer;
  QTimer m_interfaceTimer;
  QDateTime m_lastQuery;
  QDateTime m_nextContinuous;
  qint64 m_intervalMs = FirstIntervalMs;
  bool m_firstOfRound = true;
  bool m_running = false;
  QSet<QHostAddress> m_localAddresses;
  QString m_interfaceSignature;
  QString m_lastPublished;
};

#endif // CASTDISCOVERY_H
