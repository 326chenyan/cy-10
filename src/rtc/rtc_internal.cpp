#include "rtc/rtc_internal.h"

#include "common/logger_manager.h"

#include <api/rtp_transceiver_interface.h>
#include <modules/desktop_capture/desktop_capture_types.h>
#include <rtc_base/logging.h>
#include <rtc_base/ssl_adapter.h>
#include <system_wrappers/include/clock.h>

#include <QStringList>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstring>
#include <mutex>
#include <stdexcept>

namespace rtc
{
std::atomic<int> g_instanceCount{0};

namespace
{
std::mutex g_desktopCaptureBackendMutex;
std::string g_desktopCaptureBackend;

class NativeLogSink final : public webrtc::LogSink
{
public:
    void OnLogMessage(const std::string &message) override { logLine(message); }
    void OnLogMessage(absl::string_view message) override { logLine(std::string(message)); }

private:
    static void logLine(const std::string &text)
    {
        auto logger = LoggerManager::instance().getLogger(QStringLiteral("webrtc"));
        size_t pos = 0;
        while (pos < text.size())
        {
            const size_t end = text.find_first_of("\r\n", pos);
            const size_t lineEnd = end == std::string::npos ? text.size() : end;
            if (lineEnd > pos)
            {
                const std::string line = text.substr(pos, lineEnd - pos);
                logger->debug("{}", line);
            }
            if (end == std::string::npos)
                break;
            pos = end + 1;
            while (pos < text.size() && (text[pos] == '\r' || text[pos] == '\n'))
                ++pos;
        }
    }
};

NativeLogSink g_nativeLogSink;

std::string desktopCapturerIdToBackend(uint32_t capturerId)
{
    switch (capturerId)
    {
#if defined(WEBRTC_WIN)
    case webrtc::DesktopCapturerId::kWgcCapturerWin:
        return "WGC";
    case webrtc::DesktopCapturerId::kScreenCapturerWinDirectx:
        return "DXGI";
    case webrtc::DesktopCapturerId::kScreenCapturerWinGdi:
        return "GDI";
#endif
#if defined(WEBRTC_USE_X11)
    case webrtc::DesktopCapturerId::kX11CapturerLinux:
        return "X11";
#endif
#if defined(WEBRTC_USE_PIPEWIRE)
    case webrtc::DesktopCapturerId::kWaylandCapturerLinux:
        return "PipeWire";
#endif
    default:
        return {};
    }
}

void setDesktopCaptureBackend(std::string backend)
{
    if (backend.empty())
        return;

    std::lock_guard<std::mutex> lock(g_desktopCaptureBackendMutex);
    if (g_desktopCaptureBackend == backend)
        return;
    g_desktopCaptureBackend = std::move(backend);
    LOG_INFO("Google WebRTC desktop capture backend selected: {}", g_desktopCaptureBackend);
}

uint8_t clampToByte(int value)
{
    if (value < 0)
        return 0;
    if (value > 255)
        return 255;
    return static_cast<uint8_t>(value);
}

std::string lowerAscii(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    return value;
}

void bgraToYuv(uint8_t b, uint8_t g, uint8_t r, uint8_t &y, uint8_t &u, uint8_t &v)
{
    y = clampToByte(((66 * r + 129 * g + 25 * b + 128) >> 8) + 16);
    u = clampToByte(((-38 * r - 74 * g + 112 * b + 128) >> 8) + 128);
    v = clampToByte(((112 * r - 94 * g - 18 * b + 128) >> 8) + 128);
}

void yuvToBgra(uint8_t yValue, uint8_t uValue, uint8_t vValue, uint8_t *dst)
{
    const int c = static_cast<int>(yValue) - 16;
    const int d = static_cast<int>(uValue) - 128;
    const int e = static_cast<int>(vValue) - 128;
    const int r = (298 * c + 409 * e + 128) >> 8;
    const int g = (298 * c - 100 * d - 208 * e + 128) >> 8;
    const int b = (298 * c + 516 * d + 128) >> 8;

    dst[0] = clampToByte(b);
    dst[1] = clampToByte(g);
    dst[2] = clampToByte(r);
    dst[3] = 255;
}

int hardwareFirstVideoCodecRank(const webrtc::RtpCodecCapability &codec)
{
    const std::string mime = lowerAscii(codec.mime_type());
    const std::string fmtp = lowerAscii(codec.parameters.empty() ? std::string() : [&codec]() {
        std::string joined;
        for (const auto &item : codec.parameters)
        {
            if (!joined.empty())
                joined += ";";
            joined += item.first + "=" + item.second;
        }
        return joined;
    }());

    if (mime == "video/h264")
    {
        if (fmtp.find("packetization-mode=1") != std::string::npos)
            return 0;
        return 1;
    }
    if (mime == "video/vp9")
        return 10;
    if (mime == "video/av1")
        return 20;
    if (mime == "video/vp8")
        return 30;
    if (mime == "video/rtx")
        return 100;
    if (mime == "video/red")
        return 110;
    if (mime == "video/ulpfec")
        return 120;
    if (mime == "video/flexfec-03")
        return 130;
    return 200;
}

std::vector<webrtc::RtpCodecCapability> hardwareFirstVideoCodecs(
    const webrtc::scoped_refptr<webrtc::PeerConnectionFactoryInterface> &factory,
    bool senderCapabilities)
{
    if (!factory)
        return {};

    auto capabilities = senderCapabilities
                            ? factory->GetRtpSenderCapabilities(webrtc::MediaType::VIDEO)
                            : factory->GetRtpReceiverCapabilities(webrtc::MediaType::VIDEO);
    std::vector<webrtc::RtpCodecCapability> codecs = capabilities.codecs;
    std::stable_sort(codecs.begin(), codecs.end(), [](const auto &left, const auto &right) {
        return hardwareFirstVideoCodecRank(left) < hardwareFirstVideoCodecRank(right);
    });
    return codecs;
}
} // namespace

std::string currentDesktopCaptureBackend()
{
    std::lock_guard<std::mutex> lock(g_desktopCaptureBackendMutex);
    return g_desktopCaptureBackend;
}

void resetDesktopCaptureBackend()
{
    std::lock_guard<std::mutex> lock(g_desktopCaptureBackendMutex);
    g_desktopCaptureBackend.clear();
}

bool convertFrameToQtBgra(const webrtc::VideoFrame &frame, uint8_t *dst, int width, int height)
{
    if (!dst || width <= 0 || height <= 0)
        return false;

    auto buffer = frame.video_frame_buffer();
    if (!buffer)
        return false;

    auto i420 = buffer->ToI420();
    if (!i420)
        return false;

    const uint8_t *dataY = i420->DataY();
    const uint8_t *dataU = i420->DataU();
    const uint8_t *dataV = i420->DataV();
    const int strideY = i420->StrideY();
    const int strideU = i420->StrideU();
    const int strideV = i420->StrideV();
    if (!dataY || !dataU || !dataV || strideY <= 0 || strideU <= 0 || strideV <= 0)
        return false;

    for (int y = 0; y < height; ++y)
    {
        const uint8_t *rowY = dataY + y * strideY;
        const uint8_t *rowU = dataU + (y / 2) * strideU;
        const uint8_t *rowV = dataV + (y / 2) * strideV;
        uint8_t *rowDst = dst + static_cast<size_t>(y) * static_cast<size_t>(width) * 4;
        for (int x = 0; x < width; ++x)
            yuvToBgra(rowY[x], rowU[x / 2], rowV[x / 2], rowDst + x * 4);
    }
    return true;
}

void configureDesktopVideoSender(const webrtc::scoped_refptr<webrtc::RtpSenderInterface> &sender, int fps)
{
    if (!sender)
        return;

    auto parameters = sender->GetParameters();
    parameters.degradation_preference = webrtc::DegradationPreference::MAINTAIN_RESOLUTION;
    if (parameters.encodings.empty())
        parameters.encodings.emplace_back();

    for (auto &encoding : parameters.encodings)
    {
        encoding.active = true;
        encoding.network_priority = webrtc::Priority::kHigh;
        encoding.bitrate_priority = 2.0;
        encoding.scale_resolution_down_by = 1.0;
        encoding.max_framerate = static_cast<double>((std::max)(1, fps));
        encoding.min_bitrate_bps = 800000;
        encoding.max_bitrate_bps = 12000000;
    }

    const auto error = sender->SetParameters(parameters);
    if (error.ok())
        LOG_INFO("Desktop video sender tuned: fps={}, minBitrate=800000, maxBitrate=12000000", fps);
    else
        LOG_WARN("Failed to tune desktop video sender parameters: {}", error.message());
}

void applyHardwareFirstVideoCodecPreferences(const webrtc::scoped_refptr<webrtc::RtpTransceiverInterface> &transceiver,
                                             const webrtc::scoped_refptr<webrtc::PeerConnectionFactoryInterface> &factory,
                                             bool senderCapabilities)
{
    if (!transceiver)
        return;

    auto codecs = hardwareFirstVideoCodecs(factory, senderCapabilities);
    if (codecs.empty())
    {
        LOG_WARN("Cannot apply hardware-first video codec preferences: no codec capabilities");
        return;
    }

    QStringList ordered;
    for (const auto &codec : codecs)
        ordered.append(QString::fromStdString(codec.mime_type()));

    const auto error = transceiver->SetCodecPreferences(codecs);
    if (error.ok())
        LOG_INFO("Applied hardware-first video codec preferences: direction={}, codecs={}",
                 senderCapabilities ? "send" : "receive", ordered.join(","));
    else
        LOG_WARN("Failed to apply video codec preferences: {}", error.message());
}

const char *desktopCaptureResultText(webrtc::DesktopCapturer::Result result)
{
    switch (result)
    {
    case webrtc::DesktopCapturer::Result::SUCCESS:
        return "success";
    case webrtc::DesktopCapturer::Result::ERROR_TEMPORARY:
        return "temporary-error";
    case webrtc::DesktopCapturer::Result::ERROR_PERMANENT:
        return "permanent-error";
    default:
        return "unknown";
    }
}

void ensureInitialized()
{
    static std::once_flag initFlag;
    std::call_once(initFlag, []() {
        webrtc::InitializeSSL();
        webrtc::LogMessage::SetLogToStderr(false);
        webrtc::LogMessage::AddLogToStream(&g_nativeLogSink, webrtc::LoggingSeverity::LS_INFO);
        LOG_INFO("Google WebRTC native runtime initialized");
    });
}

int parseMLineIndex(const std::string &mid)
{
    try
    {
        return mid.empty() ? 0 : std::stoi(mid);
    }
    catch (...)
    {
        return 0;
    }
}

binary bytesToBinary(const uint8_t *data, size_t size)
{
    binary out(size);
    if (size > 0)
        std::memcpy(out.data(), data, size);
    return out;
}

webrtc::RtpTransceiverDirection toNativeDirection(Description::Direction direction)
{
    switch (direction)
    {
    case Description::Direction::SendOnly:
        return webrtc::RtpTransceiverDirection::kSendOnly;
    case Description::Direction::RecvOnly:
        return webrtc::RtpTransceiverDirection::kRecvOnly;
    case Description::Direction::SendRecv:
    default:
        return webrtc::RtpTransceiverDirection::kSendRecv;
    }
}

webrtc::SdpType toNativeSdpType(Description::Type type)
{
    return type == Description::Type::Answer ? webrtc::SdpType::kAnswer : webrtc::SdpType::kOffer;
}

DesktopVideoTrackSource::DesktopVideoTrackSource(std::unique_ptr<webrtc::DesktopCapturer> capturer, int fps)
    : webrtc::VideoTrackSource(false), m_capturer(std::move(capturer)), m_fps((std::max)(1, fps))
{
}

DesktopVideoTrackSource::~DesktopVideoTrackSource()
{
    stop();
}

bool DesktopVideoTrackSource::start()
{
    if (!m_capturer || m_running.exchange(true))
        return m_capturer != nullptr;

    m_capturer->SetMaxFrameRate(static_cast<uint32_t>(m_fps));
    m_capturer->Start(this);
    SetState(webrtc::MediaSourceInterface::SourceState::kLive);
    m_captureThread = std::thread(&DesktopVideoTrackSource::captureLoop, this);
    return true;
}

void DesktopVideoTrackSource::stop()
{
    if (!m_running.exchange(false))
        return;
    if (m_captureThread.joinable())
        m_captureThread.join();
    SetState(webrtc::MediaSourceInterface::SourceState::kEnded);
}

bool DesktopVideoTrackSource::GetStats(Stats *stats)
{
    if (!stats)
        return false;
    std::lock_guard<std::mutex> lock(m_statsMutex);
    if (m_lastWidth <= 0 || m_lastHeight <= 0)
        return false;
    stats->input_width = m_lastWidth;
    stats->input_height = m_lastHeight;
    return true;
}

void DesktopVideoTrackSource::captureLoop()
{
    LOG_INFO("Google WebRTC desktop capture loop started: fps={}", m_fps);
    const auto interval = std::chrono::milliseconds((std::max)(1, 1000 / (std::max)(1, m_fps)));
    while (m_running.load())
    {
        if (m_capturer && !m_capturePending.exchange(true))
            m_capturer->CaptureFrame();
        std::this_thread::sleep_for(interval);
    }
    LOG_INFO("Google WebRTC desktop capture loop stopped");
}

void DesktopVideoTrackSource::OnCaptureResult(webrtc::DesktopCapturer::Result result, std::unique_ptr<webrtc::DesktopFrame> frame)
{
    m_capturePending.store(false);
    if (!m_running.load())
        return;

    if (result != webrtc::DesktopCapturer::Result::SUCCESS || !frame)
    {
        LOG_WARN("Desktop capture returned {}", desktopCaptureResultText(result));
        if (result == webrtc::DesktopCapturer::Result::ERROR_PERMANENT)
            stop();
        return;
    }

    auto i420 = desktopFrameToI420(*frame);
    if (!i420)
        return;

    setDesktopCaptureBackend(desktopCapturerIdToBackend(frame->capturer_id()));

    {
        std::lock_guard<std::mutex> lock(m_statsMutex);
        m_lastWidth = i420->width();
        m_lastHeight = i420->height();
    }

    bool expected = false;
    if (m_firstFrameLogged.compare_exchange_strong(expected, true))
        LOG_INFO("First Google WebRTC desktop frame captured: {}x{}, stride={}",
                 frame->size().width(), frame->size().height(), frame->stride());

    auto videoFrame = webrtc::VideoFrame::Builder()
                          .set_video_frame_buffer(i420)
                          .set_timestamp_us(webrtc::Clock::GetRealTimeClock()->TimeInMicroseconds())
                          .set_rotation(webrtc::kVideoRotation_0)
                          .build();
    m_broadcaster.OnFrame(videoFrame);
}

webrtc::scoped_refptr<webrtc::I420Buffer> DesktopVideoTrackSource::desktopFrameToI420(const webrtc::DesktopFrame &frame)
{
    const int width = frame.size().width();
    const int height = frame.size().height();
    if (width <= 0 || height <= 0 || !frame.data())
        return nullptr;

    auto buffer = webrtc::I420Buffer::Create(width, height);
    if (!buffer)
        return nullptr;

    for (int y = 0; y < height; ++y)
    {
        const uint8_t *src = frame.data() + y * frame.stride();
        uint8_t *dstY = buffer->MutableDataY() + y * buffer->StrideY();
        for (int x = 0; x < width; ++x)
        {
            uint8_t yy = 0;
            uint8_t uu = 0;
            uint8_t vv = 0;
            bgraToYuv(src[x * 4 + 0], src[x * 4 + 1], src[x * 4 + 2], yy, uu, vv);
            dstY[x] = yy;
        }
    }

    for (int y = 0; y < height; y += 2)
    {
        uint8_t *dstU = buffer->MutableDataU() + (y / 2) * buffer->StrideU();
        uint8_t *dstV = buffer->MutableDataV() + (y / 2) * buffer->StrideV();
        const int y2 = (std::min)(y + 1, height - 1);
        const uint8_t *row0 = frame.data() + y * frame.stride();
        const uint8_t *row1 = frame.data() + y2 * frame.stride();
        for (int x = 0; x < width; x += 2)
        {
            const int x2 = (std::min)(x + 1, width - 1);
            int uSum = 0;
            int vSum = 0;
            const uint8_t *pixels[4] = {
                row0 + x * 4,
                row0 + x2 * 4,
                row1 + x * 4,
                row1 + x2 * 4,
            };
            for (const uint8_t *pixel : pixels)
            {
                uint8_t yy = 0;
                uint8_t uu = 0;
                uint8_t vv = 0;
                bgraToYuv(pixel[0], pixel[1], pixel[2], yy, uu, vv);
                uSum += uu;
                vSum += vv;
            }
            dstU[x / 2] = static_cast<uint8_t>(uSum / 4);
            dstV[x / 2] = static_cast<uint8_t>(vSum / 4);
        }
    }

    return buffer;
}

} // namespace rtc
