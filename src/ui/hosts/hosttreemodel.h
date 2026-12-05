#pragma once

#include "sshconfig/sshhost.h"

#include <QAbstractItemModel>
#include <QHash>
#include <QHostAddress>
#include <QIcon>
#include <QList>

class PingMonitor;

// Two-level tree for the sidebar: groups → hosts.
//
// Managed hosts are grouped by their `group` metadata. Hosts from any other
// file are read-only and grouped by the file they came from.
class HostTreeModel : public QAbstractItemModel
{
    Q_OBJECT

public:
    enum Roles {
        SearchTextRole = Qt::UserRole + 1,
        GroupKeyRole,
        // PingMonitor::Status as an int, for hosts with a private address that is pinged.
        PingStatusRole,
    };

    explicit HostTreeModel(QObject *parent = nullptr);

    void setHosts(const QList<SshHost> &hosts, const QString &homeDir);

    // The monitor whose results the host rows show. It must outlive the model.
    void setPingMonitor(PingMonitor *monitor);
    // The distinct addresses of the hosts to ping (see PingTarget::addressFor).
    QList<QHostAddress> pingAddresses() const;

    // nullptr for group rows or invalid indexes.
    const SshHost *hostForIndex(const QModelIndex &index) const;
    QModelIndex indexForHost(const QString &sourceFile, int lineNumber) const;
    // Names of the groups used by managed hosts, sorted.
    QStringList managedGroupNames() const;

    QModelIndex index(int row, int column, const QModelIndex &parent = {}) const override;
    QModelIndex parent(const QModelIndex &child) const override;
    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;

    static QIcon colorIcon(const QString &color);

private:
    struct Group {
        QString key; // stable identity, used to restore expansion state
        QString title;
        bool managed = false;
        QList<SshHost> hosts;
        QList<QHostAddress> pingAddresses; // one per host, null when not pinged
    };

    QVariant groupData(const Group &group, int role) const;
    QVariant hostData(const SshHost &host, const QHostAddress &pingAddress, int role) const;
    void onPingStatusChanged(const QHostAddress &address);

    QList<Group> m_groups;
    QString m_homeDir;
    PingMonitor *m_pingMonitor = nullptr;
};
