#include "Utils.h"
#include <QtGlobal>
#include <QStandardPaths>
#include <QCoreApplication>
#include <QDir>
#include <QProcess>
#include <QHostInfo>
#include <QJsonDocument>
#include <QVariant>
#include <qnetworkinterface.h>
#include <QUuid>
#include <QFile>
#include <QSaveFile>
#include <QDebug>
#include <QRegularExpression>

#include <mutex>

#include "settings/SettingsComponent.h"
#include "settings/SettingsSection.h"

QList<QChar> httpSeparators = { '(', ')', '<', '>', '@', ',', ';', ':', '\\', '\"', '/', '[', ']', '?', '=', '{', '}', '\'' };

QUrl Utils::playbackServerBaseUrl(const QUrl& streamUrl, const QUrl& serverUrl)
{
  const auto scheme = streamUrl.scheme();
  if (!streamUrl.isValid() || streamUrl.host().isEmpty() || (scheme != "http" && scheme != "https"))
    return {};

  QUrl base = streamUrl.adjusted(QUrl::RemovePath | QUrl::RemoveQuery | QUrl::RemoveFragment | QUrl::RemoveUserInfo);
  const int defaultPort = scheme == "https" ? 443 : 80;
  // The server path is useful only when it belongs to the stream's origin.
  if (serverUrl.isValid() && serverUrl.scheme() == scheme && serverUrl.host() == streamUrl.host() &&
      serverUrl.port(defaultPort) == streamUrl.port(defaultPort))
  {
    base.setPath(serverUrl.path(QUrl::FullyEncoded), QUrl::TolerantMode);
  }
  return base;
}

QUrl Utils::jellyfinApiUrl(const QUrl& serverBaseUrl, const QString& apiPath)
{
  if (serverBaseUrl.isEmpty())
    return {};

  QUrl url = serverBaseUrl;
  QString prefix = url.path(QUrl::FullyEncoded);
  while (prefix.endsWith('/'))
    prefix.chop(1);
  url.setPath(prefix + apiPath, QUrl::TolerantMode);
  return url;
}

/////////////////////////////////////////////////////////////////////////////////////////
QString Utils::ComputerName()
{
  static std::once_flag flag;
  static QString name;
  std::call_once(flag, [](){
#ifdef Q_OS_MAC
    name = OSXUtils::ComputerName();
#else
    name = QHostInfo::localHostName();
#endif
  });
  return name;
}

/////////////////////////////////////////////////////////////////////////////////////////
QJsonDocument Utils::OpenJsonDocument(const QString& path, QJsonParseError* err)
{
  QFile fp(path);
  QByteArray fdata;
  QRegularExpression commentMatch("^\\s*//");

  if (fp.open(QFile::ReadOnly))
  {
    while(true)
    {
      QByteArray row = fp.readLine();

      if (row.isEmpty())
        break;

      // filter all comments
      if (commentMatch.match(row).hasMatch())
        continue;

      fdata.append(row);
    }

    fp.close();
  }

  return QJsonDocument::fromJson(fdata, err);
}

/////////////////////////////////////////////////////////////////////////////////////////
Platform Utils::CurrentPlatform()
{
#if defined(Q_OS_MAC)
  return PLATFORM_OSX;
#elif defined(KONVERGO_OPENELEC)
  #ifdef TARGET_RPI
    return PLATFORM_OE_RPI;
  #else
    return PLATFORM_OE_X86;
  #endif
#elif defined(Q_OS_LINUX)
  return PLATFORM_LINUX;
#elif defined(Q_OS_WIN32)
  return PLATFORM_WINDOWS;
#elif defined(Q_OS_FREEBSD)
  return PLATFORM_FREEBSD;
#else
  return PLATFORM_UNKNOWN;
#endif
}

