#include "pingmonitor.h"
#include "logging.h"

#include <QNetworkInterface>
#include <QSocketNotifier>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>

namespace
{
IcmpEcho::Family familyOf(const QHostAddress &address)
{
    return address.protocol() == QAbstractSocket::IPv6Protocol ? IcmpEcho::Family::IPv6 : IcmpEcho::Family::IPv4;
}

bool toSocketAddress(const QHostAddress &address, sockaddr_storage &storage, socklen_t &length)
{
    std::memset(&storage, 0, sizeof(storage));
    if (address.protocol() == QAbstractSocket::IPv4Protocol) {
        auto *in = reinterpret_cast<sockaddr_in *>(&storage);
        in->sin_family = AF_INET;
        in->sin_addr.s_addr = htonl(address.toIPv4Address());
        length = sizeof(sockaddr_in);
        return true;
    }
    if (address.protocol() == QAbstractSocket::IPv6Protocol) {
        auto *in6 = reinterpret_cast<sockaddr_in6 *>(&storage);
        in6->sin6_family = AF_INET6;
        const Q_IPV6ADDR bytes = address.toIPv6Address();
        std::memcpy(&in6->sin6_addr, bytes.c, sizeof(bytes.c));
        const QString scope = address.scopeId();
        if (!scope.isEmpty()) {
            bool numeric = false;
            const uint index = scope.toUInt(&numeric);
            in6->sin6_scope_id = numeric ? index : uint(QNetworkInterface::interfaceIndexFromName(scope));
        }
        length = sizeof(sockaddr_in6);
        return true;
    }
    return false;
}
}

PingMonitor::PingMonitor(QObject *parent)
    : QObject(parent)
{
    m_roundTimer.setInterval(DefaultIntervalMs);
    m_timeoutTimer.setSingleShot(true);
    m_timeoutTimer.setInterval(ReplyTimeoutMs);
    connect(&m_roundTimer, &QTimer::timeout, this, &PingMonitor::sendRound);
    connect(&m_timeoutTimer, &QTimer::timeout, this, &PingMonitor::onReplyTimeout);
}

PingMonitor::~PingMonitor()
{
    closeSockets();
}

QHostAddress PingMonitor::key(const QHostAddress &address)
{
    // Replies carry the interface index as their scope, not the name the
    // configuration used, so addresses are matched without it.
    QHostAddress result = address;
    result.setScopeId(QString());
    return result;
}

void PingMonitor::setAddresses(const QList<QHostAddress> &addresses)
{
    QHash<QHostAddress, Target> targets;
    for (const QHostAddress &address : addresses) {
        if (address.isNull()) {
            continue;
        }
        const QHostAddress k = key(address);
        if (targets.contains(k)) {
            continue;
        }
        Target target = m_targets.value(k);
        target.address = address;
        targets.insert(k, target);
    }
    m_targets = targets;
    updateRunning();
}

void PingMonitor::setInterval(int intervalMs)
{
    m_roundTimer.setInterval(std::max(intervalMs, MinimumIntervalMs));
}

int PingMonitor::interval() const
{
    return m_roundTimer.interval();
}

void PingMonitor::setActive(bool active)
{
    if (m_active == active) {
        return;
    }
    m_active = active;
    updateRunning();
}

bool PingMonitor::isActive() const
{
    return m_active;
}

void PingMonitor::reset()
{
    QList<QHostAddress> changed;
    for (Target &target : m_targets) {
        target.misses = 0;
        target.awaitingReply = false;
        if (setStatus(target, Status::Unknown, -1)) {
            changed.append(target.address);
        }
    }
    emitChanged(changed);
}

PingMonitor::Status PingMonitor::status(const QHostAddress &address) const
{
    const auto it = m_targets.constFind(key(address));
    return it == m_targets.constEnd() ? Status::Unknown : it->status;
}

int PingMonitor::roundTripMs(const QHostAddress &address) const
{
    const auto it = m_targets.constFind(key(address));
    return it == m_targets.constEnd() ? -1 : it->roundTripMs;
}

void PingMonitor::updateRunning()
{
    const bool run = m_active && !m_targets.isEmpty();
    if (run == m_roundTimer.isActive()) {
        return;
    }
    if (!run) {
        m_roundTimer.stop();
        m_timeoutTimer.stop();
        for (Target &target : m_targets) {
            target.awaitingReply = false;
        }
        closeSockets();
        return;
    }
    m_roundTimer.start();
    if (!m_lastRound.isValid() || m_lastRound.elapsed() >= MinimumIntervalMs) {
        sendRound();
    }
}

void PingMonitor::sendRound()
{
    // With the shortest interval, the previous round may still be waiting.
    if (m_timeoutTimer.isActive()) {
        m_timeoutTimer.stop();
        onReplyTimeout();
    }
    m_lastRound.start();
    ++m_sequence;
    bool awaiting = false;
    QList<QHostAddress> changed;
    for (Target &target : m_targets) {
        target.awaitingReply = false;
        const IcmpEcho::Family family = familyOf(target.address);
        Socket *socket = socketFor(family);
        sockaddr_storage destination;
        socklen_t length = 0;
        if (!socket || !toSocketAddress(target.address, destination, length)) {
            continue;
        }
        const QByteArray request = IcmpEcho::request(family, m_sequence);
        const ssize_t sent = ::sendto(socket->fd, request.constData(), size_t(request.size()), 0, reinterpret_cast<const sockaddr *>(&destination), length);
        if (sent == ssize_t(request.size())) {
            target.awaitingReply = true;
            awaiting = true;
            continue;
        }
        // For example, no route to the network: the host can't answer.
        ++target.misses;
        if (target.misses >= MissesBeforeUnreachable && setStatus(target, Status::Unreachable, -1)) {
            changed.append(target.address);
        }
    }
    if (awaiting) {
        m_timeoutTimer.start();
    }
    emitChanged(changed);
}

void PingMonitor::onReplyTimeout()
{
    QList<QHostAddress> changed;
    for (Target &target : m_targets) {
        if (!target.awaitingReply) {
            continue;
        }
        target.awaitingReply = false;
        ++target.misses;
        if (target.misses >= MissesBeforeUnreachable && setStatus(target, Status::Unreachable, -1)) {
            changed.append(target.address);
        }
    }
    emitChanged(changed);
}

void PingMonitor::readReplies(IcmpEcho::Family family)
{
    const Socket &socket = m_sockets[int(family)];
    if (socket.fd < 0) {
        return;
    }
    QList<QHostAddress> changed;
    char buffer[1500];
    for (;;) {
        sockaddr_storage source;
        socklen_t length = sizeof(source);
        const ssize_t received = ::recvfrom(socket.fd, buffer, sizeof(buffer), 0, reinterpret_cast<sockaddr *>(&source), &length);
        if (received < 0) {
            if (errno == EINTR) {
                continue;
            }
            break; // EAGAIN: nothing more to read
        }
        const std::optional<quint16> sequence = IcmpEcho::replySequence(family, QByteArray::fromRawData(buffer, int(received)));
        if (!sequence || *sequence != m_sequence) {
            continue; // not a reply, or a late reply to an earlier round
        }
        const auto it = m_targets.find(key(QHostAddress(reinterpret_cast<const sockaddr *>(&source))));
        if (it == m_targets.end() || !it->awaitingReply) {
            continue;
        }
        it->awaitingReply = false;
        it->misses = 0;
        if (setStatus(*it, Status::Reachable, int(m_lastRound.elapsed()))) {
            changed.append(it->address);
        }
    }
    emitChanged(changed);
}

PingMonitor::Socket *PingMonitor::socketFor(IcmpEcho::Family family)
{
    Socket &socket = m_sockets[int(family)];
    if (socket.fd >= 0) {
        return &socket;
    }
    if (socket.failed) {
        return nullptr;
    }
    const bool ipv6 = family == IcmpEcho::Family::IPv6;
    socket.fd = ::socket(ipv6 ? AF_INET6 : AF_INET, SOCK_DGRAM | SOCK_NONBLOCK | SOCK_CLOEXEC, ipv6 ? int(IPPROTO_ICMPV6) : int(IPPROTO_ICMP));
    if (socket.fd < 0) {
        socket.failed = true;
        // Usually net.ipv4.ping_group_range doesn't include the user's group.
        qCWarning(KSSHM_PING, "Can't open an unprivileged %s ping socket, so hosts won't be pinged: %s", ipv6 ? "ICMPv6" : "ICMP", std::strerror(errno));
        return nullptr;
    }
    socket.notifier = new QSocketNotifier(socket.fd, QSocketNotifier::Read, this);
    connect(socket.notifier, &QSocketNotifier::activated, this, [this, family] {
        readReplies(family);
    });
    return &socket;
}

void PingMonitor::closeSockets()
{
    for (Socket &socket : m_sockets) {
        if (socket.notifier) {
            // This may run from a slot connected to the notifier's own signal.
            socket.notifier->setEnabled(false);
            socket.notifier->deleteLater();
            socket.notifier = nullptr;
        }
        if (socket.fd >= 0) {
            ::close(socket.fd);
            socket.fd = -1;
        }
    }
}

bool PingMonitor::setStatus(Target &target, Status status, int roundTripMs)
{
    const bool changed = target.status != status || target.roundTripMs != roundTripMs;
    target.status = status;
    target.roundTripMs = roundTripMs;
    return changed;
}

void PingMonitor::emitChanged(const QList<QHostAddress> &addresses)
{
    for (const QHostAddress &address : addresses) {
        Q_EMIT statusChanged(address);
    }
}
