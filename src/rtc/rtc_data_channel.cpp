#include "rtc/rtc_internal.h"

#include "common/logger_manager.h"

#include <api/data_channel_interface.h>
#include <rtc_base/copy_on_write_buffer.h>

namespace rtc
{
DataChannel::DataChannel(webrtc::scoped_refptr<webrtc::DataChannelInterface> channel)
    : m_channel(channel)
{
    LOG_DEBUG("Wrapping Google WebRTC data channel: label={}", label());
    if (m_channel)
        m_channel->RegisterObserver(this);
}

DataChannel::~DataChannel()
{
    resetCallbacks();
    if (m_channel)
        m_channel->UnregisterObserver();
}

bool DataChannel::send(const std::string &message)
{
    if (!m_channel || !isOpen())
        return false;
    return m_channel->Send(webrtc::DataBuffer(message));
}

bool DataChannel::send(const binary &data)
{
    if (!m_channel || !isOpen())
        return false;
    webrtc::CopyOnWriteBuffer buffer(reinterpret_cast<const uint8_t *>(data.data()), data.size());
    return m_channel->Send(webrtc::DataBuffer(buffer, true));
}

bool DataChannel::send(const message_variant &message)
{
    if (std::holds_alternative<std::string>(message))
        return send(std::get<std::string>(message));
    return send(std::get<binary>(message));
}

void DataChannel::close()
{
    if (m_channel)
        m_channel->Close();
}

bool DataChannel::isOpen() const
{
    return m_channel && m_channel->state() == webrtc::DataChannelInterface::kOpen;
}

uint64_t DataChannel::bufferedAmount() const
{
    return m_channel ? m_channel->buffered_amount() : 0;
}

std::string DataChannel::label() const
{
    return m_channel ? m_channel->label() : std::string();
}

void DataChannel::resetCallbacks()
{
    m_onOpen = nullptr;
    m_onClosed = nullptr;
    m_onError = nullptr;
    m_onMessage = nullptr;
}

void DataChannel::OnStateChange()
{
    if (!m_channel)
        return;

    const auto state = m_channel->state();
    LOG_DEBUG("Data channel state changed: label={}, state={}", label(), webrtc::DataChannelInterface::DataStateString(state));
    if (state == webrtc::DataChannelInterface::kOpen && m_onOpen)
        m_onOpen();
    else if (state == webrtc::DataChannelInterface::kClosed)
    {
        const auto error = m_channel->error();
        if (!error.ok() && m_onError)
            m_onError(error.message());
        if (m_onClosed)
            m_onClosed();
    }
}

void DataChannel::OnMessage(const webrtc::DataBuffer &buffer)
{
    if (!m_onMessage)
        return;
    if (buffer.binary)
        m_onMessage(bytesToBinary(buffer.data.data(), buffer.data.size()));
    else
        m_onMessage(std::string(reinterpret_cast<const char *>(buffer.data.data()), buffer.data.size()));
}

} // namespace rtc
