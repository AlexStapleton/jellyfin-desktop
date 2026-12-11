#ifndef UPDATER_H
#define UPDATER_H

#include <QCryptographicHash>
#include <QFile>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QUrl>
#include <optional>

class QNetworkAccessManager;
class QNetworkReply;

// Finds the newest release of this fork on GitHub and, where the app can
// update itself (an installed Windows build), downloads its installer and
// checks it against the release's SHA256SUMS.txt. Running the installer is up
// to the caller (SystemComponent asks the user first).
//
// The page can only start a check or a download of the newest release; it
// never supplies a URL. Asset URLs from the API answer are used only when they
// are under the repository's release download address.
class Updater : public QObject
{
  Q_OBJECT
public:
  struct Release
  {
    QString version;      // "2.2.1" (the tag without its "v")
    QString pageUrl;      // https://github.com/<repo>/releases/tag/v2.2.1
    QString installerName;
    QUrl installerUrl;    // empty when the release has no Windows installer
    QUrl sumsUrl;         // empty when the release has no SHA256SUMS.txt
  };

  struct Config
  {
    QUrl apiUrl;            // .../repos/<repo>/releases?per_page=10
    QString pagePrefix;     // https://github.com/<repo>/releases/tag/
    QString downloadPrefix; // https://github.com/<repo>/releases/download/
    QString currentVersion; // this build, e.g. "2.2.1" or "2.2.1-rc.1"
    QString downloadDir;    // where installers are saved
    QString userAgent;
    int requestTimeoutMs = 30000;  // for the API and checksum requests
    int stallTimeoutMs = 60000;    // a download that receives nothing this long fails
  };

  Updater(QNetworkAccessManager* networkManager, const Config& config, QObject* parent = nullptr);

  // > 0 when a is newer than b, < 0 when older, 0 when equal; nullopt when
  // either is not a version. Same rules as native/updatePlugin.js: numbers
  // compare numerically, a suffix ranks below the plain version, and suffixes
  // compare with numbers inside them read as numbers ("-fork.10" > "-fork.9").
  static std::optional<int> compareVersions(const QString& a, const QString& b);

  // The newest non-draft release in a GitHub "list releases" answer.
  static std::optional<Release> newestRelease(const QByteArray& json, const QString& pagePrefix,
                                              const QString& downloadPrefix);

  static QString installerAssetName(const QString& version);

  // The lowercase hex SHA-256 listed for fileName in a sha256sum-style file
  // ("<hash>  <name>" or "<hash> *<name>"), or empty.
  static QString sha256For(const QByteArray& sums, const QString& fileName);

  // Inno Setup arguments for an unattended upgrade of the install in appDir.
  static QString installerArguments(const QString& appDir, bool perUser, const QString& logPath);

  enum class CheckStatus { Available, UpToDate, Failed };
  Q_ENUM(CheckStatus)

  void check();
  bool isChecking() const { return m_checkReply != nullptr; }
  const std::optional<Release>& release() const { return m_release; }
  bool isNewer() const;

  // Downloads and verifies the installer of release(). Emits downloaded() or
  // failed(). Does nothing while a download is running.
  void download();
  void cancelDownload();
  bool isDownloading() const { return m_downloadReply != nullptr || m_sumsReply != nullptr; }

  // Re-hashes a downloaded installer before it is run.
  static bool fileHasSha256(const QString& path, const QString& sha256);

Q_SIGNALS:
  void checked(Updater::CheckStatus status, const QString& message);
  void progress(qint64 received, qint64 total);
  void stateChanged(const QString& state);
  void downloaded(const QString& path, const QString& sha256);
  void failed(const QString& message);

private:
  void onCheckFinished();
  void onSumsFinished();
  void startInstallerDownload();
  void onInstallerReadyRead();
  void onInstallerFinished();
  void fail(const QString& message);
  void appendData(QNetworkReply* reply);

  QNetworkAccessManager* m_networkManager;
  Config m_config;
  std::optional<Release> m_release;

  QPointer<QNetworkReply> m_checkReply;
  QPointer<QNetworkReply> m_sumsReply;
  QPointer<QNetworkReply> m_downloadReply;
  QString m_expectedSha256;
  QFile m_file;
  QCryptographicHash m_hash{QCryptographicHash::Sha256};
  QTimer m_stallTimer;
  bool m_cancelled = false;
};

#endif // UPDATER_H
