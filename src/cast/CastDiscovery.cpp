#include "CastDiscovery.h"

#include <QDebug>
#include <QNetworkInterface>
#include <QUdpSocket>
#include <QtEndian>

#include <algorithm>

namespace
{
const QHostAddress MdnsGroup(QStringLiteral("224.0.0.251"));
constexpr quint16 MdnsPort = 5353;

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
    labels << QString::fromUtf8(packet.mid(cursor + 1, length));
    cursor += 1 + length;
  }

  if (!jumped)
    pos = cursor;
  name = labels.join('.');
  return true;
}

bool readU16(const QByteArray& packet, int pos, quint16& value)
{
  if (pos + 2 > packet.size())
    return false;
  value = qFromBigEndian<quint16>(packet.constData() + pos);
  return true;
}

bool readU32(const QByteArray& packet, int pos, quint32& value)
{
  if (pos + 4 > packet.size())
    return false;
  value = qFromBigEndian<quint32>(packet.constData() + pos);
  return true;
}

void appendName(QByteArray& out, const QString& name)
{
  for (const QString& label : name.split('.', Qt::SkipEmptyParts))
  {
    const QByteArray bytes = label.toUtf8();
    out.append(char(bytes.size()));
    out.append(bytes);
  }
  out.append('\0');
}

QString key(const QString& name)
{
  return name.toLower();
}
}

const QString MdnsCastCache::ServiceName = QStringLiteral("_googlecast._tcp.local");

/////////////////////////////////////////////////////////////////////////////////////////
QByteArray MdnsCastCache::buildQuery(bool unicastResponse)
{
  QByteArray packet(12, '\0');
  qToBigEndian<quint16>(1, packet.data() + 4); // one question
  appendName(packet, ServiceName);
  QByteArray tail(4, '\0');
  qToBigEndian<quint16>(TypePtr, tail.data());
  qToBigEndian<quint16>(unicastResponse ? 0x8001 : 0x0001, tail.data() + 2);
  packet.append(tail);
  return packet;
}

/////////////////////////////////////////////////////////////////////////////////////////
bool MdnsCastCache::ingest(const QByteArray& packet, const QDateTime& now)
{
  quint16 flags, questions, answers, authorities, additionals;
  if (!readU16(packet, 2, flags) || !readU16(packet, 4, questions) || !readU16(packet, 6, answers) ||
      !readU16(packet, 8, authorities) || !readU16(packet, 10, additionals))
    return false;

  // Only responses carry records we can use.
  if (!(flags & 0x8000))
    return true;

  int pos = 12;
  for (int i = 0; i < questions; i++)
  {
    QString name;
    if (!readName(packet, pos, name) || pos + 4 > packet.size())
      return false;
    pos += 4;
  }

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

    if ((rrClass & 0x7fff) != 1)
      continue;
    const QDateTime expires = now.addSecs(qint64(ttl));

    switch (type)
    {
      case TypePtr:
      {
        if (key(name) != key(ServiceName))
          break;
        int cursor = dataStart;
        QString instance;
        if (!readName(packet, cursor, instance))
          return false;
        if (ttl == 0)
          m_instances.remove(key(instance));
        else
          m_instances.insert(key(instance), expires);
        break;
      }
      case TypeSrv:
      {
        quint16 port;
        if (!readU16(packet, dataStart + 4, port))
          return false;
        int cursor = dataStart + 6;
        QString target;
        if (!readName(packet, cursor, target))
          return false;
        if (ttl == 0)
          m_srv.remove(key(name));
        else
          m_srv.insert(key(name), Srv{target, port, expires});
        break;
      }
      case TypeTxt:
      {
        Txt txt;
        txt.expires = expires;
        int cursor = dataStart;
        while (cursor < dataEnd)
        {
          const int length = quint8(packet.at(cursor));
          if (cursor + 1 + length > dataEnd)
            return false;
          const QString entry = QString::fromUtf8(packet.mid(cursor + 1, length));
          const int eq = entry.indexOf('=');
          if (eq > 0)
            txt.values.insert(entry.left(eq).toLower(), entry.mid(eq + 1));
          cursor += 1 + length;
        }
        if (ttl == 0)
          m_txt.remove(key(name));
        else
          m_txt.insert(key(name), txt);
        break;
      }
      case TypeA:
      {
        quint32 ipv4;
        if (rdLength != 4 || !readU32(packet, dataStart, ipv4))
          return false;
        if (ttl == 0)
          m_addresses.remove(key(name));
        else
          m_addresses.insert(key(name), Address{QHostAddress(ipv4), expires});
        break;
      }
      default:
        break;
    }
  }
  return true;
}

/////////////////////////////////////////////////////////////////////////////////////////
QList<CastDevice> MdnsCastCache::devices() const
{
  QList<CastDevice> result;
  for (auto it = m_instances.cbegin(); it != m_instances.cend(); ++it)
  {
    const auto srv = m_srv.constFind(it.key());
    if (srv == m_srv.cend() || srv->port == 0)
      continue;
    const auto address = m_addresses.constFind(key(srv->target));
    if (address == m_addresses.cend())
      continue;

    CastDevice device;
    device.address = address->address;
    device.port = srv->port;
    const auto txt = m_txt.constFind(it.key());
    if (txt != m_txt.cend())
    {
      device.id = txt->values.value("id");
      device.name = txt->values.value("fn");
      device.model = txt->values.value("md");
    }
    if (device.id.isEmpty())
      device.id = it.key();
    if (device.name.isEmpty())
      device.name = it.key().section('.', 0, 0);
    result << device;
  }

  std::sort(result.begin(), result.end(), [](const CastDevice& a, const CastDevice& b) {
    return a.name.localeAwareCompare(b.name) < 0;
  });
  return result;
}

/////////////////////////////////////////////////////////////////////////////////////////
void MdnsCastCache::expire(const QDateTime& now)
{
  for (auto it = m_instances.begin(); it != m_instances.end();)
    it = it.value() <= now ? m_instances.erase(it) : std::next(it);
  for (auto it = m_srv.begin(); it != m_srv.end();)
    it = it->expires <= now ? m_srv.erase(it) : std::next(it);
  for (auto it = m_txt.begin(); it != m_txt.end();)
    it = it->expires <= now ? m_txt.erase(it) : std::next(it);
  for (auto it = m_addresses.begin(); it != m_addresses.end();)
    it = it->expires <= now ? m_addresses.erase(it) : std::next(it);
}

/////////////////////////////////////////////////////////////////////////////////////////
CastDiscovery::CastDiscovery(QObject* parent) : QObject(parent)
{
  connect(&m_queryTimer, &QTimer::timeout, this, [this]() {
    sendQuery();
    // A short burst finds devices quickly, then query occasionally.
    m_burst++;
    m_queryTimer.setInterval(m_burst < 3 ? 1000 * m_burst : 30000);
  });
  m_expireTimer.setInterval(10000);
  connect(&m_expireTimer, &QTimer::timeout, this, [this]() {
    m_cache.expire();
    publishIfChanged();
  });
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
  m_burst = 0;
  sendQuery();
  m_queryTimer.start(1000);
  m_expireTimer.start();
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::stop()
{
  m_running = false;
  m_queryTimer.stop();
  m_expireTimer.stop();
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
  sendQuery();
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
void CastDiscovery::openSockets()
{
  // Listen on the mDNS port for multicast answers. Other mDNS software usually
  // holds the port too, so share it.
  auto* multicast = new QUdpSocket(this);
  if (multicast->bind(QHostAddress::AnyIPv4, MdnsPort, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint))
  {
    bool joined = false;
    for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces())
    {
      const auto flags = iface.flags();
      if ((flags & QNetworkInterface::IsUp) && (flags & QNetworkInterface::IsRunning) &&
          (flags & QNetworkInterface::CanMulticast) && !(flags & QNetworkInterface::IsLoopBack))
        joined = multicast->joinMulticastGroup(MdnsGroup, iface) || joined;
    }
    if (!joined)
      joined = multicast->joinMulticastGroup(MdnsGroup);
    if (joined)
      m_sockets << multicast;
    else
    {
      qWarning() << "Cast discovery: could not join the mDNS group";
      delete multicast;
    }
  }
  else
  {
    qInfo() << "Cast discovery: mDNS port unavailable:" << multicast->errorString();
    delete multicast;
  }

  // Also query from a private port. Responders answer such queries directly,
  // which works even when the mDNS port is held exclusively.
  auto* unicast = new QUdpSocket(this);
  if (unicast->bind(QHostAddress::AnyIPv4, 0))
    m_sockets << unicast;
  else
    delete unicast;

  for (QUdpSocket* socket : m_sockets)
    connect(socket, &QUdpSocket::readyRead, this, [this, socket]() { readPending(socket); });

  if (m_sockets.isEmpty())
    qWarning() << "Cast discovery: no usable sockets";
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::closeSockets()
{
  qDeleteAll(m_sockets);
  m_sockets.clear();
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::sendQuery()
{
  QList<QNetworkInterface> interfaces;
  for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces())
  {
    const auto flags = iface.flags();
    if ((flags & QNetworkInterface::IsUp) && (flags & QNetworkInterface::IsRunning) &&
        (flags & QNetworkInterface::CanMulticast) && !(flags & QNetworkInterface::IsLoopBack))
      interfaces << iface;
  }

  for (QUdpSocket* socket : m_sockets)
  {
    // Queries from the mDNS port get multicast answers. Queries from the
    // private port are legacy queries, which responders answer directly.
    const QByteArray query = MdnsCastCache::buildQuery(false);
    if (interfaces.isEmpty())
    {
      socket->writeDatagram(query, MdnsGroup, MdnsPort);
      continue;
    }
    for (const QNetworkInterface& iface : interfaces)
    {
      socket->setMulticastInterface(iface);
      socket->writeDatagram(query, MdnsGroup, MdnsPort);
    }
  }
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastDiscovery::readPending(QUdpSocket* socket)
{
  bool changed = false;
  while (socket->hasPendingDatagrams())
  {
    QByteArray packet;
    packet.resize(int(socket->pendingDatagramSize()));
    if (socket->readDatagram(packet.data(), packet.size()) < 0)
      continue;
    changed = m_cache.ingest(packet) || changed;
  }
  if (changed)
    publishIfChanged();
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
