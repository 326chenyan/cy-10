/* 控制窗口发送给被控端的命令。 */

#include "control_window.h"

#include "util/config_util.h"
#include "util/json_util.h"

#include <QAction>
#include <QCoreApplication>
#include <QCursor>
#include <QMenu>
#include <QMetaObject>
#include <QSignalBlocker>

namespace
{
QString networkPathLabel(const QString &path)
{
    if (path == QStringLiteral("direct"))
        return QCoreApplication::translate("ControlWindow", "Direct");
    if (path == QStringLiteral("turn_udp"))
        return QCoreApplication::translate("ControlWindow", "TURN UDP");
    if (path == QStringLiteral("turn_tcp"))
        return QCoreApplication::translate("ControlWindow", "TURN TCP");
    return QCoreApplication::translate("ControlWindow", "Auto");
}
} /* namespace */

void ControlWindow::onSwitchScreenClicked()
{
    QJsonObject obj = JsonUtil::createObject()
                          .add(Constant::KEY_MSGTYPE, Constant::TYPE_SWITCH_SCREEN)
                          .add(Constant::KEY_SENDER, ConfigUtil->local_id)
                          .add(Constant::KEY_RECEIVER, remote_id)
                          .add(Constant::KEY_RECEIVER_PWD, remote_pwd_md5)
                          .build();

    rtc::message_variant msgStr(JsonUtil::toCompactBytes(obj).toStdString());
    emit sendMsg2InputChannel(msgStr);
    LOG_INFO("Switch screen request sent to remote: {}", remote_id);
}

void ControlWindow::sendAndroidNavigation(const QString &action)
{
    QJsonObject obj = JsonUtil::createObject()
                          .add(Constant::KEY_MSGTYPE, Constant::TYPE_ANDROID_NAVIGATION)
                          .add(Constant::KEY_SENDER, ConfigUtil->local_id)
                          .add(Constant::KEY_RECEIVER, remote_id)
                          .add(Constant::KEY_RECEIVER_PWD, remote_pwd_md5)
                          .add(Constant::KEY_ACTION, action)
                          .build();

    rtc::message_variant msgStr(JsonUtil::toCompactBytes(obj).toStdString());
    emit sendMsg2InputChannel(msgStr);
    LOG_INFO("Android navigation requested: {}", action);
}

void ControlWindow::sendRemoteKeyTap(int winKey)
{
    sendRemoteShortcut(QList<int>{winKey});
}

void ControlWindow::sendRemoteShortcut(const QList<int> &winKeys)
{
    if (winKeys.isEmpty())
        return;

    auto sendKey = [this](int winKey, const QString &flags)
    {
        QJsonObject obj = JsonUtil::createObject()
                              .add(Constant::KEY_MSGTYPE, Constant::TYPE_KEYBOARD)
                              .add(Constant::KEY_SENDER, ConfigUtil->local_id)
                              .add(Constant::KEY_RECEIVER, remote_id)
                              .add(Constant::KEY_RECEIVER_PWD, remote_pwd_md5)
                              .add(Constant::KEY_KEY, winKey)
                              .add(Constant::KEY_DWFLAGS, flags)
                              .build();
        emit sendMsg2InputChannel(rtc::message_variant(JsonUtil::toCompactBytes(obj).toStdString()));
    };

    for (int key : winKeys)
        sendKey(key, Constant::KEY_DOWN);
    for (auto it = winKeys.crbegin(); it != winKeys.crend(); ++it)
        sendKey(*it, Constant::KEY_UP);
    LOG_INFO("Remote keyboard shortcut sent: {}", winKeys.size());
}

void ControlWindow::onRemoteOsChanged(const QString &osName)
{
    m_remoteOsName = osName.trimmed();
    const bool android = osName.trimmed().toLower().contains(QStringLiteral("android"));
    setAndroidNavigationVisible(android);
    LOG_INFO("Remote OS changed: {}, androidNavigationVisible={}", osName, android);
}

void ControlWindow::onNetworkPathSelected(QAction *action)
{
    if (!action)
        return;

    m_networkPath = action->data().toString();
    refreshStatsLabel();
    QMetaObject::invokeMethod(&m_rtc_ctl, "setNetworkPath", Qt::QueuedConnection,
                              Q_ARG(QString, m_networkPath));
    LOG_INFO("Network path change requested: {}", m_networkPath);
}

void ControlWindow::onNetworkPathStateChanged(const QStringList &availablePaths, const QString &selectedPath, const QString &requestedPath)
{
    if (!m_networkActionGroup)
        return;

    const QString current = selectedPath.isEmpty() ? requestedPath : selectedPath;
    const QStringList visiblePaths = availablePaths.isEmpty() ? QStringList{QStringLiteral("auto")} : availablePaths;
    QSignalBlocker blocker(m_networkActionGroup);

    for (QAction *action : m_networkActionGroup->actions())
    {
        const QString path = action->data().toString();
        const bool isAuto = path == QStringLiteral("auto");
        const bool isRequested = path == requestedPath;
        const bool isCurrent = path == current;
        const bool available = isAuto || visiblePaths.contains(path);

        action->setVisible(isAuto || available || isRequested || isCurrent);
        action->setEnabled(isAuto || available || isRequested || isCurrent);
        action->setChecked(path == (requestedPath.isEmpty() ? QStringLiteral("auto") : requestedPath));

        QString text = networkPathLabel(path);
        if (isCurrent)
            text += tr("（当前）");
        else if (available && !isAuto)
            text += tr("（可用）");
        else if (isRequested && selectedPath.isEmpty())
            text += tr("（协商中）");
        action->setText(text);

        QString tooltip = tr("请求：%1，当前：%2")
                              .arg(networkPathLabel(requestedPath.isEmpty() ? QStringLiteral("auto") : requestedPath),
                                   networkPathLabel(current.isEmpty() ? QStringLiteral("auto") : current));
        if (!available && !isAuto)
            tooltip += tr("，本次协商未发现该候选路径");
        action->setToolTip(tooltip);
    }

    LOG_INFO("Network path state updated: requested={}, selected={}, available={}",
             requestedPath, selectedPath, visiblePaths.join(","));
    refreshStatsLabel();
}

void ControlWindow::onDisplayModeSelected(QAction *action)
{
    if (!action)
        return;

    const QString mode = action->data().toString();
    m_fitToWindow = (mode == "fit");
    scrollArea.setWidgetResizable(m_fitToWindow);
    label.setSizePolicy(m_fitToWindow ? QSizePolicy::Ignored : QSizePolicy::Expanding, QSizePolicy::Ignored);
    scrollArea.setVerticalScrollBarPolicy(m_fitToWindow ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);
    scrollArea.setHorizontalScrollBarPolicy(m_fitToWindow ? Qt::ScrollBarAlwaysOff : Qt::ScrollBarAsNeeded);

    if (!m_fitToWindow && !m_sourcePixmap.isNull())
        label.resize(m_sourcePixmap.size());
    updateScaledPixmap();
    updateToolbarPosition();
    refreshStatsLabel();
    LOG_INFO("Display mode changed: {}", m_fitToWindow ? "fit-to-window" : "actual-size");
}

void ControlWindow::onRemoteOperationTriggered()
{
    if (!ConfigUtil->showUI)
        return;

    QAction *selected = qobject_cast<QAction *>(sender());
    if (!selected)
        return;

    const QString action = selected->data().toString();
    QJsonObject obj = JsonUtil::createObject()
                          .add(Constant::KEY_MSGTYPE, Constant::TYPE_REMOTE_OPERATION)
                          .add(Constant::KEY_SENDER, ConfigUtil->local_id)
                          .add(Constant::KEY_RECEIVER, remote_id)
                          .add(Constant::KEY_RECEIVER_PWD, remote_pwd_md5)
                          .add(Constant::KEY_ACTION, action)
                          .build();

    rtc::message_variant msgStr(JsonUtil::toCompactBytes(obj).toStdString());
    emit sendMsg2InputChannel(msgStr);
    LOG_INFO("Remote operation requested: {}", action);
}
