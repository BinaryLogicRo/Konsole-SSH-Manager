#include "network/icmpecho.h"
#include "network/pingmonitor.h"
#include "network/pingtarget.h"

#include <QSignalSpy>
#include <QTest>

#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

Q_DECLARE_METATYPE(SshOption)

namespace
{
SshHost makeHost(const QStringList &patterns, const QList<SshOption> &options = {})
{
    SshHost host;
    host.patterns = patterns;
    host.options = options;
    return host;
}

// The system may not allow unprivileged ping sockets (net.ipv4.ping_group_range).
bool pingSocketsAllowed()
{
    const int fd = ::socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_ICMP);
    if (fd < 0) {
        return false;
    }
    ::close(fd);
    return true;
}
}

class TestPing : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void privateAddresses_data()
    {
        QTest::addColumn<QString>("address");
        QTest::addColumn<bool>("isPrivate");

        QTest::newRow("10/8") << QStringLiteral("10.20.30.40") << true;
        QTest::newRow("172.16/12 start") << QStringLiteral("172.16.0.1") << true;
        QTest::newRow("172.16/12 end") << QStringLiteral("172.31.255.254") << true;
        QTest::newRow("above 172.16/12") << QStringLiteral("172.32.0.1") << false;
        QTest::newRow("192.168/16") << QStringLiteral("192.168.1.10") << true;
        QTest::newRow("shared address space") << QStringLiteral("100.100.1.1") << true;
        QTest::newRow("above shared address space") << QStringLiteral("100.128.0.1") << false;
        QTest::newRow("IPv4 link-local") << QStringLiteral("169.254.10.1") << true;
        QTest::newRow("public IPv4") << QStringLiteral("8.8.8.8") << false;
        QTest::newRow("loopback") << QStringLiteral("127.0.0.1") << false;
        QTest::newRow("unique local") << QStringLiteral("fd12:3456::1") << true;
        QTest::newRow("IPv6 link-local") << QStringLiteral("fe80::1") << true;
        QTest::newRow("public IPv6") << QStringLiteral("2001:db8::1") << false;
        QTest::newRow("IPv6 loopback") << QStringLiteral("::1") << false;
    }

    void privateAddresses()
    {
        QFETCH(QString, address);
        QFETCH(bool, isPrivate);
        QCOMPARE(PingTarget::isPrivateAddress(QHostAddress(address)), isPrivate);
    }

    void nullAddressIsNotPrivate()
    {
        QVERIFY(!PingTarget::isPrivateAddress(QHostAddress()));
    }

    void literalAddresses_data()
    {
        QTest::addColumn<QString>("text");
        QTest::addColumn<QString>("expected"); // empty when the text isn't an address

        QTest::newRow("IPv4") << QStringLiteral("192.168.1.10") << QStringLiteral("192.168.1.10");
        QTest::newRow("quoted IPv4") << QStringLiteral("\"10.0.0.5\"") << QStringLiteral("10.0.0.5");
        QTest::newRow("short IPv4") << QStringLiteral("10.1") << QString();
        QTest::newRow("out of range") << QStringLiteral("10.0.0.256") << QString();
        QTest::newRow("host name") << QStringLiteral("nas.lan") << QString();
        QTest::newRow("token") << QStringLiteral("%h.lan") << QString();
        QTest::newRow("empty") << QString() << QString();
        QTest::newRow("IPv6") << QStringLiteral("fd00::1") << QStringLiteral("fd00::1");
        QTest::newRow("IPv6 with scope") << QStringLiteral("fe80::1%eth0") << QStringLiteral("fe80::1%eth0");
        QTest::newRow("not IPv6") << QStringLiteral("fd00:::zz") << QString();
    }

    void literalAddresses()
    {
        QFETCH(QString, text);
        QFETCH(QString, expected);
        const QHostAddress address = PingTarget::parseLiteralAddress(text);
        if (expected.isEmpty()) {
            QVERIFY(address.isNull());
        } else {
            QCOMPARE(address.toString(), expected);
        }
    }

    void hostAddresses_data()
    {
        QTest::addColumn<QStringList>("patterns");
        QTest::addColumn<QList<SshOption>>("options");
        QTest::addColumn<QString>("expected"); // empty when the host isn't pinged

        const QString lan = QStringLiteral("192.168.1.10");
        const auto hostName = [](const QString &value) {
            return SshOption{QStringLiteral("HostName"), value};
        };
        QTest::newRow("private host name") << QStringList{QStringLiteral("nas")} << QList<SshOption>{hostName(lan)} << lan;
        QTest::newRow("keyword case") << QStringList{QStringLiteral("nas")} << QList<SshOption>{{QStringLiteral("hostname"), lan}} << lan;
        QTest::newRow("address as alias") << QStringList{QStringLiteral("10.0.0.5")} << QList<SshOption>{} << QStringLiteral("10.0.0.5");
        QTest::newRow("public host name") << QStringList{QStringLiteral("web")} << QList<SshOption>{hostName(QStringLiteral("8.8.8.8"))} << QString();
        QTest::newRow("DNS host name") << QStringList{QStringLiteral("nas")} << QList<SshOption>{hostName(QStringLiteral("nas.lan"))} << QString();
        QTest::newRow("no host name") << QStringList{QStringLiteral("nas")} << QList<SshOption>{} << QString();
        QTest::newRow("proxy jump") << QStringList{QStringLiteral("db")}
                                    << QList<SshOption>{hostName(lan), {QStringLiteral("ProxyJump"), QStringLiteral("bastion")}} << QString();
        QTest::newRow("proxy jump none") << QStringList{QStringLiteral("db")}
                                         << QList<SshOption>{hostName(lan), {QStringLiteral("ProxyJump"), QStringLiteral("none")}} << lan;
        QTest::newRow("proxy command") << QStringList{QStringLiteral("db")}
                                       << QList<SshOption>{hostName(lan), {QStringLiteral("ProxyCommand"), QStringLiteral("nc -x proxy %h %p")}} << QString();
        QTest::newRow("wildcard") << QStringList{QStringLiteral("10.0.0.*")} << QList<SshOption>{} << QString();
        QTest::newRow("link-local without scope") << QStringList{QStringLiteral("printer")} << QList<SshOption>{hostName(QStringLiteral("fe80::1"))}
                                                  << QString();
        QTest::newRow("link-local with scope") << QStringList{QStringLiteral("printer")} << QList<SshOption>{hostName(QStringLiteral("fe80::1%eth0"))}
                                               << QStringLiteral("fe80::1%eth0");
    }

    void hostAddresses()
    {
        QFETCH(QStringList, patterns);
        QFETCH(QList<SshOption>, options);
        QFETCH(QString, expected);
        const QHostAddress address = PingTarget::addressFor(makeHost(patterns, options));
        if (expected.isEmpty()) {
            QVERIFY(address.isNull());
        } else {
            QCOMPARE(address.toString(), expected);
        }
    }

    void matchBlocksAreNotPinged()
    {
        SshHost host = makeHost({QStringLiteral("host"), QStringLiteral("10.0.0.5")}, {{QStringLiteral("HostName"), QStringLiteral("10.0.0.5")}});
        host.kind = SshHost::Kind::Match;
        QVERIFY(PingTarget::addressFor(host).isNull());
    }

    void echoRequest()
    {
        const QByteArray v4 = IcmpEcho::request(IcmpEcho::Family::IPv4, 0x1234);
        QVERIFY(v4.size() > 8);
        QCOMPARE(quint8(v4.at(0)), quint8(8));
        QCOMPARE(quint8(v4.at(1)), quint8(0));
        QCOMPARE(quint8(v4.at(6)), quint8(0x12));
        QCOMPARE(quint8(v4.at(7)), quint8(0x34));

        const QByteArray v6 = IcmpEcho::request(IcmpEcho::Family::IPv6, 7);
        QCOMPARE(quint8(v6.at(0)), quint8(128));
        QCOMPARE(quint8(v6.at(7)), quint8(7));
    }

    void echoReply()
    {
        QByteArray reply = IcmpEcho::request(IcmpEcho::Family::IPv4, 0xbeef);
        // A request is not a reply.
        QVERIFY(!IcmpEcho::replySequence(IcmpEcho::Family::IPv4, reply));
        reply[0] = char(0);
        const std::optional<quint16> sequence = IcmpEcho::replySequence(IcmpEcho::Family::IPv4, reply);
        QVERIFY(sequence);
        QCOMPARE(*sequence, quint16(0xbeef));
        // An IPv4 echo reply type means nothing on an ICMPv6 socket.
        QVERIFY(!IcmpEcho::replySequence(IcmpEcho::Family::IPv6, reply));

        QByteArray reply6 = IcmpEcho::request(IcmpEcho::Family::IPv6, 42);
        reply6[0] = char(129);
        const std::optional<quint16> sequence6 = IcmpEcho::replySequence(IcmpEcho::Family::IPv6, reply6);
        QVERIFY(sequence6);
        QCOMPARE(*sequence6, quint16(42));

        reply[1] = char(1); // non-zero code
        QVERIFY(!IcmpEcho::replySequence(IcmpEcho::Family::IPv4, reply));
        QVERIFY(!IcmpEcho::replySequence(IcmpEcho::Family::IPv4, QByteArray(7, '\0')));
    }

    void intervalHasAMinimum()
    {
        PingMonitor monitor;
        QCOMPARE(monitor.interval(), PingMonitor::DefaultIntervalMs);
        monitor.setInterval(200);
        QCOMPARE(monitor.interval(), PingMonitor::MinimumIntervalMs);
        monitor.setInterval(5000);
        QCOMPARE(monitor.interval(), 5000);
    }

    void unknownUntilPinged()
    {
        PingMonitor monitor;
        const QHostAddress address(QStringLiteral("192.168.1.10"));
        monitor.setAddresses({address, QHostAddress(), address});
        QCOMPARE(monitor.status(address), PingMonitor::Status::Unknown);
        QCOMPARE(monitor.roundTripMs(address), -1);
        QVERIFY(!monitor.isActive());
    }

    void loopbackAnswers()
    {
        if (!pingSocketsAllowed()) {
            QSKIP("This system doesn't allow unprivileged ping sockets.");
        }
        qRegisterMetaType<QHostAddress>();
        PingMonitor monitor;
        QSignalSpy changed(&monitor, &PingMonitor::statusChanged);
        const QHostAddress loopback(QHostAddress::LocalHost);
        monitor.setAddresses({loopback});
        monitor.setActive(true);
        QTRY_VERIFY_WITH_TIMEOUT(monitor.status(loopback) == PingMonitor::Status::Reachable, 3000);
        QVERIFY(monitor.roundTripMs(loopback) >= 0);
        QCOMPARE(changed.count(), 1);
        QCOMPARE(changed.first().first().value<QHostAddress>(), loopback);

        // Addresses that stay in the list keep their status.
        monitor.setAddresses({QHostAddress(QStringLiteral("10.0.0.5")), loopback});
        QCOMPARE(monitor.status(loopback), PingMonitor::Status::Reachable);

        // Stopping keeps the last status; resetting forgets it.
        monitor.setActive(false);
        QCOMPARE(monitor.status(loopback), PingMonitor::Status::Reachable);
        monitor.reset();
        QCOMPARE(monitor.status(loopback), PingMonitor::Status::Unknown);
        QCOMPARE(changed.count(), 2);
    }
};

QTEST_GUILESS_MAIN(TestPing)
#include "tst_ping.moc"
