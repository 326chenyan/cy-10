#include "webrtc_cli.h"

#include "../common/constant.h"
#include "../util/json_util.h"
#include "../util/qt_callback_util.h"

namespace
{
QString firstVideoCodecFromSdp(const QString &sdp)
{
    const QStringList lines = sdp.split(QLatin1Char('\n'));
    QStringList videoPayloadTypes;
    bool inVideo = false;

    for (const QString &rawLine : lines)
    {
        const QString line = rawLine.trimmed();
        if (line.startsWith(QStringLiteral("m=")))
        {
            inVideo = line.startsWith(QStringLiteral("m=video "));
            if (inVideo)
            {
                const QStringList parts = line.split(QLatin1Char(' '), Qt::SkipEmptyParts);
                for (int i = 3; i < parts.size(); ++i)
                    videoPayloadTypes.append(parts.at(i));
            }
            continue;
        }

        if (!inVideo || !line.startsWith(QStringLiteral("a=rtpmap:")))
            continue;

        const int colon = line.indexOf(QLatin1Char(':'));
        const int space = line.indexOf(QLatin1Char(' '), colon + 1);
        if (colon < 0 || space < 0)
            continue;

        const QString payloadType = line.mid(colon + 1, space - colon - 1);
        if (!videoPayloadTypes.contains(payloadType))
            continue;

        const QString codecSpec = line.mid(space + 1);
        return codecSpec.section(QLatin1Char('/'), 0, 0).toUpper();
    }

    return QStringLiteral("H264");
}
} /* namespace */

void WebRtcCli::initPeerConnection()
{
    try
    {
        rtc::Configuration config = buildRtcConfiguration();

        /* 创建 PeerConnection，编码、带宽估计、丢包恢复和关键帧请求都交给 libwebrtc。 */
        m_peerConnection = std::make_shared<rtc::PeerConnection>(config);
        LOG_INFO("PeerConnection created successfully, networkPath={}", m_networkPath);
    }
    catch (const std::exception &e)
    {
        LOG_ERROR("Failed to initialize PeerConnection: {}", e.what());
    }
    catch (...)
    {
        LOG_ERROR("Unknown error during PeerConnection initialization");
    }
}

void WebRtcCli::createTracksAndChannels()
{
    if (!m_peerConnection)
    {
        LOG_ERROR("PeerConnection not available for creating tracks");
        return;
    }

    try
    {
        if (!m_isOnlyFile)
        {
            LOG_INFO("Creating libwebrtc desktop video track");
            const std::string videoName = Constant::TYPE_VIDEO.toStdString();
            rtc::Description::Video videoDesc(videoName);
            videoDesc.addSSRC(1, videoName, Constant::TYPE_VIDEO_MSID.toStdString(), videoName);
            videoDesc.setDirection(rtc::Description::Direction::SendOnly);
            videoDesc.setDesktopSourceIndex(m_screenIndex);
            videoDesc.setDesktopFps(effectiveCaptureFps());
            m_videoTrack = m_peerConnection->addTrack(videoDesc);

            LOG_INFO("Creating libwebrtc custom system loopback audio track");
            const std::string audioName = Constant::TYPE_AUDIO.toStdString();
            rtc::Description::Audio audioDesc(audioName);
            audioDesc.addSSRC(2, audioName, Constant::TYPE_VIDEO_MSID.toStdString(), audioName);
            audioDesc.setDirection(rtc::Description::Direction::SendRecv);
            audioDesc.setSystemLoopback(true);
            m_audioTrack = m_peerConnection->addTrack(audioDesc);
            if (m_audioTrack)
            {
                m_audioTrack->setEnabled(false);
                m_audioTrack->onFrame(makeWeakCallback(this, &WebRtcCli::onAudioFrameReceived));
            }

            /* 输入通道低延迟优先：无序且不重传，新的鼠标/键盘事件会覆盖旧状态。 */
            LOG_INFO("Creating input data channel");
            rtc::Reliability inputReliability;
            inputReliability.unordered = true;
            inputReliability.maxRetransmits = 0;
            m_inputChannel = m_peerConnection->createDataChannel(Constant::TYPE_INPUT.toStdString(), {inputReliability});
            setupInputChannelCallbacks();
        }

        LOG_INFO("Creating file data channel");
        m_fileChannel = m_peerConnection->createDataChannel(Constant::TYPE_FILE.toStdString());
        setupFileChannelCallbacks();

        LOG_INFO("Creating file text data channel");
        m_fileTextChannel = m_peerConnection->createDataChannel(Constant::TYPE_FILE_TEXT.toStdString());
        setupFileTextChannelCallbacks();

        m_channelsReady = true;
        LOG_INFO("All tracks and channels created successfully");
    }
    catch (const std::exception &e)
    {
        LOG_ERROR("Failed to create tracks and channels: {}", e.what());
    }
    catch (...)
    {
        LOG_ERROR("Unknown error during tracks and channels creation");
    }
}

void WebRtcCli::setupCallbacks()
{
    if (!m_peerConnection)
        return;

    m_peerConnection->onStateChange(makeWeakCallback(this, &WebRtcCli::onPeerConnectionStateChanged));
    m_peerConnection->onIceStateChange(makeWeakCallback(this, &WebRtcCli::onPeerIceStateChanged));
    m_peerConnection->onGatheringStateChange(makeWeakCallback(this, &WebRtcCli::onPeerGatheringStateChanged));
    m_peerConnection->onLocalDescription(makeWeakCallback(this, &WebRtcCli::onPeerLocalDescription));
    m_peerConnection->onLocalCandidate(makeWeakCallback(this, &WebRtcCli::onPeerLocalCandidate));
}

void WebRtcCli::onPeerConnectionStateChanged(rtc::PeerConnection::State state)
{
    if (QThread::currentThread() != thread())
    {
        QMetaObject::invokeMethod(this, "onPeerConnectionStateChanged", Qt::QueuedConnection,
                                  Q_ARG(rtc::PeerConnection::State, state));
        return;
    }

    if (m_destroying)
    {
        LOG_DEBUG("Ignoring state change callback during destruction");
        return;
    }

    m_connected = (state == rtc::PeerConnection::State::Connected);
    std::string stateStr;
    if (m_connected)
    {
        stateStr = "Connected";
        rtc::Candidate local;
        rtc::Candidate remote;
        if (m_peerConnection && m_peerConnection->getSelectedCandidatePair(&local, &remote))
            LOG_INFO("Selected candidate pair: local={}, remote={}", std::string(local), std::string(remote));
    }
    else if (state == rtc::PeerConnection::State::Connecting)
        stateStr = "Checking";
    else if (state == rtc::PeerConnection::State::New)
        stateStr = "New";
    else if (state == rtc::PeerConnection::State::Failed)
        stateStr = "Failed";
    else if (state == rtc::PeerConnection::State::Disconnected)
        stateStr = "Disconnected";
    else if (state == rtc::PeerConnection::State::Closed)
        stateStr = "Closed";
    else
        stateStr = "Unknown";

    LOG_INFO("Client side connection state: {}", stateStr);
    if (m_isOnlyFile)
        return;

    if (m_connected)
    {
        LOG_INFO("WebRTC connection established, enabling libwebrtc media tracks");
        if (m_disconnectGraceTimer)
            QMetaObject::invokeMethod(m_disconnectGraceTimer, "stop", Qt::QueuedConnection);
        m_lastControlAliveMs = QDateTime::currentMSecsSinceEpoch();
        if (m_controlWatchdogTimer)
            QMetaObject::invokeMethod(m_controlWatchdogTimer, "start", Qt::QueuedConnection, Q_ARG(int, 2000));
        if (m_mediaStatsTimer)
            QMetaObject::invokeMethod(m_mediaStatsTimer, "start", Qt::QueuedConnection, Q_ARG(int, 2000));
        QMetaObject::invokeMethod(this, "startMediaCapture", Qt::QueuedConnection);
    }
    else if (state == rtc::PeerConnection::State::Disconnected)
    {
        LOG_INFO("WebRTC disconnected, starting grace timer before stopping media");
        if (m_controlWatchdogTimer)
            QMetaObject::invokeMethod(m_controlWatchdogTimer, "stop", Qt::QueuedConnection);
        if (m_mediaStatsTimer)
            QMetaObject::invokeMethod(m_mediaStatsTimer, "stop", Qt::QueuedConnection);
        if (m_disconnectGraceTimer)
            QMetaObject::invokeMethod(m_disconnectGraceTimer, "start", Qt::QueuedConnection, Q_ARG(int, 6000));
    }
    else if (state == rtc::PeerConnection::State::Failed || state == rtc::PeerConnection::State::Closed)
    {
        LOG_INFO("WebRTC connection failed/closed, stopping media");
        if (m_controlWatchdogTimer)
            QMetaObject::invokeMethod(m_controlWatchdogTimer, "stop", Qt::QueuedConnection);
        if (m_mediaStatsTimer)
            QMetaObject::invokeMethod(m_mediaStatsTimer, "stop", Qt::QueuedConnection);
        if (m_disconnectGraceTimer)
            QMetaObject::invokeMethod(m_disconnectGraceTimer, "stop", Qt::QueuedConnection);
        QMetaObject::invokeMethod(this, "stopMediaCapture", Qt::QueuedConnection);
    }
}

void WebRtcCli::onPeerIceStateChanged(rtc::PeerConnection::IceState state)
{
    if (QThread::currentThread() != thread())
    {
        QMetaObject::invokeMethod(this, "onPeerIceStateChanged", Qt::QueuedConnection,
                                  Q_ARG(rtc::PeerConnection::IceState, state));
        return;
    }

    std::string stateStr;
    if (state == rtc::PeerConnection::IceState::Connected)
        stateStr = "Connected";
    else if (state == rtc::PeerConnection::IceState::Checking)
        stateStr = "Checking";
    else if (state == rtc::PeerConnection::IceState::New)
        stateStr = "New";
    else if (state == rtc::PeerConnection::IceState::Failed)
        stateStr = "Failed";
    else if (state == rtc::PeerConnection::IceState::Disconnected)
        stateStr = "Disconnected";
    else if (state == rtc::PeerConnection::IceState::Closed)
        stateStr = "Closed";
    else if (state == rtc::PeerConnection::IceState::Completed)
        stateStr = "Completed";
    else
        stateStr = "Unknown";
    LOG_INFO("Client side ICE state: {}", stateStr);
}

void WebRtcCli::onPeerGatheringStateChanged(rtc::PeerConnection::GatheringState state)
{
    if (QThread::currentThread() != thread())
    {
        QMetaObject::invokeMethod(this, "onPeerGatheringStateChanged", Qt::QueuedConnection,
                                  Q_ARG(rtc::PeerConnection::GatheringState, state));
        return;
    }

    std::string stateStr;
    if (state == rtc::PeerConnection::GatheringState::InProgress)
        stateStr = "InProgress";
    else if (state == rtc::PeerConnection::GatheringState::Complete)
        stateStr = "Complete";
    else if (state == rtc::PeerConnection::GatheringState::New)
        stateStr = "New";
    else
        stateStr = "Unknown";
    LOG_DEBUG("Client side gathering state: {}", stateStr);
}

void WebRtcCli::onPeerLocalDescription(rtc::Description description)
{
    try
    {
        QString sdp = QString::fromStdString(std::string(description));
        QString type = QString::fromStdString(description.typeString());
        const QString codec = firstVideoCodecFromSdp(sdp);
        if (!codec.isEmpty() && codec != m_negotiatedVideoCodec)
        {
            m_negotiatedVideoCodec = codec;
            QMetaObject::invokeMethod(this, "notifyCurrentStreamConfig", Qt::QueuedConnection);
            LOG_INFO("Local video codec selected by SDP: {}", m_negotiatedVideoCodec);
        }

        QJsonObject descriptionMsg = JsonUtil::createObject()
                                         .add(Constant::KEY_ROLE, Constant::ROLE_CLI)
                                         .add(Constant::KEY_TYPE, type)
                                         .add(Constant::KEY_RECEIVER, m_remoteId)
                                         .add(Constant::KEY_SENDER, ConfigUtil->local_id)
                                         .add(Constant::KEY_DATA, sdp)
                                         .build();

        QString message = JsonUtil::toCompactString(descriptionMsg);
        emit sendWsCliTextMsg(message);
        LOG_INFO("Sent local description type={} to ctl, size={} bytes", type, message.toUtf8().size());
    }
    catch (const std::exception &e)
    {
        LOG_ERROR("Failed to send local description: {}", e.what());
    }
    catch (...)
    {
        LOG_ERROR("Unknown error during local description handling");
    }
}

void WebRtcCli::onPeerLocalCandidate(const rtc::Candidate &candidate)
{
    QString candidateStr = QString::fromStdString(std::string(candidate));
    QString midStr = QString::fromStdString(candidate.mid());

    QJsonObject candidateMsg = JsonUtil::createObject()
                                   .add(Constant::KEY_ROLE, Constant::ROLE_CLI)
                                   .add(Constant::KEY_TYPE, Constant::TYPE_CANDIDATE)
                                   .add(Constant::KEY_RECEIVER, m_remoteId)
                                   .add(Constant::KEY_SENDER, ConfigUtil->local_id)
                                   .add(Constant::KEY_DATA, candidateStr)
                                   .add(Constant::KEY_MID, midStr)
                                   .build();

    QString message = JsonUtil::toCompactString(candidateMsg);
    emit sendWsCliTextMsg(message);
    LOG_DEBUG("Sent local ICE candidate to ctl, mid={}, size={} bytes", midStr, message.toUtf8().size());
}

rtc::Configuration WebRtcCli::buildRtcConfiguration() const
{
    rtc::Configuration config;
    const QString path = m_networkPath.toLower();
    const bool hasTurnCreds = !m_username.empty() && !m_password.empty();
    const bool forceRelay = (path == QStringLiteral("turn_udp") || path == QStringLiteral("turn_tcp"));

    if (forceRelay && !hasTurnCreds)
    {
        LOG_WARN("TURN relay path requested but TURN credentials are empty; falling back to direct/STUN candidates");
        config.iceServers.push_back(rtc::IceServer(m_host, m_port));
        return config;
    }

    if (path == QStringLiteral("direct") || path == QStringLiteral("auto"))
        config.iceServers.push_back(rtc::IceServer(m_host, m_port));

    if ((path == QStringLiteral("turn_udp") || path == QStringLiteral("auto")) && hasTurnCreds)
        config.iceServers.push_back(rtc::IceServer(m_host, m_port, m_username, m_password, rtc::IceServer::RelayType::TurnUdp));

    if ((path == QStringLiteral("turn_tcp") || path == QStringLiteral("auto")) && hasTurnCreds)
    {
        config.iceServers.push_back(rtc::IceServer(m_host, m_port, m_username, m_password, rtc::IceServer::RelayType::TurnTcp));
        config.enableIceTcp = true;
    }

    if (forceRelay)
        config.iceTransportPolicy = rtc::TransportPolicy::Relay;

    return config;
}

void WebRtcCli::setRemoteDescription(const QString &data, const QString &type)
{
    if (!m_peerConnection)
        return;

    try
    {
        rtc::Description::Type descType;
        if (type == Constant::TYPE_OFFER)
            descType = rtc::Description::Type::Offer;
        else if (type == Constant::TYPE_ANSWER)
            descType = rtc::Description::Type::Answer;
        else
        {
            LOG_ERROR("Unknown description type: {}", type);
            return;
        }

        const bool shouldAnswer = (type == Constant::TYPE_OFFER);
        rtc::Description description(data.toStdString(), descType);
        m_peerConnection->setRemoteDescription(
            description,
            [this, type, shouldAnswer]() {
                m_remoteDescriptionSet = true;
                flushPendingRemoteCandidates();
                if (shouldAnswer)
                    m_peerConnection->createAnswer();
                LOG_INFO("Set remote description succeeded: {}", type);
            },
            [type](const std::string &error) {
                LOG_ERROR("Set remote description failed: {}, error={}", type, error);
            });
    }
    catch (const std::exception &e)
    {
        LOG_ERROR("Failed to set remote description: {}", e.what());
    }
    catch (...)
    {
        LOG_ERROR("Failed to set remote description: unknown error");
    }
}

void WebRtcCli::addIceCandidate(const QString &candidate, const QString &mid)
{
    addRemoteCandidateOrQueue(candidate, mid);
}

void WebRtcCli::addRemoteCandidateOrQueue(const QString &candidate, const QString &mid)
{
    if (!m_peerConnection)
        return;

    if (!m_remoteDescriptionSet)
    {
        m_pendingRemoteCandidates.append(qMakePair(candidate, mid));
        LOG_DEBUG("Queued remote ICE candidate until remote description is set, pending={}", m_pendingRemoteCandidates.size());
        return;
    }

    try
    {
        rtc::Candidate rtcCandidate(candidate.toStdString(), mid.toStdString());
        m_peerConnection->addRemoteCandidate(rtcCandidate);
        LOG_TRACE("Added ICE candidate");
    }
    catch (const std::exception &e)
    {
        LOG_ERROR("Failed to add ICE candidate: {}", e.what());
    }
    catch (...)
    {
        LOG_ERROR("Failed to add ICE candidate: unknown error");
    }
}

void WebRtcCli::flushPendingRemoteCandidates()
{
    if (!m_peerConnection || !m_remoteDescriptionSet || m_pendingRemoteCandidates.isEmpty())
        return;

    const QVector<QPair<QString, QString>> pending = m_pendingRemoteCandidates;
    m_pendingRemoteCandidates.clear();
    for (const auto &candidate : pending)
        addRemoteCandidateOrQueue(candidate.first, candidate.second);
}
