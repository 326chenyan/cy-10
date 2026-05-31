#include "system_audio_loopback_worker.h"

#include "common/logger_manager.h"

#include <QtGlobal>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>

#if defined(Q_OS_WIN)
#include <Windows.h>
#include <audioclient.h>
#include <mmdeviceapi.h>
#include <wrl/client.h>

using Microsoft::WRL::ComPtr;
#elif defined(Q_OS_LINUX)
#include <alsa/asoundlib.h>
#include <dlfcn.h>
#include <unistd.h>
#endif

#if defined(Q_OS_MACOS)
void captureMacSystemAudio(SystemAudioLoopbackWorker *owner, const std::atomic_bool &stopRequested);
void captureMacMicrophoneAudio(SystemAudioLoopbackWorker *owner, const std::atomic_bool &stopRequested);
#endif

namespace
{
constexpr int kOutputSampleRate = 48000;
constexpr size_t kOutputChannels = 2;
constexpr size_t kFrameSamples = kOutputSampleRate / 100;
constexpr size_t kFrameInterleavedSamples = kFrameSamples * kOutputChannels;
constexpr size_t kMaxQueuedSamples = kOutputSampleRate * kOutputChannels * 4;

int16_t clampToS16(float sample)
{
    sample = std::max(-1.0f, std::min(1.0f, sample));
    return static_cast<int16_t>(std::lrint(sample * 32767.0f));
}

int16_t mixS16(int left, int right)
{
    return static_cast<int16_t>(std::max(-32768, std::min(32767, left + right)));
}

std::vector<int16_t> toStereo48k(const int16_t *samples, size_t frames, int sampleRate, size_t channels)
{
    if (!samples || frames == 0 || sampleRate <= 0 || channels == 0)
        return {};

    const size_t outFrames = static_cast<size_t>((static_cast<uint64_t>(frames) * kOutputSampleRate + sampleRate - 1) / sampleRate);
    std::vector<int16_t> out(outFrames * kOutputChannels);
    for (size_t frame = 0; frame < outFrames; ++frame)
    {
        size_t srcFrame = static_cast<size_t>((static_cast<uint64_t>(frame) * sampleRate) / kOutputSampleRate);
        if (srcFrame >= frames)
            srcFrame = frames - 1;
        const int16_t left = samples[srcFrame * channels];
        const int16_t right = channels > 1 ? samples[srcFrame * channels + 1] : left;
        out[frame * 2] = left;
        out[frame * 2 + 1] = right;
    }
    return out;
}

#if defined(Q_OS_WIN)
bool isFloatFormat(const WAVEFORMATEX *format)
{
    if (!format)
        return false;
    if (format->wFormatTag == WAVE_FORMAT_IEEE_FLOAT)
        return true;
    if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
    {
        const auto *ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE *>(format);
        return IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_IEEE_FLOAT);
    }
    return false;
}

bool isPcmFormat(const WAVEFORMATEX *format)
{
    if (!format)
        return false;
    if (format->wFormatTag == WAVE_FORMAT_PCM)
        return true;
    if (format->wFormatTag == WAVE_FORMAT_EXTENSIBLE)
    {
        const auto *ext = reinterpret_cast<const WAVEFORMATEXTENSIBLE *>(format);
        return IsEqualGUID(ext->SubFormat, KSDATAFORMAT_SUBTYPE_PCM);
    }
    return false;
}

std::vector<int16_t> convertWasapiPacketToS16(const BYTE *data, UINT32 frameCount, const WAVEFORMATEX *format)
{
    const size_t sourceChannels = std::max<size_t>(1, format ? format->nChannels : 2);
    std::vector<int16_t> out(static_cast<size_t>(frameCount) * sourceChannels);
    if (!data || !format)
    {
        std::fill(out.begin(), out.end(), 0);
        return out;
    }

    if (isFloatFormat(format) && format->wBitsPerSample == 32)
    {
        const auto *samples = reinterpret_cast<const float *>(data);
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = clampToS16(samples[i]);
        return out;
    }

    if (isPcmFormat(format) && format->wBitsPerSample == 16)
    {
        std::memcpy(out.data(), data, out.size() * sizeof(int16_t));
        return out;
    }

    LOG_WARN("Unsupported WASAPI capture format: tag={}, bits={}, channels={}",
             format->wFormatTag, format->wBitsPerSample, format->nChannels);
    std::fill(out.begin(), out.end(), 0);
    return out;
}
#elif defined(Q_OS_LINUX)
std::string runCommandFirstLine(const char *command)
{
    FILE *pipe = popen(command, "r");
    if (!pipe)
        return {};
    char buffer[512] = {};
    std::string line;
    if (fgets(buffer, sizeof(buffer), pipe))
        line = buffer;
    pclose(pipe);
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r' || line.back() == ' ' || line.back() == '\t'))
        line.pop_back();
    return line;
}

std::string defaultPulseMonitorName()
{
    const std::string defaultSink = runCommandFirstLine("pactl get-default-sink 2>/dev/null");
    if (!defaultSink.empty())
        return defaultSink + ".monitor";
    return runCommandFirstLine("pactl list short sources 2>/dev/null | awk '/\\.monitor/ {print $2; exit}'");
}

struct PulseSimpleApi
{
    using PaSimple = struct pa_simple;
    using PaStreamDirection = int;
    struct PaSampleSpec
    {
        int format;
        uint32_t rate;
        uint8_t channels;
    };

    void *handle{nullptr};
    PaSimple *(*simpleNew)(const char *, const char *, PaStreamDirection, const char *, const char *,
                           const PaSampleSpec *, const void *, const void *, int *){nullptr};
    int (*simpleRead)(PaSimple *, void *, size_t, int *){nullptr};
    void (*simpleFree)(PaSimple *){nullptr};

    bool load()
    {
        handle = dlopen("libpulse-simple.so.0", RTLD_LAZY);
        if (!handle)
            return false;
        simpleNew = reinterpret_cast<decltype(simpleNew)>(dlsym(handle, "pa_simple_new"));
        simpleRead = reinterpret_cast<decltype(simpleRead)>(dlsym(handle, "pa_simple_read"));
        simpleFree = reinterpret_cast<decltype(simpleFree)>(dlsym(handle, "pa_simple_free"));
        return simpleNew && simpleRead && simpleFree;
    }

    ~PulseSimpleApi()
    {
        if (handle)
            dlclose(handle);
    }
};

bool configureAlsaCapture(snd_pcm_t *pcm)
{
    const int err = snd_pcm_set_params(pcm,
                                       SND_PCM_FORMAT_S16_LE,
                                       SND_PCM_ACCESS_RW_INTERLEAVED,
                                       static_cast<unsigned int>(kOutputChannels),
                                       kOutputSampleRate,
                                       1,
                                       20000);
    if (err < 0)
    {
        LOG_WARN("ALSA capture parameter setup failed: {}", snd_strerror(err));
        return false;
    }
    return true;
}
#endif
} /* namespace */

SystemAudioLoopbackWorker::SystemAudioLoopbackWorker(std::weak_ptr<rtc::Track> track, bool includeMicrophone)
    : m_track(std::move(track)), m_includeMicrophone(includeMicrophone)
{
}

SystemAudioLoopbackWorker::~SystemAudioLoopbackWorker()
{
    stop();
}

void SystemAudioLoopbackWorker::setIncludeMicrophone(bool includeMicrophone)
{
    m_includeMicrophone.store(includeMicrophone);
}

void SystemAudioLoopbackWorker::start()
{
    if (m_running.exchange(true))
        return;

    m_stopRequested.store(false);
    m_mixerThread = std::thread(&SystemAudioLoopbackWorker::runMixer, this);
    m_captureThreads.emplace_back(&SystemAudioLoopbackWorker::captureSystemAudio, this);
    if (m_includeMicrophone.load())
        m_captureThreads.emplace_back(&SystemAudioLoopbackWorker::captureMicrophoneAudio, this);
}

void SystemAudioLoopbackWorker::stop()
{
    m_stopRequested.store(true);
    for (auto &thread : m_captureThreads)
    {
        if (thread.joinable())
            thread.join();
    }
    m_captureThreads.clear();
    if (m_mixerThread.joinable())
        m_mixerThread.join();
    m_running.store(false);
}

bool SystemAudioLoopbackWorker::isRunning() const
{
    return m_running.load();
}

void SystemAudioLoopbackWorker::appendSamples(Source source, const int16_t *samples, size_t frames, int sampleRate, size_t channels)
{
    std::vector<int16_t> converted = toStereo48k(samples, frames, sampleRate, channels);
    if (converted.empty())
        return;

    std::lock_guard<std::mutex> lock(m_audioMutex);
    auto &queue = source == Source::System ? m_systemSamples : m_microphoneSamples;
    queue.insert(queue.end(), converted.begin(), converted.end());
    while (queue.size() > kMaxQueuedSamples)
        queue.pop_front();
}

void SystemAudioLoopbackWorker::runMixer()
{
    LOG_INFO("Remote mixed audio source started: system=true, microphone={}", m_includeMicrophone.load());
    std::vector<int16_t> frame(kFrameInterleavedSamples);
    while (!m_stopRequested.load())
    {
        bool hasAny = false;
        {
            std::lock_guard<std::mutex> lock(m_audioMutex);
            hasAny = !m_systemSamples.empty() || !m_microphoneSamples.empty();
            if (hasAny)
            {
                for (size_t i = 0; i < frame.size(); ++i)
                {
                    int mixed = 0;
                    if (!m_systemSamples.empty())
                    {
                        mixed += m_systemSamples.front();
                        m_systemSamples.pop_front();
                    }
                    if (!m_microphoneSamples.empty())
                    {
                        mixed += m_microphoneSamples.front();
                        m_microphoneSamples.pop_front();
                    }
                    frame[i] = mixS16(mixed, 0);
                }
            }
        }

        if (!hasAny)
        {
#if defined(Q_OS_WIN)
            Sleep(5);
#else
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
#endif
            continue;
        }

        if (auto track = m_track.lock())
            track->captureAudioFrame(frame.data(), 16, kOutputSampleRate, kOutputChannels, kFrameSamples);

#if defined(Q_OS_WIN)
        Sleep(10);
#else
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
#endif
    }
    LOG_INFO("Remote mixed audio source stopped");
}

#if defined(Q_OS_WIN)
void captureWasapiEndpoint(const std::atomic_bool &stopRequested,
                           SystemAudioLoopbackWorker *owner,
                           SystemAudioLoopbackWorker::Source source,
                           EDataFlow dataFlow,
                           DWORD streamFlags)
{
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    const bool comInitialized = SUCCEEDED(hr);
    if (hr == RPC_E_CHANGED_MODE)
        hr = S_OK;
    if (FAILED(hr))
    {
        LOG_ERROR("WASAPI capture COM initialization failed: hr=0x{:08x}", static_cast<unsigned>(hr));
        return;
    }

    ComPtr<IMMDeviceEnumerator> enumerator;
    hr = CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&enumerator));
    if (FAILED(hr))
    {
        LOG_ERROR("WASAPI device enumerator creation failed: hr=0x{:08x}", static_cast<unsigned>(hr));
        if (comInitialized)
            CoUninitialize();
        return;
    }

    ComPtr<IMMDevice> device;
    hr = enumerator->GetDefaultAudioEndpoint(dataFlow, eConsole, &device);
    if (FAILED(hr))
    {
        LOG_ERROR("WASAPI default endpoint is unavailable: flow={}, hr=0x{:08x}", static_cast<int>(dataFlow), static_cast<unsigned>(hr));
        if (comInitialized)
            CoUninitialize();
        return;
    }

    ComPtr<IAudioClient> audioClient;
    hr = device->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, reinterpret_cast<void **>(audioClient.GetAddressOf()));
    if (FAILED(hr))
    {
        LOG_ERROR("WASAPI audio client activation failed: hr=0x{:08x}", static_cast<unsigned>(hr));
        if (comInitialized)
            CoUninitialize();
        return;
    }

    WAVEFORMATEX *mixFormat = nullptr;
    hr = audioClient->GetMixFormat(&mixFormat);
    if (FAILED(hr) || !mixFormat)
    {
        LOG_ERROR("WASAPI mix format query failed: hr=0x{:08x}", static_cast<unsigned>(hr));
        if (comInitialized)
            CoUninitialize();
        return;
    }

    constexpr REFERENCE_TIME bufferDuration = 10000000;
    hr = audioClient->Initialize(AUDCLNT_SHAREMODE_SHARED, streamFlags, bufferDuration, 0, mixFormat, nullptr);
    if (FAILED(hr))
    {
        LOG_ERROR("WASAPI capture initialization failed: flow={}, hr=0x{:08x}", static_cast<int>(dataFlow), static_cast<unsigned>(hr));
        CoTaskMemFree(mixFormat);
        if (comInitialized)
            CoUninitialize();
        return;
    }

    ComPtr<IAudioCaptureClient> captureClient;
    hr = audioClient->GetService(IID_PPV_ARGS(&captureClient));
    if (FAILED(hr))
    {
        LOG_ERROR("WASAPI capture service query failed: hr=0x{:08x}", static_cast<unsigned>(hr));
        CoTaskMemFree(mixFormat);
        if (comInitialized)
            CoUninitialize();
        return;
    }

    hr = audioClient->Start();
    if (FAILED(hr))
    {
        LOG_ERROR("WASAPI capture start failed: hr=0x{:08x}", static_cast<unsigned>(hr));
        CoTaskMemFree(mixFormat);
        if (comInitialized)
            CoUninitialize();
        return;
    }

    LOG_INFO("WASAPI capture started: source={}, sampleRate={}, channels={}, bits={}",
             source == SystemAudioLoopbackWorker::Source::System ? "system" : "microphone",
             mixFormat->nSamplesPerSec, mixFormat->nChannels, mixFormat->wBitsPerSample);

    while (!stopRequested.load())
    {
        UINT32 packetFrames = 0;
        hr = captureClient->GetNextPacketSize(&packetFrames);
        if (FAILED(hr))
        {
            LOG_WARN("WASAPI packet query failed: hr=0x{:08x}", static_cast<unsigned>(hr));
            break;
        }

        if (packetFrames == 0)
        {
            Sleep(5);
            continue;
        }

        BYTE *data = nullptr;
        DWORD flags = 0;
        UINT64 devicePosition = 0;
        UINT64 qpcPosition = 0;
        hr = captureClient->GetBuffer(&data, &packetFrames, &flags, &devicePosition, &qpcPosition);
        if (FAILED(hr))
        {
            LOG_WARN("WASAPI buffer query failed: hr=0x{:08x}", static_cast<unsigned>(hr));
            break;
        }

        if ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0)
            data = nullptr;

        const std::vector<int16_t> converted = convertWasapiPacketToS16(data, packetFrames, mixFormat);
        owner->appendSamples(source, converted.data(), packetFrames, static_cast<int>(mixFormat->nSamplesPerSec), std::max<size_t>(1, mixFormat->nChannels));
        captureClient->ReleaseBuffer(packetFrames);
    }

    audioClient->Stop();
    CoTaskMemFree(mixFormat);
    if (comInitialized)
        CoUninitialize();
    LOG_INFO("WASAPI capture stopped: source={}", source == SystemAudioLoopbackWorker::Source::System ? "system" : "microphone");
}
#endif

void SystemAudioLoopbackWorker::captureSystemAudio()
{
#if defined(Q_OS_WIN)
    captureWasapiEndpoint(m_stopRequested, this, Source::System, eRender, AUDCLNT_STREAMFLAGS_LOOPBACK);
#elif defined(Q_OS_LINUX)
    PulseSimpleApi pulse;
    if (!pulse.load())
    {
        LOG_WARN("PulseAudio simple API is unavailable; system audio monitor capture is disabled");
        return;
    }
    const std::string monitor = defaultPulseMonitorName();
    if (monitor.empty())
    {
        LOG_WARN("PulseAudio/PipeWire monitor source was not found; system audio monitor capture is disabled");
        return;
    }
    PulseSimpleApi::PaSampleSpec spec{3, kOutputSampleRate, static_cast<uint8_t>(kOutputChannels)};
    int error = 0;
    auto *stream = pulse.simpleNew(nullptr, "airan-desk", 2, monitor.c_str(), "remote system audio", &spec, nullptr, nullptr, &error);
    if (!stream)
    {
        LOG_WARN("PulseAudio monitor capture open failed: device={}, error={}", monitor, error);
        return;
    }
    LOG_INFO("PulseAudio monitor capture started: device={}", monitor);
    std::vector<int16_t> buffer(kFrameInterleavedSamples);
    while (!m_stopRequested.load())
    {
        error = 0;
        if (pulse.simpleRead(stream, buffer.data(), buffer.size() * sizeof(int16_t), &error) < 0)
        {
            LOG_WARN("PulseAudio monitor read failed: error={}", error);
            break;
        }
        appendSamples(Source::System, buffer.data(), kFrameSamples, kOutputSampleRate, kOutputChannels);
    }
    pulse.simpleFree(stream);
    LOG_INFO("PulseAudio monitor capture stopped");
#elif defined(Q_OS_MACOS)
    captureMacSystemAudio(this, m_stopRequested);
#else
    LOG_WARN("System audio loopback capture is not implemented on this platform");
#endif
}

void SystemAudioLoopbackWorker::captureMicrophoneAudio()
{
#if defined(Q_OS_WIN)
    captureWasapiEndpoint(m_stopRequested, this, Source::Microphone, eCapture, 0);
#elif defined(Q_OS_LINUX)
    PulseSimpleApi pulse;
    if (pulse.load())
    {
        PulseSimpleApi::PaSampleSpec spec{3, kOutputSampleRate, static_cast<uint8_t>(kOutputChannels)};
        int error = 0;
        auto *stream = pulse.simpleNew(nullptr, "airan-desk", 2, nullptr, "remote microphone audio", &spec, nullptr, nullptr, &error);
        if (stream)
        {
            LOG_INFO("PulseAudio microphone capture started");
            std::vector<int16_t> buffer(kFrameInterleavedSamples);
            while (!m_stopRequested.load())
            {
                error = 0;
                if (pulse.simpleRead(stream, buffer.data(), buffer.size() * sizeof(int16_t), &error) < 0)
                {
                    LOG_WARN("PulseAudio microphone read failed: error={}", error);
                    break;
                }
                appendSamples(Source::Microphone, buffer.data(), kFrameSamples, kOutputSampleRate, kOutputChannels);
            }
            pulse.simpleFree(stream);
            LOG_INFO("PulseAudio microphone capture stopped");
            return;
        }
        LOG_WARN("PulseAudio microphone open failed: error={}", error);
    }

    snd_pcm_t *pcm = nullptr;
    int err = snd_pcm_open(&pcm, "default", SND_PCM_STREAM_CAPTURE, 0);
    if (err < 0)
    {
        LOG_WARN("ALSA microphone capture open failed: {}", snd_strerror(err));
        return;
    }
    if (!configureAlsaCapture(pcm))
    {
        snd_pcm_close(pcm);
        return;
    }
    LOG_INFO("ALSA microphone capture started");
    std::vector<int16_t> buffer(kFrameInterleavedSamples);
    while (!m_stopRequested.load())
    {
        snd_pcm_sframes_t frames = snd_pcm_readi(pcm, buffer.data(), kFrameSamples);
        if (frames == -EPIPE)
        {
            snd_pcm_prepare(pcm);
            continue;
        }
        if (frames < 0)
        {
            LOG_WARN("ALSA microphone read failed: {}", snd_strerror(static_cast<int>(frames)));
            break;
        }
        appendSamples(Source::Microphone, buffer.data(), static_cast<size_t>(frames), kOutputSampleRate, kOutputChannels);
    }
    snd_pcm_close(pcm);
    LOG_INFO("ALSA microphone capture stopped");
#elif defined(Q_OS_MACOS)
    captureMacMicrophoneAudio(this, m_stopRequested);
#else
    LOG_WARN("Microphone capture is not implemented on this platform");
#endif
}
