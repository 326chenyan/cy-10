#include "webrtc_ctl.h"

#include "../common/constant.h"
#include "../util/qt_callback_util.h"

namespace
{
bool sendsMicrophoneAudio(const QString &mode)
{
    return mode == QStringLiteral("call");
}
}

void WebRtcCtl::setAudioMode(const QString &mode)
{
    QString normalized = mode.toLower();
    if (normalized != QStringLiteral("listen") && normalized != QStringLiteral("call"))
        normalized = QStringLiteral("off");

    if (m_audioMode == normalized)
        return;

    const bool needTrack = normalized != QStringLiteral("off") && !m_audioTrack;
    m_audioMode = normalized;
    if (needTrack && !ensureAudioTrack())
        LOG_WARN("Audio mode {} selected but audio track could not be created", m_audioMode);

    if (m_audioTrack)
        m_audioTrack->setEnabled(m_audioMode != QStringLiteral("off"));

    if (needTrack && m_peerConnection)
    {
        try
        {
            m_peerConnection->setLocalDescription(rtc::Description::Type::Offer);
            LOG_INFO("Audio mode requires renegotiation offer: {}", m_audioMode);
        }
        catch (const std::exception &e)
        {
            LOG_WARN("Audio renegotiation offer failed: {}", e.what());
        }
    }

    LOG_INFO("Control audio mode changed: {}", m_audioMode);
}

bool WebRtcCtl::ensureAudioTrack()
{
    if (m_isOnlyFile || !m_peerConnection)
        return false;
    if (m_audioTrack)
        return true;

    try
    {
        const std::string audioName = Constant::TYPE_AUDIO.toStdString();
        rtc::Description::Audio audioDesc(audioName);
        audioDesc.addSSRC(3, audioName, Constant::TYPE_VIDEO_MSID.toStdString(), audioName);
        audioDesc.setDirection(sendsMicrophoneAudio(m_audioMode)
                                   ? rtc::Description::Direction::SendRecv
                                   : rtc::Description::Direction::RecvOnly);
        m_audioTrack = m_peerConnection->addTrack(audioDesc);
        if (!m_audioTrack)
            return false;
        m_audioTrack->setEnabled(m_audioMode != QStringLiteral("off"));
        LOG_INFO("Control audio track created through libwebrtc audio device, mode={}", m_audioMode);
        return true;
    }
    catch (const std::exception &e)
    {
        LOG_WARN("Failed to create control audio track: {}", e.what());
    }
    catch (...)
    {
        LOG_WARN("Failed to create control audio track: unknown error");
    }
    return false;
}

void WebRtcCtl::startAudioPlayback()
{
    /* 远端音频播放由 libwebrtc 的音频设备模块处理。 */
}

void WebRtcCtl::stopAudioPlayback()
{
    /* 远端音频播放由 libwebrtc 的音频设备模块处理。 */
}

void WebRtcCtl::startAudioCapture()
{
    if (m_audioTrack)
        m_audioTrack->setEnabled(sendsMicrophoneAudio(m_audioMode));
}

void WebRtcCtl::stopAudioCapture()
{
    if (m_audioTrack && sendsMicrophoneAudio(m_audioMode))
        m_audioTrack->setEnabled(false);
}
