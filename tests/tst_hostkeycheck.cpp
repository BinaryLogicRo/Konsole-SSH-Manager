#include "session/hostkeycheck.h"

#include <QFile>
#include <QProcess>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <unistd.h>

namespace
{
const QString Fingerprint = QStringLiteral("SHA256:AbCdEfGhIjKlMnOpQrStUvWxYz0123456789+/abcde");

// ssh's warning for a changed host key, with fictional values. `quote` is the
// quote character of the suggested ssh-keygen command.
QByteArray changedKeyWarning(const QString &file, const QString &name, QChar quote = QLatin1Char('\''), const QString &newline = QStringLiteral("\n"))
{
    const QStringList lines{
        QStringLiteral("@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@"),
        QStringLiteral("@    WARNING: REMOTE HOST IDENTIFICATION HAS CHANGED!     @"),
        QStringLiteral("@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@"),
        QStringLiteral("IT IS POSSIBLE THAT SOMEONE IS DOING SOMETHING NASTY!"),
        QStringLiteral("Someone could be eavesdropping on you right now (man-in-the-middle attack)!"),
        QStringLiteral("It is also possible that a host key has just been changed."),
        QStringLiteral("The fingerprint for the ED25519 key sent by the remote host is"),
        Fingerprint + QLatin1Char('.'),
        QStringLiteral("Please contact your system administrator."),
        QStringLiteral("Add correct host key in %1 to get rid of this message.").arg(file),
        QStringLiteral("Offending ED25519 key in %1:48").arg(file),
        QStringLiteral("  remove with:"),
        QStringLiteral("  ssh-keygen -f %1%2%1 -R %1%3%1").arg(quote).arg(file, name),
        QStringLiteral("Host key for %1 has changed and you have requested strict checking.").arg(name),
        QStringLiteral("Host key verification failed."),
    };
    return (lines.join(newline) + newline).toUtf8();
}

// Puts `dir` first in PATH while it exists, so a fake program there is found first.
class PathPrefix
{
public:
    explicit PathPrefix(const QString &dir)
        : m_saved(qgetenv("PATH"))
    {
        const QByteArray path = QFile::encodeName(dir) + ':' + m_saved;
        qputenv("PATH", path);
    }
    ~PathPrefix()
    {
        qputenv("PATH", m_saved);
    }

private:
    QByteArray m_saved;
};
}

class TestHostKeyCheck : public QObject
{
    Q_OBJECT

private:
    // A fake `ssh` that records its arguments and SSH_ASKPASS_REQUIRE, prints
    // the contents of the file "output" to stderr and exits with 255. No real
    // connection is ever attempted.
    static void writeFakeSsh(const QTemporaryDir &dir, const QByteArray &output)
    {
        QFile outputFile(dir.filePath(QStringLiteral("output")));
        QVERIFY(outputFile.open(QIODevice::WriteOnly));
        outputFile.write(output);
        outputFile.close();

        QFile script(dir.filePath(QStringLiteral("ssh")));
        QVERIFY(script.open(QIODevice::WriteOnly));
        script.write(
            QStringLiteral("#!/bin/sh\nprintf '%s\\n' \"$@\" > \"%1\"\nprintf '%s' \"${SSH_ASKPASS_REQUIRE-unset}\" > \"%2\"\ncat \"%3\" >&2\nexit 255\n")
                .arg(dir.filePath(QStringLiteral("args")), dir.filePath(QStringLiteral("env")), outputFile.fileName())
                .toUtf8());
        script.close();
        QVERIFY(script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
    }

    static QByteArray readFile(const QString &path)
    {
        QFile file(path);
        return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
    }

private Q_SLOTS:
    void initTestCase()
    {
        qRegisterMetaType<ChangedHostKey>();
    }

    void parsesChangedKey_data()
    {
        QTest::addColumn<QByteArray>("output");
        QTest::addColumn<QString>("file");
        QTest::addColumn<QString>("name");

        const QString file = QStringLiteral("/home/alice/.ssh/known_hosts");
        QTest::newRow("OpenSSH 10 quotes") << changedKeyWarning(file, QStringLiteral("192.168.1.20")) << file << QStringLiteral("192.168.1.20");
        QTest::newRow("older quotes") << changedKeyWarning(file, QStringLiteral("192.168.1.20"), QLatin1Char('"')) << file << QStringLiteral("192.168.1.20");
        QTest::newRow("carriage returns") << changedKeyWarning(file, QStringLiteral("192.168.1.20"), QLatin1Char('\''), QStringLiteral("\r\n")) << file
                                          << QStringLiteral("192.168.1.20");
        QTest::newRow("port") << changedKeyWarning(file, QStringLiteral("[nas.lan]:2222")) << file << QStringLiteral("[nas.lan]:2222");
        QTest::newRow("space in path") << changedKeyWarning(QStringLiteral("/home/alice/my keys/known_hosts"), QStringLiteral("nas"))
                                       << QStringLiteral("/home/alice/my keys/known_hosts") << QStringLiteral("nas");
    }

    void parsesChangedKey()
    {
        QFETCH(QByteArray, output);
        QFETCH(QString, file);
        QFETCH(QString, name);
        const std::optional<ChangedHostKey> key = HostKeyFormat::parseChangedKey(output);
        QVERIFY(key);
        QCOMPARE(key->knownHostsFile, file);
        QCOMPARE(key->hostName, name);
        QCOMPARE(key->keyType, QStringLiteral("ED25519"));
        QCOMPARE(key->fingerprint, Fingerprint);
    }

    void ignoresOtherOutput_data()
    {
        QTest::addColumn<QByteArray>("output");

        QTest::newRow("connection refused") << QByteArray("ssh: connect to host 192.168.1.20 port 22: Connection refused\n");
        QTest::newRow("permission denied") << QByteArray("alice@192.168.1.20: Permission denied (publickey).\n");
        QTest::newRow("empty") << QByteArray();
        QByteArray noCommand = changedKeyWarning(QStringLiteral("/home/alice/.ssh/known_hosts"), QStringLiteral("nas"));
        noCommand.replace("ssh-keygen -f", "something else");
        QTest::newRow("no remove command") << noCommand;
        QTest::newRow("relative path") << changedKeyWarning(QStringLiteral("known_hosts"), QStringLiteral("nas"));
        QTest::newRow("option as name") << changedKeyWarning(QStringLiteral("/home/alice/.ssh/known_hosts"), QStringLiteral("-D"));
        QTest::newRow("space in name") << changedKeyWarning(QStringLiteral("/home/alice/.ssh/known_hosts"), QStringLiteral("nas -D"));
    }

    void ignoresOtherOutput()
    {
        QFETCH(QByteArray, output);
        QVERIFY(!HostKeyFormat::parseChangedKey(output));
    }

    void checkNeverLogsIn()
    {
        const QStringList arguments = HostKeyChecker::checkArguments(QStringLiteral("nas"));
        QCOMPARE(arguments.mid(arguments.size() - 2), QStringList({QStringLiteral("nas"), QStringLiteral("true")}));
        for (const char *option : {"BatchMode=yes", "PreferredAuthentications=none", "StrictHostKeyChecking=yes", "UpdateHostKeys=no", "ControlPath=none"}) {
            const qsizetype at = arguments.indexOf(QString::fromLatin1(option));
            QVERIFY2(at > 0, option);
            QCOMPARE(arguments.at(at - 1), QStringLiteral("-o"));
        }
    }

    void checkRejectsInvalidAlias()
    {
        HostKeyChecker checker;
        QVERIFY(!checker.check(QStringLiteral("-oProxyCommand=x")));
        QVERIFY(!checker.isBusy());
    }

    void checkFindsChangedKey()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString knownHosts = dir.filePath(QStringLiteral("known_hosts"));
        QFile file(knownHosts);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        writeFakeSsh(dir, changedKeyWarning(knownHosts, QStringLiteral("192.168.1.20")));
        const PathPrefix path(dir.path());

        HostKeyChecker checker;
        QSignalSpy checked(&checker, &HostKeyChecker::checked);
        QVERIFY(checker.check(QStringLiteral("lan-box")));
        QVERIFY(checker.isBusy());
        QTRY_COMPARE_WITH_TIMEOUT(checked.count(), 1, 5000);
        QVERIFY(!checker.isBusy());
        QVERIFY(checked.at(0).at(0).toBool());
        const auto key = checked.at(0).at(1).value<ChangedHostKey>();
        QCOMPARE(key.knownHostsFile, knownHosts);
        QCOMPARE(key.hostName, QStringLiteral("192.168.1.20"));
        QCOMPARE(key.fingerprint, Fingerprint);

        QStringList expected = HostKeyChecker::checkArguments(QStringLiteral("lan-box"));
        QCOMPARE(readFile(dir.filePath(QStringLiteral("args"))), (expected.join(QLatin1Char('\n')) + QLatin1Char('\n')).toUtf8());
        // ssh must never prompt for a password, not even through an askpass program.
        QCOMPARE(readFile(dir.filePath(QStringLiteral("env"))), QByteArray("never"));
    }

    void checkIgnoresFilesTheUserCannotChange()
    {
        if (::getuid() == 0) {
            QSKIP("root can write any file.");
        }
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString knownHosts = dir.filePath(QStringLiteral("ssh_known_hosts"));
        QFile file(knownHosts);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.close();
        QVERIFY(file.setPermissions(QFileDevice::ReadOwner));
        writeFakeSsh(dir, changedKeyWarning(knownHosts, QStringLiteral("192.168.1.20")));
        const PathPrefix path(dir.path());

        HostKeyChecker checker;
        QSignalSpy checked(&checker, &HostKeyChecker::checked);
        QVERIFY(checker.check(QStringLiteral("lan-box")));
        QTRY_COMPARE_WITH_TIMEOUT(checked.count(), 1, 5000);
        QVERIFY(!checked.at(0).at(0).toBool());
    }

    void checkIgnoresOtherFailures()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        writeFakeSsh(dir, "ssh: connect to host 192.168.1.20 port 22: Connection refused\n");
        const PathPrefix path(dir.path());

        HostKeyChecker checker;
        QSignalSpy checked(&checker, &HostKeyChecker::checked);
        QVERIFY(checker.check(QStringLiteral("lan-box")));
        QTRY_COMPARE_WITH_TIMEOUT(checked.count(), 1, 5000);
        QVERIFY(!checked.at(0).at(0).toBool());
    }

    void cancelEmitsNothing()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        writeFakeSsh(dir, "Connection refused\n");
        const PathPrefix path(dir.path());

        HostKeyChecker checker;
        QSignalSpy checked(&checker, &HostKeyChecker::checked);
        QVERIFY(checker.check(QStringLiteral("lan-box")));
        checker.cancel();
        QVERIFY(!checker.isBusy());
        QTest::qWait(200);
        QCOMPARE(checked.count(), 0);
    }

    void removesOnlyTheOldKey()
    {
        if (QStandardPaths::findExecutable(QStringLiteral("ssh-keygen")).isEmpty()) {
            QSKIP("ssh-keygen is not installed.");
        }
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        QProcess keygen;
        keygen.start(QStringLiteral("ssh-keygen"),
                     {QStringLiteral("-q"),
                      QStringLiteral("-t"),
                      QStringLiteral("ed25519"),
                      QStringLiteral("-N"),
                      QString(),
                      QStringLiteral("-f"),
                      dir.filePath(QStringLiteral("key"))});
        QVERIFY(keygen.waitForFinished(10000));
        QCOMPARE(keygen.exitCode(), 0);
        const QByteArray publicKey = readFile(dir.filePath(QStringLiteral("key.pub"))).split(' ').mid(0, 2).join(' ');
        QVERIFY(!publicKey.isEmpty());

        const QString knownHosts = dir.filePath(QStringLiteral("known_hosts"));
        QFile file(knownHosts);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("192.168.1.20 " + publicKey + "\nother.example " + publicKey + '\n');
        file.close();

        HostKeyChecker checker;
        QSignalSpy removed(&checker, &HostKeyChecker::removed);
        QVERIFY(checker.removeOldKey({knownHosts, QStringLiteral("192.168.1.20"), QStringLiteral("ED25519"), Fingerprint}));
        QTRY_COMPARE_WITH_TIMEOUT(removed.count(), 1, 10000);
        QVERIFY2(removed.at(0).at(0).toBool(), qPrintable(removed.at(0).at(1).toString()));

        const QByteArray remaining = readFile(knownHosts);
        QVERIFY(!remaining.contains("192.168.1.20"));
        QVERIFY(remaining.contains("other.example"));
        // ssh-keygen keeps the previous contents.
        QVERIFY(readFile(knownHosts + QStringLiteral(".old")).contains("192.168.1.20"));
    }

    void removeRejectsUnsafeInput()
    {
        HostKeyChecker checker;
        QVERIFY(!checker.removeOldKey({QStringLiteral("known_hosts"), QStringLiteral("nas"), {}, {}}));
        QVERIFY(!checker.removeOldKey({QStringLiteral("/tmp/known_hosts"), QStringLiteral("-D"), {}, {}}));
        QVERIFY(!checker.removeOldKey({QStringLiteral("/tmp/known_hosts"), QString(), {}, {}}));
        QVERIFY(!checker.isBusy());
    }
};

QTEST_GUILESS_MAIN(TestHostKeyCheck)
#include "tst_hostkeycheck.moc"
