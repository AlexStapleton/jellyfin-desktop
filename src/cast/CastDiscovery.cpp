#include "CastDiscovery.h"

#include <QDebug>
#include <QNetworkInterface>
#include <QRandomGenerator>
#include <QUdpSocket>
#include <QtEndian>

#include <algorithm>

namespace
{
const QHostAddress MdnsGroup(QStringLiteral("224.0.0.251"));
constexpr quint16 MdnsPort = 5353;
constexpr quint16 ClassIn = 1;
constexpr quint16 UnicastResponseBit = 0x8000;
constexpr quint16 FlagResponse = 0x8000;
constexpr quint16 FlagTruncated = 0x0200;

enum RecordType : quint16
{
  TypeA = 1,
  TypePtr = 12,
  TypeTxt = 16,
  TypeSrv = 33
};

// Reads a possibly compressed DNS name starting at `pos`. On return `pos`
// points after the name in the original position.
bool readName(const QByteArray& packet, int& pos, QString& name)
{
  QStringList labels;
  int cursor = pos;
  bool jumped = false;
  int jumps = 0;

  while (true)
  {
    if (cursor >= packet.size())
      return false;
    const quint8 length = quint8(packet.at(cursor));
    if (length == 0)
    {
      cursor++;
      break;
    }
    if ((length & 0xc0) == 0xc0)
    {
      if (cursor + 1 >= packet.size() || ++jumps > 32)
        return false;
      const int target = ((length & 0x3f) << 8) | quint8(packet.at(cursor + 1));
      if (!jumped)
        pos = cursor + 2;
      jumped = true;
      cursor = target;
      continue;
    }
    if (length & 0xc0)
      return false;
    if (cursor + 1 + length > packet.size())
      return false;
    // Presentation form: escape dots and backslashes inside a label so the
    // name can be split into the same labels again.
    QString label = QString::fromUtf8(packet.mid(cursor + 1, length));
    label.replace(QLatin1Char('\\'), QLatin1String("\\\\")).replace(QLatin1Char('.'), QLatin1String("\\."));
    labels << label;
    cursor += 1 + length;
  }

  if (!jumped)
    pos = cursor;
  name = labels.join('.');
  return true;
}

bool readU16(const QByteArray& packet, int pos, quint16& value)
{
  if (pos < 0 || pos + 2 > packet.size())
    return false;
  value = qFromBigEndian<quint16>(packet.constData() + pos);
  return true;
}

bool readU32(const QByteArray& packet, int pos, quint32& value)
{
  if (pos < 0 || pos + 4 > packet.size())
    return false;
  value = qFromBigEndian<quint32>(packet.constData() + pos);
  return true;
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

// Splits a name in presentation form into its labels, undoing the escapes
// readName() adds.
QStringList splitName(const QString& name)
{
  QStringList labels;
  QString label;
  for (int i = 0; i < name.size(); i++)
  {
    const QChar c = name.at(i);
    if (c == QLatin1Char('\\') && i + 1 < name.size())
      label += name.at(++i);
    else if (c == QLatin1Char('.'))
    {
      if (!label.isEmpty())
        labels << label;
      label.clear();
    }
    else
      label += c;
  }
  if (!label.isEmpty())
    labels << label;
  return labels;
}

// A label is at most 63 bytes. Cut longer ones on a UTF-8 character
// boundary, never inside a multibyte sequence.
QByteArray labelBytes(const QString& label)
{
  QByteArray bytes = label.toUtf8();
  if (bytes.size() <= 63)
    return bytes;
  int cut = 63;
  while (cut > 0 && (quint8(bytes.at(cut)) & 0xc0) == 0x80)
    cut--;
  return bytes.left(cut);
}

void appendName(QByteArray& out, const QString& name)
{
  for (const QString& label : splitName(name))
  {
    const QByteArray bytes = labelBytes(label);
    out.append(char(bytes.size()));
    out.append(bytes);
  }
  out.append('\0');
}

QString key(const QString& name)
{
  return name.toLower();
}

QByteArray header(quint16 flags, quint16 questions, quint16 answers)
{
  QByteArray out;
  appendU16(out, 0); // id: 0 in multicast queries
  appendU16(out, flags);
  appendU16(out, questions);
  appendU16(out, answers);
  appendU16(out, 0);
  appendU16(out, 0);
  return out;
}

// A PTR known answer. The service name is written in full, so each record
// stands alone in any packet of a multipacket query.
QByteArray knownAnswerRecord(const MdnsCastCache::KnownAnswer& answer)
{
  QByteArray rdata;
  appendName(rdata, answer.instance);

  QByteArray record;
  appendName(record, MdnsCastCache::ServiceName);
  appendU16(record, TypePtr);
  appendU16(record, ClassIn);
  appendU32(record, answer.remainingTtl);
  appendU16(record, quint16(rdata.size()));
  record.append(rdata);
  return record;
}
}

const QString MdnsCastCache::ServiceName = QStringLiteral("_googlecast._tcp.local");

/////////////////////////////////////////////////////////////////////////////////////////
QByteArray MdnsCastCache::buildQuery(bool unicastResponse)
{
  return buildQueries(unicastResponse, {}).first();
}

/////////////////////////////////////////////////////////////////////////////////////////
QList<QByteArray> MdnsCastCache::buildQueries(bool unicastResponse, const QList<KnownAnswer>& known, int maxSize,
                                              const QList<Question>& extraQuestions)
{
  const quint16 qclass = unicastResponse ? quint16(UnicastResponseBit | ClassIn) : ClassIn;
  QByteArray question;
  appendName(question, ServiceName);
  appendU16(question, TypePtr);
  appendU16(question, qclass);
  for (const Question& extra : extraQuestions)
  {
    appendName(question, extra.name);
    appendU16(question, extra.type);
    appendU16(question, qclass);
  }
  const quint16 questionCount = quint16(1 + extraQuestions.size());

  // RFC 6762 section 7.2: the first packet carries the question; any further
  // packets carry only known answers. All but the last have the TC bit.
  QList<QByteArray> bodies{question};
  QList<int> answerCounts{0};
  const int headerSize = 12;
  for (const KnownAnswer& answer : known)
  {
    const QByteArray record = knownAnswerRecord(answer);
    if (headerSize + bodies.last().size() + record.size() > maxSize && answerCounts.last() > 0)
    {
      bodies << QByteArray();
      answerCounts << 0;
    }
    bodies.last().append(record);
    answerCounts.last()++;
  }

  QList<QByteArray> packets;
  for (int i = 0; i < bodies.size(); i++)
  {
    const bool last = i == bodies.size() - 1;
    packets << header(last ? 0 : FlagTruncated, i == 0 ? questionCount : 0, quint16(answerCounts[i])) + bodies[i];
  }
  return packets;
}

/////////////////////////////////////////////////////////////////////////////////////////
MdnsCastCache::Record MdnsCastCache::makeRecord(const QDateTime& now, quint32 ttl, bool legacy, double jitter)
{
  Record record;
  record.received = now;
  if (ttl == 0)
  {
    // RFC 6762 section 10.1: keep a goodbye for one second, then delete.
    record.ttl = 1;
    record.goodbye = true;
  }
  else
  {
    record.ttl = std::min(legacy ? std::max(ttl, LegacyMinimumTtl) : ttl, MaxTtl);
    record.jitter = jitter;
  }
  return record;
}

/////////////////////////////////////////////////////////////////////////////////////////
bool MdnsCastCache::ingest(const QByteArray& packet, const QDateTime& now, bool legacy, bool* changed)
{
  if (changed)
    *changed = false;

  quint16 flags, questions, answers, authorities, additionals;
  if (!readU16(packet, 2, flags) || !readU16(packet, 4, questions) || !readU16(packet, 6, answers) ||
      !readU16(packet, 8, authorities) || !readU16(packet, 10, additionals))
    return false;

  // Only responses carry records we can use. RFC 6762 section 7.1: records
  // in other hosts' queries must not be cached.
  if (!(flags & FlagResponse))
    return true;

  // One random offset for the whole packet: a receiver's records arrive
  // together, and one query refreshes them all.
  const double jitter = QRandomGenerator::global()->bounded(0.02);

  int pos = 12;
  for (int i = 0; i < questions; i++)
  {
    QString name;
    if (!readName(packet, pos, name) || pos + 4 > packet.size())
      return false;
    pos += 4;
  }

  // First read and check every record, then store the relevant ones. The
  // records of one receiver can come in any order, so PTRs are stored before
  // the SRV and TXT records they name, and those before the addresses.
  struct Parsed
  {
    QString name;
    quint16 type = 0;
    Record record;
    QString target; // PTR instance or SRV target
    quint16 port = 0;
    QHash<QString, QString> values;
    QHostAddress address;
  };
  QList<Parsed> parsed;

  const int records = answers + authorities + additionals;
  for (int i = 0; i < records; i++)
  {
    QString name;
    quint16 type, rrClass, rdLength;
    quint32 ttl;
    if (!readName(packet, pos, name) || !readU16(packet, pos, type) || !readU16(packet, pos + 2, rrClass) ||
        !readU32(packet, pos + 4, ttl) || !readU16(packet, pos + 8, rdLength))
      return false;
    pos += 10;
    if (pos + rdLength > packet.size())
      return false;
    const int dataStart = pos;
    const int dataEnd = pos + rdLength;
    pos = dataEnd;

    // The top bit is the cache-flush bit (section 10.2). Each name holds one
    // record of each type here, so a new record always replaces the old one.
    if ((rrClass & 0x7fff) != ClassIn)
      continue;

    Parsed entry;
    entry.name = key(name);
    entry.type = type;
    switch (type)
    {
      case TypePtr:
      {
        if (entry.name != key(ServiceName))
          continue;
        int cursor = dataStart;
        QString instance;
        if (!readName(packet, cursor, instance) || cursor > dataEnd)
          return false;
        entry.target = key(instance);
        break;
      }
      case TypeSrv:
      {
        // Priority, weight, port, then a name of at least one byte.
        if (rdLength < 7 || !readU16(packet, dataStart + 4, entry.port))
          return false;
        int cursor = dataStart + 6;
        QString target;
        if (!readName(packet, cursor, target) || cursor > dataEnd)
          return false;
        entry.target = key(target);
        break;
      }
      case TypeTxt:
      {
        int cursor = dataStart;
        while (cursor < dataEnd)
        {
          const int length = quint8(packet.at(cursor));
          if (cursor + 1 + length > dataEnd)
            return false;
          const QString text = QString::fromUtf8(packet.mid(cursor + 1, length));
          const int eq = text.indexOf('=');
          if (eq > 0)
            entry.values.insert(text.left(eq).toLower(), text.mid(eq + 1));
          cursor += 1 + length;
        }
        break;
      }
      case TypeA:
      {
        quint32 ipv4;
        if (rdLength != 4 || !readU32(packet, dataStart, ipv4))
          return false;
        entry.address = QHostAddress(ipv4);
        break;
      }
      default:
        continue;
    }
    entry.record = makeRecord(now, ttl, legacy, jitter);
    parsed << entry;
  }

  bool stored = false;
  for (const Parsed& entry : parsed)
  {
    if (entry.type == TypePtr)
    {
      m_instances.insert(entry.target, entry.record);
      stored = true;
    }
  }
  for (const Parsed& entry : parsed)
  {
    if ((entry.type != TypeSrv && entry.type != TypeTxt) || !m_instances.contains(entry.name))
      continue;
    if (entry.type == TypeSrv)
    {
      Srv srv;
      static_cast<Record&>(srv) = entry.record;
      srv.target = entry.target;
      srv.port = entry.port;
      m_srv.insert(entry.name, srv);
    }
    else
    {
      Txt txt;
      static_cast<Record&>(txt) = entry.record;
      txt.values = entry.values;
      m_txt.insert(entry.name, txt);
    }
    stored = true;
  }
  QSet<QString> hosts;
  for (const Srv& srv : std::as_const(m_srv))
    hosts.insert(srv.target);
  for (const Parsed& entry : parsed)
  {
    if (entry.type != TypeA || !hosts.contains(entry.name))
      continue;
    Address address;
    static_cast<Record&>(address) = entry.record;
    address.address = entry.address;
    m_addresses.insert(entry.name, address);
    stored = true;
  }

  // A new SRV target leaves the old address unreferenced.
  const bool pruned = pruneUnreferenced();
  if (changed)
    *changed = stored || pruned;
  return true;
}

/////////////////////////////////////////////////////////////////////////////////////////
bool MdnsCastCache::pruneUnreferenced()
{
  bool dropped = false;
  auto dropIf = [&dropped](auto& map, auto unreferenced) {
    for (auto it = map.begin(); it != map.end();)
    {
      if (unreferenced(it))
      {
        it = map.erase(it);
        dropped = true;
      }
      else
        ++it;
    }
  };
  dropIf(m_srv, [this](auto it) { return !m_instances.contains(it.key()); });
  dropIf(m_txt, [this](auto it) { return !m_instances.contains(it.key()); });
  QSet<QString> hosts;
  for (const Srv& srv : std::as_const(m_srv))
    hosts.insert(srv.target);
  dropIf(m_addresses, [&hosts](auto it) { return !hosts.contains(it.key()); });
  return dropped;
}

/////////////////////////////////////////////////////////////////////////////////////////
QList<CastDevice> MdnsCastCache::devices() const
{
  QList<CastDevice> result;
  for (auto it = m_instances.cbegin(); it != m_instances.cend(); ++it)
  {
    if (it->goodbye)
      continue;
    const auto srv = m_srv.constFind(it.key());
    if (srv == m_srv.cend() || srv->goodbye || srv->port == 0)
      continue;
    const auto address = m_addresses.constFind(key(srv->target));
    if (address == m_addresses.cend() || address->goodbye)
      continue;

    CastDevice device;
    device.address = address->address;
    device.port = srv->port;
    const auto txt = m_txt.constFind(it.key());
    if (txt != m_txt.cend() && !txt->goodbye)
    {
      device.id = txt->values.value("id");
      device.name = txt->values.value("fn");
      device.model = txt->values.value("md");
    }
    if (device.id.isEmpty())
      device.id = it.key();
    if (device.name.isEmpty())
      device.name = splitName(it.key()).value(0);
    result << device;
  }

  std::sort(result.begin(), result.end(), [](const CastDevice& a, const CastDevice& b) {
    return a.name.localeAwareCompare(b.name) < 0;
  });
  return result;
}

/////////////////////////////////////////////////////////////////////////////////////////
bool MdnsCastCache::expire(const QDateTime& now)
{
  bool dropped = false;
  auto drop = [&now, &dropped](auto& map) {
    for (auto it = map.begin(); it != map.end();)
    {
      if (it->expires() <= now)
      {
        it = map.erase(it);
        dropped = true;
      }
      else
        ++it;
    }
  };
  drop(m_instances);
  drop(m_srv);
  drop(m_txt);
  drop(m_addresses);
  const bool pruned = pruneUnreferenced();
  return dropped || pruned;
}

/////////////////////////////////////////////////////////////////////////////////////////
QDateTime MdnsCastCache::nextExpiry() const
{
  QDateTime earliest;
  for (const Record* record : allRecords())
  {
    const QDateTime expires = record->expires();
    if (!earliest.isValid() || expires < earliest)
      earliest = expires;
  }
  return earliest;
}

namespace
{
// RFC 6762 section 7.1: a record with half its TTL or less left is no longer
// a known answer, so responders refresh it.
template<typename R>
bool isFresh(const R& record, const QDateTime& now)
{
  return !record.goodbye && now.secsTo(record.expires()) * 2 > qint64(record.ttl);
}
}

/////////////////////////////////////////////////////////////////////////////////////////
QList<MdnsCastCache::KnownAnswer> MdnsCastCache::knownAnswers(const QDateTime& now) const
{
  // An instance whose SRV, TXT or A record needs refreshing is left out too:
  // listing its PTR would make the responder suppress the whole answer, and
  // with it the additional records we need (sections 5.2 and 7.1).
  QSet<QString> stale;
  for (const Question& question : refreshQuestions(now))
  {
    if (question.type != TypeA)
    {
      stale.insert(question.name);
      continue;
    }
    for (auto srv = m_srv.cbegin(); srv != m_srv.cend(); ++srv)
    {
      if (srv->target == question.name)
        stale.insert(srv.key());
    }
  }

  QList<KnownAnswer> result;
  for (auto it = m_instances.cbegin(); it != m_instances.cend(); ++it)
  {
    if (!isFresh(*it, now) || stale.contains(it.key()))
      continue;
    result << KnownAnswer{it.key(), quint32(now.secsTo(it->expires()))};
  }
  std::sort(result.begin(), result.end(),
            [](const KnownAnswer& a, const KnownAnswer& b) { return a.instance < b.instance; });
  return result;
}

/////////////////////////////////////////////////////////////////////////////////////////
QList<MdnsCastCache::Question> MdnsCastCache::refreshQuestions(const QDateTime& now) const
{
  QList<Question> result;
  QSet<QString> askedHosts;
  QStringList instances = m_instances.keys();
  instances.sort();
  for (const QString& instance : instances)
  {
    if (m_instances.value(instance).goodbye)
      continue;
    const auto srv = m_srv.constFind(instance);
    if (srv == m_srv.cend() || (!srv->goodbye && !isFresh(*srv, now)))
      result << Question{instance, TypeSrv};
    const auto txt = m_txt.constFind(instance);
    if (txt == m_txt.cend() || (!txt->goodbye && !isFresh(*txt, now)))
      result << Question{instance, TypeTxt};
    if (srv == m_srv.cend() || srv->goodbye || askedHosts.contains(srv->target))
      continue;
    const auto address = m_addresses.constFind(srv->target);
    if (address == m_addresses.cend() || (!address->goodbye && !isFresh(*address, now)))
    {
      askedHosts.insert(srv->target);
      result << Question{srv->target, TypeA};
    }
  }
  return result;
}

/////////////////////////////////////////////////////////////////////////////////////////
QList<const MdnsCastCache::Record*> MdnsCastCache::allRecords() const
{
  QList<const Record*> records;
  for (const Record& record : m_instances)
    records << &record;
  for (const Srv& record : m_srv)
    records << &record;
  for (const Txt& record : m_txt)
    records << &record;
  for (const Address& record : m_addresses)
    records << &record;
  return records;
}

/////////////////////////////////////////////////////////////////////////////////////////
QDateTime MdnsCastCache::nextRefresh(const QDateTime& lastQuery) const
{
  // RFC 6762 section 5.2: query at 80, 85, 90 and 95 % of a record's
  // lifetime, each plus a random 0-2 %, until an answer renews it.
  static constexpr double Points[] = {0.80, 0.85, 0.90, 0.95};
  QDateTime earliest;
  for (const Record* record : allRecords())
  {
    if (record->goodbye)
      continue;
    for (double point : Points)
    {
      const QDateTime due = record->received.addMSecs(qint64((point + record->jitter) * record->ttl * 1000));
      if (lastQuery.isValid() && due <= lastQuery)
        continue;
      if (!earliest.isValid() || due < earliest)
        earliest = due;
      break;
    }
  }
  return earliest;
}

/////////////////////////////////////////////////////////////////////////////////////////
bool MdnsCastCache::coversOurQuery(const QByteArray& packet, const QDateTime& now) const
{
  quint16 flags, questions, answers;
  if (!readU16(packet, 2, flags) || !readU16(packet, 4, questions) || !readU16(packet, 6, answers))
    return false;
  if ((flags & FlagResponse) || questions == 0)
    return false;

  // RFC 6762 section 7.3: another host asked the same QM question.
  bool asksForCast = false;
  int pos = 12;
  for (int i = 0; i < questions; i++)
  {
    QString name;
    quint16 type, qclass;
    if (!readName(packet, pos, name) || !readU16(packet, pos, type) || !readU16(packet, pos + 2, qclass))
      return false;
    pos += 4;
    if (key(name) == key(ServiceName) && type == TypePtr && qclass == ClassIn)
      asksForCast = true;
  }
  if (!asksForCast)
    return false;

  // Our own query would also ask for records that are due for refresh.
  if (!refreshQuestions(now).isEmpty())
    return false;

  // Its known answers must all be ones we would list too: an answer we do
  // not know would be suppressed by the responder, and we would miss it.
  QSet<QString> listed;
  for (int i = 0; i < answers; i++)
  {
    QString name;
    quint16 type, rdLength;
    if (!readName(packet, pos, name) || !readU16(packet, pos, type) || !readU16(packet, pos + 8, rdLength))
      return false;
    pos += 10;
    if (pos + rdLength > packet.size())
      return false;
    if (type == TypePtr && key(name) == key(ServiceName))
    {
      int cursor = pos;
      QString instance;
      if (readName(packet, cursor, instance))
        listed.insert(key(instance));
    }
    pos += rdLength;
  }

  // A query whose answers continue in further packets is not judged here.
  if (flags & FlagTruncated)
    return false;

  QSet<QString> ours;
  for (const KnownAnswer& answer : knownAnswers(now))
    ours.insert(answer.instance);
  for (const QString& instance : listed)
  {
    if (!ours.contains(instance))
      return false;
  }
  return true;
}

/////////////////////////////////////////////////////////////////////////////////////////
CastDiscovery::CastDiscovery(QObject* parent) : QObject(parent)
{
  m_queryTimer.setSingleShot(true);
  connect(&m_queryTimer, &QTimer::timeout, this, &CastDiscovery::onTimer);

  // Records are dropped when the first of them expires, not on a fixed tick.
  m_expiryTimer.setSingleShot(true);
  m_expiryTimer.setTimerType(Qt::PreciseTimer);
  connect(&m_expiryTimer, &QTimer::timeout, this, &CastDiscovery::onExpiryTimer);

  // Listing interfaces can take milliseconds on Windows with many adapters,
  // so it is polled slowly; refresh() (the menu opening) also checks.
  m_interfaceTimer.setInterval(InterfaceCheckMs);
  connect(&m_interfaceTimer, &QTimer::timeout, this, &CastDiscovery::checkInterfaces);
}

/////////////////////////////////////////////////////////////////////////////////////////
CastDiscovery::~CastDiscovery()
{
  closeSockets();
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::start()
{
  if (m_running)
    return;
  m_running = true;
  openSockets();
  m_interfaceTimer.start();
  m_cache.expire();
  publishIfChanged();
  scheduleExpiry();
  startRound();
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::stop()
{
  m_running = false;
  m_queryTimer.stop();
  m_expiryTimer.stop();
  m_interfaceTimer.stop();
  closeSockets();
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::refresh()
{
  if (!m_running)
  {
    start();
    return;
  }
  // The user is looking for receivers: pick up a network change now rather
  // than at the next interface check.
  if (!checkInterfaces())
    startRound();
}

/////////////////////////////////////////////////////////////////////////////////////////
std::optional<CastDevice> CastDiscovery::device(const QString& id) const
{
  for (const CastDevice& device : m_cache.devices())
  {
    if (device.id == id)
      return device;
  }
  return std::nullopt;
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::ingestForTesting(const QByteArray& packet)
{
  bool changed = false;
  if (m_cache.ingest(packet, QDateTime::currentDateTimeUtc(), false, &changed) && changed)
  {
    publishIfChanged();
    scheduleExpiry();
  }
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::scheduleExpiry()
{
  const QDateTime next = m_cache.nextExpiry();
  if (!next.isValid())
  {
    m_expiryTimer.stop();
    return;
  }
  // expire() drops records whose expiry is at or before now; a timer that
  // fires a little early just schedules itself again.
  const qint64 wait = std::max<qint64>(0, QDateTime::currentDateTimeUtc().msecsTo(next));
  m_expiryTimer.start(int(std::min<qint64>(wait, MaxIntervalMs)));
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::onExpiryTimer()
{
  if (m_cache.expire())
  {
    publishIfChanged();
    schedule(); // fewer records, fewer refresh points
  }
  scheduleExpiry();
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::startRound()
{
  // RFC 6762 section 5.2: delay the first query of a series by 20-120 ms,
  // then wait at least 1 s and double the interval each time.
  m_firstOfRound = true;
  m_intervalMs = FirstIntervalMs;
  m_nextContinuous = QDateTime::currentDateTimeUtc().addMSecs(20 + QRandomGenerator::global()->bounded(101));
  schedule();
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::schedule()
{
  if (!m_running)
    return;
  QDateTime next = m_nextContinuous;
  const QDateTime refresh = m_cache.nextRefresh(m_lastQuery);
  if (refresh.isValid() && (!next.isValid() || refresh < next))
    next = refresh;
  if (!next.isValid())
    return;
  const qint64 wait = std::max<qint64>(0, QDateTime::currentDateTimeUtc().msecsTo(next));
  m_queryTimer.start(int(std::min<qint64>(wait, MaxIntervalMs)));
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::onTimer()
{
  const QDateTime now = QDateTime::currentDateTimeUtc();
  if (m_nextContinuous.isValid() && m_nextContinuous <= now)
  {
    sendQuery(m_firstOfRound);
    m_firstOfRound = false;
    m_nextContinuous = now.addMSecs(m_intervalMs);
    m_intervalMs = std::min<qint64>(m_intervalMs * 2, MaxIntervalMs);
  }
  else
  {
    const QDateTime refresh = m_cache.nextRefresh(m_lastQuery);
    if (refresh.isValid() && refresh <= now)
      sendQuery(false); // cache maintenance, outside the backoff series
  }
  schedule();
}

/////////////////////////////////////////////////////////////////////////////////////////
QList<QNetworkInterface> CastDiscovery::multicastInterfaces() const
{
  QList<QNetworkInterface> interfaces;
  for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces())
  {
    const auto flags = iface.flags();
    if (!(flags & QNetworkInterface::IsUp) || !(flags & QNetworkInterface::IsRunning) ||
        !(flags & QNetworkInterface::CanMulticast) || (flags & QNetworkInterface::IsLoopBack))
      continue;
    // Discovery is IPv4 only. The IPv4 socket cannot send on an interface
    // without an IPv4 address: setMulticastInterface() fails and the packet
    // would go out again on the previously selected interface.
    const QList<QNetworkAddressEntry> entries = iface.addressEntries();
    const bool hasIpv4 = std::any_of(entries.cbegin(), entries.cend(), [](const QNetworkAddressEntry& entry) {
      return entry.ip().protocol() == QAbstractSocket::IPv4Protocol;
    });
    if (hasIpv4)
      interfaces << iface;
  }
  return interfaces;
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::openSockets()
{
  m_localAddresses.clear();
  QStringList signature;
  const QList<QNetworkInterface> interfaces = multicastInterfaces();
  for (const QNetworkInterface& iface : interfaces)
  {
    for (const QNetworkAddressEntry& entry : iface.addressEntries())
    {
      if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol)
      {
        m_localAddresses.insert(entry.ip());
        signature << iface.name() + '=' + entry.ip().toString();
      }
    }
  }
  signature.sort();
  m_interfaceSignature = signature.join(',');

  // Port 5353 makes us a full querier (RFC 6762 section 5.2). Other mDNS
  // software usually holds the port too, so share it.
  auto* mdns = new QUdpSocket(this);
  if (mdns->bind(QHostAddress::AnyIPv4, MdnsPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
  {
    bool joined = false;
    for (const QNetworkInterface& iface : interfaces)
      joined = mdns->joinMulticastGroup(MdnsGroup, iface) || joined;
    if (!joined)
      joined = mdns->joinMulticastGroup(MdnsGroup);
    if (joined)
      m_mdnsSocket = mdns;
    else
    {
      qWarning() << "Cast discovery: could not join the mDNS group";
      delete mdns;
    }
  }
  else
  {
    qInfo() << "Cast discovery: mDNS port unavailable, using one-shot queries only:" << mdns->errorString();
    delete mdns;
  }

  // A private port for one-shot queries (section 5.1). Responders answer
  // them directly (section 6.7), which works even when port 5353 is held
  // exclusively by other software.
  auto* oneShot = new QUdpSocket(this);
  if (oneShot->bind(QHostAddress::AnyIPv4, 0))
    m_oneShotSocket = oneShot;
  else
    delete oneShot;

  for (QUdpSocket* socket : {m_mdnsSocket, m_oneShotSocket})
  {
    if (socket)
      connect(socket, &QUdpSocket::readyRead, this, [this, socket]() { readPending(socket); });
  }

  if (!m_mdnsSocket && !m_oneShotSocket)
    qWarning() << "Cast discovery: no usable sockets";
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::closeSockets()
{
  delete m_mdnsSocket;
  m_mdnsSocket = nullptr;
  delete m_oneShotSocket;
  m_oneShotSocket = nullptr;
}

/////////////////////////////////////////////////////////////////////////////////////////
bool CastDiscovery::checkInterfaces()
{
  QStringList signature;
  for (const QNetworkInterface& iface : multicastInterfaces())
  {
    for (const QNetworkAddressEntry& entry : iface.addressEntries())
    {
      if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol)
        signature << iface.name() + '=' + entry.ip().toString();
    }
  }
  signature.sort();
  if (signature.join(',') == m_interfaceSignature)
    return false;

  // A network came up, went away or changed address: rejoin the group on the
  // new interfaces and start a new round (section 5.4 "interface activation").
  qInfo() << "Cast discovery: network interfaces changed, searching again";
  closeSockets();
  openSockets();
  startRound();
  return true;
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::sendQuery(bool firstOfRound)
{
  const QDateTime now = QDateTime::currentDateTimeUtc();
  m_lastQuery = now;
  const QList<QNetworkInterface> interfaces = multicastInterfaces();

  auto sendAll = [&interfaces](QUdpSocket* socket, const QList<QByteArray>& packets) {
    // Packets of one multipacket query go out back to back (section 7.2).
    if (interfaces.isEmpty())
    {
      for (const QByteArray& packet : packets)
        socket->writeDatagram(packet, MdnsGroup, MdnsPort);
      return;
    }
    for (const QNetworkInterface& iface : interfaces)
    {
      // multicastInterfaces() lists only interfaces with an IPv4 address:
      // Qt 6 does not report a failure here, and a failed call would send
      // the packet again on the previously selected interface.
      socket->setMulticastInterface(iface);
      for (const QByteArray& packet : packets)
        socket->writeDatagram(packet, MdnsGroup, MdnsPort);
    }
  };

  if (m_mdnsSocket)
  {
    // QU on the first query of a round (section 5.4), never on retransmissions.
    sendAll(m_mdnsSocket, MdnsCastCache::buildQueries(firstOfRound, m_cache.knownAnswers(now),
                                                      MdnsCastCache::MaxQuerySize, m_cache.refreshQuestions(now)));
  }

  // One-shot query from the private port: at the start of each round, and on
  // every query when port 5353 is unavailable. Responders answer it directly
  // and ignore known answers in it, so send the bare question.
  if (m_oneShotSocket && (firstOfRound || !m_mdnsSocket))
    sendAll(m_oneShotSocket, {MdnsCastCache::buildQuery(false)});
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::readPending(QUdpSocket* socket)
{
  bool changed = false;
  bool covered = false;
  const QDateTime now = QDateTime::currentDateTimeUtc();
  const bool legacy = socket == m_oneShotSocket;
  while (socket->hasPendingDatagrams())
  {
    QByteArray packet;
    packet.resize(int(socket->pendingDatagramSize()));
    QHostAddress sender;
    quint16 senderPort = 0;
    if (socket->readDatagram(packet.data(), packet.size(), &sender, &senderPort) < 0)
      continue;

    // Another host's query that covers ours counts as our own query (section
    // 7.3). Our own queries loop back to us and are not counted.
    if (!legacy && !m_localAddresses.contains(sender) && m_cache.coversOurQuery(packet, now))
      covered = true;

    bool packetChanged = false;
    m_cache.ingest(packet, now, legacy, &packetChanged);
    changed = changed || packetChanged;
  }

  if (covered && m_nextContinuous.isValid() && !m_firstOfRound)
  {
    m_nextContinuous = now.addMSecs(m_intervalMs);
    m_intervalMs = std::min<qint64>(m_intervalMs * 2, MaxIntervalMs);
    m_lastQuery = now;
    schedule();
  }

  if (changed)
  {
    publishIfChanged();
    schedule(); // new records bring new refresh points
    scheduleExpiry();
  }
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::publishIfChanged()
{
  QStringList summary;
  for (const CastDevice& device : m_cache.devices())
    summary << device.id + '|' + device.name + '|' + device.address.toString() + ':' + QString::number(device.port);
  const QString joined = summary.join('\n');
  if (joined == m_lastPublished)
    return;
  m_lastPublished = joined;
  qInfo() << "Cast discovery:" << summary.size() << "receiver(s) found";
  emit devicesChanged();
}
