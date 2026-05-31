/* 控制窗口工具栏动作。 */

#include "control_window.h"
#include "file_transfer_window.h"
#include "ui/control_window_view_helpers.h"
#include "util/config_util.h"
#include "util/json_util.h"

#include <QApplication>
#include <QClipboard>
#include <QCoreApplication>
#include <QCursor>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QMetaObject>
#include <QPushButton>
#include <QTimer>
#include <QSignalBlocker>
#include <QToolButton>
#include <QUuid>

namespace
{
QString audioModeLabelForUi(const QString &mode, QObject *context)
{
    Q_UNUSED(context);
    if (mode == QStringLiteral("listen"))
        return QCoreApplication::translate("ControlWindow", "监听");
    if (mode == QStringLiteral("call"))
        return QCoreApplication::translate("ControlWindow", "通话");
    return QCoreApplication::translate("ControlWindow", "音频关闭");
}
} /* namespace */

void ControlWindow::onScreenshotClicked()
{
#if QT_VERSION >= QT_VERSION_CHECK(5, 15, 0)
    QPixmap screenshot = label.pixmap(Qt::ReturnByValue);
#else
    const QPixmap *labelPixmap = label.pixmap();
    QPixmap screenshot = labelPixmap ? *labelPixmap : QPixmap();
#endif
    if (screenshot.isNull())
    {
        LOG_WARN("No image available for screenshot");
        return;
    }

    /* 复制当前远程画面到系统剪贴板。 */
    QClipboard *clipboard = QApplication::clipboard();
    clipboard->setPixmap(screenshot);

    LOG_INFO("Screenshot copied to clipboard, size: {}x{}",
             screenshot.width(), screenshot.height());

    m_screenshotBtn->setText(tr("已复制"));
    QTimer::singleShot(1000, this, &ControlWindow::restoreScreenshotButtonText);
}

void ControlWindow::onRemoteEncoderChanged(const QString &encoderName, const QString &encoderType)
{
    m_remoteEncoderName = encoderName;
    m_remoteEncoderType = encoderType;
    refreshStatsLabel();
}

void ControlWindow::onRemoteMediaStateChanged(const QString &codec, const QString &captureMethod)
{
    m_remoteVideoCodec = codec;
    m_remoteCaptureMethod = captureMethod;
    refreshStatsLabel();
}

void ControlWindow::restoreScreenshotButtonText()
{
    m_screenshotBtn->setText(tr("截屏"));
}

void ControlWindow::onFileTransferClicked()
{
    if (!ConfigUtil->showUI)
        return;

    /* 文件传输窗口复用当前控制会话的 WebRTC 连接。 */
    FileTransferWindow *fileWindow = new FileTransferWindow(remote_id, remote_pwd_md5, m_ws, this, &m_rtc_ctl);
    fileWindow->setAttribute(Qt::WA_DeleteOnClose);
    fileWindow->setWindowTitle(tr("文件传输 - %1").arg(remote_id));
    fileWindow->show();
    fileWindow->raise();
    fileWindow->activateWindow();

    LOG_INFO("Shared-session file transfer window opened");
}

void ControlWindow::updateAudioButtonState(const QString &mode, bool pending)
{
    if (!m_audioCaptureBtn)
        return;

    m_audioCaptureBtn->setText(tr("音频"));
    m_audioCaptureBtn->setToolTip(pending
                                      ? tr("正在请求被控端确认音频模式：%1").arg(audioModeLabelForUi(mode, this))
                                      : tr("当前音频模式：%1").arg(audioModeLabelForUi(mode, this)));
    if (m_audioActionGroup)
    {
        QSignalBlocker blocker(m_audioActionGroup);
        const QString checkedMode = pending ? mode : m_audioMode;
        for (QAction *action : m_audioActionGroup->actions())
            action->setChecked(action->data().toString() == checkedMode);
    }
    refreshStatsLabel();
    if (shouldPlaceToolbarInSidePanel())
        applyToolbarLayoutMode(true);
    else
        fitControlToolButtonWidthToText(m_audioCaptureBtn);
}

void ControlWindow::onAudioCaptureClicked()
{
    QAction *action = qobject_cast<QAction *>(sender());
    if (!action && m_audioActionGroup)
        action = m_audioActionGroup->checkedAction();
    onAudioModeActionTriggered(action);
}

void ControlWindow::onAudioModeActionTriggered(QAction *action)
{
    if (!action)
        return;

    const QString requestedMode = action->data().toString();
    if (requestedMode == m_audioMode && m_pendingAudioRequestId.isEmpty())
    {
        updateAudioButtonState(m_audioMode, false);
        return;
    }

    const QString requestId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_pendingAudioMode = requestedMode;
    m_pendingAudioRequestId = requestId;
    updateAudioButtonState(requestedMode, true);

    QJsonObject obj = JsonUtil::createObject()
                          .add(Constant::KEY_MSGTYPE, Constant::TYPE_AUDIO_CAPTURE)
                          .add(Constant::KEY_SENDER, ConfigUtil->local_id)
                          .add(Constant::KEY_RECEIVER, remote_id)
                          .add(Constant::KEY_RECEIVER_PWD, remote_pwd_md5)
                          .add(Constant::KEY_REQUEST_ID, requestId)
                          .add(Constant::KEY_ENABLED, requestedMode != QStringLiteral("off"))
                          .add(Constant::KEY_AUDIO_MODE, requestedMode)
                          .build();

    rtc::message_variant msgStr(JsonUtil::toCompactBytes(obj).toStdString());
    emit sendMsg2InputChannel(msgStr);
    LOG_INFO("Remote audio mode requested: mode={}, requestId={}", requestedMode, requestId);
}

void ControlWindow::onAudioModeRequestFinished(const QString &requestId, const QString &mode, bool accepted, const QString &message)
{
    if (!m_pendingAudioRequestId.isEmpty() && requestId != m_pendingAudioRequestId)
    {
        LOG_DEBUG("Ignoring stale audio response: requestId={}, pending={}", requestId, m_pendingAudioRequestId);
        return;
    }

    m_pendingAudioRequestId.clear();
    m_pendingAudioMode.clear();

    if (!accepted)
    {
        updateAudioButtonState(m_audioMode, false);
        if (ConfigUtil->showUI)
        {
            QMessageBox::information(this,
                                     tr("音频请求被拒绝"),
                                     message.isEmpty() ? tr("被控端拒绝开启音频。") : message);
        }
        LOG_INFO("Remote audio mode rejected: requestId={}, message={}", requestId, message);
        return;
    }

    QString normalized = mode.toLower();
    if (normalized != QStringLiteral("listen") && normalized != QStringLiteral("call"))
        normalized = QStringLiteral("off");

    m_audioMode = normalized;
    m_audioCaptureEnabled = m_audioMode != QStringLiteral("off");
    updateAudioButtonState(m_audioMode, false);

    QMetaObject::invokeMethod(&m_rtc_ctl, "setAudioMode", Qt::QueuedConnection,
                              Q_ARG(QString, m_audioMode));
    LOG_INFO("Remote audio mode accepted: mode={}, requestId={}", m_audioMode, requestId);
}
