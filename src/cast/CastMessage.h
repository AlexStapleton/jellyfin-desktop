#ifndef CASTMESSAGE_H
#define CASTMESSAGE_H

#include <QByteArray>
#include <QString>
#include <optional>

// A Cast V2 channel message. The wire format is the protobuf message
// `extensions.api.cast_channel.CastMessage` (proto2) prefixed with its length
// as a 32-bit big-endian integer. Only string payloads are used here.
struct CastMessage
{
  QString sourceId;
  QString destinationId;
  QString nameSpace;
  QString payload;

  // Cast receivers reject frames larger than this.
  static constexpr int MaxFrameSize = 64 * 1024;

  // Encodes the message as a length-prefixed frame.
  QByteArray toFrame() const;

  // Decodes a protobuf body (without the length prefix). Returns nothing when
  // the body is malformed or carries a binary payload.
  static std::optional<CastMessage> fromBody(const QByteArray& body);
};

// Splits a byte stream into frames. Feed it everything read from the socket.
class CastFrameReader
{
public:
  void append(const QByteArray& data);

  // Returns the next complete frame body, or nothing if more data is needed.
  // Sets `error` when the stream announces an oversized frame.
  std::optional<QByteArray> next(bool& error);

private:
  QByteArray m_buffer;
  qsizetype m_offset = 0; // start of the first unread frame in m_buffer
};

#endif // CASTMESSAGE_H
