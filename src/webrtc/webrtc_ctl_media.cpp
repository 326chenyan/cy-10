#include "webrtc_ctl.h"

#include "../util/convert_util.h"

#include <QDateTime>
#include <cstring>

void WebRtcCtl::processAudioFrame(const rtc::binary &audioData, const rtc::FrameInfo &frameInfo)
{
    Q_UNUSED(audioData);
    Q_UNUSED(frameInfo);
    LOG_TRACE("Ignored legacy audio playback path; remote audio is rendered by the libwebrtc audio device");
}

void WebRtcCtl::processVideoFrame(const rtc::binary &data, const rtc::FrameInfo &frameInfo)
{
    Q_UNUSED(frameInfo);
    LOG_TRACE("Received libwebrtc decoded video frame: {}", ConvertUtil::formatFileSize(data.size()));

    if (data.size() < sizeof(int) * 2)
    {
        LOG_WARN("Dropped unsupported video payload: expected libwebrtc decoded BGRA frame, got {} bytes", data.size());
        return;
    }

    try
    {
        int width = 0;
        int height = 0;
        std::memcpy(&width, data.data(), sizeof(width));
        std::memcpy(&height, data.data() + sizeof(width), sizeof(height));

        const size_t pixelBytes = data.size() - sizeof(width) - sizeof(height);
        if (width <= 0 || height <= 0 || pixelBytes != static_cast<size_t>(width) * static_cast<size_t>(height) * 4)
        {
            LOG_WARN("Dropped malformed libwebrtc video payload: {}x{}, bytes={}", width, height, data.size());
            return;
        }

        const uchar *pixels = reinterpret_cast<const uchar *>(data.data() + sizeof(width) + sizeof(height));
        QImage decodedFrame(pixels, width, height, width * 4, QImage::Format_ARGB32);
        decodedFrame = decodedFrame.copy();

        if (m_remoteVisibleSize.isValid() &&
            m_remoteVisibleSize.width() > 0 && m_remoteVisibleSize.height() > 0)
        {
            const QRect visibleRect(QPoint(qBound(0, m_remotePadding.left(), qMax(0, decodedFrame.width() - 1)),
                                           qBound(0, m_remotePadding.top(), qMax(0, decodedFrame.height() - 1))),
                                    QSize(qMin(m_remoteVisibleSize.width(), decodedFrame.width()),
                                          qMin(m_remoteVisibleSize.height(), decodedFrame.height())));
            const QRect boundedRect = visibleRect.intersected(decodedFrame.rect());
            if (boundedRect.isValid() && boundedRect.size() != decodedFrame.size())
                decodedFrame = decodedFrame.copy(boundedRect);
        }

        const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
        m_lastVideoDecodedMs = nowMs;
        ++m_videoFeedbackDecodedFrames;

        if (m_videoStatsStartMs == 0)
            m_videoStatsStartMs = nowMs;
        m_videoStatsBytes += static_cast<qint64>(pixelBytes);

        emit videoFrameDecoded(decodedFrame);

        const qint64 elapsedMs = nowMs - m_videoStatsStartMs;
        if (elapsedMs >= 1000)
        {
            const double kbps = (m_videoStatsBytes * 8.0) / elapsedMs;
            emit videoStatsUpdated(kbps, decodedFrame.size());
            m_videoStatsStartMs = nowMs;
            m_videoStatsBytes = 0;
        }

        LOG_TRACE("Rendered libwebrtc-decoded video frame: {}x{}", decodedFrame.width(), decodedFrame.height());
    }
    catch (const std::exception &e)
    {
        LOG_ERROR("Error processing video frame: {}", e.what());
    }
    catch (...)
    {
        LOG_ERROR("Unknown error processing video frame");
    }
}
