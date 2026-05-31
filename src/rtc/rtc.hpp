#ifndef AIRAN_RTC_COMPAT_HPP
#define AIRAN_RTC_COMPAT_HPP

#include <api/data_channel_interface.h>
#include <api/jsep.h>
#include <api/media_stream_interface.h>
#include <api/peer_connection_interface.h>
#include <api/rtp_parameters.h>
#include <api/rtp_receiver_interface.h>
#include <api/rtp_sender_interface.h>
#include <api/rtp_transceiver_interface.h>
#include <api/scoped_refptr.h>
#include <api/video/video_frame.h>
#include <api/video/video_sink_interface.h>
#include <modules/desktop_capture/desktop_capturer.h>
#include <pc/video_track_source.h>
#include <rtc_base/thread.h>

#include <atomic>
#include <chrono>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace rtc
{
using binary = std::vector<std::byte>;
using message_variant = std::variant<binary, std::string>;

struct FrameInfo
{
    double timestamp{0.0};
    std::optional<std::chrono::duration<double>> timestampSeconds;

    FrameInfo() = default;
    explicit FrameInfo(std::chrono::duration<double> ts)
        : timestamp(static_cast<double>(std::chrono::duration_cast<std::chrono::microseconds>(ts).count())), timestampSeconds(ts)
    {
    }
};

enum class TransportPolicy
{
    All,
    Relay
};

struct IceServer
{
    enum class RelayType
    {
        TurnUdp,
        TurnTcp
    };

    std::string hostname;
    uint16_t port{0};
    std::string username;
    std::string password;
    bool relay{false};
    RelayType relayType{RelayType::TurnUdp};

    IceServer() = default;
    IceServer(const std::string &host, uint16_t p)
        : hostname(host), port(p)
    {
    }
    IceServer(const std::string &host, uint16_t p, const std::string &user, const std::string &pass, RelayType type)
        : hostname(host), port(p), username(user), password(pass), relay(true), relayType(type)
    {
    }

    std::string uri() const
    {
        if (!relay)
            return "stun:" + hostname + ":" + std::to_string(port);
        const char *transport = relayType == RelayType::TurnTcp ? "tcp" : "udp";
        return "turn:" + hostname + ":" + std::to_string(port) + "?transport=" + transport;
    }
};

struct Configuration
{
    std::vector<IceServer> iceServers;
    bool enableIceTcp{false};
    TransportPolicy iceTransportPolicy{TransportPolicy::All};
};

class Candidate
{
public:
    Candidate() = default;
    Candidate(std::string candidate, std::string mid)
        : m_candidate(std::move(candidate)), m_mid(std::move(mid))
    {
    }

    operator std::string() const { return m_candidate; }
    const std::string &mid() const { return m_mid; }

private:
    std::string m_candidate;
    std::string m_mid;
};

class Description
{
public:
    enum class Type
    {
        Offer,
        Answer
    };

    enum class Direction
    {
        SendOnly,
        RecvOnly,
        SendRecv
    };

    class Media
    {
    public:
        using Direction = Description::Direction;
    };

    class Video : public Media
    {
    public:
        explicit Video(std::string name) : m_name(std::move(name)) {}
        void addSSRC(uint32_t, const std::string &, const std::string &, const std::string &) {}
        void setDirection(Direction direction) { m_direction = direction; }
        void setDesktopSourceIndex(int index) { m_desktopSourceIndex = index; }
        void setDesktopFps(int fps) { m_desktopFps = fps; }
        const std::string &name() const { return m_name; }
        Direction direction() const { return m_direction; }
        int desktopSourceIndex() const { return m_desktopSourceIndex; }
        int desktopFps() const { return m_desktopFps; }

    private:
        std::string m_name;
        Direction m_direction{Direction::SendRecv};
        int m_desktopSourceIndex{0};
        int m_desktopFps{30};
    };

    class Audio : public Media
    {
    public:
        explicit Audio(std::string name) : m_name(std::move(name)) {}
        void addSSRC(uint32_t, const std::string &, const std::string &, const std::string &) {}
        void setDirection(Direction direction) { m_direction = direction; }
        void setSystemLoopback(bool enabled) { m_systemLoopback = enabled; }
        const std::string &name() const { return m_name; }
        Direction direction() const { return m_direction; }
        bool systemLoopback() const { return m_systemLoopback; }

    private:
        std::string m_name;
        Direction m_direction{Direction::SendRecv};
        bool m_systemLoopback{false};
    };

    Description() = default;
    Description(std::string sdp, Type type) : m_sdp(std::move(sdp)), m_type(type) {}
    Description(std::string sdp, std::string type)
        : m_sdp(std::move(sdp)), m_type(type == "answer" ? Type::Answer : Type::Offer)
    {
    }

    operator std::string() const { return m_sdp; }
    std::string typeString() const { return m_type == Type::Answer ? "answer" : "offer"; }
    Type type() const { return m_type; }

private:
    std::string m_sdp;
    Type m_type{Type::Offer};
};

struct Reliability
{
    bool unordered{false};
    int maxRetransmits{-1};
};

class MediaHandler
{
public:
    virtual ~MediaHandler() = default;
};

class Track;
class PeerConnection;
class DesktopVideoTrackSource;

struct MediaStats
{
    std::string videoCodec;
    std::string encoderImplementation;
    std::string decoderImplementation;
};

std::string currentDesktopCaptureBackend();

class DataChannel final : public std::enable_shared_from_this<DataChannel>, private webrtc::DataChannelObserver
{
public:
    using OpenCallback = std::function<void()>;
    using ClosedCallback = std::function<void()>;
    using ErrorCallback = std::function<void(std::string)>;
    using MessageCallback = std::function<void(message_variant)>;

    explicit DataChannel(webrtc::scoped_refptr<webrtc::DataChannelInterface> channel);
    ~DataChannel() override;

    bool send(const std::string &message);
    bool send(const binary &data);
    bool send(const message_variant &message);
    void close();
    bool isOpen() const;
    uint64_t bufferedAmount() const;
    std::string label() const;
    void resetCallbacks();

    void onOpen(OpenCallback cb) { m_onOpen = std::move(cb); }
    void onClosed(ClosedCallback cb) { m_onClosed = std::move(cb); }
    void onError(ErrorCallback cb) { m_onError = std::move(cb); }
    void onMessage(MessageCallback cb) { m_onMessage = std::move(cb); }

private:
    void OnStateChange() override;
    void OnMessage(const webrtc::DataBuffer &buffer) override;

    webrtc::scoped_refptr<webrtc::DataChannelInterface> m_channel;
    OpenCallback m_onOpen;
    ClosedCallback m_onClosed;
    ErrorCallback m_onError;
    MessageCallback m_onMessage;
};

class Track final : public std::enable_shared_from_this<Track>,
                    private webrtc::VideoSinkInterface<webrtc::VideoFrame>,
                    private webrtc::AudioTrackSinkInterface
{
public:
    using FrameCallback = std::function<void(binary, FrameInfo)>;

    Track(webrtc::scoped_refptr<DesktopVideoTrackSource> source,
          webrtc::scoped_refptr<webrtc::VideoTrackInterface> track,
          webrtc::scoped_refptr<webrtc::RtpSenderInterface> sender,
          std::string mid);
    Track(webrtc::scoped_refptr<webrtc::AudioSourceInterface> source,
          webrtc::scoped_refptr<webrtc::AudioTrackInterface> track,
          webrtc::scoped_refptr<webrtc::RtpSenderInterface> sender,
          std::string mid);
    Track(bool isVideoPlaceholder, std::string mid, Description::Media::Direction direction);
    explicit Track(webrtc::scoped_refptr<webrtc::MediaStreamTrackInterface> remoteTrack,
                   std::string mid);
    ~Track() override;

    bool isOpen() const { return m_open.load(); }
    void close();
    void resetCallbacks();
    void onFrame(FrameCallback cb);
    void setMediaHandler(std::shared_ptr<MediaHandler>) {}
    void setEnabled(bool enabled);
    void captureAudioFrame(const void *audioData, int bitsPerSample, int sampleRate, size_t channels, size_t frames);
    std::string mid() const { return m_mid; }

    struct DescriptionView
    {
        std::string typeValue;
        std::string type() const { return typeValue; }
    };
    DescriptionView description() const { return {m_isVideo ? "video" : "audio"}; }
    Description::Media::Direction direction() const { return m_direction; }

private:
    void OnFrame(const webrtc::VideoFrame &frame) override;
    void OnData(const void *audio_data, int bits_per_sample, int sample_rate, size_t number_of_channels, size_t number_of_frames) override;

    webrtc::scoped_refptr<DesktopVideoTrackSource> m_videoSource;
    webrtc::scoped_refptr<webrtc::VideoTrackInterface> m_videoTrack;
    webrtc::scoped_refptr<webrtc::AudioSourceInterface> m_audioSource;
    webrtc::scoped_refptr<webrtc::AudioTrackInterface> m_audioTrack;
    webrtc::scoped_refptr<webrtc::MediaStreamTrackInterface> m_remoteTrack;
    webrtc::scoped_refptr<webrtc::RtpSenderInterface> m_sender;
    std::string m_mid;
    bool m_isVideo{false};
    Description::Media::Direction m_direction{Description::Media::Direction::SendRecv};
    std::atomic_bool m_open{true};
    std::atomic_bool m_firstFrameLogged{false};
    std::atomic_bool m_frameConvertFailureLogged{false};
    std::atomic_bool m_customAudioWarningLogged{false};
    std::mutex m_callbackMutex;
    FrameCallback m_onFrame;
};

class PeerConnection final : public std::enable_shared_from_this<PeerConnection>, private webrtc::PeerConnectionObserver
{
public:
    enum class State
    {
        New,
        Connecting,
        Connected,
        Disconnected,
        Failed,
        Closed
    };
    enum class IceState
    {
        New,
        Checking,
        Connected,
        Completed,
        Failed,
        Disconnected,
        Closed
    };
    enum class GatheringState
    {
        New,
        InProgress,
        Complete
    };

    explicit PeerConnection(const Configuration &config);
    ~PeerConnection() override;

    std::shared_ptr<Track> addTrack(const Description::Video &desc);
    std::shared_ptr<Track> addTrack(const Description::Audio &desc);
    std::shared_ptr<DataChannel> createDataChannel(const std::string &label);
    std::shared_ptr<DataChannel> createDataChannel(const std::string &label, std::initializer_list<Reliability> reliability);
    void setLocalDescription(Description::Type type);
    void setRemoteDescription(const Description &description,
                              std::function<void()> onSuccess = nullptr,
                              std::function<void(std::string)> onFailure = nullptr);
    void addRemoteCandidate(const Candidate &candidate);
    void createOffer() { setLocalDescription(Description::Type::Offer); }
    void createAnswer();
    void close();
    void resetCallbacks();
    bool getSelectedCandidatePair(Candidate *, Candidate *) const { return false; }
    void queryMediaStats(std::function<void(MediaStats)> cb);

    void onStateChange(std::function<void(State)> cb) { m_onStateChange = std::move(cb); }
    void onIceStateChange(std::function<void(IceState)> cb) { m_onIceStateChange = std::move(cb); }
    void onGatheringStateChange(std::function<void(GatheringState)> cb) { m_onGatheringStateChange = std::move(cb); }
    void onLocalDescription(std::function<void(Description)> cb) { m_onLocalDescription = std::move(cb); }
    void onLocalCandidate(std::function<void(Candidate)> cb) { m_onLocalCandidate = std::move(cb); }
    void onTrack(std::function<void(std::shared_ptr<Track>)> cb) { m_onTrack = std::move(cb); }
    void onDataChannel(std::function<void(std::shared_ptr<DataChannel>)> cb) { m_onDataChannel = std::move(cb); }

private:
    static webrtc::PeerConnectionInterface::RTCConfiguration toNativeConfiguration(const Configuration &config);
    std::shared_ptr<Track> wrapRemoteTrack(webrtc::scoped_refptr<webrtc::MediaStreamTrackInterface> track, const std::string &mid);

    void OnSignalingChange(webrtc::PeerConnectionInterface::SignalingState state) override;
    void OnConnectionChange(webrtc::PeerConnectionInterface::PeerConnectionState state) override;
    void OnIceGatheringChange(webrtc::PeerConnectionInterface::IceGatheringState state) override;
    void OnIceConnectionChange(webrtc::PeerConnectionInterface::IceConnectionState state) override;
    void OnIceCandidate(const webrtc::IceCandidate *candidate) override;
    void OnDataChannel(webrtc::scoped_refptr<webrtc::DataChannelInterface> data_channel) override;
    void OnRenegotiationNeeded() override;
    void OnTrack(webrtc::scoped_refptr<webrtc::RtpTransceiverInterface> transceiver) override;
    void OnAddTrack(webrtc::scoped_refptr<webrtc::RtpReceiverInterface> receiver,
                    const std::vector<webrtc::scoped_refptr<webrtc::MediaStreamInterface>> &streams) override;
    void OnRemoveTrack(webrtc::scoped_refptr<webrtc::RtpReceiverInterface> receiver) override;

    std::unique_ptr<webrtc::Thread> m_networkThread;
    std::unique_ptr<webrtc::Thread> m_workerThread;
    std::unique_ptr<webrtc::Thread> m_signalingThread;
    webrtc::scoped_refptr<webrtc::PeerConnectionFactoryInterface> m_factory;
    webrtc::scoped_refptr<webrtc::PeerConnectionInterface> m_pc;
    std::vector<std::shared_ptr<Track>> m_tracks;
    std::vector<std::shared_ptr<DataChannel>> m_channels;
    std::atomic_bool m_closed{false};
    std::function<void(State)> m_onStateChange;
    std::function<void(IceState)> m_onIceStateChange;
    std::function<void(GatheringState)> m_onGatheringStateChange;
    std::function<void(Description)> m_onLocalDescription;
    std::function<void(Candidate)> m_onLocalCandidate;
    std::function<void(std::shared_ptr<Track>)> m_onTrack;
    std::function<void(std::shared_ptr<DataChannel>)> m_onDataChannel;
};

void Cleanup();

} // namespace rtc

#endif
