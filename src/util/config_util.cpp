#include "config_util.h"
#include "util/i18n_util.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QtGlobal>

namespace
{
QString appConfigDir()
{
#if defined(Q_OS_LINUX)
    const QString homeDir = QDir::homePath();
    if (!homeDir.isEmpty())
        return QDir(homeDir).filePath(QStringLiteral(".wxalh/airan-desk/conf"));
#endif
    return QCoreApplication::applicationDirPath() + QStringLiteral("/conf");
}

void configureDefaultSettingsPath()
{
#if defined(Q_OS_LINUX)
    QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, appConfigDir());
    QSettings::setDefaultFormat(QSettings::IniFormat);
#endif
}

QString runtimeConfFile(const QString &fileName)
{
    return QCoreApplication::applicationDirPath() + QStringLiteral("/conf/") + fileName;
}

QStringList defaultConfCandidates(const QString &fileName)
{
    QStringList candidates;

#if defined(Q_OS_LINUX)
#ifdef AIRAN_DESK_INSTALL_DATADIR
    candidates << QStringLiteral(AIRAN_DESK_INSTALL_DATADIR) + QStringLiteral("/conf/") + fileName;
#endif
    const QString located = QStandardPaths::locate(
        QStandardPaths::GenericDataLocation,
        QStringLiteral("airan-desk/conf/") + fileName);
    if (!located.isEmpty())
        candidates << located;

    candidates << QStringLiteral("/usr/local/share/airan-desk/conf/") + fileName;
    candidates << QStringLiteral("/usr/share/airan-desk/conf/") + fileName;
#endif

    candidates << runtimeConfFile(fileName);
    candidates << QDir(QCoreApplication::applicationDirPath()).absoluteFilePath(
        QStringLiteral("../../../../resource/conf/") + fileName);

    candidates.removeDuplicates();
    return candidates;
}

QString writableConfFile(const QString &fileName, bool copyDefault)
{
    const QString dirPath = appConfigDir();
    QDir dir(dirPath);
    if (!dir.exists() && !dir.mkpath(QStringLiteral(".")))
        SPDLOG_WARN("Failed to create config directory: {}", dirPath.toStdString());

    const QString targetPath = dir.filePath(fileName);
    if (copyDefault && !QFile::exists(targetPath))
    {
        const QStringList candidates = defaultConfCandidates(fileName);
        for (const QString &candidate : candidates)
        {
            if (candidate == targetPath || !QFile::exists(candidate))
                continue;

            if (QFile::copy(candidate, targetPath))
            {
                QFile::setPermissions(targetPath,
                                      QFileDevice::ReadOwner | QFileDevice::WriteOwner |
                                      QFileDevice::ReadUser | QFileDevice::WriteUser |
                                      QFileDevice::ReadGroup | QFileDevice::ReadOther);
                SPDLOG_INFO("Copied default config from {} to {}",
                            candidate.toStdString(), targetPath.toStdString());
                break;
            }
            SPDLOG_WARN("Failed to copy default config from {} to {}",
                        candidate.toStdString(), targetPath.toStdString());
        }
    }

    return targetPath;
}
}

ConfigUtilData::ConfigUtilData(QObject *parent)
    : QObject{parent}
{
    configureDefaultSettingsPath();
    initCommonIni();
    initIdIni();
    SPDLOG_INFO("local control code initialized: {}", local_id.toStdString());
}

ConfigUtilData::~ConfigUtilData()
{
    if (m_idIni)
    {
        try { m_idIni->sync(); } catch (...) {}
        delete m_idIni;
        m_idIni = nullptr;
    }
    if (m_commonIni)
    {
        try { m_commonIni->sync(); } catch (...) {}
        delete m_commonIni;
        m_commonIni = nullptr;
    }
}

ConfigUtilData *ConfigUtilData::getInstance()
{
    static ConfigUtilData configUtil;
    return &configUtil;
}

QString ConfigUtilData::getOrCreateUuid()
{
#if defined(Q_OS_LINUX)
    const QString uuidKey = QStringLiteral("local_id");
    const QString storedUuid = m_idIni ? m_idIni->value(uuidKey).toString().toUpper() : QString();
    if (!storedUuid.isEmpty() && !QUuid(storedUuid).isNull())
        return storedUuid;

    const QString newUuidStr = QUuid::createUuid().toString().remove("{").remove("}").toUpper();
    if (m_idIni)
    {
        m_idIni->setValue(uuidKey, newUuidStr);
        m_idIni->sync();
    }
    return newUuidStr;
#else
    QSettings settings;

    const QString uuidKey = QStringLiteral("Global/Uuid");
    const QString storedUuid = settings.value(uuidKey).toString().toUpper();
    if (!storedUuid.isEmpty() && !QUuid(storedUuid).isNull())
        return storedUuid;

    const QString newUuidStr = QUuid::createUuid().toString().remove("{").remove("}").toUpper();
    settings.setValue(uuidKey, newUuidStr);
    settings.sync();
    return newUuidStr;
#endif
}

QString ConfigUtilData::getOrCreateInstallId()
{
#if defined(Q_OS_LINUX)
    QSettings settings(writableConfFile(QStringLiteral("install.ini"), false), QSettings::IniFormat);
#else
    QSettings settings;
#endif

    const QString installIdKey = QStringLiteral("Global/InstallId");
    const QString storedInstallId = settings.value(installIdKey).toString().toUpper();
    if (!storedInstallId.isEmpty() && !QUuid(storedInstallId).isNull())
        return storedInstallId;

    const QString newInstallId = QUuid::createUuid().toString().remove("{").remove("}").toUpper();
    settings.setValue(installIdKey, newInstallId);
    settings.sync();
    return newInstallId;
}

void ConfigUtilData::saveIdIni()
{
    local_id = local_id.trimmed();
    local_pwd = local_pwd.trimmed();
    m_idIni->beginGroup(QStringLiteral("local"));
    m_idIni->setValue(QStringLiteral("local_id"), local_id);
    m_idIni->setValue(QStringLiteral("local_pwd"), local_pwd);
    m_idIni->endGroup();
    m_idIni->sync();
}

void ConfigUtilData::replaceLocalId(const QString &localId)
{
    const QString normalized = localId.trimmed().remove("{").remove("}").toUpper();
    if (normalized.isEmpty() || QUuid(normalized).isNull())
    {
        SPDLOG_WARN("Ignoring invalid local id replacement: {}", localId.toStdString());
        return;
    }

    local_id = normalized;

#if !defined(Q_OS_LINUX)
    QSettings settings;
    settings.setValue(QStringLiteral("Global/Uuid"), local_id);
    settings.sync();
#endif

    saveIdIni();
}

void ConfigUtilData::saveCommonIni()
{
    m_commonIni->beginGroup(QStringLiteral("local"));
    m_commonIni->setValue(QStringLiteral("showUI"), showUI);
    m_commonIni->setValue(QStringLiteral("logLevel"), logLevelStr);
    language = I18nUtil::normalizeUiLanguage(language);
    m_commonIni->setValue(QStringLiteral("language"), language);
    m_commonIni->endGroup();

    m_commonIni->beginGroup(QStringLiteral("remote"));
    m_commonIni->setValue(QStringLiteral("fps"), fps);
    m_commonIni->setValue(QStringLiteral("networkPath"), remote_network_path);
    m_commonIni->setValue(QStringLiteral("width"), remote_width);
    m_commonIni->setValue(QStringLiteral("height"), remote_height);
    m_commonIni->endGroup();

    m_commonIni->beginGroup(QStringLiteral("signal_server"));
    m_commonIni->setValue(QStringLiteral("wsUrl"), wsUrl);
    m_commonIni->endGroup();

    m_commonIni->beginGroup(QStringLiteral("ice_server"));
    m_commonIni->setValue(QStringLiteral("host"), ice_host);
    m_commonIni->setValue(QStringLiteral("port"), ice_port);
    m_commonIni->setValue(QStringLiteral("username"), ice_username);
    m_commonIni->setValue(QStringLiteral("password"), ice_password);
    m_commonIni->endGroup();

    m_commonIni->beginGroup(QStringLiteral("audio"));
    m_commonIni->setValue(QStringLiteral("micDevice"), audio_mic_device);
    m_commonIni->setValue(QStringLiteral("loopbackDevice"), audio_loopback_device);
    m_commonIni->endGroup();

    m_commonIni->sync();
}

void ConfigUtilData::saveCommonConfig()
{
    saveCommonIni();
}

void ConfigUtilData::initIdIni()
{
    idFilePath = writableConfFile(QStringLiteral("id.ini"), false);
    m_idIni = new QSettings(idFilePath, QSettings::IniFormat);
    m_idIni->setIniCodec("UTF-8");

    m_idIni->beginGroup(QStringLiteral("local"));
    local_id = getOrCreateUuid().trimmed();
    install_id = getOrCreateInstallId().trimmed();
    local_pwd = m_idIni->value(QStringLiteral("local_pwd"), "").toString().trimmed();
    m_idIni->endGroup();

    if (local_pwd.isEmpty() || QUuid(local_pwd).isNull())
        local_pwd = QUuid::createUuid().toString().remove("{").remove("}").toUpper();

    setLocalPwd(local_pwd);
}

void ConfigUtilData::initCommonIni()
{
    commonFilePath = writableConfFile(QStringLiteral("common.ini"), true);
    QFile fileCheck(commonFilePath);
    const bool fileExists = fileCheck.exists();

    m_commonIni = new QSettings(commonFilePath, QSettings::IniFormat);
    m_commonIni->setIniCodec("UTF-8");

    m_commonIni->beginGroup(QStringLiteral("local"));
    showUI = m_commonIni->value(QStringLiteral("showUI"), true).toBool();
    logLevelStr = m_commonIni->value(QStringLiteral("logLevel"), "info").toString();
    language = m_commonIni->value(QStringLiteral("language"), "auto").toString().trimmed();
    m_commonIni->endGroup();

    language = I18nUtil::normalizeUiLanguage(language);

    m_commonIni->beginGroup(QStringLiteral("remote"));
    fps = m_commonIni->value(QStringLiteral("fps"), 25).toInt();
    remote_network_path = m_commonIni->value(QStringLiteral("networkPath"), "auto").toString().trimmed().toLower();
    remote_width = m_commonIni->value(QStringLiteral("width"), 0).toInt();
    remote_height = m_commonIni->value(QStringLiteral("height"), 0).toInt();
    m_commonIni->endGroup();

    if (fps < 1 || fps > 60)
        fps = 25;

    if (remote_network_path != QStringLiteral("auto") &&
        remote_network_path != QStringLiteral("direct") &&
        remote_network_path != QStringLiteral("turn_udp") &&
        remote_network_path != QStringLiteral("turn_tcp"))
    {
        remote_network_path = QStringLiteral("auto");
    }
    if (remote_width < 0 || remote_height < 0)
    {
        remote_width = 0;
        remote_height = 0;
    }

    m_commonIni->beginGroup(QStringLiteral("signal_server"));
    wsUrl = m_commonIni->value(QStringLiteral("wsUrl"), "").toString();
    m_commonIni->endGroup();

    m_commonIni->beginGroup(QStringLiteral("ice_server"));
    ice_host = m_commonIni->value(QStringLiteral("host"), "stun.l.google.com").toString();
    ice_port = static_cast<uint16_t>(m_commonIni->value(QStringLiteral("port"), 19302).toUInt());
    ice_username = m_commonIni->value(QStringLiteral("username"), "").toString();
    ice_password = m_commonIni->value(QStringLiteral("password"), "").toString();
    m_commonIni->endGroup();

    m_commonIni->beginGroup(QStringLiteral("audio"));
    audio_mic_device = m_commonIni->value(QStringLiteral("micDevice"), "").toString().trimmed();
    audio_loopback_device = m_commonIni->value(QStringLiteral("loopbackDevice"), "").toString().trimmed();
    m_commonIni->endGroup();

    if (logLevelStr == QStringLiteral("trace"))
        logLevel = spdlog::level::trace;
    else if (logLevelStr == QStringLiteral("debug"))
        logLevel = spdlog::level::debug;
    else if (logLevelStr == QStringLiteral("info"))
        logLevel = spdlog::level::info;
    else if (logLevelStr == QStringLiteral("warn"))
        logLevel = spdlog::level::warn;
    else if (logLevelStr == QStringLiteral("error"))
        logLevel = spdlog::level::err;
    else if (logLevelStr == QStringLiteral("critical"))
        logLevel = spdlog::level::critical;
    else
        logLevel = spdlog::level::info;

    if (fileExists)
        m_commonIni->sync();
}

void ConfigUtilData::setLocalPwd(const QString &pwd)
{
    local_pwd = pwd.trimmed();
    const QByteArray hashResult = QCryptographicHash::hash(local_pwd.toUtf8(), QCryptographicHash::Md5);
    local_pwd_md5 = hashResult.toHex().toUpper();
    saveIdIni();
}

QString ConfigUtilData::getLocalPwd()
{
    return local_pwd;
}
