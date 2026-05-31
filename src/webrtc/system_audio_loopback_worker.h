#ifndef SYSTEM_AUDIO_LOOPBACK_WORKER_H
#define SYSTEM_AUDIO_LOOPBACK_WORKER_H

#include "rtc/rtc.hpp"

#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <vector>

class SystemAudioLoopbackWorker
{
public:
    enum class Source
    {
        System,
        Microphone
    };

    explicit SystemAudioLoopbackWorker(std::weak_ptr<rtc::Track> track, bool includeMicrophone = true);
    ~SystemAudioLoopbackWorker();

    void setIncludeMicrophone(bool includeMicrophone);
    void start();
    void stop();
    bool isRunning() const;
    void appendSamples(Source source, const int16_t *samples, size_t frames, int sampleRate, size_t channels);

private:
    void runMixer();
    void captureSystemAudio();
    void captureMicrophoneAudio();

    std::weak_ptr<rtc::Track> m_track;
    std::atomic_bool m_stopRequested{false};
    std::atomic_bool m_running{false};
    std::atomic_bool m_includeMicrophone{true};
    std::thread m_mixerThread;
    std::vector<std::thread> m_captureThreads;
    std::mutex m_audioMutex;
    std::deque<int16_t> m_systemSamples;
    std::deque<int16_t> m_microphoneSamples;
};

#endif /* SYSTEM_AUDIO_LOOPBACK_WORKER_H */
