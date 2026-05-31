#include "system_audio_loopback_worker.h"

#include "common/logger_manager.h"

#import <AudioToolbox/AudioToolbox.h>
#import <CoreMedia/CoreMedia.h>
#import <Foundation/Foundation.h>
#import <ScreenCaptureKit/ScreenCaptureKit.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

namespace
{
constexpr int kSampleRate = 48000;
constexpr size_t kChannels = 2;
constexpr size_t kFrameSamples = kSampleRate / 100;

int16_t clampFloatToS16(float sample)
{
    sample = std::max(-1.0f, std::min(1.0f, sample));
    return static_cast<int16_t>(std::lrint(sample * 32767.0f));
}

struct MacMicContext
{
    SystemAudioLoopbackWorker *owner{nullptr};
    const std::atomic_bool *stopRequested{nullptr};
    AudioQueueRef queue{nullptr};
};

void macMicInputCallback(void *userData,
                         AudioQueueRef queue,
                         AudioQueueBufferRef buffer,
                         const AudioTimeStamp *,
                         UInt32,
                         const AudioStreamPacketDescription *)
{
    auto *context = static_cast<MacMicContext *>(userData);
    if (!context || !context->owner || !buffer)
        return;

    const size_t bytes = buffer->mAudioDataByteSize;
    const size_t frames = bytes / (sizeof(int16_t) * kChannels);
    if (frames > 0)
        context->owner->appendSamples(SystemAudioLoopbackWorker::Source::Microphone,
                                      static_cast<const int16_t *>(buffer->mAudioData),
                                      frames,
                                      kSampleRate,
                                      kChannels);

    if (!context->stopRequested || !context->stopRequested->load())
        AudioQueueEnqueueBuffer(queue, buffer, 0, nullptr);
}

std::vector<int16_t> sampleBufferToS16(CMSampleBufferRef sampleBuffer, int *sampleRate, size_t *channels)
{
    if (!sampleBuffer)
        return {};

    CMAudioFormatDescriptionRef formatDescription = CMSampleBufferGetFormatDescription(sampleBuffer);
    const AudioStreamBasicDescription *asbd = formatDescription ? CMAudioFormatDescriptionGetStreamBasicDescription(formatDescription) : nullptr;
    if (!asbd)
        return {};

    *sampleRate = static_cast<int>(asbd->mSampleRate);
    *channels = std::max<size_t>(1, asbd->mChannelsPerFrame);

    CMBlockBufferRef blockBuffer = nullptr;
    AudioBufferList stackBufferList{};
    size_t bufferListSize = sizeof(stackBufferList);
    OSStatus status = CMSampleBufferGetAudioBufferListWithRetainedBlockBuffer(sampleBuffer,
                                                                              &bufferListSize,
                                                                              &stackBufferList,
                                                                              sizeof(stackBufferList),
                                                                              nullptr,
                                                                              nullptr,
                                                                              kCMSampleBufferFlag_AudioBufferList_Assure16ByteAlignment,
                                                                              &blockBuffer);
    if (status != noErr)
        return {};

    std::vector<int16_t> out;
    const bool floatFormat = (asbd->mFormatFlags & kAudioFormatFlagIsFloat) != 0;
    const bool signedInteger = (asbd->mFormatFlags & kAudioFormatFlagIsSignedInteger) != 0;
    const UInt32 bits = asbd->mBitsPerChannel;
    const size_t frames = static_cast<size_t>(CMSampleBufferGetNumSamples(sampleBuffer));
    out.resize(frames * (*channels));

    if (stackBufferList.mNumberBuffers == 1)
    {
        const auto *bytes = static_cast<const uint8_t *>(stackBufferList.mBuffers[0].mData);
        if (floatFormat && bits == 32)
        {
            const auto *samples = reinterpret_cast<const float *>(bytes);
            for (size_t i = 0; i < out.size(); ++i)
                out[i] = clampFloatToS16(samples[i]);
        }
        else if (signedInteger && bits == 16)
        {
            std::memcpy(out.data(), bytes, out.size() * sizeof(int16_t));
        }
    }
    else
    {
        for (UInt32 channel = 0; channel < stackBufferList.mNumberBuffers && channel < *channels; ++channel)
        {
            const auto *bytes = static_cast<const uint8_t *>(stackBufferList.mBuffers[channel].mData);
            if (floatFormat && bits == 32)
            {
                const auto *samples = reinterpret_cast<const float *>(bytes);
                for (size_t frame = 0; frame < frames; ++frame)
                    out[frame * (*channels) + channel] = clampFloatToS16(samples[frame]);
            }
            else if (signedInteger && bits == 16)
            {
                const auto *samples = reinterpret_cast<const int16_t *>(bytes);
                for (size_t frame = 0; frame < frames; ++frame)
                    out[frame * (*channels) + channel] = samples[frame];
            }
        }
    }

    if (blockBuffer)
        CFRelease(blockBuffer);
    return out;
}
} // namespace

@interface AiranScreenAudioDelegate : NSObject <SCStreamOutput>
{
@public
    SystemAudioLoopbackWorker *owner;
}
@end

@implementation AiranScreenAudioDelegate
- (void)stream:(SCStream *)stream didOutputSampleBuffer:(CMSampleBufferRef)sampleBuffer ofType:(SCStreamOutputType)type
{
    (void)stream;
    if (type != SCStreamOutputTypeAudio || !owner)
        return;

    int sampleRate = kSampleRate;
    size_t channels = kChannels;
    std::vector<int16_t> samples = sampleBufferToS16(sampleBuffer, &sampleRate, &channels);
    if (!samples.empty())
        owner->appendSamples(SystemAudioLoopbackWorker::Source::System,
                             samples.data(),
                             samples.size() / channels,
                             sampleRate,
                             channels);
}
@end

void captureMacSystemAudio(SystemAudioLoopbackWorker *owner, const std::atomic_bool &stopRequested)
{
    if (!owner)
        return;

    if (@available(macOS 13.0, *))
    {
        __block SCShareableContent *content = nil;
        dispatch_semaphore_t semaphore = dispatch_semaphore_create(0);
        [SCShareableContent getShareableContentWithCompletionHandler:^(SCShareableContent *shareableContent, NSError *error) {
            if (error)
                LOG_WARN("ScreenCaptureKit shareable content query failed: {}", [[error localizedDescription] UTF8String]);
            content = shareableContent;
            dispatch_semaphore_signal(semaphore);
        }];
        dispatch_semaphore_wait(semaphore, DISPATCH_TIME_FOREVER);

        SCDisplay *display = content.displays.firstObject;
        if (!display)
        {
            LOG_WARN("ScreenCaptureKit display was not found; system audio capture is disabled");
            return;
        }

        SCContentFilter *filter = [[SCContentFilter alloc] initWithDisplay:display excludingWindows:@[]];
        SCStreamConfiguration *configuration = [[SCStreamConfiguration alloc] init];
        configuration.capturesAudio = YES;
        configuration.excludesCurrentProcessAudio = NO;
        configuration.width = 2;
        configuration.height = 2;
        configuration.minimumFrameInterval = CMTimeMake(1, 5);

        AiranScreenAudioDelegate *delegate = [[AiranScreenAudioDelegate alloc] init];
        delegate->owner = owner;
        SCStream *stream = [[SCStream alloc] initWithFilter:filter configuration:configuration delegate:nil];
        dispatch_queue_t queue = dispatch_queue_create("airan-desk.screen-audio", DISPATCH_QUEUE_SERIAL);
        NSError *outputError = nil;
        if (![stream addStreamOutput:delegate type:SCStreamOutputTypeAudio sampleHandlerQueue:queue error:&outputError])
        {
            LOG_WARN("ScreenCaptureKit audio output registration failed: {}", outputError ? [[outputError localizedDescription] UTF8String] : "unknown");
            return;
        }

        dispatch_semaphore_t startSemaphore = dispatch_semaphore_create(0);
        [stream startCaptureWithCompletionHandler:^(NSError *error) {
            if (error)
                LOG_WARN("ScreenCaptureKit audio capture start failed: {}", [[error localizedDescription] UTF8String]);
            dispatch_semaphore_signal(startSemaphore);
        }];
        dispatch_semaphore_wait(startSemaphore, DISPATCH_TIME_FOREVER);
        LOG_INFO("ScreenCaptureKit system audio capture started");

        while (!stopRequested.load())
            [NSThread sleepForTimeInterval:0.02];

        dispatch_semaphore_t stopSemaphore = dispatch_semaphore_create(0);
        [stream stopCaptureWithCompletionHandler:^(NSError *) {
            dispatch_semaphore_signal(stopSemaphore);
        }];
        dispatch_semaphore_wait(stopSemaphore, DISPATCH_TIME_FOREVER);
        LOG_INFO("ScreenCaptureKit system audio capture stopped");
        return;
    }

    LOG_WARN("ScreenCaptureKit system audio requires macOS 13.0 or later");
}

void captureMacMicrophoneAudio(SystemAudioLoopbackWorker *owner, const std::atomic_bool &stopRequested)
{
    if (!owner)
        return;

    AudioStreamBasicDescription format{};
    format.mSampleRate = kSampleRate;
    format.mFormatID = kAudioFormatLinearPCM;
    format.mFormatFlags = kLinearPCMFormatFlagIsSignedInteger | kLinearPCMFormatFlagIsPacked;
    format.mBitsPerChannel = 16;
    format.mChannelsPerFrame = kChannels;
    format.mFramesPerPacket = 1;
    format.mBytesPerFrame = sizeof(int16_t) * kChannels;
    format.mBytesPerPacket = format.mBytesPerFrame;

    MacMicContext context;
    context.owner = owner;
    context.stopRequested = &stopRequested;

    OSStatus status = AudioQueueNewInput(&format, macMicInputCallback, &context, nullptr, kCFRunLoopCommonModes, 0, &context.queue);
    if (status != noErr || !context.queue)
    {
        LOG_WARN("macOS microphone AudioQueue creation failed: status={}", status);
        return;
    }

    constexpr int kBufferCount = 3;
    constexpr UInt32 kBufferBytes = static_cast<UInt32>(kFrameSamples * kChannels * sizeof(int16_t));
    for (int i = 0; i < kBufferCount; ++i)
    {
        AudioQueueBufferRef buffer = nullptr;
        if (AudioQueueAllocateBuffer(context.queue, kBufferBytes, &buffer) == noErr)
            AudioQueueEnqueueBuffer(context.queue, buffer, 0, nullptr);
    }

    status = AudioQueueStart(context.queue, nullptr);
    if (status != noErr)
    {
        LOG_WARN("macOS microphone AudioQueue start failed: status={}", status);
        AudioQueueDispose(context.queue, true);
        return;
    }

    LOG_INFO("macOS microphone capture started");
    while (!stopRequested.load())
        CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0.02, false);

    AudioQueueStop(context.queue, true);
    AudioQueueDispose(context.queue, true);
    LOG_INFO("macOS microphone capture stopped");
}
