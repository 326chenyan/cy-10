#include "webrtc_cli.h"

#include "../common/constant.h"

#include <QDateTime>

int WebRtcCli::effectiveCaptureFps() const
{
    return qBound(1, m_fps, 60);
}

void WebRtcCli::startMediaCapture()
{
    if (m_isOnlyFile || m_subscribed)
        return;

    m_subscribed = true;
    if (m_videoTrack)
        m_videoTrack->setEnabled(true);

    LOG_INFO("libwebrtc desktop capture started: screen={}, visible={}x{}, fps={}",
             m_screenIndex, m_visible_width, m_visible_height, effectiveCaptureFps());
    notifyCurrentStreamConfig();
    queryMediaStats();
}

void WebRtcCli::stopMediaCapture()
{
    LOG_INFO("Stopping media capture");
    if (m_subscribed)
    {
        m_subscribed = false;
        if (m_videoTrack)
            m_videoTrack->setEnabled(false);
        if (m_mediaStatsTimer)
            m_mediaStatsTimer->stop();
        LOG_INFO("libwebrtc desktop capture stopped");
    }

    m_destroying = true;
    emit destroyCli();
}

void WebRtcCli::checkControlAlive()
{
    if (m_destroying || m_isOnlyFile || !m_connected)
        return;

    const qint64 nowMs = QDateTime::currentMSecsSinceEpoch();
    if (m_lastControlAliveMs <= 0)
        m_lastControlAliveMs = nowMs;

    constexpr qint64 kControlAliveTimeoutMs = 10000;
    if (nowMs - m_lastControlAliveMs > kControlAliveTimeoutMs)
    {
        LOG_WARN("Control side heartbeat timeout ({} ms), stop capture and destroy stale controlled session", nowMs - m_lastControlAliveMs);
        stopMediaCapture();
    }
}

void WebRtcCli::calculateEncodeResolution(int requestedMaxWidth, int requestedMaxHeight)
{
    LOG_INFO("Calculating desktop stream constraints - requested max: {}x{}, local screen: {}x{}",
             requestedMaxWidth, requestedMaxHeight, m_screen_width, m_screen_height);

    if (requestedMaxWidth <= 0 || requestedMaxHeight <= 0)
    {
        m_visible_width = m_screen_width;
        m_visible_height = m_screen_height;
        LOG_INFO("Using original local visible resolution: {}x{}", m_visible_width, m_visible_height);
    }
    else if (m_screen_width <= requestedMaxWidth && m_screen_height <= requestedMaxHeight)
    {
        m_visible_width = m_screen_width;
        m_visible_height = m_screen_height;
        LOG_INFO("Using local visible resolution: {}x{} (fits within requested max)", m_visible_width, m_visible_height);
    }
    else
    {
        const double localAspectRatio = static_cast<double>(m_screen_width) / m_screen_height;
        const double requestedAspectRatio = static_cast<double>(requestedMaxWidth) / requestedMaxHeight;

        if (localAspectRatio > requestedAspectRatio)
        {
            m_visible_width = requestedMaxWidth;
            m_visible_height = static_cast<int>(requestedMaxWidth / localAspectRatio);
        }
        else
        {
            m_visible_height = requestedMaxHeight;
            m_visible_width = static_cast<int>(requestedMaxHeight * localAspectRatio);
        }

        LOG_INFO("Scaled to maintain aspect ratio: {}x{} (local aspect: {:.3f}, requested aspect: {:.3f})",
                 m_visible_width, m_visible_height, localAspectRatio, requestedAspectRatio);
    }

    m_visible_width = qMax(2, m_visible_width & ~1);
    m_visible_height = qMax(2, m_visible_height & ~1);
    auto alignUp16 = [](int value) {
        return qMax(16, (value + 15) & ~15);
    };
    m_coded_width = alignUp16(m_visible_width);
    m_coded_height = alignUp16(m_visible_height);

    LOG_INFO("Final visible resolution: {}x{}, coded resolution: {}x{}",
             m_visible_width, m_visible_height, m_coded_width, m_coded_height);
}
