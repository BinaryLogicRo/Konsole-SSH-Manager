#pragma once

#include "sshconfig/sshhost.h"

#include <QSet>
#include <QWidget>

#include <optional>

class HostTreeModel;
class PingMonitor;
class QLineEdit;
class QSortFilterProxyModel;
class QTreeView;

// Filter box + host tree. Keeps expansion and selection across reloads.
// Hosts with a private IP address are pinged, and their icons show whether they answer.
class HostSidebar : public QWidget
{
    Q_OBJECT

public:
    explicit HostSidebar(QWidget *parent = nullptr);

    void setHosts(const QList<SshHost> &hosts, const QString &homeDir);
    // Whether the user wants hosts pinged (Settings menu). Turning it off removes the bullets.
    void setPingEnabled(bool enabled);
    // Whether pinging may run now: the window owner passes false while the window is hidden or minimized.
    void setPingAllowed(bool allowed);
    std::optional<SshHost> currentHost() const;
    QStringList managedGroupNames() const;
    void focusFilter();

Q_SIGNALS:
    // Double-click or Enter on a host.
    void hostActivated(const SshHost &host);
    void currentHostChanged();
    void contextMenuRequested(const QPoint &globalPos);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void activateIndex(const QModelIndex &proxyIndex);
    void updatePingActivity();

    QLineEdit *m_filter = nullptr;
    QTreeView *m_view = nullptr;
    HostTreeModel *m_model = nullptr;
    QSortFilterProxyModel *m_proxy = nullptr;
    PingMonitor *m_pingMonitor = nullptr; // a child of the model, so it outlives the model's use of it
    QSet<QString> m_collapsedGroups;
    bool m_pingEnabled = true;
    bool m_pingAllowed = false;
};
