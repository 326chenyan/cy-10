#include "main_window.h"
#include "settings_window.h"
#include "common/constant.h"
#include <QApplication>
#include <QCloseEvent>
#include <QKeyEvent>
#include <QMessageBox>
#include <QResizeEvent>
#include <QSignalBlocker>

#if defined(Q_OS_WIN64) || defined(Q_OS_WIN32)
#include <windows.h>
#include <wtsapi32.h>
#endif

void MainWindow::initTray()
{
    if (!ConfigUtil->showUI)
        return;

    if (!QSystemTrayIcon::isSystemTrayAvailable())
    {
        LOG_WARN("System tray is not available");
        return;
    }

    m_trayMenu = new QMenu(this);
    m_trayOpenAction = m_trayMenu->addAction(tr("打开窗口"), this, &MainWindow::showWindowFromTray);
    m_traySettingsAction = m_trayMenu->addAction(tr("设置"), this, &MainWindow::openSettingsFromTray);
    m_trayMenu->addSeparator();
    m_trayQuitAction = m_trayMenu->addAction(tr("退出"), this, &MainWindow::quitFromTray);

    m_trayIcon = new QSystemTrayIcon(this);
    m_trayIcon->setToolTip(windowTitle);
    m_trayIcon->setContextMenu(m_trayMenu);
    m_trayIcon->setIcon(qApp->windowIcon());
    connect(m_trayIcon, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason)
            {
        if (reason == QSystemTrayIcon::DoubleClick || reason == QSystemTrayIcon::Trigger)
            showWindowFromTray(); });
    connect(qApp, &QCoreApplication::aboutToQuit, this, &MainWindow::cleanupTray, Qt::DirectConnection);
    m_trayIcon->show();
}

void MainWindow::cleanupTray()
{
    if (!m_trayIcon)
        return;

    m_trayIcon->hide();
    m_trayIcon->setContextMenu(nullptr);
    delete m_trayIcon;
    m_trayIcon = nullptr;
}

void MainWindow::closeEvent(QCloseEvent *event)
{
    if (m_trayIcon && m_trayIcon->isVisible())
    {
        hide();
        event->ignore();
        LOG_INFO("Main window hidden to system tray");
        return;
    }

    QWidget::closeEvent(event);
}

void MainWindow::keyPressEvent(QKeyEvent *event)
{
    if (event->key() == Qt::Key_Escape && m_trayIcon && m_trayIcon->isVisible())
    {
        hide();
        event->accept();
        LOG_INFO("Main window hidden to system tray by Escape");
        return;
    }

    QWidget::keyPressEvent(event);
}

void MainWindow::resizeEvent(QResizeEvent *event)
{
    QWidget::resizeEvent(event);
    constexpr double kMainAspect = 800.0 / 638.0;
    if (event && !event->size().isEmpty())
    {
        const int expectedHeight = qMax(minimumHeight(), static_cast<int>(qRound(width() / kMainAspect)));
        if (qAbs(expectedHeight - height()) > 1)
        {
            QSignalBlocker blocker(this);
            resize(width(), expectedHeight);
            return;
        }
    }
    if (m_content)
        layoutMainContent();
}

void MainWindow::showWindowFromTray()
{
    if (!ConfigUtil->showUI)
        return;

    showNormal();
    raise();
    activateWindow();
}

void MainWindow::openSettingsFromTray()
{
    if (!ConfigUtil->showUI)
        return;

    if (m_settingsWindow)
    {
        m_settingsWindow->show();
        m_settingsWindow->raise();
        m_settingsWindow->activateWindow();
        return;
    }

    m_settingsWindow = new SettingsWindow(this);
    m_settingsWindow->setAttribute(Qt::WA_DeleteOnClose);
    connect(m_settingsWindow, &QObject::destroyed, this, [this]() {
        m_settingsWindow = nullptr;
    });
    m_settingsWindow->show();
    m_settingsWindow->raise();
    m_settingsWindow->activateWindow();
}

void MainWindow::quitFromTray()
{
    cleanupTray();
    qApp->quit();
}

void MainWindow::updateDesktopStateForSessions(bool locked, const QString &message)
{
    m_desktopLocked = locked;
    for (auto it = m_rtcCliSessions.begin(); it != m_rtcCliSessions.end(); ++it)
    {
        WebRtcCli *cli = it.key();
        if (!cli)
            continue;

        QMetaObject::invokeMethod(cli, "setDesktopLocked", Qt::QueuedConnection, Q_ARG(bool, locked));
    }

    LOG_INFO("Windows session desktop state changed: locked={}, message={}", locked, message);
}

#if defined(Q_OS_WIN64) || defined(Q_OS_WIN32)
bool MainWindow::nativeEvent(const QByteArray &eventType, void *message, long *result)
{
    Q_UNUSED(eventType);
    Q_UNUSED(result);

    MSG *msg = static_cast<MSG *>(message);
    if (!msg || msg->message != WM_WTSSESSION_CHANGE)
        return false;

    if (msg->wParam == WTS_SESSION_LOCK)
    {
        updateDesktopStateForSessions(true, QStringLiteral("locked"));
    }
    else if (msg->wParam == WTS_SESSION_UNLOCK)
    {
        updateDesktopStateForSessions(false, QStringLiteral("unlocked"));
    }
    return false;
}
#endif
