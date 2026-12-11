#include "CastMessage.h"

#include <QtEndian>

namespace
{
// Field numbers from cast_channel.proto.
enum Field
{
  ProtocolVersion = 1,
  SourceId = 2,
  DestinationId = 3,
  Namespace = 4,
  PayloadType = 5,
  PayloadUtf8 = 6,
  PayloadBinary = 7
};

enum WireType
{
  Varint = 0,
  Fixed64 = 1,
  LengthDelimited = 2,
  Fixed32 = 5
};

void writeVarint(QByteArray& out, quint64 value)
{
  do
  {
    quint8 byte = value & 0x7f;
    value >>= 7;
    if (value)
      byte |= 0x80;
    out.append(char(byte));
  } while (value);
}

void writeKey(QByteArray& out, int field, WireType type)
{
  writeVarint(out, (quint64(field) << 3) | type);
}

void writeString(QByteArray& out, int field, const QString& value)
{
  const QByteArray utf8 = value.toUtf8();
  writeKey(out, field, LengthDelimited);
  writeVarint(out, quint64(utf8.size()));
  out.append(utf8);
}

// Largest protobuf field number (2^29 - 1).
constexpr quint64 MaxFieldNumber = 0x1FFFFFFF;

bool readVarint(const QByteArray& in, int& pos, quint64& value)
{
  value = 0;
  for (int shift = 0; shift < 64; shift += 7)
  {
    if (pos >= in.size())
      return false;
    const quint8 byte = quint8(in.at(pos++));
    // The tenth byte holds only the top bit of a 64-bit value.
    if (shift == 63 && byte > 1)
      return false;
    value |= quint64(byte & 0x7f) << shift;
    if (!(byte & 0x80))
      return true;
  }
  return false;
}
}

/////////////////////////////////////////////////////////////////////////////////////////
QByteArray CastMessage::toFrame() const
{
  QByteArray body;
  // proto2 required fields are always written, including zero enum values.
  writeKey(body, ProtocolVersion, Varint);
  writeVarint(body, 0); // CASTV2_1_0
  writeString(body, SourceId, sourceId);
  writeString(body, DestinationId, destinationId);
  writeString(body, Namespace, nameSpace);
  writeKey(body, PayloadType, Varint);
  writeVarint(body, 0); // STRING
  writeString(body, PayloadUtf8, payload);

  QByteArray frame(4, '\0');
  qToBigEndian<quint32>(quint32(body.size()), frame.data());
  frame.append(body);
  return frame;
}

/////////////////////////////////////////////////////////////////////////////////////////
std::optional<CastMessage> CastMessage::fromBody(const QByteArray& body)
{
  CastMessage message;
  bool hasPayload = false;
  quint64 payloadType = 0;
  int pos = 0;

  while (pos < body.size())
  {
    quint64 key;
    if (!readVarint(body, pos, key))
      return std::nullopt;
    // Field 0 is invalid, and larger numbers than 2^29 - 1 would alias the
    // known fields once cast to int.
    if ((key >> 3) == 0 || (key >> 3) > MaxFieldNumber)
      return std::nullopt;
    const int field = int(key >> 3);
    const int type = int(key & 0x7);

    switch (type)
    {
      case Varint:
      {
        quint64 value;
        if (!readVarint(body, pos, value))
          return std::nullopt;
        if (field == PayloadType)
          payloadType = value;
        break;
      }
      case LengthDelimited:
      {
        quint64 length;
        if (!readVarint(body, pos, length) || length > quint64(body.size() - pos))
          return std::nullopt;
        const QByteArray bytes = body.mid(pos, int(length));
        pos += int(length);
        const QString text = QString::fromUtf8(bytes);
        if (field == SourceId)
          message.sourceId = text;
        else if (field == DestinationId)
          message.destinationId = text;
        else if (field == Namespace)
          message.nameSpace = text;
        else if (field == PayloadUtf8)
        {
          message.payload = text;
          hasPayload = true;
        }
        break;
      }
      case Fixed64:
        if (body.size() - pos < 8)
          return std::nullopt;
        pos += 8;
        break;
      case Fixed32:
        if (body.size() - pos < 4)
          return std::nullopt;
        pos += 4;
        break;
      default:
        return std::nullopt;
    }
  }

  if (payloadType != 0 || !hasPayload || message.nameSpace.isEmpty())
    return std::nullopt;
  return message;
}

/////////////////////////////////////////////////////////////////////////////////////////
void CastFrameReader::append(const QByteArray& data)
{
  // Drop the frames already read once per append rather than once per frame.
  if (m_offset > 0)
  {
    m_buffer.remove(0, m_offset);
    m_offset = 0;
  }
  m_buffer.append(data);
}

/////////////////////////////////////////////////////////////////////////////////////////
std::optional<QByteArray> CastFrameReader::next(bool& error)
{
  error = false;
  const qsizetype available = m_buffer.size() - m_offset;
  if (available < 4)
    return std::nullopt;

  const quint32 length = qFromBigEndian<quint32>(m_buffer.constData() + m_offset);
  if (length > quint32(CastMessage::MaxFrameSize))
  {
    error = true;
    m_buffer.clear();
    m_offset = 0;
    return std::nullopt;
  }
  if (quint64(available - 4) < length)
    return std::nullopt;

  QByteArray body = m_buffer.mid(m_offset + 4, qsizetype(length));
  m_offset += 4 + qsizetype(length);
  return body;
}
