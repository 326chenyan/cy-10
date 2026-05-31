#ifndef WEBRTC_CLI_H
#define WEBRTC_CLI_H

#include <QThread>
#include <QEventLoop>
#include <QJsonObject>
#include <QMetaEnum>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QMutex>
#include <QJsonArray>
#include <QJsonDocument>
#include <QImage>
#include <QSettings>
#include <QDir>
#include <QDirIterator>
#include <QRect>
#include <QHostInfo>
#include <QScreen>
#include <QMessageBox>
#include <QMetaObject>
#include <QGuiApplication>
#include <QTimer>
#include <QDateTime>
#include <QUuid>
#include <QSet>
#include <memory>
#include "rtc/rtc.hpp"
#include "webrtc/system_audio_loopback_worker.h"
#include "../util/input_util.h"
#include "../common/constant.h"
#include "../util/json_util.h"

class FilePacketUtil;
class TerminalSession;

class WebRtcCli : public QObject
{
    Q_OBJECT
public:
    WebRtcCli(const QString &remoteId, int fps, bool isOnlyFile, QObject *parent = nullptr);
    WebRtcCli(const QString &remoteId, int fps, bool isOnlyFile, int requestedWidth, int requestedHeight,
              const QString &networkPath = QStringLiteral("auto"), QObject *parent = nullptr);
    ~WebRtcCli();

    void parseWsMsg(const QJsonObject &object);

private:
    void initPeerConnection();
    void createTracksAndChannels();
    void setupCallbacks();

    int effectiveCaptureFps() const;
    rtc::Configuration buildRtcConfiguration() const;
    void switchToNextScreen();

    QString m_remoteId;
    QString m_subscriberId;
    bool m_isOnlyFile;
    QDir m_currentDir;

    std::shared_ptr<rtc::PeerConnection> m_peerConnection;
    std::shared_ptr<rtc::DataChannel> m_fileChannel;
    std::shared_ptr<rtc::DataChannel> m_fileTextChannel;
    std::shared_ptr<rtc::DataChannel> m_inputChannel;
    std::shared_ptr<rtc::Track> m_videoTrack;
    std::shared_ptr<rtc::Track> m_audioTrack;
    std::unique_ptr<SystemAudioLoopbackWorker> m_systemAudioLoopbackWorker;

    bool m_connected = false;
    bool m_channelsReady = false;
    bool m_destroying = false;
    bool m_remoteDescriptionSet = false;
    QVector<QPair<QString, QString>> m_pendingRemoteCandidates;

    int m_fps = 0;
    bool m_subscribed = false;
    QString m_lastStreamConfigSignature;
    QJsonObject m_pendingStreamConfig;
    QString m_networkPath{QStringLiteral("auto")};
    int m_baseRequestedEncodeWidth = 0;
    int m_baseRequestedEncodeHeight = 0;

    FilePacketUtil *m_filePacketUtil = nullptr;
    TerminalSession *m_terminalSession = nullptr;

    std::string m_host;
    uint16_t m_port = 0;
    std::string m_username;
    std::string m_password;
    int m_screen_width = 0;
    int m_screen_height = 0;
    int m_screenIndex = 0;

    int m_coded_width = 0;
    int m_coded_height = 0;
    int m_visible_width = 0;
    int m_visible_height = 0;
    int m_requestedEncodeWidth = 0;
    int m_requestedEncodeHeight = 0;
    QString m_negotiatedVideoCodec{QStringLiteral("H264")};
    QString m_currentCaptureMethod;
    QString m_currentEncoderName;
    QString m_currentEncoderType;
    bool m_desktopLocked{false};
    bool m_audioCaptureEnabled{false};
    QString m_audioMode{QStringLiteral("off")};
    QTimer *m_inputChannelRecoverTimer = nullptr;
    QTimer *m_streamConfigApplyTimer = nullptr;
    QTimer *m_controlWatchdogTimer = nullptr;
    QTimer *m_disconnectGraceTimer = nullptr;
    QTimer *m_mediaStatsTimer = nullptr;
    qint64 m_lastControlAliveMs = 0;

    QMap<QString, QVector<QByteArray>> m_uploadFragments;
    mutable QMutex m_transferMutex;
    QSet<QString> m_cancelledTransfers;

signals:
    void sendWsCliBinaryMsg(const QByteArray &message);
    void sendWsCliTextMsg(const QString &message);
    void destroyCli();

public slots:
    void init();
    void destroy();
    void onWsCliRecvBinaryMsg(const QByteArray &message);
    void onWsCliRecvTextMsg(const QString &message);
    void handleFileReceived(bool status, const QString &tempPath);
    void recoverInputChannel();
    void checkControlAlive();
    void setDesktopLocked(bool locked);

private slots:
    void startMediaCapture();
    void stopMediaCapture();
    void setupFileChannelCallbacks();
    void setupFileTextChannelCallbacks();
    void setupInputChannelCallbacks();
    void scheduleInputChannelRecovery(const QString &reason);
    void notifyCurrentStreamConfig();
    void notifyDesktopState();
    void setAudioCaptureEnabled(bool enabled);
    void setAudioMode(const QString &mode);
    void onPeerConnectionStateChanged(rtc::PeerConnection::State state);
    void onPeerIceStateChanged(rtc::PeerConnection::IceState state);
    void onPeerGatheringStateChanged(rtc::PeerConnection::GatheringState state);
    void parseFileMsg(const QJsonObject &object);
    void handleTerminalMessage(const QJsonObject &object);
    void onInputChannelOpen();
    void onInputChannelClosed();
    void handleInputChannelErrorOnThread(const QString &reason);
    void parseInputMsgIfAlive(const QJsonObject &object);
    void parseInputMsg(const QJsonObject &object);

private:
    void onPeerLocalDescription(rtc::Description description);
    void onPeerLocalCandidate(const rtc::Candidate &candidate);
    void onAudioFrameReceived(rtc::binary data, rtc::FrameInfo info);
    void onFileChannelOpen();
    void onFileChannelMessage(rtc::message_variant data);
    void onFileChannelError(std::string error);
    void onFileChannelClosed();
    void onFileTextChannelOpen();
    void onFileTextChannelMessage(rtc::message_variant data);
    void onFileTextChannelError(std::string error);
    void onFileTextChannelClosed();
    void onInputChannelMessage(rtc::message_variant data);
    void onInputChannelError(std::string error);
    void onTerminalOutputReady(const QByteArray &data);
    void onTerminalClosed(int exitCode);
    void onTerminalError(const QString &message);
    void onTerminalInfoReady(const QString &osName, const QString &shellPath, const QString &mode, bool pathTracking);

    void setRemoteDescription(const QString &data, const QString &type);
    void addIceCandidate(const QString &candidate, const QString &mid);

    void populateLocalFiles();

    void sendFile(const QString &cliPath, const QString &ctlPath, const QString &transferId);
    bool sendSingleFile(const QString &cliPath, const QString &ctlPath, const QString &transferId,
                        qint64 baseBytes = 0, qint64 totalBytes = -1, int currentFileIndex = 1, int totalFiles = 1);
    void sendDirectory(const QString &cliPath, const QString &ctlPath, const QString &transferId);
    bool sendFileMetadataPacket(const QJsonObject &header, const QString &transferId = QString());
    bool isTransferCancelled(const QString &transferId) const;
    void markTransferCancelled(const QString &transferId);
    void clearTransferCancelled(const QString &transferId);
    void sendTransferProgress(const QString &transferId, qint64 transferredBytes, qint64 totalBytes, int transferredFiles, int totalFiles,
                              const QString &ctlPath = QString(), const QString &cliPath = QString());
    void sendTransferCancel(const QString &transferId);
    qint64 collectDirectoryStats(const QString &path, int *fileCount) const;
    void addRemoteCandidateOrQueue(const QString &candidate, const QString &mid);
    void flushPendingRemoteCandidates();
    void sendFileErrorResponse(const QString &filePath, const QString &error);
    void sendUploadResponse(const QString &fileName, bool success, const QString &message);
    void saveUploadedFile(const QString &filePath, const QByteArray &data);

    void handleMouseEvent(const QJsonObject &object);
    void handleKeyboardEvent(const QJsonObject &object);
    void handleStreamConfig(const QJsonObject &object);
    void applyPendingStreamConfig();
    void applyStreamConfig(const QJsonObject &object);
    void handleAudioCaptureConfig(const QJsonObject &object);
    void handleSwitchScreen(const QJsonObject &object);
    void handleRemoteOperation(const QJsonObject &object);
    void handleRunFile(const QJsonObject &object);
    void applyRequestedResolution(int requestedWidth, int requestedHeight);

    void sendFileChannelMessage(const QJsonObject &message);
    void sendFileTextChannelMessage(const QJsonObject &message);
    bool sendInputChannelMessage(const QJsonObject &message);
    void sendAudioCaptureResponse(const QString &requestId, const QString &mode, bool accepted, const QString &message);

    void calculateEncodeResolution(int requestedMaxWidth, int requestedMaxHeight);
    void startAudioCapture();
    void stopAudioCapture();
    void startAudioPlayback();
    void stopAudioPlayback();
    void queryMediaStats();
};

#endif /* WEBRTC_CLI_H */
