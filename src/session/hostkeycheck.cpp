#include "hostkeycheck.h"
#include "logging.h"
#include "sshagent/sshagentformat.h"
#include "sshconfig/sshhost.h"
#include "sshconfig/sshresolver.h"

#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QProcessEnvironment>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>

#include <KLocalizedString>

#include <algorithm>

namespace
{
constexpr int CheckTimeoutMs = 20000;
constexpr int RemoveTimeoutMs = 10000;

// The name goes to `ssh-keygen -R` as one argument, so it must not look like an
// option or hold anything but the name.
bool isSafeHostName(const QString &name)
{
    if (name.isEmpty() || name.startsWith(QLatin1Char('-'))) {
        return false;
    }
    return std::none_of(name.cbegin(), name.cend(), [](QChar c) {
        return c.isSpace() || c.category() == QChar::Other_Control;
    });
}
}

std::optional<ChangedHostKey> HostKeyFormat::parseChangedKey(const QByteArray &sshOutput)
{
    const QString text = QString::fromUtf8(sshOutput);
    if (!text.contains(QLatin1String("REMOTE HOST IDENTIFICATION HAS CHANGED"))) {
        return std::nullopt;
    }
    // OpenSSH 10 quotes the suggested command's arguments with ', older versions with ".
    static const QRegularExpression removeCommand(QStringLiteral(R"(ssh-keygen -f (['"])([^\r\n]+?)\1 -R (['"])([^\r\n]+?)\3)"));
    static const QRegularExpression newKey(QStringLiteral(R"(The fingerprint for the (\S+) key sent by the remote host is\s+(SHA256:[A-Za-z0-9+/]+))"));

    const QRegularExpressionMatch command = removeCommand.match(text);
    if (!command.hasMatch()) {
        return std::nullopt;
    }
    ChangedHostKey key;
    key.knownHostsFile = command.captured(2);
    key.hostName = command.captured(4);
    if (!QDir::isAbsolutePath(key.knownHostsFile) || !isSafeHostName(key.hostName)) {
        return std::nullopt;
    }
    const QRegularExpressionMatch fingerprint = newKey.match(text);
    if (fingerprint.hasMatch()) {
        key.keyType = fingerprint.captured(1);
        key.fingerprint = fingerprint.captured(2);
    }
    return key;
}

HostKeyChecker::HostKeyChecker(QObject *parent)
    : QObject(parent)
{
}

HostKeyChecker::~HostKeyChecker()
{
    cancel();
}

QStringList HostKeyChecker::checkArguments(const QString &alias)
{
    // ssh checks the host key before authentication, so offering no method
    // learns the result without logging in. The remote command never runs.
    return {
        QStringLiteral("-o"),
        QStringLiteral("BatchMode=yes"),
        QStringLiteral("-o"),
        QStringLiteral("PreferredAuthentications=none"),
        QStringLiteral("-o"),
        QStringLiteral("StrictHostKeyChecking=yes"),
        QStringLiteral("-o"),
        QStringLiteral("UpdateHostKeys=no"),
        // A shared connection would skip the host key check.
        QStringLiteral("-o"),
        QStringLiteral("ControlMaster=no"),
        QStringLiteral("-o"),
        QStringLiteral("ControlPath=none"),
        QStringLiteral("-o"),
        QStringLiteral("ConnectTimeout=10"),
        // The warning is logged at this level; a quieter LogLevel would hide it.
        QStringLiteral("-o"),
        QStringLiteral("LogLevel=INFO"),
        QStringLiteral("-o"),
        QStringLiteral("ClearAllForwardings=yes"),
        QStringLiteral("-o"),
        QStringLiteral("ForwardAgent=no"),
        QStringLiteral("-o"),
        QStringLiteral("PermitLocalCommand=no"),
        QStringLiteral("-o"),
        QStringLiteral("RequestTTY=no"),
        alias,
        QStringLiteral("true"),
    };
}

bool HostKeyChecker::check(const QString &alias)
{
    const QString program = SshResolver::sshProgram();
    if (program.isEmpty() || !SshValidation::isValidAlias(alias) || isBusy()) {
        return false;
    }
    QProcess *process = startProcess(program, checkArguments(alias));
    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, [this, process] {
        const std::optional<ChangedHostKey> key = HostKeyFormat::parseChangedKey(process->readAllStandardError());
        m_process = nullptr;
        process->deleteLater();
        // ssh may name a file only root can change, such as /etc/ssh/ssh_known_hosts.
        const QFileInfo file(key ? key->knownHostsFile : QString());
        const bool changed = key && file.isFile() && file.isWritable();
        qCDebug(KSSHM_TERMINAL) << "Host key check finished; changed:" << changed;
        Q_EMIT checked(changed, changed ? *key : ChangedHostKey{});
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            m_process = nullptr;
            process->deleteLater();
            Q_EMIT checked(false, ChangedHostKey{});
        }
    });
    QTimer::singleShot(CheckTimeoutMs, process, [process] {
        process->kill();
    });
    process->start();
    return true;
}

bool HostKeyChecker::removeOldKey(const ChangedHostKey &key)
{
    const QString program = QStandardPaths::findExecutable(QStringLiteral("ssh-keygen"));
    if (program.isEmpty() || isBusy() || !QDir::isAbsolutePath(key.knownHostsFile) || !isSafeHostName(key.hostName)) {
        return false;
    }
    QProcess *process = startProcess(program, {QStringLiteral("-R"), key.hostName, QStringLiteral("-f"), key.knownHostsFile});
    connect(process, qOverload<int, QProcess::ExitStatus>(&QProcess::finished), this, [this, process](int exitCode, QProcess::ExitStatus status) {
        const QByteArray errors = process->readAllStandardError();
        m_process = nullptr;
        process->deleteLater();
        if (status == QProcess::NormalExit && exitCode == 0) {
            Q_EMIT removed(true, QString());
            return;
        }
        const QString message = SshAgentFormat::message(errors);
        Q_EMIT removed(false, message.isEmpty() ? i18n("ssh-keygen failed.") : message);
    });
    connect(process, &QProcess::errorOccurred, this, [this, process](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            m_process = nullptr;
            process->deleteLater();
            Q_EMIT removed(false, i18n("ssh-keygen could not be started."));
        }
    });
    QTimer::singleShot(RemoveTimeoutMs, process, [process] {
        process->kill();
    });
    process->start();
    return true;
}

void HostKeyChecker::cancel()
{
    if (!m_process) {
        return;
    }
    QProcess *process = m_process;
    m_process = nullptr;
    disconnect(process, nullptr, this, nullptr);
    process->kill();
    process->waitForFinished(1000);
    process->deleteLater();
}

bool HostKeyChecker::isBusy() const
{
    return m_process != nullptr;
}

QProcess *HostKeyChecker::startProcess(const QString &program, const QStringList &arguments)
{
    auto *process = new QProcess(this);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    // Never ask for a password or passphrase, not even for a ProxyJump host.
    environment.insert(QStringLiteral("SSH_ASKPASS_REQUIRE"), QStringLiteral("never"));
    process->setProcessEnvironment(environment);
    process->setStandardInputFile(QProcess::nullDevice());
    process->setProgram(program);
    process->setArguments(arguments);
    m_process = process;
    return process;
}
