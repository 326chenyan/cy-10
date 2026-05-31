#include "webrtc_cli.h"

#include "../common/constant.h"
#include "../util/json_util.h"

#include <QMetaObject>
#include <QPointer>
#include <QStringList>
#include <QSysInfo>

namespace
{
QString localOsName()
{
#if defined(Q_OS_ANDROID)
    return QStringLiteral("android");
#elif defined(Q_OS_WIN64) || defined(Q_OS_WIN32)
    return QStringLiteral("windows");
#elif defined(Q_OS_MACOS)
    return QStringLiteral("macos");
#elif defined(Q_OS_LINUX)
    return QStringLiteral("linux");
#else
    return QStringLiteral("unknown");
#endif
}

QString desktopCaptureMethodLabel()
{
    const QString actual = QString::fromStdString(rtc::currentDesktopCaptureBackend()).trimmed();
    if (!actual.isEmpty())
        return actual;
    return "auto";
}

QString encoderBackendFromImplementation(const QString &implementation)
{
    const QString normalized = implementation.toLower();
    if (normalized.contains(QStringLiteral("openh264")) ||
        normalized.contains(QStringLiteral("libx264")) ||
        normalized.contains(QStringLiteral("software")) ||
        normalized.contains(QStringLiteral("libvpx")) ||
        normalized.contains(QStringLiteral("google")))
        return QStringLiteral("software");
    if (normalized.contains(QStringLiteral("mediafoundation")) ||
        normalized == QStringLiteral("mf") ||
        normalized.contains(QStringLiteral("mf ")))
        return QStringLiteral("mf");
    if (normalized.contains(QStringLiteral("qsv")) ||
        normalized.contains(QStringLiteral("intel")) ||
        normalized.contains(QStringLiteral("quick sync")))
        return QStringLiteral("qsv");
    if (normalized.contains(QStringLiteral("nvenc")) ||
        normalized.contains(QStringLiteral("nvidia")))
        return QStringLiteral("nvidia");
    if (normalized.contains(QStringLiteral("amf")) ||
        normalized.contains(QStringLiteral("amd")))
        return QStringLiteral("amf");
    if (normalized.contains(QStringLiteral("vaapi")))
        return QStringLiteral("vaapi");
    if (normalized.contains(QStringLiteral("videotoolbox")))
        return QStringLiteral("videotoolbox");
    if (normalized.contains(QStringLiteral("hardware")))
        return QStringLiteral("hw");
    return implementation.isEmpty() ? QStringLiteral("hw_preferred") : normalized.simplified().replace(QLatin1Char(' '), QLatin1Char('_'));
}

QString encoderTypeFromBackend(const QString &backend)
{
    if (backend == QStringLiteral("software"))
        return QStringLiteral("software");
    if (backend == QStringLiteral("hw_preferred"))
        return QStringLiteral("hardware_preferred");
    if (backend == QStringLiteral("auto"))
        return QStringLiteral("auto");
    return QStringLiteral("hardware");
}

QString readableEncoderName(const QString &implementation, const QString &codec)
{
    QString codecName = codec.trimmed().isEmpty() ? QStringLiteral("H264") : codec.trimmed();
    codecName.replace(QLatin1Char('/'), QLatin1Char('_'));
    codecName = codecName.toUpper();
    const QString backend = encoderBackendFromImplementation(implementation);
    return QStringLiteral("%1_%2").arg(codecName, backend);
}

QString encoderTypeFromImplementation(const QString &implementation)
{
    return encoderTypeFromBackend(encoderBackendFromImplementation(implementation));
}
}

void WebRtcCli::sendFileChannelMessage(const QJsonObject &message)
{
    if (!m_connected || !m_fileChannel || !m_fileChannel->isOpen())
    {
        LOG_ERROR("File channel not available");
        return;
    }

    const QString jsonStr = JsonUtil::toCompactString(message);
    try
    {
        m_fileChannel->send(jsonStr.toStdString());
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

void WebRtcCli::sendFileTextChannelMessage(const QJsonObject &message)
{
    if (!m_connected || !m_fileTextChannel || !m_fileTextChannel->isOpen())
    {
        LOG_ERROR("File text channel not available");
        return;
    }

    const QString jsonStr = JsonUtil::toCompactString(message);
    try
    {
        const bool sent = m_fileTextChannel->send(jsonStr.toStdString());
        const QString msgType = JsonUtil::getString(message, Constant::KEY_MSGTYPE);
        if (!sent)
        {
            LOG_WARN("File text channel send returned false: type={}, size={} bytes, buffered={} bytes",
                     msgType, jsonStr.toUtf8().size(), m_fileTextChannel->bufferedAmount());
        }
        else if (msgType == Constant::TYPE_TERMINAL_OUTPUT)
        {
            LOG_INFO("Terminal output message sent to controller: size={} bytes, buffered={} bytes",
                     jsonStr.toUtf8().size(), m_fileTextChannel->bufferedAmount());
        }
        else
        {
            LOG_TRACE("Sent file text channel message type={}, size={} bytes", msgType, jsonStr.toUtf8().size());
        }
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

bool WebRtcCli::sendInputChannelMessage(const QJsonObject &message)
{
    if (!m_inputChannel || !m_inputChannel->isOpen())
    {
        LOG_DEBUG("Input channel not available");
        return false;
    }

    const QString jsonStr = JsonUtil::toCompactString(message);
    try
    {
        const bool sent = m_inputChannel->send(jsonStr.toStdString());
        if (!sent)
        {
            LOG_WARN("Input channel send returned false: size={} bytes, buffered={} bytes",
                     jsonStr.toUtf8().size(), m_inputChannel->bufferedAmount());
            return false;
        }
        return true;
    }
    catch (const std::exception &e)
    {
        LOG_ERROR("Failed to send input channel message: {}", e.what());
    }
    catch (...)
    {
        LOG_ERROR("Failed to send input channel message: unknown error");
    }
    return false;
}

void WebRtcCli::setDesktopLocked(bool locked)
{
    if (m_desktopLocked == locked)
        return;

    m_desktopLocked = locked;
    notifyDesktopState();
}

void WebRtcCli::notifyDesktopState()
{
    if (m_isOnlyFile || !m_inputChannel || !m_inputChannel->isOpen())
        return;

    QJsonObject obj = JsonUtil::createObject()
                          .add(Constant::KEY_MSGTYPE, Constant::TYPE_DESKTOP_STATE)
                          .add(Constant::KEY_SENDER, ConfigUtil->local_id)
                          .add(Constant::KEY_RECEIVER, m_remoteId)
                          .add(Constant::KEY_LOCKED, m_desktopLocked)
                          .add(Constant::KEY_MESSAGE, m_desktopLocked
                                                       ? QStringLiteral("Remote desktop is locked.")
                                                       : QStringLiteral("Remote desktop is unlocked."))
                          .build();
    sendInputChannelMessage(obj);
    LOG_INFO("Notified control side desktop lock state: {}", m_desktopLocked);
}

void WebRtcCli::notifyCurrentStreamConfig()
{
    if (m_isOnlyFile)
        return;
    if (!m_inputChannel || !m_inputChannel->isOpen())
    {
        LOG_DEBUG("Stream config notification delayed until input channel is open");
        return;
    }

    if (m_currentCaptureMethod.isEmpty())
        m_currentCaptureMethod = desktopCaptureMethodLabel();
    if (m_currentEncoderName.isEmpty())
        m_currentEncoderName = readableEncoderName(QString(), m_negotiatedVideoCodec);
    if (m_currentEncoderType.isEmpty())
        m_currentEncoderType = QStringLiteral("hardware_preferred");

    const QString signature = QStringLiteral("%1|%2|%3|%4|%5|%6|%7|%8")
                                  .arg(m_networkPath)
                                  .arg(m_coded_width)
                                  .arg(m_coded_height)
                                  .arg(m_fps)
                                  .arg(m_negotiatedVideoCodec)
                                  .arg(m_currentCaptureMethod)
                                  .arg(m_currentEncoderName)
                                  .arg(m_currentEncoderType);
    if (signature == m_lastStreamConfigSignature)
        return;

    QJsonObject obj = JsonUtil::createObject()
                          .add(Constant::KEY_MSGTYPE, Constant::TYPE_STREAM_CONFIG)
                          .add(Constant::KEY_SENDER, ConfigUtil->local_id)
                          .add(Constant::KEY_RECEIVER, m_remoteId)
                          .add(Constant::KEY_STATUS_ONLY, true)
                          .add(Constant::KEY_CODED_WIDTH, m_coded_width)
                          .add(Constant::KEY_CODED_HEIGHT, m_coded_height)
                          .add(Constant::KEY_VISIBLE_WIDTH, m_visible_width)
                          .add(Constant::KEY_VISIBLE_HEIGHT, m_visible_height)
                          .add(Constant::KEY_PAD_LEFT, 0)
                          .add(Constant::KEY_PAD_TOP, 0)
                          .add(Constant::KEY_PAD_RIGHT, qMax(0, m_coded_width - m_visible_width))
                          .add(Constant::KEY_PAD_BOTTOM, qMax(0, m_coded_height - m_visible_height))
                          .add(Constant::KEY_NETWORK_PATH, m_networkPath)
                          .add(Constant::KEY_OS, localOsName())
                          .add(Constant::KEY_VIDEO_CODEC, m_negotiatedVideoCodec)
                          .add(Constant::KEY_CAPTURE_METHOD, m_currentCaptureMethod)
                          .add(Constant::KEY_ENCODER_NAME, m_currentEncoderName)
                          .add(Constant::KEY_ENCODER_TYPE, m_currentEncoderType)
                          .build();
    if (sendInputChannelMessage(obj))
    {
        m_lastStreamConfigSignature = signature;
        LOG_INFO("Notified control side stream config: codec={}, capture={}, encoder={}, type={}",
                 m_negotiatedVideoCodec,
                 m_currentCaptureMethod,
                 m_currentEncoderName,
                 m_currentEncoderType);
    }
}

void WebRtcCli::queryMediaStats()
{
    if (m_isOnlyFile || !m_peerConnection || m_destroying)
        return;

    QPointer<WebRtcCli> self(this);
    m_peerConnection->queryMediaStats([self](rtc::MediaStats stats) {
        if (!self)
            return;
        QMetaObject::invokeMethod(self, [self, stats]() {
            if (!self || self->m_destroying)
                return;

            bool changed = false;
            const QString codec = QString::fromStdString(stats.videoCodec).trimmed();
            if (!codec.isEmpty() && codec != self->m_negotiatedVideoCodec)
            {
                self->m_negotiatedVideoCodec = codec;
                changed = true;
            }

            const QString implementation = QString::fromStdString(stats.encoderImplementation).trimmed();
            if (!implementation.isEmpty())
            {
                const QString encoderName = readableEncoderName(implementation, self->m_negotiatedVideoCodec);
                const QString encoderType = encoderTypeFromImplementation(implementation);
                if (encoderName != self->m_currentEncoderName || encoderType != self->m_currentEncoderType)
                {
                    self->m_currentEncoderName = encoderName;
                    self->m_currentEncoderType = encoderType;
                    changed = true;
                    LOG_INFO("Outbound video encoder implementation: raw={}, label={}, type={}",
                             implementation, encoderName, encoderType);
                }
            }

            const QString captureMethod = desktopCaptureMethodLabel();
            if (captureMethod != self->m_currentCaptureMethod)
            {
                self->m_currentCaptureMethod = captureMethod;
                changed = true;
            }

            if (changed)
                self->notifyCurrentStreamConfig();
        }, Qt::QueuedConnection);
    });
}
