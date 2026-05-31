#include "webrtc_cli.h"

#include "../common/constant.h"
#include "../util/json_util.h"

#include <QApplication>
#include <QCoreApplication>
#include <QMessageBox>
#include <QPointer>

namespace
{
bool sendsMicrophoneAudio(const QString &mode)
{
    return mode == QStringLiteral("listen") || mode == QStringLiteral("call");
}

bool sendsRemoteSystemAudio(const QString &mode)
{
    return mode == QStringLiteral("listen") || mode == QStringLiteral("call");
}

QString normalizeAudioMode(const QString &mode)
{
    const QString normalized = mode.toLower();
    if (normalized == QStringLiteral("listen") || normalized == QStringLiteral("call"))
        return normalized;
    return QStringLiteral("off");
}

QString audioModeLabel(const QString &mode)
{
    if (mode == QStringLiteral("listen"))
        return QCoreApplication::translate("WebRtcCli", "监听");
    if (mode == QStringLiteral("call"))
        return QCoreApplication::translate("WebRtcCli", "通话");
    return QCoreApplication::translate("WebRtcCli", "关闭");
}
} /* namespace */

void WebRtcCli::setAudioCaptureEnabled(bool enabled)
{
    if (m_audioCaptureEnabled == enabled)
        return;

    m_audioCaptureEnabled = enabled;
    const bool sendSystemAudio = enabled && sendsRemoteSystemAudio(m_audioMode);
    if (m_audioTrack)
        m_audioTrack->setEnabled(sendSystemAudio);

    if (sendSystemAudio)
    {
        if (!m_systemAudioLoopbackWorker)
            m_systemAudioLoopbackWorker = std::make_unique<SystemAudioLoopbackWorker>(m_audioTrack);
        m_systemAudioLoopbackWorker->start();
    }
    else if (m_systemAudioLoopbackWorker)
    {
        m_systemAudioLoopbackWorker->stop();
    }

    LOG_INFO("Client system loopback audio track enabled={}, microphoneMode={}",
             sendSystemAudio, sendsMicrophoneAudio(m_audioMode));
}

void WebRtcCli::setAudioMode(const QString &mode)
{
    const QString normalized = normalizeAudioMode(mode);
    if (m_audioMode == normalized)
        return;

    m_audioMode = normalized;
    setAudioCaptureEnabled(sendsRemoteSystemAudio(m_audioMode));
    LOG_INFO("Client audio mode changed: {}", m_audioMode);
}

void WebRtcCli::startAudioCapture()
{
    setAudioCaptureEnabled(sendsRemoteSystemAudio(m_audioMode));
}

void WebRtcCli::stopAudioCapture()
{
    if (m_audioTrack)
        m_audioTrack->setEnabled(false);
    if (m_systemAudioLoopbackWorker)
        m_systemAudioLoopbackWorker->stop();
    m_audioCaptureEnabled = false;
}

void WebRtcCli::sendAudioCaptureResponse(const QString &requestId, const QString &mode, bool accepted, const QString &message)
{
    QJsonObject obj = JsonUtil::createObject()
                          .add(Constant::KEY_MSGTYPE, Constant::TYPE_AUDIO_CAPTURE)
                          .add(Constant::KEY_SENDER, ConfigUtil->local_id)
                          .add(Constant::KEY_RECEIVER, m_remoteId)
                          .add(Constant::KEY_STATUS_ONLY, true)
                          .add(Constant::KEY_REQUEST_ID, requestId)
                          .add(Constant::KEY_ACCEPTED, accepted)
                          .add(Constant::KEY_ENABLED, accepted && mode != QStringLiteral("off"))
                          .add(Constant::KEY_AUDIO_MODE, mode)
                          .add(Constant::KEY_MESSAGE, message)
                          .build();
    sendInputChannelMessage(obj);
    LOG_INFO("Audio mode response sent: mode={}, accepted={}, requestId={}", mode, accepted, requestId);
}

void WebRtcCli::handleAudioCaptureConfig(const QJsonObject &object)
{
    if (JsonUtil::getBool(object, Constant::KEY_STATUS_ONLY, false))
        return;

    const bool enabled = JsonUtil::getBool(object, Constant::KEY_ENABLED, false);
    const QString requestId = JsonUtil::getString(object, Constant::KEY_REQUEST_ID);
    const QString requestedMode = normalizeAudioMode(JsonUtil::getString(object, Constant::KEY_AUDIO_MODE,
                                                                        enabled ? QStringLiteral("call") : QStringLiteral("off")));

    auto applyDecisionOnOwnerThread = [this, requestId, requestedMode](bool accepted, const QString &message) {
        const QString appliedMode = accepted ? requestedMode : QStringLiteral("off");
        if (accepted)
            setAudioMode(appliedMode);
        sendAudioCaptureResponse(requestId, appliedMode, accepted, message);
    };

    if (requestedMode == QStringLiteral("off"))
    {
        setAudioMode(QStringLiteral("off"));
        sendAudioCaptureResponse(requestId, QStringLiteral("off"), true, QStringLiteral("Audio disabled."));
        return;
    }

    if (!ConfigUtil->showUI || !QApplication::instance())
    {
        applyDecisionOnOwnerThread(true, QStringLiteral("Accepted without prompt."));
        return;
    }

    QPointer<WebRtcCli> self(this);
    const QString modeLabel = audioModeLabel(requestedMode);
    QMetaObject::invokeMethod(QApplication::instance(), [self, requestId, requestedMode, modeLabel]() {
        if (!self)
            return;

        const QString title = QCoreApplication::translate("WebRtcCli", "远程音频请求");
        const QString text = QCoreApplication::translate("WebRtcCli", "控制端请求开启“%1”音频模式，是否允许？").arg(modeLabel);
        const QMessageBox::StandardButton result = QMessageBox::question(nullptr, title, text, QMessageBox::Yes | QMessageBox::No, QMessageBox::No);
        const bool accepted = result == QMessageBox::Yes;
        const QString message = accepted
                                    ? QCoreApplication::translate("WebRtcCli", "被控端已同意开启音频。")
                                    : QCoreApplication::translate("WebRtcCli", "被控端拒绝开启音频。");

        QMetaObject::invokeMethod(self.data(), [self, requestId, requestedMode, accepted, message]() {
            if (!self)
                return;
            const QString appliedMode = accepted ? requestedMode : QStringLiteral("off");
            if (accepted)
                self->setAudioMode(appliedMode);
            self->sendAudioCaptureResponse(requestId, appliedMode, accepted, message);
        }, Qt::QueuedConnection);
    }, Qt::QueuedConnection);
}

void WebRtcCli::startAudioPlayback()
{
    /* 远端音频播放由 libwebrtc 的音频设备模块处理。 */
}

void WebRtcCli::stopAudioPlayback()
{
    /* 远端音频播放由 libwebrtc 的音频设备模块处理。 */
}

void WebRtcCli::onAudioFrameReceived(rtc::binary data, rtc::FrameInfo info)
{
    Q_UNUSED(data);
    Q_UNUSED(info);
    LOG_TRACE("Remote audio frame callback received; playback is handled by the libwebrtc audio device");
}
