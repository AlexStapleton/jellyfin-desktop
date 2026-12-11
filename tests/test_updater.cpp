// Tests for Updater: version order, reading the GitHub releases answer and
// SHA256SUMS.txt, the installer arguments, and the download-and-verify flow
// against a local HTTP server.
#include <QtTest>
#include <QCryptographicHash>
#include <QNetworkAccessManager>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include "system/SystemComponent.h"
#include "system/Updater.h"

namespace
{
// Serves fixed paths with HTTP/1.1, one request per connection, and counts them.
class TinyHttpServer : public QObject
{
public:
  QTcpServer server;
  QMap<QString, QByteArray> routes;
  QMap<QString, int> hits;

  TinyHttpServer()
  {
    server.listen(QHostAddress::LocalHost);
    connect(&server, &QTcpServer::newConnection, this, [this]() {
      while (QTcpSocket* socket = server.nextPendingConnection())
      {
        connect(socket, &QTcpSocket::readyRead, socket, [this, socket]() {
          const QByteArray request = socket->readAll();
          const QList<QByteArray> parts = request.split(' ');
          const QString path = parts.size() > 1 ? QString::fromLatin1(parts[1]) : QString();
          hits[path]++;
          QByteArray response;
          if (routes.contains(path))
          {
            const QByteArray& body = routes[path];
            response = "HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(body.size()) +
                       "\r\nConnection: close\r\n\r\n" + body;
          }
          else
          {
            response = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
          }
          socket->write(response);
          socket->disconnectFromHost();
        });
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
      }
    });
  }

  QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(server.serverPort()); }
};

QByteArray releasesJson(const QString& base, const QString& tag, bool withSums = true)
{
  const QString dl = base + "/dl/" + tag + "/";
  const QString version = tag.mid(1);
  QJsonArray assets = {
    QJsonObject{{"name", "JellyfinDesktop-" + version + "-x64.exe"},
                {"browser_download_url", dl + "JellyfinDesktop-" + version + "-x64.exe"}},
  };
  if (withSums)
    assets.append(QJsonObject{{"name", "SHA256SUMS.txt"}, {"browser_download_url", dl + "SHA256SUMS.txt"}});
  return QJsonDocument(QJsonArray{QJsonObject{
    {"draft", false}, {"html_url", base + "/tag/" + tag}, {"assets", assets}}}).toJson();
}
}

class TestUpdater : public QObject
{
  Q_OBJECT

private:
  Updater* makeUpdater(QNetworkAccessManager* nam, const TinyHttpServer& http, const QString& current,
                       const QString& dir)
  {
    Updater::Config config;
    config.apiUrl = QUrl(http.base() + "/api");
    config.pagePrefix = http.base() + "/tag/";
    config.downloadPrefix = http.base() + "/dl/";
    config.currentVersion = current;
    config.downloadDir = dir;
    config.userAgent = "test";
    return new Updater(nam, config, this);
  }

  // Serves release v2.3.0 with an installer body and a SHA256SUMS.txt.
  void serveRelease(TinyHttpServer& http, const QByteArray& installer, const QByteArray& listedHash)
  {
    http.routes["/api"] = releasesJson(http.base(), "v2.3.0");
    http.routes["/dl/v2.3.0/JellyfinDesktop-2.3.0-x64.exe"] = installer;
    http.routes["/dl/v2.3.0/SHA256SUMS.txt"] =
      "0000000000000000000000000000000000000000000000000000000000000000  Jellyfin-Cast-Probe.exe\n" +
      listedHash + "  JellyfinDesktop-2.3.0-x64.exe\n";
  }

  static QByteArray sha256(const QByteArray& data)
  {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex();
  }

  bool checkNow(Updater* updater)
  {
    QSignalSpy spy(updater, &Updater::checked);
    updater->check();
    return spy.wait(5000);
  }

private slots:
  void compareVersions_data()
  {
    QTest::addColumn<QString>("a");
    QTest::addColumn<QString>("b");
    QTest::addColumn<int>("expected");  // sign; 99 = not comparable

    QTest::newRow("patch") << "2.2.1" << "2.2.0" << 1;
    QTest::newRow("equal") << "2.2.1" << "v2.2.1" << 0;
    QTest::newRow("minor numeric") << "2.10.0" << "2.9.0" << 1;
    QTest::newRow("missing part") << "2.2" << "2.2.0" << 0;
    QTest::newRow("release above suffix") << "2.2.0" << "2.2.0-rc.1" << 1;
    QTest::newRow("fork builds") << "2.2.0" << "2.1.0-pre2-fork.5" << 1;
    QTest::newRow("suffix numbers") << "2.1.0-pre2-fork.10" << "2.1.0-pre2-fork.9" << 1;
    QTest::newRow("rc order") << "2.3.0-rc.1" << "2.3.0-rc.2" << -1;
    QTest::newRow("older") << "2.1.0-pre2-fork.5" << "2.2.1" << -1;
    QTest::newRow("not a version") << "latest" << "2.2.1" << 99;
    QTest::newRow("empty") << "" << "2.2.1" << 99;
  }

  void compareVersions()
  {
    QFETCH(QString, a);
    QFETCH(QString, b);
    QFETCH(int, expected);
    const auto result = Updater::compareVersions(a, b);
    if (expected == 99)
    {
      QVERIFY(!result.has_value());
      return;
    }
    QVERIFY(result.has_value());
    QCOMPARE((*result > 0) - (*result < 0), expected);
    const auto reverse = Updater::compareVersions(b, a);
    QCOMPARE((*reverse > 0) - (*reverse < 0), -expected);
  }

  void newestRelease()
  {
    const QString page = "https://github.com/o/r/releases/tag/";
    const QString dl = "https://github.com/o/r/releases/download/";
    auto asset = [](const QString& name, const QString& url) {
      return QJsonObject{{"name", name}, {"browser_download_url", url}};
    };
    auto releaseObject = [](const QString& url, const QJsonArray& assets, bool draft = false) {
      return QJsonObject{{"draft", draft}, {"html_url", url}, {"assets", assets}};
    };
    auto toJson = [](const QJsonArray& releases) { return QJsonDocument(releases).toJson(); };

    const QByteArray json = toJson({
      releaseObject(page + "v9.0.0", {}, true),
      releaseObject(page + "v2.3.0", {
        asset("JellyfinDesktop-2.3.0-x64.exe", "https://evil.example/JellyfinDesktop-2.3.0-x64.exe"),
        asset("SHA256SUMS.txt", dl + "v2.3.0/SHA256SUMS.txt"),
        asset("JellyfinDesktop-2.3.0-x64.exe", dl + "v2.2.0/JellyfinDesktop-2.3.0-x64.exe"),
      }),
    });
    auto release = Updater::newestRelease(json, page, dl);
    QVERIFY(release);
    QCOMPARE(release->version, QString("2.3.0"));
    QCOMPARE(release->pageUrl, QString(page + "v2.3.0"));
    QCOMPARE(release->installerName, QString("JellyfinDesktop-2.3.0-x64.exe"));
    QVERIFY2(!release->installerUrl.isValid(), "an installer outside the release's own folder is ignored");
    QCOMPARE(release->sumsUrl, QUrl(dl + "v2.3.0/SHA256SUMS.txt"));

    const QByteArray good = toJson({releaseObject(page + "v2.3.0", {
      asset("JellyfinDesktop-2.3.0-x64.exe", dl + "v2.3.0/JellyfinDesktop-2.3.0-x64.exe")})});
    release = Updater::newestRelease(good, page, dl);
    QVERIFY(release);
    QCOMPARE(release->installerUrl, QUrl(dl + "v2.3.0/JellyfinDesktop-2.3.0-x64.exe"));

    QVERIFY(!Updater::newestRelease(toJson({releaseObject("https://github.com/other/r/releases/tag/v3.0.0", {})}),
                                    page, dl));
    QVERIFY(!Updater::newestRelease(toJson({releaseObject(page + "nightly", {})}), page, dl));
    QVERIFY(!Updater::newestRelease("[]", page, dl));
    QVERIFY(!Updater::newestRelease("not json", page, dl));
  }

  void sha256For()
  {
    const QByteArray hash = "ABCDEF0123456789abcdef0123456789abcdef0123456789abcdef0123456789";
    const QByteArray sums = "# comment\n"
                            "1111111111111111111111111111111111111111111111111111111111111111  other.exe\r\n" +
                            hash + " *JellyfinDesktop-2.3.0-x64.exe\r\n"
                            "short  JellyfinDesktop-2.3.1-x64.exe\n";
    QCOMPARE(Updater::sha256For(sums, "JellyfinDesktop-2.3.0-x64.exe"), QString(hash).toLower());
    QCOMPARE(Updater::sha256For(sums, "JellyfinDesktop-2.3.1-x64.exe"), QString());
    QCOMPARE(Updater::sha256For(sums, "JellyfinDesktop-2.3.0-x64"), QString());
    QCOMPARE(Updater::sha256For("", "x"), QString());
  }

  void installerArguments()
  {
    const QString perUser = Updater::installerArguments("C:/Users/A B/AppData/Local/Programs/Jellyfin Desktop/",
                                                        true, "C:/tmp/install.log");
    QCOMPARE(perUser, QString("/SILENT /SUPPRESSMSGBOXES /NORESTART /CLOSEAPPLICATIONS /CURRENTUSER "
                              "/DIR=\"C:\\Users\\A B\\AppData\\Local\\Programs\\Jellyfin Desktop\" /RELAUNCH=1 "
                              "/LOG=\"C:\\tmp\\install.log\"")
                         );
    const QString allUsers = Updater::installerArguments("C:/Program Files/Jellyfin Desktop", false, QString());
    QVERIFY(allUsers.contains("/ALLUSERS"));
    QVERIFY(!allUsers.contains("/CURRENTUSER"));
    QVERIFY(!allUsers.contains("/LOG"));
  }

  // The AppId the updater looks up must be the installer's.
  void innoAppIdMatchesInstaller()
  {
    QFile iss(QStringLiteral(SOURCE_DIR "/bundle/win/JellyfinDesktop.iss.in"));
    QVERIFY(iss.open(QIODevice::ReadOnly));
    const QByteArray text = iss.readAll();
    QVERIFY(text.contains(QByteArray("#define MyAppGUID \"{") + SystemComponent::InnoAppId + "\""));
    QVERIFY(text.contains("ShouldRelaunch"));
  }

  void checkReportsNewerRelease()
  {
    TinyHttpServer http;
    QTemporaryDir dir;
    QNetworkAccessManager nam;
    serveRelease(http, "installer", sha256("installer"));

    Updater* older = makeUpdater(&nam, http, "2.2.1", dir.path());
    QSignalSpy checked(older, &Updater::checked);
    older->check();
    QVERIFY(checked.wait(5000));
    QCOMPARE(checked.at(0).at(0).value<Updater::CheckStatus>(), Updater::CheckStatus::Available);
    QVERIFY(older->isNewer());
    QCOMPARE(older->release()->version, QString("2.3.0"));

    Updater* same = makeUpdater(&nam, http, "2.3.0", dir.path());
    QSignalSpy checkedSame(same, &Updater::checked);
    same->check();
    QVERIFY(checkedSame.wait(5000));
    QCOMPARE(checkedSame.at(0).at(0).value<Updater::CheckStatus>(), Updater::CheckStatus::UpToDate);

    // Never downloads a release that is not newer.
    QSignalSpy failed(same, &Updater::failed);
    same->download();
    QCOMPARE(failed.size(), 1);
    QCOMPARE(http.hits.value("/dl/v2.3.0/SHA256SUMS.txt"), 0);

    http.routes.remove("/api");
    Updater* offline = makeUpdater(&nam, http, "2.2.1", dir.path());
    QSignalSpy checkedOffline(offline, &Updater::checked);
    offline->check();
    QVERIFY(checkedOffline.wait(5000));
    QCOMPARE(checkedOffline.at(0).at(0).value<Updater::CheckStatus>(), Updater::CheckStatus::Failed);
  }

  void downloadVerifiesAndReuses()
  {
    TinyHttpServer http;
    QTemporaryDir dir;
    QNetworkAccessManager nam;
    QByteArray installer(3 * 1024 * 1024, 'x');
    installer.append("end");
    serveRelease(http, installer, sha256(installer));

    Updater* updater = makeUpdater(&nam, http, "2.2.1", dir.path() + "/updates");
    QVERIFY(checkNow(updater));
    QSignalSpy downloaded(updater, &Updater::downloaded);
    QSignalSpy progress(updater, &Updater::progress);
    updater->download();
    QVERIFY(downloaded.wait(10000));
    const QString path = downloaded.at(0).at(0).toString();
    QCOMPARE(path, dir.path() + "/updates/JellyfinDesktop-2.3.0-x64.exe");
    QFile file(path);
    QVERIFY(file.open(QIODevice::ReadOnly));
    QCOMPARE(file.readAll(), installer);
    QVERIFY(!progress.isEmpty());
    QVERIFY(Updater::fileHasSha256(path, QString(sha256(installer))));
    QVERIFY(!QFile::exists(path + ".part"));

    // A second download reuses the verified file.
    updater->download();
    QVERIFY(downloaded.wait(5000));
    QCOMPARE(http.hits.value("/dl/v2.3.0/JellyfinDesktop-2.3.0-x64.exe"), 1);
    QCOMPARE(http.hits.value("/dl/v2.3.0/SHA256SUMS.txt"), 2);
  }

  void downloadRejectsWrongChecksum()
  {
    TinyHttpServer http;
    QTemporaryDir dir;
    QNetworkAccessManager nam;
    serveRelease(http, "tampered installer", sha256("the real installer"));

    Updater* updater = makeUpdater(&nam, http, "2.2.1", dir.path());
    QVERIFY(checkNow(updater));
    QSignalSpy failed(updater, &Updater::failed);
    QSignalSpy downloaded(updater, &Updater::downloaded);
    updater->download();
    QVERIFY(failed.wait(5000));
    QVERIFY(failed.at(0).at(0).toString().contains("checksum"));
    QCOMPARE(downloaded.size(), 0);
    QVERIFY(QDir(dir.path()).entryList(QDir::Files).isEmpty());
  }

  void downloadNeedsListedChecksum()
  {
    TinyHttpServer http;
    QTemporaryDir dir;
    QNetworkAccessManager nam;
    serveRelease(http, "installer", sha256("installer"));
    http.routes["/dl/v2.3.0/SHA256SUMS.txt"] = "nothing useful\n";

    Updater* updater = makeUpdater(&nam, http, "2.2.1", dir.path());
    QVERIFY(checkNow(updater));
    QSignalSpy failed(updater, &Updater::failed);
    updater->download();
    QVERIFY(failed.wait(5000));
    QCOMPARE(http.hits.value("/dl/v2.3.0/JellyfinDesktop-2.3.0-x64.exe"), 0);

    // A release without checksums is not installed either.
    http.routes["/api"] = releasesJson(http.base(), "v2.3.0", false);
    Updater* noSums = makeUpdater(&nam, http, "2.2.1", dir.path());
    QVERIFY(checkNow(noSums));
    QSignalSpy failedNoSums(noSums, &Updater::failed);
    noSums->download();
    QCOMPARE(failedNoSums.size(), 1);
  }

  void downloadReportsMissingInstaller()
  {
    TinyHttpServer http;
    QTemporaryDir dir;
    QNetworkAccessManager nam;
    serveRelease(http, "installer", sha256("installer"));
    http.routes.remove("/dl/v2.3.0/JellyfinDesktop-2.3.0-x64.exe");

    Updater* updater = makeUpdater(&nam, http, "2.2.1", dir.path());
    QVERIFY(checkNow(updater));
    QSignalSpy failed(updater, &Updater::failed);
    updater->download();
    QVERIFY(failed.wait(5000));
    QVERIFY(QDir(dir.path()).entryList(QDir::Files).isEmpty());
  }
};

QTEST_GUILESS_MAIN(TestUpdater)
#include "test_updater.moc"
