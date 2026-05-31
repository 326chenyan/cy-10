#include "webrtc_ctl.h"

#include "../common/constant.h"
#include "../util/file_packet_util.h"
#include "../util/json_util.h"

#include <QDateTime>
#include <QTimer>
#include <QThread>
#include <algorithm>

namespace
{
QString networkPathFromCandidate(const QString &candidate)
{
    const QString normalized = candidate.simplified().toLower();
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
    const QStringList parts = normalized.split(' ', Qt::SkipEmptyParts);
#else
    const QStringList parts = normalized.split(' ', QString::SkipEmptyParts);
#endif
    const QString protocol = parts.size() > 2 ? parts.at(2) : QString();

    if (normalized.contains(QStringLiteral(" typ relay")))
        return protocol == QStringLiteral("tcp") ? QStringLiteral("turn_tcp") : QStringLiteral("turn_udp");

    if (normalized.contains(QStringLiteral(" typ host")) ||
        normalized.contains(QStringLiteral(" typ srflx")) ||
        normalized.contains(QStringLiteral(" typ prflx")))
        return QStringLiteral("direct");

    return QString();
}

QStringList orderedNetworkPaths(QStringList paths)
{
    paths.removeDuplicates();
    QStringList ordered;
    for (const QString &path : {QStringLiteral("auto"), QStringLiteral("direct"), QStringLiteral("turn_udp"), QStringLiteral("turn_tcp")})
    {
        if (paths.contains(path))
            ordered.append(path);
    }
    return ordered;
}

void sanitizeRemoteVideoRect(QSize &codedSize, QSize &visibleSize, QMargins &padding)
{
    codedSize = QSize(qMax(0, codedSize.width()), qMax(0, codedSize.height()));
    padding = QMargins(qMax(0, padding.left()),
                       qMax(0, padding.top()),
                       qMax(0, padding.right()),
                       qMax(0, padding.bottom()));

    int visibleW = qMax(0, visibleSize.width());
    int visibleH = qMax(0, visibleSize.height());

    if (codedSize.width() > 0)
    {
        visibleW = qBound(0, visibleW, codedSize.width());
        const int horizontalPad = qMax(0, codedSize.width() - visibleW);
        const int left = qMin(padding.left(), horizontalPad);
        padding.setLeft(left);
        padding.setRight(qMin(padding.right(), qMax(0, horizontalPad - left)));
    }
    if (codedSize.height() > 0)
    {
        visibleH = qBound(0, visibleH, codedSize.height());
        const int verticalPad = qMax(0, codedSize.height() - visibleH);
        const int top = qMin(padding.top(), verticalPad);
        padding.setTop(top);
        padding.setBottom(qMin(padding.bottom(), qMax(0, verticalPad - top)));
    }
    visibleSize = QSize(visibleW, visibleH);
}
} /* namespace */

void WebRtcCtl::applyLocalStreamConfig(const QJsonObject &object)
{
    if (JsonUtil::getString(object, Constant::KEY_MSGTYPE) != Constant::TYPE_STREAM_CONFIG)
        return;

    bool streamResetRequired = false;
    const bool statusOnly = JsonUtil::getBool(object, Constant::KEY_STATUS_ONLY, false);

    const QString networkPath = JsonUtil::getString(object, Constant::KEY_NETWORK_PATH).toLower();
    if (!statusOnly && (networkPath == QStringLiteral("auto") ||
        networkPath == QStringLiteral("direct") ||
        networkPath == QStringLiteral("turn_udp") ||
        networkPath == QStringLiteral("turn_tcp")))
    {
        m_networkPath = networkPath;
        publishNetworkPathState();
    }

    const bool hasAnyVideoRect = object.contains(Constant::KEY_CODED_WIDTH) || object.contains(Constant::KEY_CODED_HEIGHT) ||
                                 object.contains(Constant::KEY_VISIBLE_WIDTH) || object.contains(Constant::KEY_VISIBLE_HEIGHT) ||
                                 object.contains(Constant::KEY_PAD_LEFT) || object.contains(Constant::KEY_PAD_TOP) ||
                                 object.contains(Constant::KEY_PAD_RIGHT) || object.contains(Constant::KEY_PAD_BOTTOM);
    const bool hasFullVideoRect = object.contains(Constant::KEY_CODED_WIDTH) && object.contains(Constant::KEY_CODED_HEIGHT) &&
                                  object.contains(Constant::KEY_VISIBLE_WIDTH) && object.contains(Constant::KEY_VISIBLE_HEIGHT) &&
                                  object.contains(Constant::KEY_PAD_LEFT) && object.contains(Constant::KEY_PAD_TOP) &&
                                  object.contains(Constant::KEY_PAD_RIGHT) && object.contains(Constant::KEY_PAD_BOTTOM);
    if (hasFullVideoRect)
    {
        m_remoteCodedSize = QSize(JsonUtil::getInt(object, Constant::KEY_CODED_WIDTH, 0),
                                  JsonUtil::getInt(object, Constant::KEY_CODED_HEIGHT, 0));
        m_remoteVisibleSize = QSize(JsonUtil::getInt(object, Constant::KEY_VISIBLE_WIDTH, 0),
                                    JsonUtil::getInt(object, Constant::KEY_VISIBLE_HEIGHT, 0));
        m_remotePadding = QMargins(JsonUtil::getInt(object, Constant::KEY_PAD_LEFT, 0),
                                   JsonUtil::getInt(object, Constant::KEY_PAD_TOP, 0),
                                   JsonUtil::getInt(object, Constant::KEY_PAD_RIGHT, 0),
                                   JsonUtil::getInt(object, Constant::KEY_PAD_BOTTOM, 0));
        sanitizeRemoteVideoRect(m_remoteCodedSize, m_remoteVisibleSize, m_remotePadding);
        LOG_INFO("Remote video rect: coded={}x{}, visible={}x{}, pad L{} T{} R{} B{}",
                 m_remoteCodedSize.width(), m_remoteCodedSize.height(),
                 m_remoteVisibleSize.width(), m_remoteVisibleSize.height(),
                 m_remotePadding.left(), m_remotePadding.top(), m_remotePadding.right(), m_remotePadding.bottom());
    }
    else if (hasAnyVideoRect)
    {
        LOG_WARN("Ignoring incomplete stream video rect from same-version protocol peer");
    }

    if (!statusOnly && (object.contains(Constant::KEY_WIDTH) || object.contains(Constant::KEY_HEIGHT)))
    {
        const int requestedWidth = JsonUtil::getInt(object, Constant::KEY_WIDTH, m_requestedWidth);
        const int requestedHeight = JsonUtil::getInt(object, Constant::KEY_HEIGHT, m_requestedHeight);
        if (requestedWidth != m_requestedWidth || requestedHeight != m_requestedHeight)
        {
            m_requestedWidth = requestedWidth;
            m_requestedHeight = requestedHeight;
            streamResetRequired = true;
            LOG_INFO("Control receive resolution switched to {}x{}", m_requestedWidth, m_requestedHeight);
        }
    }

    if (streamResetRequired)
    {
        LOG_INFO("Control receive stream settings changed");
    }

    const QString osName = JsonUtil::getString(object, Constant::KEY_OS).toLower();
    if (!osName.isEmpty())
    {
        Q_EMIT remoteOsChanged(osName);
        LOG_INFO("Remote OS reported: {}", osName);
    }

    const QString encoderName = JsonUtil::getString(object, Constant::KEY_ENCODER_NAME);
    const QString encoderType = JsonUtil::getString(object, Constant::KEY_ENCODER_TYPE);
    if (!encoderName.isEmpty() || !encoderType.isEmpty())
    {
        Q_EMIT remoteEncoderChanged(encoderName, encoderType);
        LOG_DEBUG("Remote encoder status: encoder={}, type={}", encoderName, encoderType);
    }

    const QString videoCodec = JsonUtil::getString(object, Constant::KEY_VIDEO_CODEC);
    const QString captureMethod = JsonUtil::getString(object, Constant::KEY_CAPTURE_METHOD);
    if (!videoCodec.isEmpty() || !captureMethod.isEmpty())
    {
        Q_EMIT remoteMediaStateChanged(videoCodec, captureMethod);
        LOG_DEBUG("Remote media status: codec={}, capture={}", videoCodec, captureMethod);
    }
}

void WebRtcCtl::noteLocalNetworkCandidate(const QString &candidate)
{
    const QString path = networkPathFromCandidate(candidate);
    if (path.isEmpty())
        return;

    if (!m_availableNetworkPaths.contains(path))
        m_availableNetworkPaths.append(path);
    publishNetworkPathState();
}

void WebRtcCtl::publishNetworkPathState(const QString &selectedPath)
{
    if (!selectedPath.isEmpty())
    {
        m_selectedNetworkPath = selectedPath;
        if (!m_availableNetworkPaths.contains(selectedPath))
            m_availableNetworkPaths.append(selectedPath);
    }

    Q_EMIT networkPathStateChanged(orderedNetworkPaths(m_availableNetworkPaths),
                                   m_selectedNetworkPath,
                                   m_networkPath);
}

void WebRtcCtl::inputChannelSendMsg(const rtc::message_variant &data)
{
    LOG_TRACE("inputChannelSendMsg called - connected: {}, inputChannel: {}, isOpen: {}",
              m_connected,
              (m_inputChannel != nullptr),
              (m_inputChannel && m_inputChannel->isOpen()));

    if (m_inputChannel && m_inputChannel->isOpen())
    {
        try
        {
            bool isMouseMove = false;
            if (std::holds_alternative<std::string>(data))
            {
                const std::string &msg = std::get<std::string>(data);
                isMouseMove = (msg.find("\"msgType\":\"mouse\"") != std::string::npos &&
                               msg.find("\"dwFlags\":\"move\"") != std::string::npos);
            }

            /* 弱网保护：鼠标移动事件限流（约 60fps） */
            if (isMouseMove)
            {
                qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
                if ((nowMs - m_lastInputMoveSendMs) < 16)
                    return;
                m_lastInputMoveSendMs = nowMs;

                /* 若发送缓冲区过高，直接丢弃旧 move 事件，避免输入“卡死感” */
                size_t buffered = m_inputChannel->bufferedAmount();
                if (buffered > 64 * 1024)
                {
                    LOG_TRACE("Drop mouse move due to channel backlog: {} bytes", buffered);
                    return;
                }
            }

            if (!m_inputChannel->send(data))
            {
                LOG_TRACE("Input message buffered by SCTP");
            }
        }
        catch (const std::exception &e)
        {
            LOG_ERROR("Failed to send input channel message: {}", e.what());
        }
        catch (...)
        {
            LOG_ERROR("Failed to send input channel message: unknown error");
        }
    }
    else
    {
        /* 若输入通道不可用，尝试触发恢复；重复调用由 scheduleReconnect 内部去重 */
        scheduleReconnect();

        /* 2秒节流一次告警，避免鼠标移动导致日志风暴 */
        qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        if (nowMs - m_lastInputNotReadyLogMs >= 2000)
        {
            m_lastInputNotReadyLogMs = nowMs;
            LOG_WARN("Input channel not ready for sending - channel exists: {}, channel open: {}",
                     (m_inputChannel != nullptr),
                     (m_inputChannel && m_inputChannel->isOpen()));
        }
    }
}

void WebRtcCtl::sendControlHeartbeat()
{
    if (m_isOnlyFile)
        return;

    if (!m_inputChannel || !m_inputChannel->isOpen())
    {
        if (m_controlHeartbeatTimer)
            m_controlHeartbeatTimer->stop();
        return;
    }

    QJsonObject obj = JsonUtil::createObject()
                          .add(Constant::KEY_MSGTYPE, Constant::TYPE_CONTROL_HEARTBEAT)
                          .add(Constant::KEY_SENDER, ConfigUtil->local_id)
                          .add(Constant::KEY_RECEIVER, m_remoteId)
                          .add(Constant::KEY_RECEIVER_PWD, m_remotePwdMd5)
                          .build();
    try
    {
        m_inputChannel->send(rtc::message_variant(JsonUtil::toCompactBytes(obj).toStdString()));
    }
    catch (const std::exception &e)
    {
        LOG_WARN("Failed to send control heartbeat: {}", e.what());
    }
}

void WebRtcCtl::fileChannelSendMsg(const rtc::message_variant &data)
{
    LOG_TRACE("fileChannelSendMsg called - connected: {}, fileChannel: {}, isOpen: {}",
              m_connected,
              (m_fileChannel != nullptr),
              (m_fileChannel && m_fileChannel->isOpen()));

    if (m_connected && m_fileChannel && m_fileChannel->isOpen())
    {
        try
        {
            m_fileChannel->send(data);
            LOG_TRACE("Successfully sent file channel message");
        }
        catch (const std::exception &e)
        {
            LOG_ERROR("Failed to send file channel message: {}", e.what());
        }
        catch (...)
        {
            LOG_ERROR("Failed to send file channel message: unknown error");
        }
    }
    else
    {
        LOG_WARN("File channel not ready for sending - connected: {}, channel exists: {}, channel open: {}",
                 m_connected,
                 (m_fileChannel != nullptr),
                 (m_fileChannel && m_fileChannel->isOpen()));
    }
}

void WebRtcCtl::fileTextChannelSendMsg(const rtc::message_variant &data)
{
    LOG_TRACE("fileTextChannelSendMsg called - connected: {}, fileTextChannel: {}, isOpen: {}",
              m_connected,
              (m_fileTextChannel != nullptr),
              (m_fileTextChannel && m_fileTextChannel->isOpen()));

    if (m_connected && m_fileTextChannel && m_fileTextChannel->isOpen())
    {
        try
        {
            m_fileTextChannel->send(data);
            LOG_TRACE("Successfully sent file text channel message");
        }
        catch (const std::exception &e)
        {
            LOG_ERROR("Failed to send file text channel message: {}", e.what());
        }
        catch (...)
        {
            LOG_ERROR("Failed to send file text channel message: unknown error");
        }
    }
    else
    {
        LOG_WARN("File text channel not ready for sending - connected: {}, channel exists: {}, channel open: {}",
                 m_connected,
                 (m_fileTextChannel != nullptr),
                 (m_fileTextChannel && m_fileTextChannel->isOpen()));
    }
}
