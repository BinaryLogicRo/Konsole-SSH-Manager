#pragma once

#include <QByteArray>
#include <QtGlobal>

#include <optional>

// ICMP and ICMPv6 echo messages as sent and received on the kernel's
// unprivileged ping sockets (SOCK_DGRAM with IPPROTO_ICMP or IPPROTO_ICMPV6).
// On those sockets the kernel fills in the identifier and the checksum, and a
// received message starts at the ICMP header, without an IP header.
namespace IcmpEcho
{
enum class Family {
    IPv4,
    IPv6,
};

// An echo request with the given sequence number and a short fixed payload.
QByteArray request(Family family, quint16 sequence);

// The sequence number of an echo reply, or nothing if the message is not one.
std::optional<quint16> replySequence(Family family, const QByteArray &message);
}
