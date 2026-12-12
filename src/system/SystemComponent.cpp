#include <QSysInfo>
#include <QProcess>
#include <QMap>
#include <QtNetwork/qnetworkinterface.h>
#include <QGuiApplication>
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QJsonObject>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkRequest>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QSslConfiguration>
#include <QSslSocket>
#include <QSslCertificate>
#include <QSslError>
#include <QDebug>
#include <QRegularExpression>
#include <QPointer>
#include <QElapsedTimer>
#include <memory>
#include <QWindow>
#include <QVariant>
#include <functional>

#include <QtWebEngineCore/qtwebenginecoreglobal.h>

#include "input/InputComponent.h"
#include "SystemComponent.h"
#include "Version.h"
#include "settings/SettingsComponent.h"
#include "settings/SettingsSection.h"
#include "Paths.h"
#include "core/ProfileManager.h"
#include "Names.h"
#include "utils/Utils.h"
#include "utils/Log.h"
#include "Updater.h"
#include <QApplication>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QFileInfo>
#include <QCoreApplication>


#define KONVERGO_PRODUCTID_DEFAULT  3
#define KONVERGO_PRODUCTID_OPENELEC 4

// Platform types map
QMap<SystemComponent::PlatformType, QString> g_platformTypeNames = { \
  { SystemComponent::platformTypeOsx, "macosx" }, \
  { SystemComponent::platformTypeWindows, "windows" },
  { SystemComponent::platformTypeLinux, "linux" },
  { SystemComponent::platformTypeOpenELEC, "openelec" },
  { SystemComponent::platformTypeFreeBSD, "freebsd" },
  { SystemComponent::platformTypeUnknown, "unknown" },
};

// platform Archictecture map
QMap<SystemComponent::PlatformArch, QString> g_platformArchNames = {
  { SystemComponent::platformArchX86_32, "i386" },
  { SystemComponent::platformArchX86_64, "x86_64" },
  { SystemComponent::platformArchRpi2, "rpi2" },
  { SystemComponent::platformArchUnknown, "unknown" }
};


///////////////////////////////////////////////////////////////////////////////////////////////////
SystemComponent::SystemComponent(QObject* parent) : ComponentBase(parent), m_platformType(platformTypeUnknown), m_platformArch(platformArchUnknown), m_doLogMessages(false), m_scale(1), m_connectivityCheckReply(nullptr), m_resolveUrlReply(nullptr)
{
  m_connectivityRetryTimer = new QTimer(this);
  m_connectivityRetryTimer->setSingleShot(true);
  connect(m_connectivityRetryTimer, &QTimer::timeout, [this]() {
    qInfo() << "Retrying connectivity check for" << m_pendingConnectivityUrl;
    checkServerConnectivity(m_pendingConnectivityUrl);
  });

  m_networkManager = new QNetworkAccessManager(this);

  Updater::Config updaterConfig;
  updaterConfig.apiUrl = QUrl(QStringLiteral("https://api.github.com/repos/" UPDATE_REPOSITORY "/releases?per_page=10"));
  updaterConfig.pagePrefix = QStringLiteral("https://github.com/" UPDATE_REPOSITORY "/releases/tag/");
  updaterConfig.downloadPrefix = QStringLiteral("https://github.com/" UPDATE_REPOSITORY "/releases/download/");
  updaterConfig.currentVersion = Version::GetVersionString();
  updaterConfig.downloadDir = Paths::globalCacheDir("updates");
  updaterConfig.userAgent = getUserAgent();
  updaterConfig.requestTimeoutMs = NETWORK_REQUEST_TIMEOUT_MS;
  m_updater = new Updater(m_networkManager, updaterConfig, this);
  connect(m_updater, &Updater::checked, this, [this](Updater::CheckStatus status, const QString& message) {
    onUpdateChecked(int(status), message);
  });
  connect(m_updater, &Updater::stateChanged, this, [this](const QString& state) {
    if (state == "downloading" || state == "verifying" || state == "cancelled")
      setUpdateState(state);
  });
  // The network reports progress for every chunk, thousands of times per download;
  // the page needs at most 4 a second, plus the last one.
  auto progressClock = std::make_shared<QElapsedTimer>();
  auto lastProgress = std::make_shared<qint64>(-1);
  connect(m_updater, &Updater::progress, this,
          [this, progressClock, lastProgress](qint64 received, qint64 total) {
    const bool newDownload = received < *lastProgress || !progressClock->isValid();
    if (!newDownload && received != total && progressClock->elapsed() < 250)
      return;
    progressClock->start();
    *lastProgress = received;
    emit updateDownloadProgress(double(received), double(total));
  });
  connect(m_updater, &Updater::failed, this, [this](const QString& message) {
    qWarning() << "Update download failed:" << message;
    setUpdateState("failed", message);
  });
  connect(m_updater, &Updater::downloaded, this, [this](const QString& path, const QString& sha256) {
    m_downloadedInstaller = path;
    m_downloadedSha256 = sha256;
    setUpdateState("downloaded", "Ready to install.");
    confirmAndRunInstaller();
  });

// define OS Type
#if defined(Q_OS_MAC)
  m_platformType = platformTypeOsx;
#elif defined(Q_OS_WIN)
  m_platformType = platformTypeWindows;
#elif defined(KONVERGO_OPENELEC)
  m_platformType = platformTypeOpenELEC;
#elif defined(Q_OS_LINUX)
  m_platformType = platformTypeLinux;
#elif defined(Q_OS_FREEBSD)
  m_platformType = platformTypeFreeBSD;
#endif

// define target type
#ifdef TARGET_RPI
  m_platformArch = platformArchRpi2;
#elif defined(Q_PROCESSOR_X86_32)
  m_platformArch = platformArchX86_32;
#elif defined(Q_PROCESSOR_X86_64)
  m_platformArch = platformArchX86_64;
#endif

  if (auto* s = SettingsComponent::Get().getSection(SETTINGS_SECTION_AUDIO))
  {
    connect(s, &SettingsSection::valuesUpdated, [=]()
    {
      emit capabilitiesChanged(getCapabilitiesString());
    });
  }
}

/////////////////////////////////////////////////////////////////////////////////////////
bool SystemComponent::componentInitialize()
{
  QDir().mkpath(ProfileManager::activeProfile().dataDir("scripts"));
  QDir().mkpath(ProfileManager::activeProfile().dataDir("sounds"));

  return true;
}

/////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::crashApp()
{
  *static_cast<volatile int*>(nullptr) = 0;
}

/////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::componentPostInitialize()
{
  InputComponent::Get().registerNativeHostCommand("crash!", [this](const QString&) { crashApp(); });
  InputComponent::Get().registerNativeHostCommand("script", [this](const QString& script) { runUserScript(script); });
}

///////////////////////////////////////////////////////////////////////////////////////////////////
QString SystemComponent::getPlatformTypeString() const
{
  return g_platformTypeNames[m_platformType];
}

///////////////////////////////////////////////////////////////////////////////////////////////////
QString SystemComponent::getPlatformArchString() const
{
  return g_platformArchNames[m_platformArch];
}

///////////////////////////////////////////////////////////////////////////////////////////////////
QVariantMap SystemComponent::systemInformation() const
{
  QVariantMap info;
  QString build;
  QString dist;
  QString arch;
  int productid = KONVERGO_PRODUCTID_DEFAULT;

#ifdef Q_OS_WIN
  arch = (sizeof(void *) == 8) ? "x86_64" : "i386";
#else
  arch = QSysInfo::currentCpuArchitecture();
#endif

  build = getPlatformTypeString();
  dist = getPlatformTypeString();

#if defined(KONVERGO_OPENELEC)
  productid = KONVERGO_PRODUCTID_OPENELEC;
  dist = "openelec";

  if (m_platformArch == platformArchRpi2)
  {
    build = "rpi2";
  }
  else
  {
    build = "generic";
  }
#endif


  info["build"] = build + "-" + arch;
  info["dist"] = dist;
  info["version"] = Version::GetVersionString();
  info["productid"] = productid;

 qDebug() << QString(
                "System Information : build(%1)-arch(%2).dist(%3).version(%4).productid(%5)")
                .arg(build)
                .arg(arch)
                .arg(dist)
                .arg(Version::GetVersionString())
                .arg(productid);
 return info;
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::exit()
{
  qApp->quit();
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::restart()
{
  qApp->quit();
  QProcess::startDetached(qApp->arguments()[0], qApp->arguments());
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::jsLog(int level, QString text)
{
  switch (level) {
    case 0: // Info
      qInfo() << "JS:" << qPrintable(text);
      break;
    case 1: // Warning
      qWarning() << "JS:" << qPrintable(text);
      break;
    case 2: // Error
      qCritical() << "JS:" << qPrintable(text);
      break;
    default:
      qDebug() << "JS: [uncaught level=" << level << "]" << qPrintable(text);
      break;
  }
}

///////////////////////////////////////////////////////////////////////////////////////////////////
QString SystemComponent::extractBaseUrl(const QString& url)
{
  QUrl parsedUrl(url);
  QString path = parsedUrl.path();

  // QUrl::host() drops the brackets of an IPv6 literal; put them back, or
  // "http://[fd00::10]:8096" would become the invalid "http://fd00::10:8096".
  QString host = parsedUrl.host();
  if (host.contains(':'))
    host = "[" + host + "]";

  // Find last occurrence of "/web" in path only (case-insensitive)
  qsizetype webIndex = path.toLower().lastIndexOf("/web");

  if (webIndex >= 0) {
    // Truncate path at /web
    path = path.left(webIndex);

    // Build URL without fragment/query
    QString result = parsedUrl.scheme() + "://" + host;
    int port = parsedUrl.port();
    if (port != -1 &&
        !((parsedUrl.scheme() == "https" && port == 443) ||
          (parsedUrl.scheme() == "http" && port == 80))) {
      result += ":" + QString::number(port);
    }
    result += path;
    return result;
  }

  // Fallback to origin (scheme://host:port, excluding default ports and userinfo)
  QString origin = parsedUrl.scheme() + "://" + host;
  int port = parsedUrl.port();
  // Only add port if non-default (443 for https, 80 for http)
  if (port != -1 &&
      !((parsedUrl.scheme() == "https" && port == 443) ||
        (parsedUrl.scheme() == "http" && port == 80))) {
    origin += ":" + QString::number(port);
  }
  return origin;
}

///////////////////////////////////////////////////////////////////////////////////////////////////
QSslConfiguration SystemComponent::getSSLConfiguration()
{
  QSslConfiguration sslConfig = QSslConfiguration::defaultConfiguration();
  if (SettingsComponent::Get().ignoreSSLErrors()) {
    sslConfig.setPeerVerifyMode(QSslSocket::VerifyNone);
  } else if (SettingsComponent::Get().autodetectCertBundle()) {
    QString certPath = SettingsComponent::Get().detectCertBundlePath();
    if (!certPath.isEmpty()) {
      // Parsing a system bundle takes tens of milliseconds on the GUI thread, and this
      // runs for every connectivity check and artwork request. The path is fixed for
      // the run (detectCertBundlePath caches it), so parse it once.
      static QString parsedPath;
      static QList<QSslCertificate> parsedCerts;
      if (parsedPath != certPath) {
        parsedCerts = QSslCertificate::fromPath(certPath);
        parsedPath = certPath;
      }
      if (!parsedCerts.isEmpty()) {
        sslConfig.setCaCertificates(parsedCerts);
      }
    }
  }
  return sslConfig;
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::setReplyTimeout(QNetworkReply* reply, int ms)
{
  QPointer<QNetworkReply> replyPtr(reply);
  QTimer::singleShot(ms, this, [replyPtr]() {
    if (replyPtr && !replyPtr->isFinished()) {
      // Mark timeout aborts so finished handlers can distinguish them from
      // user cancellations. Both arrive as OperationCanceledError.
      replyPtr->setProperty("requestTimedOut", true);
      replyPtr->abort();
    }
  });
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::resolveUrl(const QString& url, std::function<void(const QString&, const QString&)> callback)
{
  // Abort any pending resolve. Clear the member first: abort() can emit
  // finished() synchronously.
  if (m_resolveUrlReply) {
    QNetworkReply* pending = m_resolveUrlReply;
    m_resolveUrlReply = nullptr;
    pending->abort();
    pending->deleteLater();
  }

  QNetworkRequest request(url);
  request.setHeader(QNetworkRequest::UserAgentHeader, getUserAgent());
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
  request.setSslConfiguration(getSSLConfiguration());

  m_resolveUrlReply = m_networkManager->head(request);

  QNetworkReply* reply = m_resolveUrlReply;
  setReplyTimeout(reply, NETWORK_REQUEST_TIMEOUT_MS);

  if (SettingsComponent::Get().ignoreSSLErrors()) {
    connect(reply, QOverload<const QList<QSslError>&>::of(&QNetworkReply::sslErrors),
            reply, QOverload<>::of(&QNetworkReply::ignoreSslErrors));
  }
  connect(reply, &QNetworkReply::finished, this, [this, reply, callback]() {
    const bool timedOut = reply->property("requestTimedOut").toBool();

    if (reply->error() == QNetworkReply::OperationCanceledError && !timedOut) {
      reply->deleteLater();
      if (m_resolveUrlReply == reply) {
        m_resolveUrlReply = nullptr;
      }
      return;
    }

    QString error;
    if (timedOut) {
      error = QStringLiteral("Connection timed out");
      qWarning() << "resolveUrl: timed out";
    } else if (reply->error() != QNetworkReply::NoError) {
      qWarning() << "resolveUrl: error:" << reply->errorString();
    }

    callback(reply->url().toString(), error);
    reply->deleteLater();
    if (m_resolveUrlReply == reply) {
      m_resolveUrlReply = nullptr;
    }
  });
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::checkServerConnectivity(QString url)
{
  // A different URL starts a new attempt sequence with a fresh deadline.
  if (url != m_pendingConnectivityUrl) {
    m_connectivityDeadline.start();
  }

  // Stop any pending retry
  if (m_connectivityRetryTimer->isActive()) {
    m_connectivityRetryTimer->stop();
  }

  if (m_connectivityCheckReply) {
    QNetworkReply* pending = m_connectivityCheckReply;
    m_connectivityCheckReply = nullptr;
    pending->abort();
    pending->deleteLater();
  }

  // Store for retry
  m_pendingConnectivityUrl = url;

  resolveUrl(url, [this, url](const QString& fullResolvedUrl, const QString& resolveError) {
    if (url != m_pendingConnectivityUrl) {
      return;
    }

    if (!resolveError.isEmpty()) {
      handleConnectivityFailure(url, resolveError);
      return;
    }

    QString baseUrl = extractBaseUrl(fullResolvedUrl);

    QString checkUrl = baseUrl + "/System/Info/Public";

    QNetworkRequest request(checkUrl);
    request.setHeader(QNetworkRequest::UserAgentHeader, getUserAgent());
    request.setRawHeader("Cache-Control", "no-cache");
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setSslConfiguration(getSSLConfiguration());

    m_connectivityCheckReply = m_networkManager->get(request);

    QNetworkReply* reply = m_connectivityCheckReply;
    setReplyTimeout(reply, NETWORK_REQUEST_TIMEOUT_MS);

    if (SettingsComponent::Get().ignoreSSLErrors()) {
      connect(reply, QOverload<const QList<QSslError>&>::of(&QNetworkReply::sslErrors),
              reply, QOverload<>::of(&QNetworkReply::ignoreSslErrors));
    }

    connect(reply, &QNetworkReply::finished, this, [this, reply, url, fullResolvedUrl]() {
      if (url != m_pendingConnectivityUrl) {
        reply->deleteLater();
        if (m_connectivityCheckReply == reply) {
          m_connectivityCheckReply = nullptr;
        }

        return;
      }

      const bool timedOut = reply->property("requestTimedOut").toBool();

      if (reply->error() == QNetworkReply::OperationCanceledError && !timedOut) {
        reply->deleteLater();
        if (m_connectivityCheckReply == reply) {
          m_connectivityCheckReply = nullptr;
        }
        return;
      }

      bool success = false;
      QString error;
      if (timedOut) {
        error = QStringLiteral("Connection timed out");
        qWarning() << "checkServerConnectivity: timed out";
      } else if (reply->error() == QNetworkReply::NoError) {
        QByteArray data = reply->readAll();
        QJsonDocument doc = QJsonDocument::fromJson(data);
        if (doc.isObject() && doc.object().contains("Id") && !doc.object()["Id"].toString().isEmpty()) {
          success = true;
        } else {
          error = QStringLiteral("Received an invalid response from the server");
          qWarning() << "checkServerConnectivity: invalid response";
        }
      } else {
        error = reply->errorString();
        qWarning() << "checkServerConnectivity: error:" << error;
      }

      if (success) {
        m_connectivityRetryTimer->stop();
        m_pendingConnectivityUrl.clear();
        m_connectivityDeadline.invalidate();
        emit serverConnectivityResult(url, true, fullResolvedUrl);
      } else {
        handleConnectivityFailure(url, error);
      }

      reply->deleteLater();
      if (m_connectivityCheckReply == reply) {
        m_connectivityCheckReply = nullptr;
      }
    });
  });
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::handleConnectivityFailure(const QString& url, const QString& error)
{
  if (url != m_pendingConnectivityUrl) {
    return;
  }

  const qint64 elapsed = m_connectivityDeadline.isValid() ? m_connectivityDeadline.elapsed() : CONNECTIVITY_TIMEOUT_MS;
  if (elapsed < CONNECTIVITY_TIMEOUT_MS) {
    m_connectivityRetryTimer->start(CONNECTIVITY_RETRY_INTERVAL_MS);
    return;
  }

  qWarning() << "checkServerConnectivity: giving up after" << elapsed << "ms:" << error;

  m_connectivityRetryTimer->stop();
  m_pendingConnectivityUrl.clear();
  m_connectivityDeadline.invalidate();
  emit serverConnectivityResult(url, false, error);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::cancelServerConnectivity()
{
  if (m_connectivityRetryTimer->isActive()) {
    m_connectivityRetryTimer->stop();
  }

  // Save pointers before abort() since it synchronously triggers finished handlers
  // which may set member variables to nullptr
  if (m_resolveUrlReply) {
    QNetworkReply* reply = m_resolveUrlReply;
    m_resolveUrlReply = nullptr;
    reply->abort();
    reply->deleteLater();
  }

  if (m_connectivityCheckReply) {
    QNetworkReply* reply = m_connectivityCheckReply;
    m_connectivityCheckReply = nullptr;
    reply->abort();
    reply->deleteLater();
  }

  m_pendingConnectivityUrl.clear();
  m_connectivityDeadline.invalidate();
}

///////////////////////////////////////////////////////////////////////////////////////////////////
QString SystemComponent::getUserAgent()
{
  QString kernel = QSysInfo::kernelType();
  kernel[0] = kernel[0].toUpper();
  QString chromeVersion = QString(qWebEngineChromiumVersion()).split('.').first() + ".0.0.0";
  QString userAgent = QString("JellyfinDesktop/%1 (%2; %3) Chrome/%4")
    .arg(Version::GetVersionString())
    .arg(kernel)
    .arg(getPlatformArchString())
    .arg(chromeVersion);
  return userAgent;
}

/////////////////////////////////////////////////////////////////////////////////////////
QString SystemComponent::debugInformation()
{
  QString debugInfo;
  QTextStream stream(&debugInfo);

  stream << "Jellyfin\n";
  stream << "  Version: " << Version::GetVersionString() << " built: " << Version::GetBuildDate() << "\n";
  stream << "  Web Client Version: " << Version::GetWebVersion() << "\n";
  stream << "  Web Client URL: " << SettingsComponent::Get().value(SETTINGS_SECTION_PATH, "startupurl").toString() << "\n";
  stream << "  Platform: " << getPlatformTypeString() << "-" << getPlatformArchString() << "\n";
  stream << "  User-Agent: " << getUserAgent() << "\n";
  stream << "  Qt version: " << qVersion() << QString("(%1)").arg(Version::GetQtDepsVersion()) << "\n";
  stream << "  Depends version: " << Version::GetDependenciesVersion() << "\n";
  stream << "\n";

  stream << "Files\n";
  stream << "  Log file: " << ProfileManager::activeProfile().logDir() + "/" + Names::DataName() + ".log" << "\n";
  stream << "  Config file: " << ProfileManager::activeProfile().dataDir(Names::DataName() + ".conf") << "\n";
  stream << "\n";

  stream << "Network Addresses\n";
  for(const QString& addr : networkAddresses())
  {
    stream << "  " << addr << "\n";
  }
  stream << "\n";

  stream.flush();
  return debugInfo;
}

/////////////////////////////////////////////////////////////////////////////////////////
QStringList SystemComponent::networkAddresses() const
{
  QStringList list;
  for(const QHostAddress& address : QNetworkInterface::allAddresses())
  {
    if (! address.isLoopback() && (address.protocol() == QAbstractSocket::IPv4Protocol ||
                                   address.protocol() == QAbstractSocket::IPv6Protocol))
    {
      auto s = address.toString();
      if (!s.startsWith("fe80::"))
        list << s;
    }
  }

  return list;
}

/////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::openExternalUrl(const QString& url)
{
  // Page code (and links in server-supplied metadata) can reach this. On Windows,
  // QDesktopServices hands any scheme to the shell, including file:// paths to
  // programs and protocol handlers such as ms-msdt: or search-ms:, so only web
  // and mail links are opened.
  if (!isAllowedExternalUrl(url))
  {
    qWarning() << "Refused to open a link with scheme" << QUrl(url).scheme();
    return;
  }
  // TolerantMode (the default) percent-encodes spaces, "|", "{}" and stray "%" in raw
  // href values from server content instead of rejecting the link. Only the scheme and
  // host decide whether it opens.
  QDesktopServices::openUrl(QUrl(url));
}

/////////////////////////////////////////////////////////////////////////////////////////
bool SystemComponent::isAllowedExternalUrl(const QString& url)
{
  const QUrl parsed(url);
  if (!parsed.isValid())
    return false;
  const QString scheme = parsed.scheme().toLower();
  if (scheme == "mailto")
    return true;
  return (scheme == "http" || scheme == "https") && !parsed.host().isEmpty();
}

/////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::runUserScript(QString script)
{
  // We take the path the user supplied and run it through fileInfo and
  // look for the fileName() part, this is to avoid people sharing keymaps
  // that tries to execute things like ../../ etc. Note that this function
  // is still not safe, people can do nasty things with it, so users needs
  // to be careful with their keymaps.
  //
  QFileInfo fi(script);
  QString scriptPath = ProfileManager::activeProfile().dataDir("scripts/" + fi.fileName());

  QFile scriptFile(scriptPath);
  if (scriptFile.exists())
  {
    if (!QFileInfo(scriptFile).isExecutable())
    {
      qWarning() << "Script:" << script << "is not executable";
      return;
    }

    qInfo() << "Running script:" << scriptPath;

    if (QProcess::startDetached(scriptPath, QStringList()))
      qDebug() << "Script started successfully";
    else
      qWarning() << "Error running script:" << scriptPath;
  }
  else
  {
    qWarning() << "Could not find script:" << scriptPath;
  }
}

/////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::hello(const QString& version)
{
  qDebug() << QString("Web-client (%1) fully inited.").arg(version);
  m_webClientVersion = version;
}

/////////////////////////////////////////////////////////////////////////////////////////
QString SystemComponent::getNativeShellScript()
{
  static QString cachedScript;
  if (!cachedScript.isEmpty()) {
    return cachedScript;
  }

  auto path = SettingsComponent::Get().getExtensionPath();
  qDebug() << QString("Using path for extension: %1").arg(path);

  QJsonObject clientData;
  clientData.insert("deviceName", QJsonValue::fromVariant(SettingsComponent::Get().getClientName()));
  clientData.insert("version", QJsonValue::fromVariant(Version::GetVersionString()));
  clientData.insert("userAgent", QJsonValue::fromVariant(getUserAgent()));
  clientData.insert("scriptPath", QJsonValue::fromVariant("file:///" + path));
  QString defaultMode = SettingsComponent::Get().value(SETTINGS_SECTION_MAIN, "layout").toString();

  QFile flatpakOsFile {"/run/host/os-release"};
  if (flatpakOsFile.exists()) {
    qDebug() << "Found flatpak os-release file";
    if (flatpakOsFile.open(QIODevice::ReadOnly)) {
      QString flatpakOsFileString = QTextStream(&flatpakOsFile).readAll();
      if (flatpakOsFileString.contains("NAME=\"SteamOS\"")) {
        qDebug() << "Detected SteamOS";
        defaultMode = "tv";
      }
    }
  }
  clientData.insert("mode", QJsonValue::fromVariant(defaultMode));
#ifdef LINUX_DBUS
  // MPRIS listens to the page's player notifications; other systems use mpv's own events.
  clientData.insert("systemMediaControls", true);
#else
  clientData.insert("systemMediaControls", false);
#endif

  QVariantList settingsDescriptionsList = SettingsComponent::Get().settingDescriptions();
  QVariantMap settingsDescriptions = QVariantMap();
  for (auto setting : settingsDescriptionsList) {
    QVariantMap settingMap = setting.toMap();
    settingsDescriptions.insert(settingMap["key"].toString(), settingMap["settings"]);
  }
  clientData.insert("sections", QJsonValue::fromVariant(SettingsComponent::Get().orderedSections()));
  clientData.insert("settingsDescriptions", QJsonValue::fromVariant(settingsDescriptions));
  clientData.insert("settings", QJsonValue::fromVariant(SettingsComponent::Get().allValues()));

  QString jmpInfoDeclaration = "const jmpInfo = JSON.parse(window.atob(\"" +
                                QJsonDocument(clientData).toJson(QJsonDocument::Compact).toBase64() +
                                "\"));\nwindow.jmpInfo = jmpInfo;\n";

  auto loadScript = [](const QString& scriptPath) -> QString {
    QFile file(scriptPath);
    if (!file.open(QIODevice::ReadOnly)) {
      qCritical() << "Failed to load" << scriptPath << "from qrc";
      return "";
    }
    return QTextStream(&file).readAll();
  };

  QStringList scriptPaths = {
    ":/qtwebchannel/qwebchannel.js",
    ":/web-client/extension/mpvVideoPlayer.js",
    ":/web-client/extension/mpvAudioPlayer.js",
    ":/web-client/extension/inputPlugin.js",
    ":/web-client/extension/updatePlugin.js",
    ":/web-client/extension/desktopCastPlayer.js",
    ":/web-client/extension/connectivityHelper.js",
    ":/web-client/extension/nativeshell.js"
  };

  cachedScript = jmpInfoDeclaration;
  for (const QString& scriptPath : scriptPaths) {
    cachedScript += loadScript(scriptPath) + "\n";
  }

  return cachedScript;
}

/////////////////////////////////////////////////////////////////////////////////////////
const char* const SystemComponent::InnoAppId = "{a78bea4a-5bd0-4aa3-bdf3-579b4f58a921}";

/////////////////////////////////////////////////////////////////////////////////////////
static bool updateCheckBuiltIn()
{
#ifdef DISABLE_UPDATE_CHECK
  return false;
#else
  // Qt 6 ships a TLS backend on every platform we build for (Schannel on Windows,
  // SecureTransport on macOS, OpenSSL elsewhere). The old in-page fallback could
  // never work: a fetch to github.com from the web client's origin is blocked by CORS.
  return QSslSocket::supportsSsl();
#endif
}

/////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::checkForUpdates()
{
  if (!updateCheckBuiltIn())
    return;
  if (!SettingsComponent::Get().value(SETTINGS_SECTION_MAIN, "checkForUpdates").toBool())
    return;

  if (m_updater->release())
  {
    // Answer the new page the same way a fresh check would, after it has connected.
    if (m_updater->isNewer())
    {
      const QString url = m_updater->release()->pageUrl;
      QTimer::singleShot(0, this, [this, url]() { emit updateInfoEmitted(url); });
    }
    return;
  }
  m_announceUpdate = true;
  if (!m_updater->isChecking())
  {
    setUpdateState("checking");
    m_updater->check();
  }
}

/////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::checkForUpdatesNow()
{
  if (!updateCheckBuiltIn())
  {
    setUpdateState("unavailable", "This build does not check for updates.");
    return;
  }
  if (m_updater->isDownloading() || m_updateState == "installing")
    return;
  if (!m_updater->isChecking())
  {
    setUpdateState("checking");
    m_updater->check();
  }
}

/////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::onUpdateChecked(int status, const QString& message)
{
  if (status == int(Updater::CheckStatus::Failed))
  {
    // Not cached: the next page load tries again.
    qWarning() << "Update check failed:" << message;
    setUpdateState("checkFailed", message);
    return;
  }
  qInfo() << "Update check: newest release is" << m_updater->release()->version;
  setUpdateState(status == int(Updater::CheckStatus::Available) ? "available" : "upToDate");
  if (m_announceUpdate && m_updater->isNewer())
    emit updateInfoEmitted(m_updater->release()->pageUrl);
  m_announceUpdate = false;
}

/////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::setUpdateState(const QString& state, const QString& message)
{
  m_updateState = state;
  m_updateMessage = message;
  emit updateStatusChanged(updateStatus());
}

/////////////////////////////////////////////////////////////////////////////////////////
QVariantMap SystemComponent::updateStatus()
{
  QVariantMap status;
  status["currentVersion"] = Version::GetVersionString();
  status["checkAvailable"] = updateCheckBuiltIn();
  status["state"] = m_updateState;
  status["message"] = m_updateMessage;
  status["canInstall"] = canSelfUpdate();
  const auto& release = m_updater->release();
  status["latestVersion"] = release ? release->version : QString();
  status["pageUrl"] = release ? release->pageUrl : QString();
  status["newer"] = m_updater->isNewer();
  return status;
}

/////////////////////////////////////////////////////////////////////////////////////////
bool SystemComponent::canSelfUpdate(QString* appDirOut, bool* perUserOut) const
{
#if defined(Q_OS_WIN) && !defined(DISABLE_UPDATE_CHECK)
  // Only a copy installed by our installer is upgraded in place: the portable
  // ZIP and builds run from elsewhere open the release page instead.
  if (Paths::isPortableMode())
    return false;
  const QString appDir = QDir::cleanPath(QCoreApplication::applicationDirPath());
  if (!QFile::exists(appDir + "/unins000.exe"))
    return false;

  // Inno records the install in HKCU (installed for the current user) or HKLM
  // (for all users). The upgrade must run in the same mode, into the same folder.
  const QString key = QStringLiteral("\\Software\\Microsoft\\Windows\\CurrentVersion\\Uninstall\\%1_is1")
                        .arg(QString::fromLatin1(InnoAppId));
  for (const bool perUser : {true, false})
  {
    QSettings entry(QString::fromLatin1(perUser ? "HKEY_CURRENT_USER" : "HKEY_LOCAL_MACHINE") + key,
                    QSettings::NativeFormat);
    const QString location = entry.value("InstallLocation").toString();
    if (!location.isEmpty() &&
        QDir::cleanPath(QDir::fromNativeSeparators(location)).compare(appDir, Qt::CaseInsensitive) == 0)
    {
      if (appDirOut)
        *appDirOut = appDir;
      if (perUserOut)
        *perUserOut = perUser;
      return true;
    }
  }
  return false;
#else
  Q_UNUSED(appDirOut);
  Q_UNUSED(perUserOut);
  return false;
#endif
}

/////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::installUpdate()
{
  if (!m_updater->isNewer() || m_updater->isDownloading() || m_updateState == "installing")
    return;

  if (!canSelfUpdate())
  {
    openExternalUrl(m_updater->release()->pageUrl);
    return;
  }

  if (!m_downloadedInstaller.isEmpty() &&
      QFileInfo(m_downloadedInstaller).fileName() == m_updater->release()->installerName)
  {
    confirmAndRunInstaller();
    return;
  }
  m_updater->download();
}

/////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::cancelUpdate()
{
  m_updater->cancelDownload();
}

/////////////////////////////////////////////////////////////////////////////////////////
void SystemComponent::confirmAndRunInstaller()
{
  // The decision to run an installer is asked here, natively, not in the page:
  // a page from the server can start a download but cannot install.
  if (m_confirmingUpdate)
    return;
  m_confirmingUpdate = true;
  const QString version = m_updater->release()->version;
  auto* box = new QMessageBox(QMessageBox::Question, QStringLiteral("Update Jellyfin Desktop"),
                              QStringLiteral("Jellyfin Desktop %1 has been downloaded and its checksum checked.\n\n"
                                             "Install it now? Jellyfin Desktop closes, installs the update "
                                             "and opens again.").arg(version),
                              QMessageBox::Yes | QMessageBox::No);
  box->setDefaultButton(QMessageBox::Yes);
  box->button(QMessageBox::Yes)->setText(QStringLiteral("Install and restart"));
  box->button(QMessageBox::No)->setText(QStringLiteral("Later"));
  box->setAttribute(Qt::WA_DeleteOnClose);
  // Keep the question above the app window, centred on it. Only without that window
  // does it stay above every other program.
  QWindow* mainWindow = nullptr;
  for (QWindow* window : QGuiApplication::topLevelWindows())
  {
    if (window->objectName() == QLatin1String("mainWindow"))
      mainWindow = window;
  }
  if (mainWindow)
  {
    box->winId();
    box->windowHandle()->setTransientParent(mainWindow);
  }
  else
  {
    box->setWindowFlag(Qt::WindowStaysOnTopHint);
  }
  connect(box, &QMessageBox::finished, this, [this](int result) {
    m_confirmingUpdate = false;
    if (result != QMessageBox::Yes)
    {
      setUpdateState("downloaded", "Ready to install.");
      return;
    }

    QString appDir;
    bool perUser = true;
    if (!canSelfUpdate(&appDir, &perUser))
      return setUpdateState("failed", "This copy of Jellyfin Desktop cannot be updated in place.");
    // Check the file again right before it runs.
    if (!Updater::fileHasSha256(m_downloadedInstaller, m_downloadedSha256))
    {
      QFile::remove(m_downloadedInstaller);
      m_downloadedInstaller.clear();
      return setUpdateState("failed", "The downloaded installer changed since it was checked. Try again.");
    }

    const QString logPath = Paths::globalCacheDir("updates/install.log");
    const QString args = Updater::installerArguments(appDir, perUser, logPath);
    qInfo() << "Starting the update installer:" << m_downloadedInstaller << args;
#ifdef Q_OS_WIN
    QProcess process;
    process.setProgram(m_downloadedInstaller);
    process.setNativeArguments(args);
    process.setWorkingDirectory(QFileInfo(m_downloadedInstaller).absolutePath());
    if (!process.startDetached())
    {
      qWarning() << "Could not start the update installer:" << process.errorString();
      return setUpdateState("failed", "Could not start the installer: " + process.errorString());
    }
    setUpdateState("installing");
    // Quit so the installer can replace the app's files; it starts the app again.
    QTimer::singleShot(500, qApp, &QCoreApplication::quit);
#else
    setUpdateState("failed", "Installing updates is only supported on Windows.");
#endif
  });
  box->open();
}

/////////////////////////////////////////////////////////////////////////////////////////
QString SystemComponent::newestReleaseUrl(const QByteArray& json, const QString& repository)
{
  // GitHub lists releases newest first. Skip drafts and anything whose page isn't on
  // this repository's release pages: the URL ends up as a link the user can open.
  const QString expectedPrefix = "https://github.com/" + repository + "/releases/tag/";
  const QJsonArray releases = QJsonDocument::fromJson(json).array();
  for (const QJsonValue& value : releases)
  {
    const QJsonObject release = value.toObject();
    if (release["draft"].toBool())
      continue;
    const QString url = release["html_url"].toString();
    if (url.startsWith(expectedPrefix, Qt::CaseInsensitive) && url.size() > expectedPrefix.size())
      return url;
  }
  return QString();
}

/////////////////////////////////////////////////////////////////////////////////////////
#define BASESTR "protocols=shoutcast,http-video;videoDecoders=h264{profile:high&resolution:2160&level:52};audioDecoders=mp3,aac,dts{bitrate:800000&channels:%1},ac3{bitrate:800000&channels:%2}"

/////////////////////////////////////////////////////////////////////////////////////////
QString SystemComponent::getCapabilitiesString()
{
  auto capstring = QString(BASESTR);
  auto channels = SettingsComponent::Get().value(SETTINGS_SECTION_AUDIO, "channels").toString();
  auto dtsenabled = SettingsComponent::Get().value(SETTINGS_SECTION_AUDIO, "passthrough.dts").toBool();
  auto ac3enabled = SettingsComponent::Get().value(SETTINGS_SECTION_AUDIO, "passthrough.ac3").toBool();

  // Assume that auto means that we want to select multi-channel tracks by default.
  // So really only disable it when 2.0 is selected.
  //
  int ac3channels = 2;
  int dtschannels = 2;

  if (channels != "2.0")
    dtschannels = ac3channels = 8;
  else if (dtsenabled)
    dtschannels = 8;
  else if (ac3enabled)
    ac3channels = 8;

  return capstring.arg(dtschannels).arg(ac3channels);
}
