#include "mainwindow.h"
#include "compat.h"
#include "session/sessionfailurelistener.h"
#include "session/sshsession.h"
#include "sshagent/sshkeylist.h"
#include "ui/agent/agentpanel.h"
#include "ui/hosts/effectivesettingsdialog.h"
#include "ui/hosts/hostoperations.h"
#include "ui/hosts/hostsidebar.h"
#include "ui/hosts/hosttreemodel.h"
#include "ui/terminal/terminaltab.h"

#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QCloseEvent>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QFile>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSizePolicy>
#include <QSplitter>
#include <QStandardPaths>
#include <QStyle>
#include <QTabBar>
#include <QTabWidget>
#include <QToolBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <KAboutData>
#include <KLocalizedString>
#include <KUser>

#include <algorithm>

namespace
{
QSettings appSettings()
{
    return QSettings(QStringLiteral("konsole-ssh-manager"), QStringLiteral("konsole-ssh-manager"));
}

const QString SingleInstanceKey = QStringLiteral("general/singleInstance");
const QString PingKey = QStringLiteral("hosts/pingPrivateAddresses");

bool plasmaSessionIsEnding()
{
    // KWin sends a regular Wayland close request when Plasma ends the session.
    // Ask the session manager because that request carries no reason.
    auto request = QDBusMessage::createMethodCall(QStringLiteral("org.kde.ksmserver"),
                                                  QStringLiteral("/KSMServer"),
                                                  QStringLiteral("org.kde.KSMServerInterface"),
                                                  QStringLiteral("isShuttingDown"));
    request.setAutoStartService(false);
    constexpr int timeoutMs = 50;
    const QDBusReply<bool> reply = QDBusConnection::sessionBus().call(request, QDBus::Block, timeoutMs);
    return reply.isValid() && reply.value();
}
}

MainWindow::MainWindow(const SshPaths &paths, QWidget *parent)
    : QMainWindow(parent)
    , m_store(new HostStore(paths, this))
    , m_sidebar(new HostSidebar(this))
    , m_tabs(new QTabWidget(this))
    , m_splitter(new QSplitter(Qt::Horizontal, this))
    , m_sidebarSplitter(new QSplitter(Qt::Vertical, this))
    , m_agentPanel(new AgentPanel(this))
    , m_operations(new HostOperations(m_store, m_sidebar, this))
    , m_sessionFailures(new SessionFailureListener(this))
{
    setWindowTitle(i18nc("@title:window", "Konsole SSH Manager"));

    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->setDocumentMode(true);
    // The agent panel sits below the host tree and moves with it.
    m_sidebarSplitter->addWidget(m_sidebar);
    m_sidebarSplitter->addWidget(m_agentPanel);
    m_sidebarSplitter->setChildrenCollapsible(false);
    m_sidebarSplitter->setStretchFactor(0, 1);
    m_sidebarSplitter->setStretchFactor(1, 0);
    m_splitter->addWidget(m_sidebarSplitter);
    m_splitter->addWidget(m_tabs);
    m_splitter->setChildrenCollapsible(false);

    m_includeBanner = new QWidget(this);
    auto *bannerLabel = new QLabel(
        i18n("Hosts you add here are stored in %1, which your %2 does not include yet, so ssh can't find them.", paths.managedFile, paths.userConfig),
        m_includeBanner);
    bannerLabel->setWordWrap(true);
    auto *bannerButton = new QPushButton(i18nc("@action:button", "Add Include Line…"), m_includeBanner);
    auto *bannerLayout = new QHBoxLayout(m_includeBanner);
    auto *bannerIcon = new QLabel(m_includeBanner);
    bannerIcon->setPixmap(QIcon::fromTheme(QStringLiteral("dialog-warning")).pixmap(22, 22));
    bannerLayout->addWidget(bannerIcon);
    bannerLayout->addWidget(bannerLabel, 1);
    bannerLayout->addWidget(bannerButton);

    m_loadErrorBanner = new QWidget(this);
    m_loadErrorLabel = new QLabel(m_loadErrorBanner);
    m_loadErrorLabel->setTextFormat(Qt::PlainText);
    m_loadErrorLabel->setWordWrap(true);
    auto *loadErrorIcon = new QLabel(m_loadErrorBanner);
    loadErrorIcon->setPixmap(QIcon::fromTheme(QStringLiteral("dialog-warning")).pixmap(22, 22));
    auto *loadErrorLayout = new QHBoxLayout(m_loadErrorBanner);
    loadErrorLayout->addWidget(loadErrorIcon);
    loadErrorLayout->addWidget(m_loadErrorLabel, 1);

    auto *central = new QWidget(this);
    auto *centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->addWidget(m_loadErrorBanner);
    centralLayout->addWidget(m_includeBanner);
    centralLayout->addWidget(m_splitter, 1);
    setCentralWidget(central);

    setupActions();
    setupMenusAndToolBar();

    connect(bannerButton, &QPushButton::clicked, m_operations, &HostOperations::offerIncludeLine);
    connect(m_store, &HostStore::hostsChanged, this, &MainWindow::onHostsChanged);
    connect(m_sidebar, &HostSidebar::hostActivated, this, &MainWindow::connectToHost);
    connect(m_sidebar, &HostSidebar::currentHostChanged, this, &MainWindow::updateActions);
    connect(m_sidebar, &HostSidebar::contextMenuRequested, this, &MainWindow::showContextMenu);
    connect(m_tabs, &QTabWidget::tabCloseRequested, this, &MainWindow::closeTab);
    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::onCurrentTabChanged);
    connect(m_tabs->tabBar(), &QTabBar::tabMoved, this, &MainWindow::updateTabCloseButtons);
    m_tabs->tabBar()->installEventFilter(this);

    // Session helpers inherit the socket's path, so a tab whose ssh fails can offer to retry.
    if (m_sessionFailures->listen(QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation))) {
        qputenv(SshSession::ReportServerVariable, QFile::encodeName(m_sessionFailures->serverName()));
    }
    connect(m_sessionFailures, &SessionFailureListener::sessionFailed, this, &MainWindow::onSessionFailed);

    restoreSettings();
    onHostsChanged();
}

bool MainWindow::isSingleInstanceEnabled()
{
    return appSettings().value(SingleInstanceKey, true).toBool();
}

void MainWindow::bringToFront(const QString &activationToken)
{
    // On Wayland, the compositor raises and restores a window only when it shows
    // the token that the compositor gave the new launch. Qt reads the token from
    // this variable when the window asks for the focus.
    const bool useToken = !activationToken.isEmpty() && QGuiApplication::platformName().startsWith(QLatin1String("wayland"));
    if (useToken) {
        qputenv("XDG_ACTIVATION_TOKEN", activationToken.toLatin1());
    }
    setWindowState((windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
    show();
    raise();
    activateWindow();
    // Programs that the app starts later must not inherit a used token.
    if (useToken) {
        qunsetenv("XDG_ACTIVATION_TOKEN");
    }
}

MainWindow::~MainWindow()
{
    const QList<TerminalTab *> tabs = findChildren<TerminalTab *>();
    for (TerminalTab *tab : tabs) {
        disconnect(tab, nullptr, this, nullptr);
    }
    disconnect(m_tabs, nullptr, this, nullptr);
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (!m_quitRequested && !qApp->isSavingSession() && !plasmaSessionIsEnding()) {
        event->ignore();
        showMinimized();
        return;
    }
    if (m_quitRequested && m_tabs->count() > 0) {
        const auto answer = QMessageBox::question(
            this,
            i18nc("@title:window", "Quit"),
            i18np("There is one open SSH session. Close it and quit?", "There are %1 open SSH sessions. Close them and quit?", m_tabs->count()));
        if (answer != QMessageBox::Yes) {
            event->ignore();
            return;
        }
    }
    saveSettings();
    event->accept();
}

// A middle click on a tab closes it, like its close button.
bool MainWindow::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::MouseButtonRelease && watched == m_tabs->tabBar()) {
        const auto *mouseEvent = static_cast<QMouseEvent *>(event);
        if (mouseEvent->button() == Qt::MiddleButton) {
            const int index = m_tabs->tabBar()->tabAt(Compat::mousePosition(mouseEvent));
            if (index >= 0) {
                closeTab(index);
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::showEvent(QShowEvent *event)
{
    QMainWindow::showEvent(event);
    updatePingAllowed();
}

void MainWindow::hideEvent(QHideEvent *event)
{
    QMainWindow::hideEvent(event);
    updatePingAllowed();
}

void MainWindow::changeEvent(QEvent *event)
{
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange) {
        updatePingAllowed();
    }
}

// Hosts are pinged while the window is on screen, focused or not, and never while it is hidden or minimized.
void MainWindow::updatePingAllowed()
{
    m_sidebar->setPingAllowed(isVisible() && !isMinimized());
}

void MainWindow::setupActions()
{
    const auto make = [this](const QString &icon, const QString &text, void (HostOperations::*slot)()) {
        auto *action = new QAction(QIcon::fromTheme(icon), text, this);
        connect(action, &QAction::triggered, m_operations, slot);
        return action;
    };
    // Shortcuts avoid plain Ctrl+<key> combinations, which the terminal needs.
    m_addAction = make(QStringLiteral("list-add"), i18nc("@action", "&Add Host…"), &HostOperations::addHost);
    m_addAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+N")));
    m_connectAction = new QAction(QIcon::fromTheme(QStringLiteral("utilities-terminal")), i18nc("@action", "&Connect"), this);
    connect(m_connectAction, &QAction::triggered, this, [this] {
        if (const auto host = m_sidebar->currentHost()) {
            connectToHost(*host);
        }
    });
    m_editAction = make(QStringLiteral("document-edit"), i18nc("@action", "&Edit Host…"), &HostOperations::editHost);
    m_duplicateAction = make(QStringLiteral("edit-copy"), i18nc("@action", "D&uplicate Host…"), &HostOperations::duplicateHost);
    m_deleteAction = make(QStringLiteral("edit-delete"), i18nc("@action", "&Delete Host"), &HostOperations::deleteHost);
    m_importAction = make(QStringLiteral("document-import"), i18nc("@action", "&Import to Managed File…"), &HostOperations::importHost);
    m_effectiveAction = new QAction(QIcon::fromTheme(QStringLiteral("dialog-information")), i18nc("@action", "Show Effective &Settings"), this);
    connect(m_effectiveAction, &QAction::triggered, this, &MainWindow::showEffectiveSettings);
    m_copyCommandAction = new QAction(QIcon::fromTheme(QStringLiteral("edit-copy")), i18nc("@action", "Copy CLI &Command"), this);
    connect(m_copyCommandAction, &QAction::triggered, this, &MainWindow::copyCommandLine);

    // Editing shortcuts only apply while the sidebar has focus, never in a terminal.
    m_editAction->setShortcut(QKeySequence(Qt::Key_F2));
    m_deleteAction->setShortcut(QKeySequence(QKeySequence::Delete));
    for (QAction *action : {m_editAction, m_deleteAction}) {
        action->setShortcutContext(Qt::WidgetWithChildrenShortcut);
        m_sidebar->addAction(action);
    }

    m_sidebarRightAction = new QAction(i18nc("@action", "Sidebar on &Right"), this);
    m_sidebarRightAction->setCheckable(true);
    connect(m_sidebarRightAction, &QAction::toggled, this, &MainWindow::setSidebarOnRight);

    m_agentPanelAction = new QAction(i18nc("@action", "Show SSH A&gent Panel"), this);
    m_agentPanelAction->setCheckable(true);
    connect(m_agentPanelAction, &QAction::toggled, m_agentPanel, &QWidget::setVisible);

    m_activeTabCloseButtonAction = new QAction(i18nc("@action", "Close Button on &Active Tab Only"), this);
    m_activeTabCloseButtonAction->setCheckable(true);
    connect(m_activeTabCloseButtonAction, &QAction::toggled, this, &MainWindow::updateTabCloseButtons);

    m_singleInstanceAction = new QAction(i18nc("@action", "&Single Instance Mode"), this);
    m_singleInstanceAction->setCheckable(true);
    connect(m_singleInstanceAction, &QAction::toggled, this, &MainWindow::setSingleInstance);

    m_pingAction = new QAction(i18nc("@action", "&Ping Hosts with Private IP Addresses"), this);
    m_pingAction->setCheckable(true);
    connect(m_pingAction, &QAction::toggled, m_sidebar, &HostSidebar::setPingEnabled);

    m_darkModeAction = new QAction(QIcon::fromTheme(QStringLiteral("weather-clear-night")), i18nc("@action", "&Dark Mode"), this);
    m_darkModeAction->setCheckable(true);
    connect(m_darkModeAction, &QAction::toggled, this, &MainWindow::setDarkMode);

    m_nextTabAction = new QAction(QIcon::fromTheme(QStringLiteral("go-next")), i18nc("@action", "&Next Tab"), this);
    m_nextTabAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+PgDown")));
    connect(m_nextTabAction, &QAction::triggered, this, [this] {
        if (m_tabs->count() > 0) {
            m_tabs->setCurrentIndex((m_tabs->currentIndex() + 1) % m_tabs->count());
        }
    });
    m_previousTabAction = new QAction(QIcon::fromTheme(QStringLiteral("go-previous")), i18nc("@action", "&Previous Tab"), this);
    m_previousTabAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+PgUp")));
    connect(m_previousTabAction, &QAction::triggered, this, [this] {
        if (m_tabs->count() > 0) {
            m_tabs->setCurrentIndex((m_tabs->currentIndex() + m_tabs->count() - 1) % m_tabs->count());
        }
    });

    m_quitAction = new QAction(QIcon::fromTheme(QStringLiteral("application-exit")), i18nc("@action", "&Quit"), this);
    m_quitAction->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+Q")));
    connect(m_quitAction, &QAction::triggered, this, [this] {
        m_quitRequested = true;
        if (!close()) { // the user kept the open sessions
            m_quitRequested = false;
        }
    });

    m_aboutAction = new QAction(QIcon::fromTheme(QStringLiteral("help-about")), i18nc("@action", "&About Konsole SSH Manager"), this);
    connect(m_aboutAction, &QAction::triggered, this, &MainWindow::showAbout);
}

void MainWindow::setupMenusAndToolBar()
{
    // Visible by default; its visibility and position are kept by saveState()/restoreState().
    QToolBar *toolBar = addToolBar(i18nc("@title:window", "Main Toolbar"));
    toolBar->setObjectName(QStringLiteral("mainToolBar"));
    toolBar->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    for (QAction *action : {m_connectAction, m_addAction, m_editAction, m_deleteAction}) {
        toolBar->addAction(action);
    }
    auto *spacer = new QWidget(toolBar);
    spacer->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    toolBar->addWidget(spacer);
    auto *darkModeButton = new QToolButton(toolBar);
    darkModeButton->setDefaultAction(m_darkModeAction);
    darkModeButton->setToolButtonStyle(Qt::ToolButtonIconOnly);
    darkModeButton->setAutoRaise(true);
    toolBar->addWidget(darkModeButton);
    // Stays in sync with the toolbar, so a hidden toolbar can always be brought back.
    QAction *toolBarAction = toolBar->toggleViewAction();
    toolBarAction->setText(i18nc("@action", "Show Main &Toolbar"));

    QMenu *fileMenu = menuBar()->addMenu(i18nc("@title:menu", "&File"));
    fileMenu->addAction(m_addAction);
    fileMenu->addSeparator();
    fileMenu->addAction(m_quitAction);

    QMenu *hostMenu = menuBar()->addMenu(i18nc("@title:menu", "&Host"));
    for (QAction *action : {m_connectAction, m_editAction, m_duplicateAction, m_deleteAction, m_importAction, m_effectiveAction, m_copyCommandAction}) {
        hostMenu->addAction(action);
    }

    QMenu *viewMenu = menuBar()->addMenu(i18nc("@title:menu", "&View"));
    viewMenu->addAction(toolBarAction);
    viewMenu->addAction(m_sidebarRightAction);
    viewMenu->addAction(m_agentPanelAction);
    viewMenu->addAction(m_darkModeAction);
    viewMenu->addSeparator();
    viewMenu->addAction(m_nextTabAction);
    viewMenu->addAction(m_previousTabAction);

    QMenu *settingsMenu = menuBar()->addMenu(i18nc("@title:menu", "&Settings"));
    settingsMenu->addAction(m_activeTabCloseButtonAction);
    settingsMenu->addAction(m_singleInstanceAction);
    settingsMenu->addAction(m_pingAction);

    QMenu *helpMenu = menuBar()->addMenu(i18nc("@title:menu", "&Help"));
    helpMenu->addAction(m_aboutAction);
}

void MainWindow::updateActions()
{
    const std::optional<SshHost> host = m_sidebar->currentHost();
    const bool connectable = host && host->isConnectable();
    const bool editable = connectable && !host->readOnly;
    m_connectAction->setEnabled(connectable);
    m_editAction->setEnabled(editable);
    m_duplicateAction->setEnabled(editable);
    m_deleteAction->setEnabled(editable);
    m_importAction->setEnabled(connectable && host->readOnly);
    m_effectiveAction->setEnabled(connectable);
    m_copyCommandAction->setEnabled(connectable && SshValidation::isValidAlias(host->alias()));
}

void MainWindow::onHostsChanged()
{
    m_sidebar->setHosts(m_store->hosts(), m_store->paths().homeDir);
    m_agentPanel->setConfigKeys(SshIdentityFiles::fromHosts(m_store->hosts(), m_store->paths().homeDir, KUser().loginName()));

    const bool hasManagedHosts = std::any_of(m_store->hosts().cbegin(), m_store->hosts().cend(), [](const SshHost &host) {
        return !host.readOnly;
    });
    m_includeBanner->setVisible(hasManagedHosts && !m_store->isManagedFileIncluded());
    m_loadErrorLabel->setText(m_store->loadErrors().join(QLatin1Char('\n')));
    m_loadErrorBanner->setVisible(!m_store->loadErrors().isEmpty());

    m_operations->checkOpenDialog();
    updateActions();
}

void MainWindow::showContextMenu(const QPoint &globalPos)
{
    QMenu menu(this);
    for (QAction *action : {m_connectAction, m_editAction, m_duplicateAction, m_deleteAction, m_importAction, m_effectiveAction, m_copyCommandAction}) {
        if (action->isEnabled()) {
            menu.addAction(action);
        }
    }
    menu.addSeparator();
    menu.addAction(m_addAction);
    menu.exec(globalPos);
}

void MainWindow::connectToHost(const SshHost &host)
{
    const QString alias = host.alias();
    if (!host.isConnectable() || !SshValidation::isValidAlias(alias)) {
        return;
    }
    if (!m_operations->confirmConnect(host)) {
        return;
    }

    QString error;
    TerminalTab *tab = TerminalTab::create(alias, m_tabs, &error);
    if (!tab) {
        QMessageBox::critical(this, i18nc("@title:window", "Konsole Not Available"), error);
        return;
    }
    connect(tab, &TerminalTab::sessionFinished, this, &MainWindow::onSessionFinished);
    connect(tab, &TerminalTab::closeRequested, this, [this](TerminalTab *closing) {
        closeTab(m_tabs->indexOf(closing));
    });

    int sameAlias = 0;
    for (int i = 0; i < m_tabs->count(); ++i) {
        const auto *other = qobject_cast<TerminalTab *>(m_tabs->widget(i));
        if (other && other->alias() == alias) {
            ++sameAlias;
        }
    }
    const QString title = sameAlias == 0 ? alias : i18nc("tab title: %1 host alias, %2 session number", "%1 (%2)", alias, sameAlias + 1);
    const int index = m_tabs->addTab(tab, HostTreeModel::colorIcon(host.color()), title);
    m_tabs->setTabToolTip(index, host.optionValue(u"HostName").isEmpty() ? alias : host.optionValue(u"HostName"));
    m_tabs->setCurrentIndex(index);
    updateTabCloseButtons();
    tab->focusTerminal();
}

void MainWindow::showEffectiveSettings()
{
    const std::optional<SshHost> current = m_sidebar->currentHost();
    if (!current || !current->isConnectable()) {
        return;
    }
    auto *dialog = new EffectiveSettingsDialog(current->alias(), this);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->show();
}

void MainWindow::copyCommandLine()
{
    const std::optional<SshHost> current = m_sidebar->currentHost();
    if (!current || !current->isConnectable() || !SshValidation::isValidAlias(current->alias())) {
        return;
    }
    QApplication::clipboard()->setText(SshSession::commandLine(*current));
}

void MainWindow::setSidebarOnRight(bool onRight)
{
    const int sidebarIndex = m_splitter->indexOf(m_sidebarSplitter);
    if ((sidebarIndex == 1) == onRight) {
        return;
    }
    QList<int> sizes = m_splitter->sizes();
    std::reverse(sizes.begin(), sizes.end());
    m_splitter->insertWidget(onRight ? 1 : 0, m_sidebarSplitter);
    m_splitter->setStretchFactor(m_splitter->indexOf(m_sidebarSplitter), 0);
    m_splitter->setStretchFactor(m_splitter->indexOf(m_tabs), 1);
    m_splitter->setSizes(sizes);
}

void MainWindow::setDarkMode(bool dark)
{
    QSettings settings = appSettings();
    if (!m_theme.setDarkMode(dark, settings)) {
        QSignalBlocker blocker(m_darkModeAction);
        m_darkModeAction->setChecked(!dark);
    }
    updateThemeControls();
}

// New launches read the setting while this window is open, so it is saved at once.
void MainWindow::setSingleInstance(bool enabled)
{
    appSettings().setValue(SingleInstanceKey, enabled);
}

void MainWindow::updateThemeControls()
{
    const bool dark = m_darkModeAction->isChecked();
    m_darkModeAction->setIcon(QIcon::fromTheme(dark ? QStringLiteral("weather-clear") : QStringLiteral("weather-clear-night")));
    m_darkModeAction->setToolTip(dark ? i18nc("@info:tooltip", "Switch to light mode") : i18nc("@info:tooltip", "Switch to dark mode"));
    for (QWidget *panel : {static_cast<QWidget *>(m_sidebarSplitter), static_cast<QWidget *>(m_sidebar), static_cast<QWidget *>(m_agentPanel)}) {
        AppTheme::applySidebarPalette(panel, dark);
    }
}

void MainWindow::closeTab(int index)
{
    auto *tab = qobject_cast<TerminalTab *>(m_tabs->widget(index));
    removeTerminalTab(index);
    if (tab) {
        disconnect(tab, nullptr, this, nullptr);
        tab->deleteLater();
    }
}

// Either every tab or only the visible one shows a close button (Settings menu).
void MainWindow::updateTabCloseButtons()
{
    QTabBar *tabBar = m_tabs->tabBar();
    const bool activeOnly = m_activeTabCloseButtonAction->isChecked();
    const auto side = static_cast<QTabBar::ButtonPosition>(tabBar->style()->styleHint(QStyle::SH_TabBar_CloseButtonPosition, nullptr, tabBar));
    for (int i = 0; i < tabBar->count(); ++i) {
        if (QWidget *button = tabBar->tabButton(i, side)) {
            button->setVisible(!activeOnly || i == tabBar->currentIndex());
        }
    }
}

// Closing the visible tab shows the tab used before it, rather than its neighbour,
// and moves the keyboard focus there if the closed tab had it.
void MainWindow::removeTerminalTab(int index)
{
    QWidget *closing = m_tabs->widget(index);
    if (!closing) {
        return;
    }
    m_tabHistory.removeAll(closing);
    if (index == m_tabs->currentIndex() && !m_tabHistory.isEmpty()) {
        QWidget *focus = QApplication::focusWidget();
        const bool hadFocus = !focus || closing->isAncestorOf(focus);
        m_tabs->setCurrentWidget(m_tabHistory.first());
        auto *previous = qobject_cast<TerminalTab *>(m_tabHistory.first());
        if (hadFocus && previous) {
            previous->focusTerminal();
        }
    }
    m_tabs->removeTab(m_tabs->indexOf(closing));
}

void MainWindow::onCurrentTabChanged(int index)
{
    if (QWidget *current = m_tabs->widget(index)) {
        m_tabHistory.removeAll(current);
        m_tabHistory.prepend(current);
    }
    updateTabCloseButtons();
}

void MainWindow::onSessionFinished(TerminalTab *tab)
{
    const int index = m_tabs->indexOf(tab);
    if (index >= 0) {
        removeTerminalTab(index);
    }
    tab->deleteLater();
}

void MainWindow::onSessionFailed(qint64 helperPid, int status)
{
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto *tab = qobject_cast<TerminalTab *>(m_tabs->widget(i));
        if (tab && tab->sessionProcessId() == helperPid) {
            tab->showFailure(status);
            return;
        }
    }
}

void MainWindow::showAbout()
{
    const KAboutData about = KAboutData::applicationData();
    QMessageBox::about(this,
                       i18nc("@title:window", "About %1", about.displayName()),
                       i18n("<h3>%1 %2</h3><p>%3</p><p>Licensed under the MIT License.</p>"
                            "<p>Uses Qt under the GNU LGPL. KDE Frameworks and Konsole have their own licenses; "
                            "their license notices are supplied with those system packages.</p>",
                            about.displayName(),
                            about.version(),
                            about.shortDescription()));
}

void MainWindow::restoreSettings()
{
    QSettings settings = appSettings();
    {
        QSignalBlocker blocker(m_darkModeAction);
        m_darkModeAction->setChecked(m_theme.restore(settings));
    }
    updateThemeControls();
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    m_splitter->setSizes({260, 900});
    m_sidebarSplitter->setSizes({460, 240});
    m_sidebarRightAction->setChecked(settings.value(QStringLiteral("sidebar/onRight"), false).toBool());
    m_activeTabCloseButtonAction->setChecked(settings.value(QStringLiteral("tabs/closeButtonOnActiveTabOnly"), false).toBool());
    {
        QSignalBlocker blocker(m_singleInstanceAction);
        m_singleInstanceAction->setChecked(settings.value(SingleInstanceKey, true).toBool());
    }
    {
        QSignalBlocker blocker(m_pingAction);
        m_pingAction->setChecked(settings.value(PingKey, true).toBool());
    }
    m_sidebar->setPingEnabled(m_pingAction->isChecked());
    m_agentPanelAction->setChecked(settings.value(QStringLiteral("agentPanel/visible"), true).toBool());
    m_agentPanel->setVisible(m_agentPanelAction->isChecked());
    m_agentPanel->setAddedKeys(settings.value(QStringLiteral("agentPanel/addedKeys")).toStringList());
    restoreGeometry(settings.value(QStringLiteral("window/geometry")).toByteArray());
    restoreState(settings.value(QStringLiteral("window/state")).toByteArray());
    const QByteArray splitterState = settings.value(QStringLiteral("window/splitter")).toByteArray();
    if (!splitterState.isEmpty()) {
        m_splitter->restoreState(splitterState);
    }
    const QByteArray sidebarSplitterState = settings.value(QStringLiteral("window/sidebarSplitter")).toByteArray();
    if (!sidebarSplitterState.isEmpty()) {
        m_sidebarSplitter->restoreState(sidebarSplitterState);
    }
    if (settings.value(QStringLiteral("window/geometry")).isNull()) {
        resize(1200, 760);
    }
}

void MainWindow::saveSettings() const
{
    QSettings settings = appSettings();
    settings.setValue(QStringLiteral("sidebar/onRight"), m_sidebarRightAction->isChecked());
    settings.setValue(QStringLiteral("tabs/closeButtonOnActiveTabOnly"), m_activeTabCloseButtonAction->isChecked());
    settings.setValue(PingKey, m_pingAction->isChecked());
    settings.setValue(QStringLiteral("agentPanel/visible"), m_agentPanelAction->isChecked());
    settings.setValue(QStringLiteral("agentPanel/addedKeys"), m_agentPanel->addedKeys());
    settings.setValue(QStringLiteral("window/geometry"), saveGeometry());
    settings.setValue(QStringLiteral("window/state"), saveState());
    settings.setValue(QStringLiteral("window/splitter"), m_splitter->saveState());
    settings.setValue(QStringLiteral("window/sidebarSplitter"), m_sidebarSplitter->saveState());
}
