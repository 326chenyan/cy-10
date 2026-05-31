#include "rtc/rtc_internal.h"

#include "common/logger_manager.h"

#include <cstring>
#include <utility>

namespace rtc
{
Track::Track(webrtc::scoped_refptr<DesktopVideoTrackSource> source,
             webrtc::scoped_refptr<webrtc::VideoTrackInterface> track,
             webrtc::scoped_refptr<webrtc::RtpSenderInterface> sender,
             std::string mid)
    : m_videoSource(source), m_videoTrack(track), m_sender(sender), m_mid(std::move(mid)), m_isVideo(true),
      m_direction(Description::Media::Direction::SendOnly)
{
    LOG_DEBUG("Video track wrapper created: mid={}, hasSource={}, hasTrack={}, hasSender={}",
              m_mid, m_videoSource != nullptr, m_videoTrack != nullptr, m_sender != nullptr);
}

Track::Track(webrtc::scoped_refptr<webrtc::AudioSourceInterface> source,
             webrtc::scoped_refptr<webrtc::AudioTrackInterface> track,
             webrtc::scoped_refptr<webrtc::RtpSenderInterface> sender,
             std::string mid)
    : m_audioSource(source), m_audioTrack(track), m_sender(sender), m_mid(std::move(mid)), m_isVideo(false),
      m_direction(Description::Media::Direction::SendRecv)
{
    LOG_DEBUG("Audio track wrapper created: mid={}, hasSource={}, hasTrack={}, hasSender={}",
              m_mid, m_audioSource != nullptr, m_audioTrack != nullptr, m_sender != nullptr);
}

Track::Track(bool isVideoPlaceholder, std::string mid, Description::Media::Direction direction)
    : m_mid(std::move(mid)), m_isVideo(isVideoPlaceholder), m_direction(direction)
{
    LOG_DEBUG("Placeholder track wrapper created: mid={}, type={}, direction={}",
              m_mid, m_isVideo ? "video" : "audio", static_cast<int>(m_direction));
}

Track::Track(webrtc::scoped_refptr<webrtc::MediaStreamTrackInterface> remoteTrack, std::string mid)
    : m_remoteTrack(remoteTrack), m_mid(std::move(mid))
{
    const std::string kind = remoteTrack ? remoteTrack->kind() : std::string();
    m_isVideo = kind == webrtc::MediaStreamTrackInterface::kVideoKind;
    LOG_DEBUG("Remote track wrapper created: mid={}, kind={}, hasTrack={}", m_mid, kind, remoteTrack != nullptr);
    if (m_isVideo)
    {
        m_videoTrack = webrtc::scoped_refptr<webrtc::VideoTrackInterface>(
            static_cast<webrtc::VideoTrackInterface *>(remoteTrack.get()));
        if (m_videoTrack)
            m_videoTrack->AddOrUpdateSink(this, webrtc::VideoSinkWants());
    }
    else
    {
        m_audioTrack = webrtc::scoped_refptr<webrtc::AudioTrackInterface>(
            static_cast<webrtc::AudioTrackInterface *>(remoteTrack.get()));
        if (m_audioTrack)
            m_audioTrack->AddSink(this);
    }
}

Track::~Track()
{
    close();
}

void Track::close()
{
    if (!m_open.exchange(false))
        return;
    if (m_videoTrack)
        m_videoTrack->RemoveSink(this);
    if (m_audioTrack)
        m_audioTrack->RemoveSink(this);
    if (m_videoSource)
        m_videoSource->stop();
    LOG_DEBUG("Track closed: mid={}, type={}", m_mid, m_isVideo ? "video" : "audio");
}

void Track::resetCallbacks()
{
    std::lock_guard<std::mutex> lock(m_callbackMutex);
    m_onFrame = nullptr;
}

void Track::onFrame(FrameCallback cb)
{
    std::lock_guard<std::mutex> lock(m_callbackMutex);
    m_onFrame = std::move(cb);
}

void Track::setEnabled(bool enabled)
{
    if (m_videoTrack)
        m_videoTrack->set_enabled(enabled);
    if (m_audioTrack)
        m_audioTrack->set_enabled(enabled);
    if (m_videoSource)
    {
        if (enabled)
            m_videoSource->start();
        else
            m_videoSource->stop();
    }
    LOG_DEBUG("Track enabled state changed: mid={}, type={}, enabled={}", m_mid, m_isVideo ? "video" : "audio", enabled);
}

void Track::captureAudioFrame(const void *audioData, int bitsPerSample, int sampleRate, size_t channels, size_t frames)
{
    Q_UNUSED(audioData);
    Q_UNUSED(bitsPerSample);
    Q_UNUSED(sampleRate);
    Q_UNUSED(channels);
    Q_UNUSED(frames);
    bool expected = false;
    if (m_customAudioWarningLogged.compare_exchange_strong(expected, true))
    {
        LOG_WARN("Custom system-loopback audio injection is not wired to Google WebRTC native ADM yet; microphone/remote audio still use WebRTC audio device");
    }
}

void Track::OnFrame(const webrtc::VideoFrame &frame)
{
    if (!m_open.load())
        return;
    const int width = frame.width();
    const int height = frame.height();
    bool expected = false;
    if (m_firstFrameLogged.compare_exchange_strong(expected, true))
        LOG_INFO("First Google WebRTC video frame received by wrapper: mid={}, size={}x{}", m_mid, width, height);

    binary out(sizeof(width) + sizeof(height) + static_cast<size_t>(width) * static_cast<size_t>(height) * 4);
    std::memcpy(out.data(), &width, sizeof(width));
    std::memcpy(out.data() + sizeof(width), &height, sizeof(height));
    uint8_t *pixels = reinterpret_cast<uint8_t *>(out.data() + sizeof(width) + sizeof(height));
    if (!convertFrameToQtBgra(frame, pixels, width, height))
    {
        bool failureExpected = false;
        if (m_frameConvertFailureLogged.compare_exchange_strong(failureExpected, true))
            LOG_WARN("Failed to convert Google WebRTC video frame to Qt BGRA: mid={}, size={}x{}", m_mid, width, height);
        return;
    }

    std::lock_guard<std::mutex> lock(m_callbackMutex);
    if (m_open.load() && m_onFrame)
        m_onFrame(std::move(out), FrameInfo(std::chrono::microseconds(frame.timestamp_us())));
}

void Track::OnData(const void *audio_data, int bits_per_sample, int sample_rate, size_t number_of_channels, size_t number_of_frames)
{
    if (!m_open.load() || !audio_data || bits_per_sample <= 0 || sample_rate <= 0 || number_of_channels == 0 || number_of_frames == 0)
        return;

    const size_t bytes = number_of_frames * number_of_channels * static_cast<size_t>(bits_per_sample / 8);
    auto out = bytesToBinary(static_cast<const uint8_t *>(audio_data), bytes);
    std::lock_guard<std::mutex> lock(m_callbackMutex);
    if (m_open.load() && m_onFrame)
        m_onFrame(std::move(out), FrameInfo{});
}

} // namespace rtc
