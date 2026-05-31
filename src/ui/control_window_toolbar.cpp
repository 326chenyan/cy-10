/* Split from control_window_view.cpp to keep ControlWindow UI responsibilities modular. */

#include "control_window.h"
#include "ui/control_window_view_helpers.h"

#include <QAction>
#include <QActionGroup>
#include <QBoxLayout>
#include <QFrame>
#include <QFontMetrics>
#include <QLabel>
#include <QLayout>
#include <QMenu>
#include <QPushButton>
#include <QSizePolicy>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

namespace
{
    QAction *addCheckedAction(QMenu *menu, QActionGroup *group, const QString &text, const QString &data, bool checked = false)
    {
        QAction *action = menu->addAction(text);
        action->setCheckable(true);
        action->setData(data);
        action->setChecked(checked);
        if (group)
            group->addAction(action);
        return action;
    }

    int textWidth(const QFontMetrics &metrics, const QString &text)
    {
        return controlWindowTextWidth(metrics, text);
    }

    void fitButtonWidthToText(QPushButton *button)
    {
        fitControlButtonWidthToText(button);
    }

    void fitToolButtonWidthToText(QToolButton *button)
    {
        fitControlToolButtonWidthToText(button);
    }
}

void ControlWindow::createFloatingToolbar()
{
    m_floatingToolbar = new QFrame(this);
    m_floatingToolbar->setFrameStyle(QFrame::StyledPanel | QFrame::Raised);
    m_floatingToolbar->setStyleSheet(
        "QFrame { background-color: rgba(38,38,38,242); border: 1px solid rgba(80,80,80,180); border-radius: 8px; }"
        "QLabel { color: rgba(255,255,255,230); background: transparent; border: none; padding: 0px 4px; font-size: 10px; }"
        "QPushButton { background-color: rgba(60,60,60,210); border: 1px solid rgba(105,105,105,170); border-radius: 4px; color: white; padding: 5px 12px; margin: 0px; font-size: 12px; }"
        "QPushButton:hover { background-color: rgba(82,82,82,230); border: 1px solid rgba(135,135,135,200); }"
        "QPushButton:pressed { background-color: rgba(48,48,48,245); }"
        "QToolButton { background-color: rgba(60,60,60,210); border: 1px solid rgba(105,105,105,170); border-radius: 4px; color: white; padding: 5px 18px 5px 10px; margin: 0px; font-size: 12px; }"
        "QToolButton::menu-indicator { subcontrol-origin: padding; subcontrol-position: right center; right: 5px; width: 9px; }"
        "QToolButton::menu-button { border: none; width: 16px; }"
        "QToolButton:hover { background-color: rgba(82,82,82,230); border: 1px solid rgba(135,135,135,200); }"
        "QToolButton:pressed, QToolButton:checked { background-color: rgba(120,48,65,235); border: 1px solid rgba(180,115,130,220); color: white; }"
        "QToolButton:disabled { background-color: rgba(45,45,45,180); border: 1px solid rgba(75,75,75,160); color: rgba(255,255,255,95); }"
        "QComboBox { background-color: rgba(60,60,60,210); border: 1px solid rgba(105,105,105,170); border-radius: 4px; color: white; padding: 5px 22px 5px 10px; margin: 0px; font-size: 12px; }"
        "QComboBox:hover { background-color: rgba(82,82,82,230); border: 1px solid rgba(135,135,135,200); }"
        "QComboBox::drop-down { border: none; background: transparent; width: 20px; }"
        "QComboBox QAbstractItemView { background-color: rgb(42,42,42); border: 1px solid rgba(120,120,120,220); color: white; padding: 4px; outline: 0; selection-background-color: rgba(70,125,220,230); selection-color: white; }");

    QVBoxLayout *mainLayout = new QVBoxLayout(m_floatingToolbar);
    mainLayout->setSpacing(5);
    mainLayout->setContentsMargins(24, 7, 24, 8);

    m_statsLabel = new QLabel(tr("FPS: -- | Kbps: -- | 分辨率: -- | 视频: --\n采集: -- | 编码: -- | 音频: -- | 网络: -- | 显示: --"), m_floatingToolbar);
    m_statsLabel->setToolTip(tr("实时显示帧率、码率、分辨率、编码格式、采集方式、编码器状态、音频、网络路径和显示模式"));
    m_statsLabel->setAlignment(Qt::AlignCenter);
    m_statsLabel->setWordWrap(true);
    /* Calculate adaptive minimum width based on font metrics to support longer localized strings */
    QFontMetrics statsFm(m_statsLabel->font());
    int statsTextW = textWidth(statsFm, m_statsLabel->text());
    const int padding = 24;
    const int minAdaptive = qMax(220, statsTextW + padding);
    m_statsLabel->setMinimumWidth(minAdaptive);
    mainLayout->addWidget(m_statsLabel);

    m_toolbarButtonRow = new QWidget(m_floatingToolbar);
    m_toolbarButtonRow->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    m_toolbarButtonLayout = new QBoxLayout(QBoxLayout::LeftToRight, m_toolbarButtonRow);
    m_toolbarButtonLayout->setSizeConstraint(QLayout::SetFixedSize);
    m_toolbarButtonLayout->setSpacing(4);
    m_toolbarButtonLayout->setContentsMargins(0, 0, 0, 0);

    m_screenshotBtn = new QPushButton(tr("截屏"), m_floatingToolbar);
    m_screenshotBtn->setToolTip(tr("截取当前窗口图像到剪切板"));
    fitButtonWidthToText(m_screenshotBtn);
    connect(m_screenshotBtn, &QPushButton::clicked, this, &ControlWindow::onScreenshotClicked);
    m_toolbarButtonLayout->addWidget(m_screenshotBtn);

    QMenu *quickMenu = new QMenu(tr("快捷操作"), m_floatingToolbar);
    auto addKeyTap = [this](QMenu *menu, const QString &text, int winKey)
    {
        QAction *action = menu->addAction(text);
        connect(action, &QAction::triggered, this, [this, winKey]()
                { sendRemoteKeyTap(winKey); });
    };
    auto addShortcut = [this](QMenu *menu, const QString &text, QList<int> winKeys)
    {
        QAction *action = menu->addAction(text);
        connect(action, &QAction::triggered, this, [this, winKeys]()
                { sendRemoteShortcut(winKeys); });
    };
    auto addRemoteOperation = [this](QMenu *menu, const QString &text, const QString &data)
    {
        QAction *action = menu->addAction(text);
        action->setData(data);
        connect(action, &QAction::triggered, this, &ControlWindow::onRemoteOperationTriggered);
    };

    QMenu *shortcutMenu = quickMenu->addMenu(tr("快捷键"));
    addKeyTap(shortcutMenu, QStringLiteral("Esc"), 27);
    addKeyTap(shortcutMenu, QStringLiteral("Tab"), 9);
    addKeyTap(shortcutMenu, QStringLiteral("Win"), 91);
    addShortcut(shortcutMenu, QStringLiteral("Alt+Tab"), QList<int>{18, 9});
    addShortcut(shortcutMenu, QStringLiteral("Ctrl+Alt+Del"), QList<int>{17, 18, 46});
    addShortcut(shortcutMenu, QStringLiteral("Ctrl+C"), QList<int>{17, 67});
    addShortcut(shortcutMenu, QStringLiteral("Ctrl+V"), QList<int>{17, 86});
    addKeyTap(shortcutMenu, QStringLiteral("F5"), 116);

    QMenu *functionMenu = quickMenu->addMenu(tr("功能键"));
    for (int i = 1; i <= 12; ++i)
        addKeyTap(functionMenu, QStringLiteral("F%1").arg(i), 111 + i);
    functionMenu->addSeparator();
    addKeyTap(functionMenu, tr("Backspace"), 8);
    addKeyTap(functionMenu, tr("Home"), 36);
    addKeyTap(functionMenu, tr("End"), 35);
    addKeyTap(functionMenu, tr("Page Up"), 33);
    addKeyTap(functionMenu, tr("Page Down"), 34);
    addShortcut(functionMenu, QStringLiteral("Ctrl+A"), QList<int>{17, 65});
    addShortcut(functionMenu, QStringLiteral("Ctrl+X"), QList<int>{17, 88});
    addShortcut(functionMenu, QStringLiteral("Alt+F4"), QList<int>{18, 115});

    QMenu *operationMenu = quickMenu->addMenu(tr("远程操作"));
    addRemoteOperation(operationMenu, tr("锁定"), QStringLiteral("lock"));
    addRemoteOperation(operationMenu, tr("注销"), QStringLiteral("logoff"));
    addRemoteOperation(operationMenu, tr("重新启动"), QStringLiteral("restart"));
    addRemoteOperation(operationMenu, tr("关机"), QStringLiteral("shutdown"));
    addRemoteOperation(operationMenu, tr("资源管理器"), QStringLiteral("resource_manager"));
    addRemoteOperation(operationMenu, tr("任务管理器"), QStringLiteral("task_manager"));

    m_remoteOperationBtn = new QToolButton(m_floatingToolbar);
    m_remoteOperationBtn->setText(tr("快捷"));
    m_remoteOperationBtn->setToolTip(tr("向被控端发送系统操作命令"));
    m_remoteOperationBtn->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_remoteOperationBtn->setPopupMode(QToolButton::InstantPopup);
    m_remoteOperationBtn->setMenu(quickMenu);
    fitToolButtonWidthToText(m_remoteOperationBtn);
    m_toolbarButtonLayout->addWidget(m_remoteOperationBtn);

    m_fileTransferBtn = new QPushButton(tr("文件"), m_floatingToolbar);
    m_fileTransferBtn->setToolTip(tr("打开文件传输窗口"));
    fitButtonWidthToText(m_fileTransferBtn);
    connect(m_fileTransferBtn, &QPushButton::clicked, this, &ControlWindow::onFileTransferClicked);
    m_toolbarButtonLayout->addWidget(m_fileTransferBtn);

    QMenu *audioMenu = new QMenu(tr("音频"), m_floatingToolbar);
    m_audioActionGroup = new QActionGroup(this);
    m_audioActionGroup->setExclusive(true);
    addCheckedAction(audioMenu, m_audioActionGroup, tr("关闭"), "off", true);
    addCheckedAction(audioMenu, m_audioActionGroup, tr("监听"), "listen");
    addCheckedAction(audioMenu, m_audioActionGroup, tr("通话"), "call");
    connect(m_audioActionGroup, &QActionGroup::triggered, this, &ControlWindow::onAudioModeActionTriggered);

    m_audioCaptureBtn = new QToolButton(m_floatingToolbar);
    m_audioCaptureBtn->setText(tr("音频"));
    m_audioCaptureBtn->setToolTip(tr("选择远程音频模式"));
    m_audioCaptureBtn->setToolButtonStyle(Qt::ToolButtonTextOnly);
    m_audioCaptureBtn->setPopupMode(QToolButton::InstantPopup);
    m_audioCaptureBtn->setMenu(audioMenu);
    fitToolButtonWidthToText(m_audioCaptureBtn);
    m_toolbarButtonLayout->addWidget(m_audioCaptureBtn);

    QMenu *networkMenu = new QMenu(tr("网络路径"), m_floatingToolbar);
    m_networkActionGroup = new QActionGroup(this);
    m_networkActionGroup->setExclusive(true);
    addCheckedAction(networkMenu, m_networkActionGroup, tr("自动"), "auto", true);
    addCheckedAction(networkMenu, m_networkActionGroup, tr("直连"), "direct");
    addCheckedAction(networkMenu, m_networkActionGroup, tr("UDP中继"), "turn_udp");
    addCheckedAction(networkMenu, m_networkActionGroup, tr("TCP中继"), "turn_tcp");
    connect(m_networkActionGroup, &QActionGroup::triggered, this, &ControlWindow::onNetworkPathSelected);

    QMenu *displayMenu = new QMenu(tr("显示"), m_floatingToolbar);
    m_displayActionGroup = new QActionGroup(this);
    m_displayActionGroup->setExclusive(true);
    addCheckedAction(displayMenu, m_displayActionGroup, "1:1", "actual");
    addCheckedAction(displayMenu, m_displayActionGroup, tr("适应窗口"), "fit", true);
    connect(m_displayActionGroup, &QActionGroup::triggered, this, &ControlWindow::onDisplayModeSelected);

    auto addTopLevelMenuButton = [this](const QString &title, QMenu *menu, QActionGroup *group)
    {
        if (!menu || !group)
            return;

        auto *button = new QToolButton(m_floatingToolbar);
        button->setToolButtonStyle(Qt::ToolButtonTextOnly);
        button->setPopupMode(QToolButton::InstantPopup);
        button->setMenu(menu);
        button->setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
        button->setToolTip(title);

        auto updateButton = [button, title, group]()
        {
            QAction *checked = group->checkedAction();
            QString current = checked ? checked->text() : QString();
            current.remove(QChar('&'));
            button->setText(title);
            button->setToolTip(current.isEmpty() ? title : QStringLiteral("%1: %2").arg(title, current));
        };

        connect(group, &QActionGroup::triggered, button, [updateButton](QAction *)
                { updateButton(); });
        for (QAction *action : group->actions())
        {
            connect(action, &QAction::changed, button, updateButton);
        }
        updateButton();
        fitToolButtonWidthToText(button);

        button->setMinimumHeight(0);
        m_toolbarButtonLayout->addWidget(button);
        m_sideMenuButtons.append(button);
    };

    addTopLevelMenuButton(tr("网络路径"), networkMenu, m_networkActionGroup);
    addTopLevelMenuButton(tr("显示"), displayMenu, m_displayActionGroup);

    m_fitToWindow = true;
    onDisplayModeSelected(m_displayActionGroup->checkedAction());

    mainLayout->addWidget(m_toolbarButtonRow, 0, Qt::AlignHCenter);

    m_floatingToolbar->setMouseTracking(true);
    m_floatingToolbar->setAttribute(Qt::WA_TransparentForMouseEvents, false);
    m_floatingToolbar->installEventFilter(this);
    m_statsLabel->installEventFilter(this);
    m_toolbarButtonRow->installEventFilter(this);

    updateToolbarPosition();
    m_floatingToolbar->raise();
    m_floatingToolbar->show();
}
