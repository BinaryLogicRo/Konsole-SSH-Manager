#include "pingtarget.h"

#include <QRegularExpression>

#include <algorithm>

namespace
{
QStringView unquoted(QStringView text)
{
    text = text.trimmed();
    if (text.size() >= 2 && text.startsWith(u'"') && text.endsWith(u'"')) {
        text = text.mid(1, text.size() - 2);
    }
    return text;
}

// A ProxyJump or ProxyCommand of "none" turns the option off.
bool usesProxy(const SshHost &host)
{
    for (const auto keyword : {u"ProxyJump", u"ProxyCommand"}) {
        const QString value = host.optionValue(keyword);
        if (!value.isEmpty() && unquoted(value).compare(u"none", Qt::CaseInsensitive) != 0) {
            return true;
        }
    }
    return false;
}
}

namespace PingTarget
{
bool isPrivateAddress(const QHostAddress &address)
{
    static const QList<QPair<QHostAddress, int>> ranges = {
        QHostAddress::parseSubnet(QStringLiteral("10.0.0.0/8")),
        QHostAddress::parseSubnet(QStringLiteral("172.16.0.0/12")),
        QHostAddress::parseSubnet(QStringLiteral("192.168.0.0/16")),
        QHostAddress::parseSubnet(QStringLiteral("100.64.0.0/10")),
        QHostAddress::parseSubnet(QStringLiteral("169.254.0.0/16")),
        QHostAddress::parseSubnet(QStringLiteral("fc00::/7")),
        QHostAddress::parseSubnet(QStringLiteral("fe80::/10")),
    };
    if (address.isNull()) {
        return false;
    }
    return std::any_of(ranges.cbegin(), ranges.cend(), [&address](const QPair<QHostAddress, int> &range) {
        return address.isInSubnet(range);
    });
}

QHostAddress parseLiteralAddress(QStringView text)
{
    static const QRegularExpression dottedQuad(QStringLiteral("^[0-9]{1,3}(\\.[0-9]{1,3}){3}$"));
    const QString value = unquoted(text).toString();
    if (value.isEmpty()) {
        return {};
    }
    const bool ipv6 = value.contains(QLatin1Char(':'));
    if (!ipv6 && !dottedQuad.match(value).hasMatch()) {
        return {};
    }
    QHostAddress address;
    if (!address.setAddress(value)) {
        return {};
    }
    const auto expected = ipv6 ? QAbstractSocket::IPv6Protocol : QAbstractSocket::IPv4Protocol;
    return address.protocol() == expected ? address : QHostAddress();
}

QHostAddress addressFor(const SshHost &host)
{
    if (!host.isConnectable() || usesProxy(host)) {
        return {};
    }
    const QString hostName = host.optionValue(u"HostName");
    const QHostAddress address = parseLiteralAddress(hostName.isEmpty() ? host.alias() : hostName);
    if (!isPrivateAddress(address)) {
        return {};
    }
    if (address.protocol() == QAbstractSocket::IPv6Protocol && address.isLinkLocal() && address.scopeId().isEmpty()) {
        return {};
    }
    return address;
}
}
