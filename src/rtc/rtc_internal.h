#ifndef AIRAN_RTC_INTERNAL_H
#define AIRAN_RTC_INTERNAL_H

#include "rtc/rtc.hpp"

#include <api/rtp_parameters.h>
#include <api/video/i420_buffer.h>
#include <media/base/video_broadcaster.h>
#include <modules/desktop_capture/desktop_frame.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>

namespace rtc
{
extern std::atomic<int> g_instanceCount;

void ensureInitialized();
std::string currentDesktopCaptureBackend();
void resetDesktopCaptureBackend();
int parseMLineIndex(const std::string &mid);
binary bytesToBinary(const uint8_t *data, size_t size);
webrtc::RtpTransceiverDirection toNativeDirection(Description::Direction direction);
webrtc::SdpType toNativeSdpType(Description::Type type);
bool convertFrameToQtBgra(const webrtc::VideoFrame &frame, uint8_t *dst, int width, int height);
void configureDesktopVideoSender(const webrtc::scoped_refptr<webrtc::RtpSenderInterface> &sender, int fps);
void applyHardwareFirstVideoCodecPreferences(const webrtc::scoped_refptr<webrtc::RtpTransceiverInterface> &transceiver,
                                             const webrtc::scoped_refptr<webrtc::PeerConnectionFactoryInterface> &factory,
                                             bool senderCapabilities);
const char *desktopCaptureResultText(webrtc::DesktopCapturer::Result result);

class DesktopVideoTrackSource : public webrtc::VideoTrackSource,
                                private webrtc::DesktopCapturer::Callback
{
public:
    DesktopVideoTrackSource(std::unique_ptr<webrtc::DesktopCapturer> capturer, int fps);
    ~DesktopVideoTrackSource() override;

    bool start();
    void stop();
    bool isRunning() const { return m_running.load(); }

    bool is_screencast() const override { return true; }
    std::optional<bool> needs_denoising() const override { return false; }
    bool GetStats(Stats *stats) override;

protected:
    webrtc::VideoSourceInterface<webrtc::VideoFrame> *source() override { return &m_broadcaster; }

private:
    void captureLoop();
    void OnFrameCaptureStart() override {}
    void OnCaptureResult(webrtc::DesktopCapturer::Result result, std::unique_ptr<webrtc::DesktopFrame> frame) override;
    static webrtc::scoped_refptr<webrtc::I420Buffer> desktopFrameToI420(const webrtc::DesktopFrame &frame);

    std::unique_ptr<webrtc::DesktopCapturer> m_capturer;
    int m_fps{30};
    std::atomic_bool m_running{false};
    std::atomic_bool m_capturePending{false};
    std::atomic_bool m_firstFrameLogged{false};
    std::thread m_captureThread;
    webrtc::VideoBroadcaster m_broadcaster;
    mutable std::mutex m_statsMutex;
    int m_lastWidth{0};
    int m_lastHeight{0};
};

} // namespace rtc

#endif /* AIRAN_RTC_INTERNAL_H */
