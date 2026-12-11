#ifndef __SYSTEM_COMPONENT_H__
#define __SYSTEM_COMPONENT_H__

#include "ComponentManager.h"
#include <QTimer>
#include <QElapsedTimer>
#include <QNetworkReply>
#include <QNetworkAccessManager>
#include <QJSValue>
#include "utils/Utils.h"
#include "Paths.h"
#include "Names.h"

class Updater;

// System modifiers
#define SYSTEM_MODIFIER_OPENELEC "OpenELEC"

// Network timeouts (milliseconds)
constexpr int NETWORK_REQUEST_TIMEOUT_MS = 30000;
constexpr int CONNECTIVITY_RETRY_INTERVAL_MS = 5000;
constexpr int CONNECTIVITY_TIMEOUT_MS = 60000;

class SystemComponent : public ComponentBase
{
  Q_OBJECT
  DEFINE_SINGLETON(SystemComponent);

public:
  Q_PROPERTY(bool isMacos READ platformIsMac CONSTANT)
  Q_PROPERTY(bool isWindows READ platformIsWindows CONSTANT)
  Q_PROPERTY(bool isLinux READ platformIsLinux CONSTANT)
  Q_PROPERTY(bool isFreeBSD READ platformIsFreeBSD CONSTANT)
  Q_PROPERTY(qreal scale MEMBER m_scale CONSTANT)

  bool componentExport() override { return true; }
  const char* componentName() override { return "system"; }
  bool componentInitialize() override;
  void componentPostInitialize() override;

  Q_INVOKABLE QVariantMap systemInformation() const;
  Q_INVOKABLE void exit();
  Q_INVOKABLE static void restart();

  Q_INVOKABLE void jsLog(int level, QString text);

  Q_INVOKABLE void checkServerConnectivity(QString url);
  Q_INVOKABLE void cancelServerConnectivity();
  Q_SIGNAL void serverConnectivityResult(QString url, bool success, QString result);

  static QString extractBaseUrl(const QString& url);
  void resolveUrl(const QString& url, std::function<void(const QString&, const QString&)> callback);
  void handleConnectivityFailure(const QString& url, const QString& error);

  Q_INVOKABLE QString getUserAgent();

  // Native only: not invokable, so pages in the view can't read local paths and LAN addresses.
  QString debugInformation();

  QStringList networkAddresses() const;

  Q_INVOKABLE void openExternalUrl(const QString& url);
  // Only http(s) links with a host, and mailto:, may be handed to the desktop.
  static bool isAllowedExternalUrl(const QString& url);

  // Page URL of the newest non-draft release in a GitHub releases API response, or empty.
  static QString newestReleaseUrl(const QByteArray& json, const QString& repository);

  Q_INVOKABLE QString getNativeShellScript();

  // Startup check: honours the Check For Updates setting and asks GitHub once
  // per run; announces a newer release with updateInfoEmitted().
  Q_INVOKABLE void checkForUpdates();

  // The settings page's Updates section. checkForUpdatesNow() asks GitHub
  // again (also when the startup check is turned off). installUpdate()
  // downloads and verifies the newest release's installer and, once the user
  // agrees in a native dialog, runs it; where the app cannot update itself
  // (portable, Linux, macOS) it opens the release page instead. The page can
  // only act on the newest release; it never passes a URL.
  Q_INVOKABLE void checkForUpdatesNow();
  Q_INVOKABLE QVariantMap updateStatus();
  Q_INVOKABLE void installUpdate();
  Q_INVOKABLE void cancelUpdate();
  Q_SIGNAL void updateStatusChanged(QVariantMap status);
  Q_SIGNAL void updateDownloadProgress(double received, double total);

  // Inno Setup AppId of the Windows installer (MyAppGUID in
  // bundle/win/JellyfinDesktop.iss.in): its uninstall entry tells where and
  // for whom the app is installed.
  static const char* const InnoAppId;

  // called by the web-client when everything is properly inited
  Q_INVOKABLE void hello(const QString& version);

  Q_INVOKABLE QString getCapabilitiesString();
  Q_SIGNAL void capabilitiesChanged(const QString& capabilities);
  Q_SIGNAL void userInfoChanged();

  Q_SIGNAL void updateInfoEmitted(QString url);

  // possible os types type enum
  enum PlatformType
  {
    platformTypeUnknown,
    platformTypeOsx,
    platformTypeWindows,
    platformTypeLinux,
    platformTypeOpenELEC,
    platformTypeFreeBSD
  };

  // possible values for target types
  enum PlatformArch
  {
    platformArchUnknown,
    platformArchX86_32,
    platformArchX86_64,
    platformArchRpi2
  };

  inline PlatformType getPlatformType() { return m_platformType; }
  inline PlatformArch getPlatformArch() { return m_platformArch; }

  QString getPlatformTypeString() const;
  QString getPlatformArchString() const;

  inline bool isOpenELEC() const { return m_platformType == platformTypeOpenELEC; }
  bool isWebClientConnected() const { return !m_webClientVersion.isEmpty(); }

  inline QString authenticationToken() { return m_authenticationToken; }

  void updateScale(qreal scale);

  QSslConfiguration getSSLConfiguration();

private Q_SLOTS:
  void onUpdateChecked(int status, const QString& message);

signals:
  void hostMessage(const QString& message);
  void settingsMessage(const QString& setting, const QString& value);
  void scaleChanged(qreal scale);

private:
  explicit SystemComponent(QObject* parent = nullptr);
  void runUserScript(QString script);
  void crashApp();
  static QMap<QString, QString> networkInterfaces();

  bool platformIsWindows() const { return m_platformType == platformTypeWindows; }
  bool platformIsMac() const { return m_platformType == platformTypeOsx; }
  bool platformIsLinux() const { return m_platformType == platformTypeLinux; }
  bool platformIsFreeBSD() const { return m_platformType == platformTypeFreeBSD; }

  void setReplyTimeout(QNetworkReply* reply, int ms);

  QNetworkAccessManager* m_networkManager;
  // Update check and self-update. The startup check runs once per run: the
  // page asks on every load, and the GitHub API allows 60 unauthenticated
  // requests an hour. Later pages get the cached answer.
  Updater* m_updater = nullptr;
  bool m_announceUpdate = false;
  bool m_confirmingUpdate = false;
  QString m_updateState = QStringLiteral("idle");
  QString m_updateMessage;
  QString m_downloadedInstaller;
  QString m_downloadedSha256;
  void setUpdateState(const QString& state, const QString& message = QString());
  bool canSelfUpdate(QString* appDir = nullptr, bool* perUser = nullptr) const;
  void confirmAndRunInstaller();
  PlatformType m_platformType;
  PlatformArch m_platformArch;
  bool m_doLogMessages;
  QString m_authenticationToken;
  QString m_webClientVersion;
  qreal m_scale;
  QNetworkReply* m_connectivityCheckReply;
  QNetworkReply* m_resolveUrlReply;
  QTimer* m_connectivityRetryTimer;
  QString m_pendingConnectivityUrl;
  QElapsedTimer m_connectivityDeadline;

};

#endif
