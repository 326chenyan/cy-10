#include "webrtc_cli.h"

#include "terminal/terminal_session.h"
#include "../util/file_packet_util.h"

void WebRtcCli::destroy()
{
    disconnect();
    m_destroying = true;
    m_subscribed = false;
    m_connected = false;
    m_channelsReady = false;
    m_remoteDescriptionSet = false;
    m_pendingRemoteCandidates.clear();
    if (m_inputChannelRecoverTimer)
        m_inputChannelRecoverTimer->stop();
    if (m_streamConfigApplyTimer)
        m_streamConfigApplyTimer->stop();
    m_pendingStreamConfig = QJsonObject();
    if (m_controlWatchdogTimer)
        m_controlWatchdogTimer->stop();
    if (m_disconnectGraceTimer)
        m_disconnectGraceTimer->stop();
    if (m_mediaStatsTimer)
        m_mediaStatsTimer->stop();

    stopAudioCapture();
    stopAudioPlayback();
    m_systemAudioLoopbackWorker.reset();
    m_audioCaptureEnabled = false;
    m_audioMode = QStringLiteral("off");
    m_currentCaptureMethod.clear();
    m_currentEncoderName.clear();
    m_currentEncoderType.clear();

    if (m_terminalSession)
    {
        m_terminalSession->stop();
        m_terminalSession->deleteLater();
        m_terminalSession = nullptr;
    }

    auto closeChannel = [](std::shared_ptr<rtc::DataChannel> &channel) {
        if (!channel)
            return;
        try
        {
            channel->resetCallbacks();
            channel->close();
        }
        catch (...)
        {
        }
        channel.reset();
    };

    closeChannel(m_inputChannel);
    closeChannel(m_fileChannel);
    closeChannel(m_fileTextChannel);

    auto closeTrack = [](std::shared_ptr<rtc::Track> &track) {
        if (!track)
            return;
        try
        {
            track->resetCallbacks();
            track->setMediaHandler(nullptr);
            track->close();
        }
        catch (...)
        {
        }
        track.reset();
    };

    closeTrack(m_videoTrack);
    closeTrack(m_audioTrack);

    if (m_peerConnection)
    {
        try
        {
            m_peerConnection->resetCallbacks();
            m_peerConnection->close();
        }
        catch (...)
        {
        }
        m_peerConnection.reset();
    }

    if (m_filePacketUtil)
    {
        m_filePacketUtil->disconnect();
        m_filePacketUtil->deleteLater();
        m_filePacketUtil = nullptr;
    }

    m_uploadFragments.clear();
    LOG_INFO("WebRtcCli destroyed");
}
