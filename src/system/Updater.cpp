#include "Updater.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>

namespace
{
// Largest installer accepted, and largest checksum file.
constexpr qint64 MaxInstallerBytes = 1024LL * 1024 * 1024;
constexpr qint64 MaxSumsBytes = 64 * 1024;

struct ParsedVersion
{
  QList<qint64> numbers;
  QString suffix;
};

std::optional<ParsedVersion> parseVersion(const QString& text)
{
  // The suffix may itself contain hyphens: fork builds were "2.1.0-pre2-fork.3".
  static const QRegularExpression re(QStringLiteral("^v?(\\d+(?:\\.\\d+)*)(?:-([0-9A-Za-z.-]+))?$"));
  const QRegularExpressionMatch m = re.match(text.trimmed());
  if (!m.hasMatch())
    return std::nullopt;
  ParsedVersion v;
  for (const QString& part : m.captured(1).split('.'))
  {
    bool ok = false;
    v.numbers.append(part.toLongLong(&ok));
    if (!ok)
      return std::nullopt;
  }
  v.suffix = m.captured(2);
  return v;
}

// Compares suffixes the way JavaScript's localeCompare(..., {numeric: true})
// does for these strings: runs of digits as numbers, the rest ignoring case.
int compareSuffix(const QString& a, const QString& b)
{
  static const QRegularExpression chunk(QStringLiteral("\\d+|\\D+"));
  auto ia = chunk.globalMatch(a);
  auto ib = chunk.globalMatch(b);
  while (ia.hasNext() && ib.hasNext())
  {
    const QString ca = ia.next().captured(0);
    const QString cb = ib.next().captured(0);
    const bool da = ca.at(0).isDigit();
    const bool db = cb.at(0).isDigit();
    int d = 0;
    if (da && db)
    {
      const qint64 na = ca.toLongLong();
      const qint64 nb = cb.toLongLong();
      d = na < nb ? -1 : (na > nb ? 1 : 0);
    }
    else
    {
      d = QString::compare(ca, cb, Qt::CaseInsensitive);
    }
    if (d != 0)
      return d < 0 ? -1 : 1;
  }
  if (ia.hasNext())
    return 1;
  if (ib.hasNext())
    return -1;
  return 0;
}
}

///////////////////////////////////////////////////////////////////////////////////////////////////
Updater::Updater(QNetworkAccessManager* networkManager, const Config& config, QObject* parent)
  : QObject(parent), m_networkManager(networkManager), m_config(config)
{
  m_stallTimer.setSingleShot(true);
  m_stallTimer.setInterval(m_config.stallTimeoutMs);
  connect(&m_stallTimer, &QTimer::timeout, this, [this]() {
    if (m_downloadReply)
    {
      m_downloadReply->setProperty("stalled", true);
      m_downloadReply->abort();
    }
  });
}

///////////////////////////////////////////////////////////////////////////////////////////////////
std::optional<int> Updater::compareVersions(const QString& a, const QString& b)
{
  const auto pa = parseVersion(a);
  const auto pb = parseVersion(b);
  if (!pa || !pb)
    return std::nullopt;
  const int n = qMax(pa->numbers.size(), pb->numbers.size());
  for (int i = 0; i < n; ++i)
  {
    const qint64 x = pa->numbers.value(i, 0);
    const qint64 y = pb->numbers.value(i, 0);
    if (x != y)
      return x < y ? -1 : 1;
  }
  if (pa->suffix == pb->suffix)
    return 0;
  if (pa->suffix.isEmpty())
    return 1;
  if (pb->suffix.isEmpty())
    return -1;
  return compareSuffix(pa->suffix, pb->suffix);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
QString Updater::installerAssetName(const QString& version)
{
  return QStringLiteral("JellyfinDesktop-%1-x64.exe").arg(version);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
std::optional<Updater::Release> Updater::newestRelease(const QByteArray& json, const QString& pagePrefix,
                                                       const QString& downloadPrefix)
{
  // GitHub lists releases newest first. Skip drafts and anything whose page
  // isn't on this repository's release pages: the URL becomes a link the user
  // can open.
  const QJsonArray releases = QJsonDocument::fromJson(json).array();
  for (const QJsonValue& value : releases)
  {
    const QJsonObject release = value.toObject();
    if (release["draft"].toBool())
      continue;
    const QString url = release["html_url"].toString();
    if (!url.startsWith(pagePrefix, Qt::CaseInsensitive) || url.size() <= pagePrefix.size())
      continue;

    Release result;
    result.pageUrl = url;
    const QString tag = url.mid(pagePrefix.size());
    result.version = tag.startsWith('v') ? tag.mid(1) : tag;
    if (!parseVersion(result.version))
      return std::nullopt;

    // Assets are taken only from this release's own download folder.
    const QString assetPrefix = downloadPrefix + tag + "/";
    result.installerName = installerAssetName(result.version);
    for (const QJsonValue& assetValue : release["assets"].toArray())
    {
      const QJsonObject asset = assetValue.toObject();
      const QString name = asset["name"].toString();
      const QString download = asset["browser_download_url"].toString();
      if (download != assetPrefix + name)
        continue;
      if (name == result.installerName)
        result.installerUrl = QUrl(download);
      else if (name == QLatin1String("SHA256SUMS.txt"))
        result.sumsUrl = QUrl(download);
    }
    return result;
  }
  return std::nullopt;
}

///////////////////////////////////////////////////////////////////////////////////////////////////
QString Updater::sha256For(const QByteArray& sums, const QString& fileName)
{
  static const QRegularExpression line(QStringLiteral("^([0-9A-Fa-f]{64}) [ *](.+)$"));
  for (QByteArray raw : sums.split('\n'))
  {
    const QString text = QString::fromUtf8(raw).trimmed();
    const QRegularExpressionMatch m = line.match(text);
    if (m.hasMatch() && m.captured(2) == fileName)
      return m.captured(1).toLower();
  }
  return QString();
}

///////////////////////////////////////////////////////////////////////////////////////////////////
QString Updater::installerArguments(const QString& appDir, bool perUser, const QString& logPath)
{
  // /SILENT shows Inno's progress window but asks nothing. /SUPPRESSMSGBOXES
  // answers the installer's own questions with their default. /RELAUNCH=1
  // makes the installer start the app again when it is done (see the [Run]
  // section of bundle/win/JellyfinDesktop.iss.in). The mode and folder are
  // those of the current install, so the upgrade replaces it in place.
  // Always Windows paths: the arguments are for the Windows installer.
  QString dir = QString(appDir).replace('/', '\\');
  while (dir.endsWith('\\') && dir.size() > 3)
    dir.chop(1);
  QStringList args = {
    QStringLiteral("/SILENT"),
    QStringLiteral("/SUPPRESSMSGBOXES"),
    QStringLiteral("/NORESTART"),
    QStringLiteral("/CLOSEAPPLICATIONS"),
    perUser ? QStringLiteral("/CURRENTUSER") : QStringLiteral("/ALLUSERS"),
    QStringLiteral("/DIR=\"%1\"").arg(dir),
    QStringLiteral("/RELAUNCH=1"),
  };
  if (!logPath.isEmpty())
    args << QStringLiteral("/LOG=\"%1\"").arg(QString(logPath).replace('/', '\\'));
  return args.join(' ');
}

///////////////////////////////////////////////////////////////////////////////////////////////////
bool Updater::fileHasSha256(const QString& path, const QString& sha256)
{
  QFile file(path);
  if (sha256.isEmpty() || !file.open(QIODevice::ReadOnly))
    return false;
  QCryptographicHash hash(QCryptographicHash::Sha256);
  if (!hash.addData(&file))
    return false;
  return QString::fromLatin1(hash.result().toHex()) == sha256.toLower();
}

///////////////////////////////////////////////////////////////////////////////////////////////////
bool Updater::isNewer() const
{
  if (!m_release)
    return false;
  const auto cmp = compareVersions(m_release->version, m_config.currentVersion);
  return cmp && *cmp > 0;
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void Updater::check()
{
  if (m_checkReply)
    return;
  QNetworkRequest req(m_config.apiUrl);
  req.setHeader(QNetworkRequest::UserAgentHeader, m_config.userAgent);
  req.setRawHeader("Accept", "application/vnd.github+json");
  req.setTransferTimeout(m_config.requestTimeoutMs);
  m_checkReply = m_networkManager->get(req);
  connect(m_checkReply, &QNetworkReply::finished, this, &Updater::onCheckFinished);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void Updater::onCheckFinished()
{
  QNetworkReply* reply = m_checkReply;
  m_checkReply = nullptr;
  if (!reply)
    return;
  reply->deleteLater();

  if (reply->error() != QNetworkReply::NoError)
  {
    emit checked(CheckStatus::Failed, reply->errorString());
    return;
  }
  auto release = newestRelease(reply->readAll(), m_config.pagePrefix, m_config.downloadPrefix);
  if (!release)
  {
    emit checked(CheckStatus::Failed, QStringLiteral("no published release found"));
    return;
  }
  m_release = release;
  emit checked(isNewer() ? CheckStatus::Available : CheckStatus::UpToDate, QString());
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void Updater::download()
{
  if (isDownloading())
    return;
  if (!isNewer())
  {
    emit failed(QStringLiteral("There is no newer release to install."));
    return;
  }
  if (!m_release->installerUrl.isValid() || !m_release->sumsUrl.isValid())
  {
    emit failed(QStringLiteral("This release has no Windows installer with checksums."));
    return;
  }

  m_cancelled = false;
  m_expectedSha256.clear();
  emit stateChanged(QStringLiteral("downloading"));

  QNetworkRequest req(m_release->sumsUrl);
  req.setHeader(QNetworkRequest::UserAgentHeader, m_config.userAgent);
  req.setTransferTimeout(m_config.requestTimeoutMs);
  m_sumsReply = m_networkManager->get(req);
  connect(m_sumsReply, &QNetworkReply::finished, this, &Updater::onSumsFinished);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void Updater::onSumsFinished()
{
  QNetworkReply* reply = m_sumsReply;
  m_sumsReply = nullptr;
  if (!reply)
    return;
  reply->deleteLater();

  if (m_cancelled)
    return;
  if (reply->error() != QNetworkReply::NoError)
  {
    fail(QStringLiteral("Could not download the checksums: %1").arg(reply->errorString()));
    return;
  }
  const QByteArray sums = reply->read(MaxSumsBytes);
  m_expectedSha256 = sha256For(sums, m_release->installerName);
  if (m_expectedSha256.isEmpty())
  {
    fail(QStringLiteral("The release's checksums do not list %1.").arg(m_release->installerName));
    return;
  }

  // Reuse an installer downloaded earlier, if it is intact.
  const QString path = QDir(m_config.downloadDir).filePath(m_release->installerName);
  if (fileHasSha256(path, m_expectedSha256))
  {
    emit stateChanged(QStringLiteral("downloaded"));
    emit downloaded(path, m_expectedSha256);
    return;
  }
  startInstallerDownload();
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void Updater::startInstallerDownload()
{
  // Only one installer is kept: remove older downloads first.
  QDir dir(m_config.downloadDir);
  if (dir.exists())
    dir.removeRecursively();
  if (!QDir().mkpath(m_config.downloadDir))
  {
    fail(QStringLiteral("Could not create the download folder."));
    return;
  }

  m_file.setFileName(dir.filePath(m_release->installerName + ".part"));
  if (!m_file.open(QIODevice::WriteOnly | QIODevice::Truncate))
  {
    fail(QStringLiteral("Could not write the download: %1").arg(m_file.errorString()));
    return;
  }
  m_hash.reset();

  QNetworkRequest req(m_release->installerUrl);
  req.setHeader(QNetworkRequest::UserAgentHeader, m_config.userAgent);
  m_downloadReply = m_networkManager->get(req);
  connect(m_downloadReply, &QNetworkReply::readyRead, this, &Updater::onInstallerReadyRead);
  connect(m_downloadReply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
    m_stallTimer.start();
    emit progress(received, total);
  });
  connect(m_downloadReply, &QNetworkReply::finished, this, &Updater::onInstallerFinished);
  m_stallTimer.start();
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void Updater::onInstallerReadyRead()
{
  if (m_downloadReply)
    appendData(m_downloadReply);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void Updater::appendData(QNetworkReply* reply)
{
  if (!m_file.isOpen())
    return;
  const QByteArray data = reply->readAll();
  if (data.isEmpty())
    return;
  if (m_file.size() + data.size() > MaxInstallerBytes)
  {
    reply->setProperty("tooLarge", true);
    reply->abort();
    return;
  }
  m_hash.addData(data);
  if (m_file.write(data) != data.size())
  {
    reply->setProperty("writeFailed", true);
    reply->abort();
  }
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void Updater::onInstallerFinished()
{
  QNetworkReply* reply = m_downloadReply;
  m_downloadReply = nullptr;
  m_stallTimer.stop();
  if (!reply)
    return;
  reply->deleteLater();

  if (reply->error() == QNetworkReply::NoError)
    appendData(reply);  // anything still buffered

  const QString partPath = m_file.fileName();
  m_file.close();

  if (m_cancelled)
  {
    QFile::remove(partPath);
    return;
  }
  if (reply->property("writeFailed").toBool())
    return fail(QStringLiteral("Could not write the download: %1").arg(m_file.errorString()));
  if (reply->property("tooLarge").toBool())
    return fail(QStringLiteral("The download is larger than an installer can be."));
  if (reply->property("stalled").toBool())
    return fail(QStringLiteral("The download stopped receiving data."));
  if (reply->error() != QNetworkReply::NoError)
    return fail(QStringLiteral("The download failed: %1").arg(reply->errorString()));

  emit stateChanged(QStringLiteral("verifying"));
  const QString actual = QString::fromLatin1(m_hash.result().toHex());
  if (actual != m_expectedSha256)
  {
    QFile::remove(partPath);
    return fail(QStringLiteral("The download does not match the release's checksum. It was deleted."));
  }

  const QString finalPath = QDir(m_config.downloadDir).filePath(m_release->installerName);
  QFile::remove(finalPath);
  if (!QFile::rename(partPath, finalPath))
  {
    QFile::remove(partPath);
    return fail(QStringLiteral("Could not save the download."));
  }
  emit stateChanged(QStringLiteral("downloaded"));
  emit downloaded(finalPath, m_expectedSha256);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void Updater::cancelDownload()
{
  if (!isDownloading())
    return;
  m_cancelled = true;
  if (m_sumsReply)
    m_sumsReply->abort();
  if (m_downloadReply)
    m_downloadReply->abort();
  emit stateChanged(QStringLiteral("cancelled"));
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void Updater::fail(const QString& message)
{
  // Never leave a partial download behind.
  if (m_file.isOpen())
    m_file.close();
  if (m_file.fileName().endsWith(QLatin1String(".part")))
    QFile::remove(m_file.fileName());
  emit stateChanged(QStringLiteral("failed"));
  emit failed(message);
}
