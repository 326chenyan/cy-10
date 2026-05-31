#include "webrtc_cli.h"

#include "../common/constant.h"
#include "../util/json_util.h"
#include "../util/qt_callback_util.h"

#include <QDateTime>
#include <QMetaObject>

void WebRtcCli::setupInputChannelCallbacks()
{
    if (!m_inputChannel)
        return;

    m_inputChannel->onOpen(makeWeakCallback(this, &WebRtcCli::onInputChannelOpen));
    m_inputChannel->onMessage(makeWeakCallback(this, &WebRtcCli::onInputChannelMessage));
    m_inputChannel->onError(makeWeakCallback(this, &WebRtcCli::onInputChannelError));
    m_inputChannel->onClosed(makeWeakCallback(this, &WebRtcCli::onInputChannelClosed));
}

void WebRtcCli::onInputChannelOpen()
{
    if (QThread::currentThread() != thread())
    {
        QMetaObject::invokeMethod(this, "onInputChannelOpen", Qt::QueuedConnection);
        return;
    }

    if (m_inputChannelRecoverTimer)
        QMetaObject::invokeMethod(m_inputChannelRecoverTimer, "stop", Qt::QueuedConnection);
    LOG_INFO("Input channel opened");
    QMetaObject::invokeMethod(this, "notifyCurrentStreamConfig", Qt::QueuedConnection);
    QMetaObject::invokeMethod(this, "notifyDesktopState", Qt::QueuedConnection);
}

void WebRtcCli::onInputChannelMessage(rtc::message_variant data)
{
    if (std::holds_alternative<std::string>(data))
    {
        std::string message = std::get<std::string>(data);
        QString msgStr = QString::fromUtf8(message.c_str(), static_cast<int>(message.length()));

        QJsonParseError parseError{};
        QJsonDocument doc = QJsonDocument::fromJson(msgStr.toUtf8(), &parseError);
        if (parseError.error != QJsonParseError::NoError)
        {
            LOG_ERROR("Input channel message parse error: {}", parseError.errorString());
            return;
        }

        const QJsonObject object = doc.object();
        if (QThread::currentThread() == thread())
        {
            parseInputMsg(object);
        }
        else
        {
            QMetaObject::invokeMethod(this, "parseInputMsgIfAlive", Qt::QueuedConnection,
                                      Q_ARG(QJsonObject, object));
        }
    }
}

void WebRtcCli::onInputChannelError(std::string error)
{
    if (QThread::currentThread() != thread())
    {
        const QString reason = QString::fromStdString(error);
        QMetaObject::invokeMethod(this, "handleInputChannelErrorOnThread", Qt::QueuedConnection,
                                  Q_ARG(QString, reason));
        return;
    }

    LOG_ERROR("Input channel error: {}", error);
    scheduleInputChannelRecovery(QString::fromStdString(error));
}

void WebRtcCli::onInputChannelClosed()
{
    if (QThread::currentThread() != thread())
    {
        QMetaObject::invokeMethod(this, "onInputChannelClosed", Qt::QueuedConnection);
        return;
    }

    LOG_INFO("Input channel closed");
    if (m_inputChannelRecoverTimer)
        m_inputChannelRecoverTimer->stop();

    if (!m_destroying && !m_isOnlyFile)
    {
        LOG_INFO("Input channel closed by control side, stopping media capture and destroying controlled session");
        stopMediaCapture();
    }
}

void WebRtcCli::handleInputChannelErrorOnThread(const QString &reason)
{
    onInputChannelError(reason.toStdString());
}

void WebRtcCli::parseInputMsgIfAlive(const QJsonObject &object)
{
    if (!m_destroying)
        parseInputMsg(object);
}

void WebRtcCli::scheduleInputChannelRecovery(const QString &reason)
{
    if (QThread::currentThread() != thread())
    {
        QMetaObject::invokeMethod(this, "scheduleInputChannelRecovery", Qt::QueuedConnection,
                                  Q_ARG(QString, reason));
        return;
    }

    if (m_destroying || m_isOnlyFile || !m_peerConnection)
        return;

    if (m_inputChannelRecoverTimer && m_inputChannelRecoverTimer->isActive())
        return;

    LOG_WARN("Input channel unavailable (reason: {}), schedule channel-level renegotiation", reason);
    if (m_inputChannelRecoverTimer)
        m_inputChannelRecoverTimer->start(1200);
}

void WebRtcCli::recoverInputChannel()
{
    if (m_destroying || m_isOnlyFile || !m_peerConnection)
        return;

    /* 若当前通道已经恢复，则跳过 */
    if (m_inputChannel && m_inputChannel->isOpen())
    {
        LOG_INFO("Input channel already open, skip recovery");
        return;
    }

    try
    {
        if (m_inputChannel)
        {
            try
            {
                m_inputChannel->resetCallbacks();
            }
            catch (...)
            {
            }
            try
            {
                m_inputChannel->close();
            }
            catch (...)
            {
            }
            m_inputChannel.reset();
        }

        rtc::Reliability inputReliability;
        inputReliability.unordered = true;
        inputReliability.maxRetransmits = 0;
        m_inputChannel = m_peerConnection->createDataChannel(Constant::TYPE_INPUT.toStdString(), {inputReliability});
        setupInputChannelCallbacks();

        /* 通道级恢复需要重新协商 */
        m_peerConnection->createOffer();
        LOG_INFO("Input channel recreated, renegotiation offer sent");
    }
    catch (const std::exception &e)
    {
        LOG_ERROR("recoverInputChannel failed: {}", e.what());
        if (m_inputChannelRecoverTimer)
            m_inputChannelRecoverTimer->start(2000);
    }
    catch (...)
    {
        LOG_ERROR("recoverInputChannel failed: unknown error");
        if (m_inputChannelRecoverTimer)
            m_inputChannelRecoverTimer->start(2000);
    }
}
