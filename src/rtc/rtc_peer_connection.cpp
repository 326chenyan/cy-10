#include "rtc/rtc_internal.h"

#include "common/logger_manager.h"

#include <api/audio_options.h>
#include <api/audio_codecs/builtin_audio_decoder_factory.h>
#include <api/audio_codecs/builtin_audio_encoder_factory.h>
#include <api/create_peerconnection_factory.h>
#include <api/make_ref_counted.h>
#include <api/stats/rtc_stats_collector_callback.h>
#include <api/stats/rtc_stats_report.h>
#include <api/stats/rtcstats_objects.h>
#include <api/video_codecs/builtin_video_decoder_factory.h>
#include <api/video_codecs/builtin_video_encoder_factory.h>
#include <media/engine/internal_decoder_factory.h>
#include <media/engine/internal_encoder_factory.h>
#include <modules/desktop_capture/desktop_capture_options.h>
#include <rtc_base/ssl_adapter.h>

#include <QStringList>

#if AIRAN_WEBRTC_MILESTONE >= 144
#include <api/audio/create_audio_device_module.h>
#include <api/environment/environment_factory.h>
#endif

#include <algorithm>
#include <cctype>
#include <stdexcept>
#include <unordered_map>
#include <utility>
#include <vector>

#if defined(WIN32)
#include <windows.h>
#endif

namespace rtc
{
namespace
{
int videoCodecRank(const std::string &name)
{
    std::string codec = name;
    std::transform(codec.begin(), codec.end(), codec.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    if (codec == "h264")
        return 0;
    if (codec == "h265" || codec == "hevc")
        return 1;
    if (codec == "vp9")
        return 10;
    if (codec == "av1")
        return 20;
    if (codec == "vp8")
        return 30;
    return 100;
}

bool containsFormat(const std::vector<webrtc::SdpVideoFormat> &formats, const webrtc::SdpVideoFormat &format)
{
    return std::any_of(formats.begin(), formats.end(), [&format](const auto &existing) {
        return existing.IsSameCodec(format);
    });
}

template <typename Factory, typename Query>
bool isPowerEfficient(const Factory &factory, const webrtc::SdpVideoFormat &format, Query query)
{
    if (!factory)
        return false;
    return query(*factory, format).is_power_efficient;
}

class HardwareFirstVideoEncoderFactory final : public webrtc::VideoEncoderFactory
{
public:
    explicit HardwareFirstVideoEncoderFactory(std::vector<std::unique_ptr<webrtc::VideoEncoderFactory>> factories)
        : m_factories(std::move(factories))
    {
        logFactoryCapabilities();
    }

    std::vector<webrtc::SdpVideoFormat> GetSupportedFormats() const override
    {
        std::vector<webrtc::SdpVideoFormat> formats;
        for (const auto &factory : m_factories)
        {
            if (!factory)
                continue;
            for (const auto &format : factory->GetSupportedFormats())
            {
                if (!containsFormat(formats, format))
                    formats.push_back(format);
            }
        }
        sortFormats(formats);
        return formats;
    }

    std::vector<webrtc::SdpVideoFormat> GetImplementations() const override
    {
        std::vector<webrtc::SdpVideoFormat> formats;
        for (const auto &factory : m_factories)
        {
            if (!factory)
                continue;
            for (const auto &format : factory->GetImplementations())
            {
                if (!containsFormat(formats, format))
                    formats.push_back(format);
            }
        }
        sortFormats(formats);
        return formats;
    }

    CodecSupport QueryCodecSupport(const webrtc::SdpVideoFormat &format,
                                   std::optional<std::string> scalabilityMode) const override
    {
        CodecSupport best;
        for (const auto &factory : m_factories)
        {
            if (!factory)
                continue;
            const auto support = factory->QueryCodecSupport(format, scalabilityMode);
            best.is_supported = best.is_supported || support.is_supported;
            best.is_power_efficient = best.is_power_efficient || support.is_power_efficient;
        }
        return best;
    }

    std::unique_ptr<webrtc::VideoEncoder> Create(const webrtc::Environment &env,
                                                 const webrtc::SdpVideoFormat &format) override
    {
        for (auto *factory : orderedFactories(format))
        {
            auto encoder = factory->Create(env, format);
            if (encoder)
            {
                const auto support = factory->QueryCodecSupport(format, std::nullopt);
                LOG_INFO("Created {} video encoder candidate: powerEfficient={}", format.name, support.is_power_efficient);
                return encoder;
            }
            LOG_WARN("Video encoder candidate returned null: {}", format.name);
        }
        LOG_ERROR("No video encoder candidate could create {}", format.ToString());
        return nullptr;
    }

private:
    std::vector<webrtc::VideoEncoderFactory *> orderedFactories(const webrtc::SdpVideoFormat &format) const
    {
        std::vector<webrtc::VideoEncoderFactory *> factories;
        for (const auto &factory : m_factories)
        {
            if (!factory)
                continue;
            const auto support = factory->QueryCodecSupport(format, std::nullopt);
            if (support.is_supported)
                factories.push_back(factory.get());
        }
        std::stable_sort(factories.begin(), factories.end(), [&format](const auto *left, const auto *right) {
            const bool leftPower = left->QueryCodecSupport(format, std::nullopt).is_power_efficient;
            const bool rightPower = right->QueryCodecSupport(format, std::nullopt).is_power_efficient;
            return leftPower && !rightPower;
        });
        return factories;
    }

    void sortFormats(std::vector<webrtc::SdpVideoFormat> &formats) const
    {
        std::stable_sort(formats.begin(), formats.end(), [this](const auto &left, const auto &right) {
            const bool leftPower = std::any_of(m_factories.begin(), m_factories.end(), [&left](const auto &factory) {
                return isPowerEfficient(factory, left, [](const auto &f, const auto &format) {
                    return f.QueryCodecSupport(format, std::nullopt);
                });
            });
            const bool rightPower = std::any_of(m_factories.begin(), m_factories.end(), [&right](const auto &factory) {
                return isPowerEfficient(factory, right, [](const auto &f, const auto &format) {
                    return f.QueryCodecSupport(format, std::nullopt);
                });
            });
            if (leftPower != rightPower)
                return leftPower;
            return videoCodecRank(left.name) < videoCodecRank(right.name);
        });
    }

    void logFactoryCapabilities() const
    {
        QStringList capabilities;
        for (const auto &format : GetSupportedFormats())
        {
            const auto support = QueryCodecSupport(format, std::nullopt);
            capabilities.append(QStringLiteral("%1:%2")
                                    .arg(QString::fromStdString(format.name),
                                         support.is_power_efficient ? QStringLiteral("hardware") : QStringLiteral("software")));
        }
        LOG_INFO("Video encoder factory ready: {}", capabilities.join(","));
    }

    std::vector<std::unique_ptr<webrtc::VideoEncoderFactory>> m_factories;
};

class HardwareFirstVideoDecoderFactory final : public webrtc::VideoDecoderFactory
{
public:
    explicit HardwareFirstVideoDecoderFactory(std::vector<std::unique_ptr<webrtc::VideoDecoderFactory>> factories)
        : m_factories(std::move(factories))
    {
        logFactoryCapabilities();
    }

    std::vector<webrtc::SdpVideoFormat> GetSupportedFormats() const override
    {
        std::vector<webrtc::SdpVideoFormat> formats;
        for (const auto &factory : m_factories)
        {
            if (!factory)
                continue;
            for (const auto &format : factory->GetSupportedFormats())
            {
                if (!containsFormat(formats, format))
                    formats.push_back(format);
            }
        }
        sortFormats(formats);
        return formats;
    }

    CodecSupport QueryCodecSupport(const webrtc::SdpVideoFormat &format, bool referenceScaling) const override
    {
        CodecSupport best;
        for (const auto &factory : m_factories)
        {
            if (!factory)
                continue;
            const auto support = factory->QueryCodecSupport(format, referenceScaling);
            best.is_supported = best.is_supported || support.is_supported;
            best.is_power_efficient = best.is_power_efficient || support.is_power_efficient;
        }
        return best;
    }

    std::unique_ptr<webrtc::VideoDecoder> Create(const webrtc::Environment &env,
                                                 const webrtc::SdpVideoFormat &format) override
    {
        for (auto *factory : orderedFactories(format))
        {
            auto decoder = factory->Create(env, format);
            if (decoder)
            {
                const auto support = factory->QueryCodecSupport(format, false);
                LOG_INFO("Created {} video decoder candidate: powerEfficient={}", format.name, support.is_power_efficient);
                return decoder;
            }
            LOG_WARN("Video decoder candidate returned null: {}", format.name);
        }
        LOG_ERROR("No video decoder candidate could create {}", format.ToString());
        return nullptr;
    }

private:
    std::vector<webrtc::VideoDecoderFactory *> orderedFactories(const webrtc::SdpVideoFormat &format) const
    {
        std::vector<webrtc::VideoDecoderFactory *> factories;
        for (const auto &factory : m_factories)
        {
            if (!factory)
                continue;
            const auto support = factory->QueryCodecSupport(format, false);
            if (support.is_supported)
                factories.push_back(factory.get());
        }
        std::stable_sort(factories.begin(), factories.end(), [&format](const auto *left, const auto *right) {
            const bool leftPower = left->QueryCodecSupport(format, false).is_power_efficient;
            const bool rightPower = right->QueryCodecSupport(format, false).is_power_efficient;
            return leftPower && !rightPower;
        });
        return factories;
    }

    void sortFormats(std::vector<webrtc::SdpVideoFormat> &formats) const
    {
        std::stable_sort(formats.begin(), formats.end(), [this](const auto &left, const auto &right) {
            const bool leftPower = std::any_of(m_factories.begin(), m_factories.end(), [&left](const auto &factory) {
                return isPowerEfficient(factory, left, [](const auto &f, const auto &format) {
                    return f.QueryCodecSupport(format, false);
                });
            });
            const bool rightPower = std::any_of(m_factories.begin(), m_factories.end(), [&right](const auto &factory) {
                return isPowerEfficient(factory, right, [](const auto &f, const auto &format) {
                    return f.QueryCodecSupport(format, false);
                });
            });
            if (leftPower != rightPower)
                return leftPower;
            return videoCodecRank(left.name) < videoCodecRank(right.name);
        });
    }

    void logFactoryCapabilities() const
    {
        QStringList capabilities;
        for (const auto &format : GetSupportedFormats())
        {
            const auto support = QueryCodecSupport(format, false);
            capabilities.append(QStringLiteral("%1:%2")
                                    .arg(QString::fromStdString(format.name),
                                         support.is_power_efficient ? QStringLiteral("hardware") : QStringLiteral("software")));
        }
        LOG_INFO("Video decoder factory ready: {}", capabilities.join(","));
    }

    std::vector<std::unique_ptr<webrtc::VideoDecoderFactory>> m_factories;
};

#if defined(WIN32)
bool canLoadSystemLibrary(const wchar_t *name)
{
    HMODULE module = LoadLibraryExW(name, nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!module)
        module = LoadLibraryW(name);
    if (!module)
        return false;
    FreeLibrary(module);
    return true;
}
#endif

void probeHardwareCodecRuntime()
{
#if defined(WIN32)
    LOG_INFO("Windows hardware codec runtime probe: MediaFoundation={}/{}/{}, NVENC={}, AMF={}, IntelQSV/VPL={}/{}/{}",
             canLoadSystemLibrary(L"mfplat.dll"),
             canLoadSystemLibrary(L"mf.dll"),
             canLoadSystemLibrary(L"mfh264enc.dll"),
             canLoadSystemLibrary(L"nvEncodeAPI64.dll"),
             canLoadSystemLibrary(L"amfrt64.dll"),
             canLoadSystemLibrary(L"libvpl.dll"),
             canLoadSystemLibrary(L"libmfx64.dll"),
             canLoadSystemLibrary(L"libmfxhw64.dll"));
#elif defined(__APPLE__)
    LOG_INFO("Apple hardware codec runtime is provided by VideoToolbox when the WebRTC package enables it");
#elif defined(__linux__)
    LOG_INFO("Linux hardware codec runtime is provided by VAAPI/V4L2 when the WebRTC package enables it");
#endif
}

std::unique_ptr<webrtc::VideoEncoderFactory> createHardwareFirstVideoEncoderFactory()
{
    probeHardwareCodecRuntime();
    std::vector<std::unique_ptr<webrtc::VideoEncoderFactory>> factories;
    if (auto builtin = webrtc::CreateBuiltinVideoEncoderFactory())
        factories.push_back(std::move(builtin));
    factories.push_back(std::make_unique<webrtc::InternalEncoderFactory>());
    return std::make_unique<HardwareFirstVideoEncoderFactory>(std::move(factories));
}

std::unique_ptr<webrtc::VideoDecoderFactory> createHardwareFirstVideoDecoderFactory()
{
    std::vector<std::unique_ptr<webrtc::VideoDecoderFactory>> factories;
    if (auto builtin = webrtc::CreateBuiltinVideoDecoderFactory())
        factories.push_back(std::move(builtin));
    factories.push_back(std::make_unique<webrtc::InternalDecoderFactory>());
    return std::make_unique<HardwareFirstVideoDecoderFactory>(std::move(factories));
}

std::string normalizeVideoCodec(std::string mimeType)
{
    const std::string prefix = "video/";
    std::transform(mimeType.begin(), mimeType.end(), mimeType.begin(), [](unsigned char ch) {
        return static_cast<char>(std::tolower(ch));
    });
    if (mimeType.rfind(prefix, 0) == 0)
        mimeType = mimeType.substr(prefix.size());
    std::transform(mimeType.begin(), mimeType.end(), mimeType.begin(), [](unsigned char ch) {
        return static_cast<char>(std::toupper(ch));
    });
    return mimeType;
}

class SetLocalObserver : public webrtc::SetLocalDescriptionObserverInterface
{
public:
    SetLocalObserver(std::function<void()> success, std::function<void(std::string)> failure)
        : m_success(std::move(success)), m_failure(std::move(failure))
    {
    }

    void OnSetLocalDescriptionComplete(webrtc::RTCError error) override
    {
        if (error.ok())
        {
            if (m_success)
                m_success();
            return;
        }
        if (m_failure)
            m_failure(error.message());
    }

private:
    std::function<void()> m_success;
    std::function<void(std::string)> m_failure;
};

class SetRemoteObserver : public webrtc::SetRemoteDescriptionObserverInterface
{
public:
    SetRemoteObserver(std::function<void()> success, std::function<void(std::string)> failure)
        : m_success(std::move(success)), m_failure(std::move(failure))
    {
    }

    void OnSetRemoteDescriptionComplete(webrtc::RTCError error) override
    {
        if (error.ok())
        {
            LOG_INFO("SetRemoteDescription succeeded");
            if (m_success)
                m_success();
            return;
        }

        const std::string message = error.message();
        LOG_ERROR("SetRemoteDescription failed: {}", message);
        if (m_failure)
            m_failure(message);
    }

private:
    std::function<void()> m_success;
    std::function<void(std::string)> m_failure;
};

class CreateDescriptionObserver : public webrtc::CreateSessionDescriptionObserver
{
public:
    CreateDescriptionObserver(webrtc::scoped_refptr<webrtc::PeerConnectionInterface> pc,
                              std::function<void(Description)> localDescription)
        : m_pc(std::move(pc)), m_localDescription(std::move(localDescription))
    {
    }

    void OnSuccess(webrtc::SessionDescriptionInterface *rawDesc) override
    {
        std::unique_ptr<webrtc::SessionDescriptionInterface> desc(rawDesc);
        if (!desc || !m_pc)
            return;

        const std::string sdp = desc->ToString();
        const std::string type = desc->type();
        LOG_INFO("Created local description: type={}, size={} bytes", type, sdp.size());
        auto observer = webrtc::make_ref_counted<SetLocalObserver>(
            [localDescription = m_localDescription, sdp, type]() {
                LOG_INFO("SetLocalDescription succeeded");
                if (localDescription)
                    localDescription(Description(sdp, type));
            },
            [](std::string error) { LOG_ERROR("SetLocalDescription failed: {}", error); });
        m_pc->SetLocalDescription(std::move(desc), observer);
    }

    void OnFailure(webrtc::RTCError error) override
    {
        LOG_ERROR("Create local description failed: {}", error.message());
    }

private:
    webrtc::scoped_refptr<webrtc::PeerConnectionInterface> m_pc;
    std::function<void(Description)> m_localDescription;
};

class MediaStatsCollector : public webrtc::RTCStatsCollectorCallback
{
public:
    explicit MediaStatsCollector(std::function<void(MediaStats)> cb) : m_cb(std::move(cb)) {}

    void OnStatsDelivered(const webrtc::scoped_refptr<const webrtc::RTCStatsReport> &report) override
    {
        MediaStats result;
        std::unordered_map<std::string, std::string> codecById;
        if (report)
        {
            for (const webrtc::RTCStats &stats : *report)
            {
                if (stats.type() != webrtc::RTCCodecStats::kType)
                    continue;
                const auto &codec = stats.cast_to<const webrtc::RTCCodecStats>();
                if (codec.mime_type)
                    codecById[std::string(codec.id())] = *codec.mime_type;
            }

            for (const webrtc::RTCStats &stats : *report)
            {
                if (stats.type() == webrtc::RTCOutboundRtpStreamStats::kType)
                {
                    const auto &outbound = stats.cast_to<const webrtc::RTCOutboundRtpStreamStats>();
                    if (outbound.kind && *outbound.kind != "video")
                        continue;
                    if (outbound.codec_id)
                    {
                        const auto it = codecById.find(*outbound.codec_id);
                        if (it != codecById.end())
                            result.videoCodec = normalizeVideoCodec(it->second);
                    }
                    if (outbound.encoder_implementation)
                        result.encoderImplementation = *outbound.encoder_implementation;
                }
                else if (stats.type() == webrtc::RTCInboundRtpStreamStats::kType)
                {
                    const auto &inbound = stats.cast_to<const webrtc::RTCInboundRtpStreamStats>();
                    if (inbound.kind && *inbound.kind != "video")
                        continue;
                    if (inbound.codec_id)
                    {
                        const auto it = codecById.find(*inbound.codec_id);
                        if (it != codecById.end())
                            result.videoCodec = normalizeVideoCodec(it->second);
                    }
                    if (inbound.decoder_implementation)
                        result.decoderImplementation = *inbound.decoder_implementation;
                }
            }
        }
        if (m_cb)
            m_cb(result);
    }

private:
    std::function<void(MediaStats)> m_cb;
};

webrtc::scoped_refptr<webrtc::AudioDeviceModule> createAudioDeviceModule()
{
#if AIRAN_WEBRTC_MILESTONE >= 144
    auto env = webrtc::CreateEnvironment();
    return webrtc::CreateAudioDeviceModule(env, webrtc::AudioDeviceModule::kPlatformDefaultAudio);
#else
    return nullptr;
#endif
}
} // namespace

PeerConnection::PeerConnection(const Configuration &config)
{
    ensureInitialized();
    g_instanceCount.fetch_add(1, std::memory_order_relaxed);
    LOG_INFO("Creating Google WebRTC PeerConnection: iceServers={}, policy={}, iceTcp={}",
             config.iceServers.size(), static_cast<int>(config.iceTransportPolicy), config.enableIceTcp);

    m_networkThread = webrtc::Thread::CreateWithSocketServer();
    m_workerThread = webrtc::Thread::Create();
    m_signalingThread = webrtc::Thread::Create();
    if (!m_networkThread || !m_workerThread || !m_signalingThread)
        throw std::runtime_error("failed to create WebRTC threads");
    m_networkThread->SetName("airan-webrtc-network", nullptr);
    m_workerThread->SetName("airan-webrtc-worker", nullptr);
    m_signalingThread->SetName("airan-webrtc-signaling", nullptr);
    m_networkThread->Start();
    m_workerThread->Start();
    m_signalingThread->Start();

    m_factory = webrtc::CreatePeerConnectionFactory(
        m_networkThread.get(),
        m_workerThread.get(),
        m_signalingThread.get(),
        createAudioDeviceModule(),
        webrtc::CreateBuiltinAudioEncoderFactory(),
        webrtc::CreateBuiltinAudioDecoderFactory(),
        createHardwareFirstVideoEncoderFactory(),
        createHardwareFirstVideoDecoderFactory(),
        nullptr,
        nullptr);
    if (!m_factory)
        throw std::runtime_error("failed to create Google WebRTC peer connection factory");

    webrtc::PeerConnectionDependencies deps(this);
    auto pcOrError = m_factory->CreatePeerConnectionOrError(toNativeConfiguration(config), std::move(deps));
    if (!pcOrError.ok())
        throw std::runtime_error("failed to create Google WebRTC peer connection: " + std::string(pcOrError.error().message()));
    m_pc = pcOrError.MoveValue();
    if (!m_pc)
        throw std::runtime_error("failed to create Google WebRTC peer connection");
    LOG_INFO("Google WebRTC PeerConnection created");
}

PeerConnection::~PeerConnection()
{
    close();
    m_factory = nullptr;
    if (m_signalingThread)
        m_signalingThread->Stop();
    if (m_workerThread)
        m_workerThread->Stop();
    if (m_networkThread)
        m_networkThread->Stop();
    g_instanceCount.fetch_sub(1, std::memory_order_relaxed);
}

webrtc::PeerConnectionInterface::RTCConfiguration PeerConnection::toNativeConfiguration(const Configuration &config)
{
    webrtc::PeerConnectionInterface::RTCConfiguration native;
    native.type = config.iceTransportPolicy == TransportPolicy::Relay ? webrtc::PeerConnectionInterface::kRelay : webrtc::PeerConnectionInterface::kAll;
    native.tcp_candidate_policy = config.enableIceTcp ? webrtc::PeerConnectionInterface::kTcpCandidatePolicyEnabled : webrtc::PeerConnectionInterface::kTcpCandidatePolicyDisabled;
    native.sdp_semantics = webrtc::SdpSemantics::kUnifiedPlan;
    native.set_cpu_adaptation(true);
    native.set_prerenderer_smoothing(false);

    for (size_t i = 0; i < config.iceServers.size(); ++i)
    {
        webrtc::PeerConnectionInterface::IceServer server;
        server.urls.push_back(config.iceServers[i].uri());
        server.uri = config.iceServers[i].uri();
        server.username = config.iceServers[i].username;
        server.password = config.iceServers[i].password;
        native.servers.push_back(std::move(server));
        LOG_INFO("Configured ICE server[{}]: uri={}", i, config.iceServers[i].uri());
    }
    return native;
}

std::shared_ptr<Track> PeerConnection::addTrack(const Description::Video &desc)
{
    std::vector<std::string> streamIds{desc.name()};

    if (desc.direction() == Description::Direction::RecvOnly)
    {
        LOG_INFO("Adding recv-only video transceiver: name={}", desc.name());
        webrtc::RtpTransceiverInit init;
        init.direction = toNativeDirection(desc.direction());
        init.stream_ids = streamIds;
        auto result = m_pc->AddTransceiver(webrtc::MediaType::VIDEO, init);
        if (!result.ok())
            throw std::runtime_error("failed to add recv-only video transceiver: " + std::string(result.error().message()));
        applyHardwareFirstVideoCodecPreferences(result.value(), m_factory, false);
        auto wrapped = std::make_shared<Track>(true, desc.name(), Description::Direction::RecvOnly);
        m_tracks.push_back(wrapped);
        return wrapped;
    }

    resetDesktopCaptureBackend();
    auto options = webrtc::DesktopCaptureOptions::CreateDefault();
#if defined(WEBRTC_WIN)
    options.set_allow_directx_capturer(true);
#if defined(RTC_ENABLE_WIN_WGC)
    options.set_allow_wgc_screen_capturer(true);
    options.set_allow_wgc_capturer_fallback(true);
#endif
#endif
#if defined(WEBRTC_USE_PIPEWIRE)
    options.set_allow_pipewire(true);
#endif
    options.set_detect_updated_region(true);
    options.set_prefer_cursor_embedded(true);

    auto capturer = webrtc::DesktopCapturer::CreateScreenCapturer(options);
    if (!capturer)
        throw std::runtime_error("failed to create Google WebRTC desktop capturer");

    webrtc::DesktopCapturer::SourceList sources;
    if (!capturer->GetSourceList(&sources) || sources.empty())
        throw std::runtime_error("no desktop capture source is available");
    const int sourceIndex = (std::max)(0, (std::min)(desc.desktopSourceIndex(), static_cast<int>(sources.size()) - 1));
    const auto &sourceInfo = sources[static_cast<size_t>(sourceIndex)];
    if (!capturer->SelectSource(sourceInfo.id))
        throw std::runtime_error("failed to select desktop capture source");
    LOG_INFO("Selected Google WebRTC desktop source: requestedIndex={}, actualIndex={}, sourceCount={}, id={}, title={}",
             desc.desktopSourceIndex(), sourceIndex, sources.size(), static_cast<long long>(sourceInfo.id), sourceInfo.title);

    auto source = webrtc::make_ref_counted<DesktopVideoTrackSource>(std::move(capturer), desc.desktopFps());
    auto track = m_factory->CreateVideoTrack(source, desc.name());
    if (!track)
        throw std::runtime_error("failed to create Google WebRTC desktop video track");
    track->set_content_hint(webrtc::VideoTrackInterface::ContentHint::kDetailed);

    webrtc::RtpTransceiverInit init;
    init.direction = toNativeDirection(desc.direction());
    init.stream_ids = streamIds;
    auto result = m_pc->AddTransceiver(track, init);
    if (!result.ok())
        throw std::runtime_error("failed to add Google WebRTC desktop video transceiver: " + std::string(result.error().message()));
    auto transceiver = result.value();
    applyHardwareFirstVideoCodecPreferences(transceiver, m_factory, true);
    configureDesktopVideoSender(transceiver->sender(), desc.desktopFps());

    auto wrapped = std::make_shared<Track>(source, track, transceiver->sender(), desc.name());
    m_tracks.push_back(wrapped);
    return wrapped;
}

std::shared_ptr<Track> PeerConnection::addTrack(const Description::Audio &desc)
{
    std::vector<std::string> streamIds{desc.name()};

    if (desc.direction() == Description::Direction::RecvOnly)
    {
        LOG_INFO("Adding recv-only audio transceiver: name={}", desc.name());
        webrtc::RtpTransceiverInit init;
        init.direction = toNativeDirection(desc.direction());
        init.stream_ids = streamIds;
        auto result = m_pc->AddTransceiver(webrtc::MediaType::AUDIO, init);
        if (!result.ok())
            throw std::runtime_error("failed to add recv-only audio transceiver: " + std::string(result.error().message()));
        auto wrapped = std::make_shared<Track>(false, desc.name(), Description::Direction::RecvOnly);
        m_tracks.push_back(wrapped);
        return wrapped;
    }

    webrtc::AudioOptions options;
    options.echo_cancellation = true;
    options.auto_gain_control = true;
    options.noise_suppression = true;
    options.highpass_filter = true;
    auto source = m_factory->CreateAudioSource(options);
    auto track = m_factory->CreateAudioTrack(desc.name(), source.get());
    if (!track)
        throw std::runtime_error("failed to create Google WebRTC audio track");

    auto senderOrError = m_pc->AddTrack(track, streamIds);
    if (!senderOrError.ok())
        throw std::runtime_error("failed to add Google WebRTC audio track: " + std::string(senderOrError.error().message()));
    if (desc.systemLoopback())
        LOG_INFO("Audio track requested as system-loopback; native Google WebRTC uses platform audio device and custom loopback injection remains disabled");
    auto wrapped = std::make_shared<Track>(source, track, senderOrError.value(), desc.name());
    m_tracks.push_back(wrapped);
    return wrapped;
}

std::shared_ptr<DataChannel> PeerConnection::createDataChannel(const std::string &label)
{
    webrtc::DataChannelInit init;
    auto native = m_pc->CreateDataChannel(label, &init);
    auto channel = std::make_shared<DataChannel>(native);
    m_channels.push_back(channel);
    return channel;
}

std::shared_ptr<DataChannel> PeerConnection::createDataChannel(const std::string &label, std::initializer_list<Reliability> reliability)
{
    webrtc::DataChannelInit init;
    if (reliability.size() > 0)
    {
        const auto &rel = *reliability.begin();
        init.ordered = !rel.unordered;
        if (rel.maxRetransmits >= 0)
            init.maxRetransmits = rel.maxRetransmits;
    }
    auto native = m_pc->CreateDataChannel(label, &init);
    auto channel = std::make_shared<DataChannel>(native);
    m_channels.push_back(channel);
    return channel;
}

void PeerConnection::setLocalDescription(Description::Type type)
{
    LOG_INFO("Creating local description: type={}", type == Description::Type::Offer ? "offer" : "answer");
    auto observer = webrtc::make_ref_counted<CreateDescriptionObserver>(m_pc, m_onLocalDescription);
    webrtc::PeerConnectionInterface::RTCOfferAnswerOptions options;
    if (type == Description::Type::Offer)
        m_pc->CreateOffer(observer.get(), options);
    else
        m_pc->CreateAnswer(observer.get(), options);
}

void PeerConnection::setRemoteDescription(const Description &description,
                                          std::function<void()> onSuccess,
                                          std::function<void(std::string)> onFailure)
{
    const std::string sdp = std::string(description);
    LOG_INFO("Setting remote description: type={}, size={} bytes", description.typeString(), sdp.size());
    webrtc::SdpParseError error;
    auto native = webrtc::CreateSessionDescription(toNativeSdpType(description.type()), sdp, &error);
    if (!native)
    {
        const std::string message = "SDP parse failed: " + error.description;
        LOG_ERROR("{}", message);
        if (onFailure)
            onFailure(message);
        return;
    }
    auto observer = webrtc::make_ref_counted<SetRemoteObserver>(std::move(onSuccess), std::move(onFailure));
    m_pc->SetRemoteDescription(std::move(native), observer);
}

void PeerConnection::addRemoteCandidate(const Candidate &candidate)
{
    LOG_DEBUG("Adding remote ICE candidate: mid={}, size={} bytes", candidate.mid(), std::string(candidate).size());
    webrtc::SdpParseError error;
    auto native = webrtc::IceCandidate::Create(candidate.mid(), parseMLineIndex(candidate.mid()), std::string(candidate), &error);
    if (!native)
        throw std::runtime_error("ICE candidate parse failed: " + error.description);
    m_pc->AddIceCandidate(std::move(native), [](webrtc::RTCError error) {
        if (!error.ok())
            LOG_WARN("AddIceCandidate failed: {}", error.message());
    });
}

void PeerConnection::createAnswer()
{
    setLocalDescription(Description::Type::Answer);
}

void PeerConnection::close()
{
    if (m_closed.exchange(true))
        return;
    resetCallbacks();
    for (auto &track : m_tracks)
        if (track)
            track->close();
    m_tracks.clear();
    for (auto &channel : m_channels)
        if (channel)
            channel->close();
    m_channels.clear();
    if (m_pc)
        m_pc->Close();
    m_pc = nullptr;
}

void PeerConnection::queryMediaStats(std::function<void(MediaStats)> cb)
{
    if (!m_pc || m_closed.load())
        return;
    auto collector = webrtc::make_ref_counted<MediaStatsCollector>(std::move(cb));
    m_pc->GetStats(collector.get());
}

void PeerConnection::resetCallbacks()
{
    m_onStateChange = nullptr;
    m_onIceStateChange = nullptr;
    m_onGatheringStateChange = nullptr;
    m_onLocalDescription = nullptr;
    m_onLocalCandidate = nullptr;
    m_onTrack = nullptr;
    m_onDataChannel = nullptr;
}

std::shared_ptr<Track> PeerConnection::wrapRemoteTrack(webrtc::scoped_refptr<webrtc::MediaStreamTrackInterface> track, const std::string &mid)
{
    if (!track)
        return nullptr;
    auto wrapped = std::make_shared<Track>(track, mid);
    m_tracks.push_back(wrapped);
    return wrapped;
}

void PeerConnection::OnSignalingChange(webrtc::PeerConnectionInterface::SignalingState) {}

void PeerConnection::OnConnectionChange(webrtc::PeerConnectionInterface::PeerConnectionState state)
{
    if (!m_onStateChange)
        return;
    switch (state)
    {
    case webrtc::PeerConnectionInterface::PeerConnectionState::kConnected:
        m_onStateChange(State::Connected);
        break;
    case webrtc::PeerConnectionInterface::PeerConnectionState::kConnecting:
        m_onStateChange(State::Connecting);
        break;
    case webrtc::PeerConnectionInterface::PeerConnectionState::kDisconnected:
        m_onStateChange(State::Disconnected);
        break;
    case webrtc::PeerConnectionInterface::PeerConnectionState::kFailed:
        m_onStateChange(State::Failed);
        break;
    case webrtc::PeerConnectionInterface::PeerConnectionState::kClosed:
        m_onStateChange(State::Closed);
        break;
    default:
        m_onStateChange(State::New);
        break;
    }
}

void PeerConnection::OnIceGatheringChange(webrtc::PeerConnectionInterface::IceGatheringState state)
{
    if (!m_onGatheringStateChange)
        return;
    if (state == webrtc::PeerConnectionInterface::kIceGatheringGathering)
        m_onGatheringStateChange(GatheringState::InProgress);
    else if (state == webrtc::PeerConnectionInterface::kIceGatheringComplete)
        m_onGatheringStateChange(GatheringState::Complete);
    else
        m_onGatheringStateChange(GatheringState::New);
}

void PeerConnection::OnIceConnectionChange(webrtc::PeerConnectionInterface::IceConnectionState state)
{
    if (!m_onIceStateChange)
        return;
    switch (state)
    {
    case webrtc::PeerConnectionInterface::kIceConnectionChecking:
        m_onIceStateChange(IceState::Checking);
        break;
    case webrtc::PeerConnectionInterface::kIceConnectionConnected:
        m_onIceStateChange(IceState::Connected);
        break;
    case webrtc::PeerConnectionInterface::kIceConnectionCompleted:
        m_onIceStateChange(IceState::Completed);
        break;
    case webrtc::PeerConnectionInterface::kIceConnectionFailed:
        m_onIceStateChange(IceState::Failed);
        break;
    case webrtc::PeerConnectionInterface::kIceConnectionDisconnected:
        m_onIceStateChange(IceState::Disconnected);
        break;
    case webrtc::PeerConnectionInterface::kIceConnectionClosed:
        m_onIceStateChange(IceState::Closed);
        break;
    default:
        m_onIceStateChange(IceState::New);
        break;
    }
}

void PeerConnection::OnIceCandidate(const webrtc::IceCandidate *candidate)
{
    if (!m_onLocalCandidate || !candidate)
        return;
    m_onLocalCandidate(Candidate(candidate->ToString(), candidate->sdp_mid()));
}

void PeerConnection::OnDataChannel(webrtc::scoped_refptr<webrtc::DataChannelInterface> data_channel)
{
    auto channel = std::make_shared<DataChannel>(data_channel);
    m_channels.push_back(channel);
    if (m_onDataChannel)
        m_onDataChannel(channel);
}

void PeerConnection::OnRenegotiationNeeded() {}

void PeerConnection::OnTrack(webrtc::scoped_refptr<webrtc::RtpTransceiverInterface> transceiver)
{
    if (!m_onTrack || !transceiver || !transceiver->receiver())
        return;
    auto mid = transceiver->mid();
    auto track = wrapRemoteTrack(transceiver->receiver()->track(), mid ? *mid : transceiver->receiver()->id());
    if (track)
        m_onTrack(track);
}

void PeerConnection::OnAddTrack(webrtc::scoped_refptr<webrtc::RtpReceiverInterface> receiver,
                                const std::vector<webrtc::scoped_refptr<webrtc::MediaStreamInterface>> &)
{
    if (!m_onTrack || !receiver)
        return;
    auto track = wrapRemoteTrack(receiver->track(), receiver->id());
    if (track)
        m_onTrack(track);
}

void PeerConnection::OnRemoveTrack(webrtc::scoped_refptr<webrtc::RtpReceiverInterface>) {}

void Cleanup()
{
    if (g_instanceCount.load(std::memory_order_relaxed) <= 0)
        webrtc::CleanupSSL();
}

} // namespace rtc
