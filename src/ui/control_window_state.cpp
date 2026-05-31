/* 控制窗口状态栏与远端媒体状态显示。 */

#include "control_window.h"
#include "ui/control_window_view_helpers.h"

#include <QAction>
#include <QActionGroup>
#include <QCoreApplication>
#include <QLabel>
#include <QSignalBlocker>
#include <QTimer>

namespace
{
QString checkedActionText(QActionGroup *group, const QString &fallback)
{
    if (!group || !group->checkedAction())
        return fallback;
    QString text = group->checkedAction()->text();
    text.remove(QChar('&'));
    const int marker = text.indexOf(QChar(0xFF08));
    if (marker > 0)
        text = text.left(marker);
    return text.trimmed().isEmpty() ? fallback : text.trimmed();
}

QString audioModeText(const QString &mode, bool pending, const QString &pendingMode, QObject *context)
{
    Q_UNUSED(context);
    const QString effective = pending ? pendingMode : mode;
    QString text;
    if (effective == QStringLiteral("listen"))
        text = QCoreApplication::translate("ControlWindow", "监听");
    else if (effective == QStringLiteral("call"))
        text = QCoreApplication::translate("ControlWindow", "通话");
    else
        text = QCoreApplication::translate("ControlWindow", "关闭");

    if (pending)
        text += QCoreApplication::translate("ControlWindow", "（请求中）");
    return text;
}
} /* namespace */

void ControlWindow::refreshStatsLabel()
{
    if (!m_statsLabel)
        return;

    const QString resolution = m_remoteResolution.isValid()
                                   ? QString("%1x%2").arg(m_remoteResolution.width()).arg(m_remoteResolution.height())
                                   : QString("--");
    const QString codec = m_remoteVideoCodec.isEmpty() ? QStringLiteral("--") : m_remoteVideoCodec;
    const QString capture = m_remoteCaptureMethod.isEmpty() ? QStringLiteral("--") : m_remoteCaptureMethod;
    const QString encoder = m_remoteEncoderName.isEmpty() ? QStringLiteral("--") : m_remoteEncoderName;

    const QString audio = audioModeText(m_audioMode,
                                        !m_pendingAudioRequestId.isEmpty(),
                                        m_pendingAudioMode,
                                        this);
    const QString network = checkedActionText(m_networkActionGroup, tr("自动"));
    const QString display = checkedActionText(m_displayActionGroup, tr("适应窗口"));

    m_statsLabel->setText(tr("FPS: %1 | Kbps: %2 | 分辨率: %3 | 视频: %4\n采集: %5 | 编码: %6 | 音频: %7 | 网络: %8 | 显示: %9")
                              .arg(m_currentFps, 0, 'f', 1)
                              .arg(m_currentKbps, 0, 'f', 0)
                              .arg(resolution)
                              .arg(codec)
                              .arg(capture)
                              .arg(encoder)
                              .arg(audio)
                              .arg(network)
                              .arg(display));
    if (!m_toolbarInSidePanel)
    {
        QFontMetrics statsFm(m_statsLabel->font());
        const int lineWidth = qMax(controlWindowTextWidth(statsFm, m_statsLabel->text().section(QLatin1Char('\n'), 0, 0)),
                                   controlWindowTextWidth(statsFm, m_statsLabel->text().section(QLatin1Char('\n'), 1, 1)));
        m_statsLabel->setMinimumWidth(qMax(220, lineWidth + 24));
    }
}
