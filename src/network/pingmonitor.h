#pragma once

#include "icmpecho.h"

#include <QElapsedTimer>
#include <QHash>
#include <QHostAddress>
#include <QList>
#include <QObject>
#include <QTimer>

class QSocketNotifier;

// Pings a set of addresses at a fixed interval and tracks which ones answer.
//
// It uses the kernel's unprivileged ping sockets, so it needs no root access
// and starts no programs. Everything runs in the event loop of the thread that
// owns the monitor: sending and reading never block. If the system doesn't
// allow ping sockets, the addresses stay Unknown.
class PingMonitor : public QObject
{
    Q_OBJECT

public:
    enum class Status {
        Unknown, // not pinged yet, or not answered just once
        Reachable,
        Unreachable,
    };

    static constexpr int DefaultIntervalMs = 3000;
    // Some firewalls block hosts that are pinged more often than this.
    static constexpr int MinimumIntervalMs = 1000;
    static constexpr int ReplyTimeoutMs = 1000;
    // A single lost reply doesn't mark a host unreachable.
    static constexpr int MissesBeforeUnreachable = 2;

    explicit PingMonitor(QObject *parent = nullptr);
    ~PingMonitor() override;

    // Keeps the status of addresses that stay in the list. New addresses are
    // first pinged in the next round. Null addresses are ignored.
    void setAddresses(const QList<QHostAddress> &addresses);

    // Values below MinimumIntervalMs are raised to it.
    void setInterval(int intervalMs);
    int interval() const;

    // While active, a round of pings goes out every interval, and one goes out
    // at once on activation unless the last round was too recent. While
    // inactive, no pings are sent and the sockets are closed; the last known
    // status of each address is kept.
    void setActive(bool active);
    bool isActive() const;

    // Forgets the status of every address.
    void reset();

    Status status(const QHostAddress &address) const;
    // Round trip of the last answered ping, or -1 when there is none.
    int roundTripMs(const QHostAddress &address) const;

Q_SIGNALS:
    // The address is passed as it was given to setAddresses().
    void statusChanged(const QHostAddress &address);

private:
    struct Target {
        QHostAddress address; // as given, including any IPv6 scope
        Status status = Status::Unknown;
        int misses = 0;
        int roundTripMs = -1;
        bool awaitingReply = false;
    };

    struct Socket {
        int fd = -1;
        QSocketNotifier *notifier = nullptr;
        bool failed = false; // the system refused to open it; don't try again
    };

    static QHostAddress key(const QHostAddress &address);
    void updateRunning();
    void sendRound();
    void onReplyTimeout();
    void readReplies(IcmpEcho::Family family);
    Socket *socketFor(IcmpEcho::Family family);
    void closeSockets();
    bool setStatus(Target &target, Status status, int roundTripMs);
    void emitChanged(const QList<QHostAddress> &addresses);

    QHash<QHostAddress, Target> m_targets; // keyed by key()
    Socket m_sockets[2]; // indexed by IcmpEcho::Family
    QTimer m_roundTimer;
    QTimer m_timeoutTimer;
    QElapsedTimer m_lastRound;
    quint16 m_sequence = 0;
    bool m_active = false;
};
