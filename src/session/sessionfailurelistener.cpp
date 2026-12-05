#include "sessionfailurelistener.h"
#include "logging.h"

#include <QCoreApplication>
#include <QLocalServer>
#include <QLocalSocket>
#include <QTimer>

#include <sys/socket.h>
#include <unistd.h>

#include <memory>

namespace
{
// A report is a few bytes; anything longer is not one.
constexpr qsizetype MaxReportSize = 32;
// A helper that connects but never finishes its report still counts as failed.
constexpr int ReportTimeoutMs = 2000;
}

SessionFailureListener::SessionFailureListener(QObject *parent)
    : QObject(parent)
    , m_server(new QLocalServer(this))
{
    m_server->setSocketOptions(QLocalServer::UserAccessOption);
    connect(m_server, &QLocalServer::newConnection, this, &SessionFailureListener::onNewConnection);
}

bool SessionFailureListener::listen(const QString &directory)
{
    // The process id makes the name unique, so an existing file can only be
    // left over from a crashed instance.
    const QString name = QStringLiteral("%1/konsole-ssh-manager-%2.socket").arg(directory).arg(QCoreApplication::applicationPid());
    QLocalServer::removeServer(name);
    if (!m_server->listen(name)) {
        qCWarning(KSSHM_TERMINAL) << "Cannot listen for failed sessions:" << m_server->errorString();
        return false;
    }
    return true;
}

QString SessionFailureListener::serverName() const
{
    return m_server->fullServerName();
}

void SessionFailureListener::onNewConnection()
{
    while (QLocalSocket *socket = m_server->nextPendingConnection()) {
        // The kernel records the peer when it connects; it can't be forged.
        struct ucred peer = {};
        socklen_t length = sizeof peer;
        const bool known = ::getsockopt(int(socket->socketDescriptor()), SOL_SOCKET, SO_PEERCRED, &peer, &length) == 0;
        if (!known || peer.uid != ::getuid()) {
            socket->abort();
            socket->deleteLater();
            continue;
        }

        // The helper sends its exit status as one line, then disconnects.
        const qint64 pid = peer.pid;
        auto received = std::make_shared<QByteArray>();
        auto done = std::make_shared<bool>(false);
        const auto finish = [this, socket, pid, received, done] {
            if (*done) {
                return;
            }
            *done = true;
            received->append(socket->readAll());
            const qsizetype end = received->indexOf('\n');
            bool ok = false;
            const int status = (end >= 0 ? received->left(end) : *received).trimmed().toInt(&ok);
            socket->abort();
            socket->deleteLater();
            Q_EMIT sessionFailed(pid, ok ? status : -1);
        };
        const auto readMore = [socket, received, finish] {
            received->append(socket->readAll());
            if (received->contains('\n') || received->size() > MaxReportSize) {
                finish();
            }
        };
        connect(socket, &QLocalSocket::readyRead, this, readMore);
        connect(socket, &QLocalSocket::disconnected, this, finish);
        QTimer::singleShot(ReportTimeoutMs, socket, finish);
        readMore();
        if (!*done && socket->state() != QLocalSocket::ConnectedState) {
            finish();
        }
    }
}
