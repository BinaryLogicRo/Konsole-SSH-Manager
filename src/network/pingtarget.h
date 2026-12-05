#pragma once

#include "sshconfig/sshhost.h"

#include <QHostAddress>
#include <QStringView>

// Decides which hosts the app pings to show whether they answer.
namespace PingTarget
{
// True for addresses that belong to a local or private network: the RFC 1918
// ranges, shared address space (100.64.0.0/10), IPv4 link-local, IPv6 unique
// local (fc00::/7) and IPv6 link-local (fe80::/10).
bool isPrivateAddress(const QHostAddress &address);

// Parses a literal IPv4 address in dotted-quad form or a literal IPv6 address
// (with an optional %scope). Host names and shortened IPv4 forms such as
// "10.1" give a null address. Surrounding double quotes are ignored.
QHostAddress parseLiteralAddress(QStringView text);

// The private address to ping for a host, or a null address if the host isn't
// pinged. Only the host's own entry counts: its HostName, or its alias when it
// has no HostName. Hosts reached through ProxyJump or ProxyCommand are never
// pinged, because their address is only reachable from the jump host. An IPv6
// link-local address needs a scope, such as fe80::1%eth0.
QHostAddress addressFor(const SshHost &host);
}
