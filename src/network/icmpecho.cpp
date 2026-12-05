#include "icmpecho.h"

namespace
{
// Message types from RFC 792 (ICMP) and RFC 4443 (ICMPv6).
constexpr quint8 EchoRequestV4 = 8;
constexpr quint8 EchoReplyV4 = 0;
constexpr quint8 EchoRequestV6 = 128;
constexpr quint8 EchoReplyV6 = 129;

// Type, code, checksum (2), identifier (2), sequence number (2).
constexpr int HeaderSize = 8;

constexpr char Payload[] = "ksshm-ping";
}

namespace IcmpEcho
{
QByteArray request(Family family, quint16 sequence)
{
    QByteArray message(HeaderSize, '\0');
    message[0] = char(family == Family::IPv4 ? EchoRequestV4 : EchoRequestV6);
    // Bytes 1 to 5 (code, checksum, identifier) stay zero; the kernel sets them.
    message[6] = char(sequence >> 8);
    message[7] = char(sequence & 0xff);
    message.append(Payload, int(sizeof(Payload) - 1));
    return message;
}

std::optional<quint16> replySequence(Family family, const QByteArray &message)
{
    if (message.size() < HeaderSize) {
        return std::nullopt;
    }
    const auto type = quint8(message.at(0));
    const auto code = quint8(message.at(1));
    if (type != (family == Family::IPv4 ? EchoReplyV4 : EchoReplyV6) || code != 0) {
        return std::nullopt;
    }
    return quint16((quint8(message.at(6)) << 8) | quint8(message.at(7)));
}
}
