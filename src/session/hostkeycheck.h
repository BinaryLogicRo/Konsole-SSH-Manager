#pragma once

#include <QByteArray>
#include <QMetaType>
#include <QObject>
#include <QString>
#include <QStringList>

#include <optional>

class QProcess;

// A host key that no longer matches the one saved in known_hosts, as ssh
// itself reported it.
struct ChangedHostKey {
    QString knownHostsFile; // absolute path of the file that holds the old key
    QString hostName; // name the old key is saved under, e.g. 192.168.1.20 or [nas]:2222
    QString keyType; // type of the key the host sends now, e.g. ED25519
    QString fingerprint; // SHA256 fingerprint of the key the host sends now

    bool operator==(const ChangedHostKey &other) const = default;
};
Q_DECLARE_METATYPE(ChangedHostKey)

namespace HostKeyFormat
{
// Reads ssh's "REMOTE HOST IDENTIFICATION HAS CHANGED" warning: the file and
// name from its "ssh-keygen -f FILE -R NAME" suggestion, and the new key's type
// and fingerprint. Returns nothing for any other output, or when the file
// isn't an absolute path or the name could be read as an option.
std::optional<ChangedHostKey> parseChangedKey(const QByteArray &sshOutput);
}

// Finds out whether a failed session failed because the host key changed, and
// removes the old key when the user asks.
//
// The check connects to the host once more with ssh itself, so OpenSSH applies
// its own rules (ports, HostKeyAlias, ProxyJump, hashed known_hosts files). It
// never logs in: it offers no authentication method, never prompts, and never
// changes known_hosts. Removing runs `ssh-keygen -R`, which keeps the previous
// file as FILE.old. The app never adds host keys; ssh asks the user to accept
// the new key when the session is retried. Programs are run asynchronously with
// an argument list, never through a shell.
class HostKeyChecker : public QObject
{
    Q_OBJECT

public:
    explicit HostKeyChecker(QObject *parent = nullptr);
    ~HostKeyChecker() override;

    // The ssh arguments of the check, without the program.
    static QStringList checkArguments(const QString &alias);

    // Emits checked(). Returns false without starting anything if the alias is
    // invalid, ssh is missing, or a check or removal is already running.
    bool check(const QString &alias);
    // Removes every key saved for key.hostName from key.knownHostsFile. Emits
    // removed(). Returns false without starting anything if ssh-keygen is
    // missing or a check or removal is already running.
    bool removeOldKey(const ChangedHostKey &key);
    // Stops a running check or removal without emitting anything.
    void cancel();
    bool isBusy() const;

Q_SIGNALS:
    // `changed` is true when ssh reported a changed host key in a file the user
    // can write; `key` then describes it.
    void checked(bool changed, const ChangedHostKey &key);
    // `message` is ssh-keygen's message when it failed.
    void removed(bool succeeded, const QString &message);

private:
    QProcess *startProcess(const QString &program, const QStringList &arguments);

    QProcess *m_process = nullptr;
};
