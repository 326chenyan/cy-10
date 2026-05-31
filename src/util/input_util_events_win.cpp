/* Platform input event implementation split from input_util_events.cpp. */

#include "input_util.h"

#include <QRect>
#include <QtGlobal>
#include <cmath>

#include "../common/logger_manager.h"

#if defined(Q_OS_WIN64) || defined(Q_OS_WIN32)
#include <windows.h>
#include <shellapi.h>

namespace
{
LONG normalizeAbsoluteCoordinate(int coord, int max)
{
    if (max <= 1)
        return 0;
    double value = (coord * 65535.0) / (static_cast<double>(max) - 1.0);
    value = qBound(0.0, value, 65535.0);
    return static_cast<LONG>(std::round(value));
}

void sendMouseEventAtPixel(int button, int x, int y, int mouseData, const QString &dwFlags)
{
    const int virtualX = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int virtualY = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int virtualW = qMax(1, GetSystemMetrics(SM_CXVIRTUALSCREEN));
    const int virtualH = qMax(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));
    const int boundedX = qBound(virtualX, x, virtualX + virtualW - 1);
    const int boundedY = qBound(virtualY, y, virtualY + virtualH - 1);
    const LONG absX = normalizeAbsoluteCoordinate(boundedX - virtualX, virtualW);
    const LONG absY = normalizeAbsoluteCoordinate(boundedY - virtualY, virtualH);

    SetCursorPos(boundedX, boundedY);

    if (dwFlags == "move")
    {
        INPUT input = {};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        input.mi.dx = absX;
        input.mi.dy = absY;
        SendInput(1, &input, sizeof(INPUT));
        return;
    }

    if (dwFlags == "wheel")
    {
        INPUT input = {};
        input.type = INPUT_MOUSE;
        input.mi.dwFlags = MOUSEEVENTF_WHEEL;
        input.mi.mouseData = mouseData;
        SendInput(1, &input, sizeof(INPUT));
        return;
    }

    if (dwFlags == "doubleClick")
    {
        INPUT inputs[4] = {};
        const DWORD downFlag = (button == Qt::LeftButton) ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_RIGHTDOWN;
        const DWORD upFlag = (button == Qt::LeftButton) ? MOUSEEVENTF_LEFTUP : MOUSEEVENTF_RIGHTUP;

        inputs[0].type = INPUT_MOUSE;
        inputs[0].mi.dwFlags = downFlag | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        inputs[0].mi.dx = absX;
        inputs[0].mi.dy = absY;
        inputs[1] = inputs[0];
        inputs[1].mi.dwFlags = upFlag | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        inputs[2] = inputs[0];
        inputs[3] = inputs[1];
        SendInput(4, inputs, sizeof(INPUT));
        return;
    }

    DWORD flag = 0;
    switch (button)
    {
    case Qt::LeftButton:
        flag = (dwFlags == "down") ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP;
        break;
    case Qt::RightButton:
        flag = (dwFlags == "down") ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP;
        break;
    case Qt::MiddleButton:
        flag = (dwFlags == "down") ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP;
        break;
    default:
        return;
    }

    INPUT input = {};
    input.type = INPUT_MOUSE;
    input.mi.dwFlags = flag | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
    input.mi.dx = absX;
    input.mi.dy = absY;
    SendInput(1, &input, sizeof(INPUT));
}
} // namespace

void InputUtil::execKeyboardEvent(int keyCode, const QString &dwFlags)
{
    INPUT input = {};
    input.type = INPUT_KEYBOARD;
    input.ki.wVk = static_cast<WORD>(keyCode);
    input.ki.dwFlags = dwFlags == "down" ? 0 : KEYEVENTF_KEYUP;
    SendInput(1, &input, sizeof(INPUT));
}

void InputUtil::execKeyboardText(const QString &text)
{
    if (text.isEmpty())
        return;
    const std::wstring value = text.toStdWString();
    for (wchar_t ch : value)
    {
        INPUT inputs[2] = {};
        inputs[0].type = INPUT_KEYBOARD;
        inputs[0].ki.wScan = static_cast<WORD>(ch);
        inputs[0].ki.dwFlags = KEYEVENTF_UNICODE;
        inputs[1] = inputs[0];
        inputs[1].ki.dwFlags = KEYEVENTF_UNICODE | KEYEVENTF_KEYUP;
        SendInput(2, inputs, sizeof(INPUT));
    }
}

void InputUtil::execMouseEvent(int button, qreal x_n, qreal y_n, int mouseData, const QString &dwFlags)
{
    const int virtualX = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int virtualY = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int virtualW = qMax(1, GetSystemMetrics(SM_CXVIRTUALSCREEN));
    const int virtualH = qMax(1, GetSystemMetrics(SM_CYVIRTUALSCREEN));
    const int x = virtualX + static_cast<int>(std::round(qBound(0.0, x_n, 1.0) * (virtualW - 1)));
    const int y = virtualY + static_cast<int>(std::round(qBound(0.0, y_n, 1.0) * (virtualH - 1)));
    sendMouseEventAtPixel(button, x, y, mouseData, dwFlags);
}

#endif
