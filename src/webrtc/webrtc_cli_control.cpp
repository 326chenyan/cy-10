#include "webrtc_cli.h"

#include "../common/constant.h"
#include "../util/input_util.h"
#include "../util/json_util.h"

#include <QGuiApplication>
#include <QScreen>

namespace
{
constexpr int kStreamConfigApplyDelayMs = 3000;
constexpr int kMinAdaptiveFps = 2;
}

void WebRtcCli::handleMouseEvent(const QJsonObject &object)
{
    int button = JsonUtil::getInt(object, Constant::KEY_BUTTON, -1);
    qreal x = JsonUtil::getDouble(object, Constant::KEY_X, -1);
    qreal y = JsonUtil::getDouble(object, Constant::KEY_Y, -1);
    int mouseData = JsonUtil::getInt(object, Constant::KEY_MOUSEDATA, -1);
    QString flags = JsonUtil::getString(object, Constant::KEY_DWFLAGS, "");
    if (x < 0 || y < 0)
    {
        LOG_ERROR("handleMouseEvent: Invalid mouse event data");
        return;
    }

    InputUtil::execMouseEvent(button, x, y, mouseData, flags);
    LOG_TRACE("Handled mouse event: {} at ({}, {})", flags, x, y);
}

void WebRtcCli::handleKeyboardEvent(const QJsonObject &object)
{
    int key = JsonUtil::getInt(object, Constant::KEY_KEY, -1);
    QString flags = JsonUtil::getString(object, Constant::KEY_DWFLAGS, "");
    QString text = JsonUtil::getString(object, Constant::KEY_TEXT, "");

    if (flags == QStringLiteral("text"))
    {
        if (text.isEmpty())
        {
            LOG_WARN("handleKeyboardEvent: Empty keyboard text event");
            return;
        }
        InputUtil::execKeyboardText(text);
        LOG_TRACE("Handled keyboard text event: chars={}", text.size());
        return;
    }

    if (key == -1 || flags.isEmpty())
    {
        LOG_ERROR("handleKeyboardEvent: Invalid keyboard event data");
        return;
    }

    InputUtil::execKeyboardEvent(key, flags);
    LOG_TRACE("Handled keyboard event: {} {}", flags, key);
}

void WebRtcCli::handleStreamConfig(const QJsonObject &object)
{
    for (auto it = object.constBegin(); it != object.constEnd(); ++it)
        m_pendingStreamConfig.insert(it.key(), it.value());

    if (m_pendingStreamConfig.isEmpty())
        return;

    if (!m_streamConfigApplyTimer)
    {
        applyPendingStreamConfig();
        return;
    }

    m_streamConfigApplyTimer->start(kStreamConfigApplyDelayMs);
    LOG_DEBUG("Queued stream config update for coalesced apply in {} ms", kStreamConfigApplyDelayMs);
}

void WebRtcCli::applyPendingStreamConfig()
{
    if (m_pendingStreamConfig.isEmpty())
        return;

    const QJsonObject object = m_pendingStreamConfig;
    m_pendingStreamConfig = QJsonObject();
    applyStreamConfig(object);
}

void WebRtcCli::applyStreamConfig(const QJsonObject &object)
{
    bool streamChanged = false;
    bool shouldNotify = false;

    if (object.contains(Constant::KEY_WIDTH) && object.contains(Constant::KEY_HEIGHT))
    {
        const int requestedWidth = JsonUtil::getInt(object, Constant::KEY_WIDTH, 0);
        const int requestedHeight = JsonUtil::getInt(object, Constant::KEY_HEIGHT, 0);
        if (requestedWidth != m_baseRequestedEncodeWidth || requestedHeight != m_baseRequestedEncodeHeight)
        {
            applyRequestedResolution(requestedWidth, requestedHeight);
            streamChanged = true;
            shouldNotify = true;
        }
    }

    if (object.contains(Constant::KEY_FPS))
    {
        const int requestedFps = qBound(kMinAdaptiveFps, JsonUtil::getInt(object, Constant::KEY_FPS, m_fps), 60);
        if (requestedFps != m_fps)
        {
            m_fps = requestedFps;
            calculateEncodeResolution(m_requestedEncodeWidth, m_requestedEncodeHeight);
            streamChanged = true;
            shouldNotify = true;
            LOG_INFO("Video fps constraint changed to {}", m_fps);
        }
    }

    if (streamChanged)
        LOG_INFO("Stream constraints changed; new values apply on the next PeerConnection session");

    if (shouldNotify || streamChanged)
        notifyCurrentStreamConfig();
}

void WebRtcCli::handleRemoteOperation(const QJsonObject &object)
{
    const QString action = JsonUtil::getString(object, Constant::KEY_ACTION);
    QString errorMessage;
    const bool ok = InputUtil::execRemoteOperation(action, &errorMessage);
    if (ok)
        LOG_INFO("Executed remote operation: {}", action);
    else
        LOG_WARN("Failed to execute remote operation {}: {}", action, errorMessage);
}

void WebRtcCli::handleRunFile(const QJsonObject &object)
{
    const QString filePath = JsonUtil::getString(object, Constant::KEY_PATH_CLI,
                                                JsonUtil::getString(object, Constant::KEY_PATH));
    if (filePath.isEmpty())
    {
        LOG_WARN("handleRunFile ignored empty path");
        return;
    }

    QString errorMessage;
    const bool ok = InputUtil::runProgram(filePath, &errorMessage);
    QJsonObject response = JsonUtil::createObject()
                               .add(Constant::KEY_ROLE, Constant::ROLE_CLI)
                               .add(Constant::KEY_MSGTYPE, Constant::TYPE_RUN_FILE)
                               .add(Constant::KEY_PATH_CLI, filePath)
                               .add(Constant::KEY_STATUS, ok)
                               .add(Constant::KEY_ERROR, errorMessage)
                               .build();
    sendFileTextChannelMessage(response);
}

void WebRtcCli::handleSwitchScreen(const QJsonObject &object)
{
    Q_UNUSED(object);
    switchToNextScreen();
}

void WebRtcCli::applyRequestedResolution(int requestedWidth, int requestedHeight)
{
    if (requestedWidth < 0 || requestedHeight < 0)
    {
        m_requestedEncodeWidth = -1;
        m_requestedEncodeHeight = -1;
        m_baseRequestedEncodeWidth = requestedWidth;
        m_baseRequestedEncodeHeight = requestedHeight;
        calculateEncodeResolution(-1, -1);
        LOG_INFO("Transfer resolution changed to original visible resolution: {}x{} (coded {}x{})",
                 m_visible_width, m_visible_height, m_coded_width, m_coded_height);
    }
    else
    {
        m_requestedEncodeWidth = requestedWidth;
        m_requestedEncodeHeight = requestedHeight;
        m_baseRequestedEncodeWidth = requestedWidth;
        m_baseRequestedEncodeHeight = requestedHeight;
        calculateEncodeResolution(m_requestedEncodeWidth, m_requestedEncodeHeight);
        LOG_INFO("Transfer resolution requested by control side: {}x{}, visible {}x{}, coded {}x{}",
                 requestedWidth, requestedHeight, m_visible_width, m_visible_height, m_coded_width, m_coded_height);
    }

    if (m_subscribed)
        LOG_INFO("Resolution constraint changed; libwebrtc will renegotiate/adapt on the next media session");
}

void WebRtcCli::switchToNextScreen()
{
    const QList<QScreen *> screens = QGuiApplication::screens();
    const int screenCount = screens.size();
    if (screenCount <= 1)
    {
        LOG_INFO("Switch screen ignored: only {} screen available", screenCount);
        return;
    }

    const int oldScreenIndex = m_screenIndex;
    const int newScreenIndex = (m_screenIndex + 1) % screenCount;
    QScreen *screen = screens.value(newScreenIndex, nullptr);
    const QSize screenSize = screen
                                 ? QSize(qMax(1, qRound(screen->geometry().width() * screen->devicePixelRatio())),
                                         qMax(1, qRound(screen->geometry().height() * screen->devicePixelRatio())))
                                 : QSize(1920, 1080);

    m_screenIndex = newScreenIndex;
    m_screen_width = screenSize.width();
    m_screen_height = screenSize.height();
    calculateEncodeResolution(m_requestedEncodeWidth, m_requestedEncodeHeight);
    notifyCurrentStreamConfig();

    LOG_INFO("Prepared screen switch from {} to {}; it will apply on the next PeerConnection session", oldScreenIndex, m_screenIndex);
}
