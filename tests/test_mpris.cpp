// MPRIS metadata must describe the current item only: artwork and length from
// the previous item must not carry over (review item P4).
//
// The component is driven directly. Without a D-Bus session bus its
// PropertiesChanged signals go nowhere, which these tests don't need.

#include <QtTest/QtTest>
#include "../src/mpris/MprisComponent.h"
#include "../src/player/AlbumArtProvider.h"
#include "../src/shared/Paths.h"
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

class TestMpris : public QObject
{
  Q_OBJECT

private:
  MprisComponent& mpris() { return MprisComponent::Get(); }

  // The player emits onMetaData when it loads an item, before artwork is requested.
  void playerLoads(const QString& id)
  {
    const QVariantMap meta{{"Id", id}};
    QVERIFY(QMetaObject::invokeMethod(&mpris(), "onPlayerItemLoaded",
                                      Q_ARG(QVariantMap, meta), Q_ARG(QUrl, QUrl())));
  }

  // The page sends the item's metadata through notifyMetadata.
  void pageSends(const QString& id, qint64 runTimeTicks = 0)
  {
    QVariantMap meta{{"Id", id}, {"Name", "Item " + id}, {"Type", "Audio"}, {"MediaType", "Audio"}};
    if (runTimeTicks > 0)
      meta["RunTimeTicks"] = runTimeTicks;
    mpris().notifyMetadata(meta);
  }

  void artworkArrives(const QByteArray& bytes)
  {
    QVERIFY(QMetaObject::invokeMethod(&mpris(), "onAlbumArtReady",
                                      Q_ARG(QByteArray, bytes), Q_ARG(QString, "image/png")));
  }

  void artworkUnavailable()
  {
    QVERIFY(QMetaObject::invokeMethod(&mpris(), "onAlbumArtUnavailable"));
  }

  QString artUrl() { return mpris().metadata().value("mpris:artUrl").toString(); }

  // The artwork shown is a file in the cache holding exactly these bytes.
  bool artIs(const QByteArray& bytes)
  {
    const QUrl url(artUrl());
    if (!url.isLocalFile() || !url.toLocalFile().startsWith(m_cacheDir.path()))
    {
      qWarning() << "artUrl is not a file in the test cache:" << artUrl().left(80);
      return false;
    }
    QFile file(url.toLocalFile());
    return file.open(QIODevice::ReadOnly) && file.readAll() == bytes;
  }

  QTemporaryDir m_cacheDir;
  qint64 length() { return mpris().metadata().value("mpris:length").toLongLong(); }

private slots:
  // Artwork files go to a temporary cache, not the user's.
  void initTestCase() { QVERIFY(m_cacheDir.isValid()); Paths::setCacheDir(m_cacheDir.path()); }
  void cleanupTestCase() { Paths::setCacheDir(QString()); }
  void testArtworkFollowsItem();
  void testMetadataBeforeLoad();
  void testLengthDoesNotCarryOver();
  void testRateStaysInRange();
  void testArtworkDownloadDoesNotOutliveItem();
  void testArtworkFileReplacesOld();
  void testArtworkFallsBackToDataUri();
};

void TestMpris::testArtworkFollowsItem()
{
  playerLoads("A");
  pageSends("A");
  artworkArrives("art-A");
  QVERIFY(artIs("art-A"));

  // Next item: the old artwork goes as soon as the player loads it...
  playerLoads("B");
  QVERIFY(artUrl().isEmpty());
  // ...and isn't brought back by the new item's metadata.
  pageSends("B");
  QVERIFY(artUrl().isEmpty());

  // The new item has no artwork: nothing is shown.
  artworkUnavailable();
  QVERIFY(artUrl().isEmpty());

  // Artwork for the new item is shown.
  artworkArrives("art-B");
  QVERIFY(artIs("art-B"));
}

void TestMpris::testMetadataBeforeLoad()
{
  // The page's metadata can arrive before the player loads the item.
  pageSends("C");
  QVERIFY(artUrl().isEmpty());
  playerLoads("C");
  artworkArrives("art-C");
  QVERIFY(artIs("art-C"));

  // Metadata sent again for the same item keeps its artwork.
  pageSends("C");
  QVERIFY(artIs("art-C"));
}

void TestMpris::testLengthDoesNotCarryOver()
{
  playerLoads("D");
  pageSends("D", 1800LL * 10000000LL); // 30 minutes in ticks
  QCOMPARE(length(), 1800LL * 1000000LL); // microseconds

  // An item whose metadata has no length must not show the previous one.
  playerLoads("E");
  pageSends("E");
  QCOMPARE(length(), 0LL);
}

void TestMpris::testRateStaysInRange()
{
  // MPRIS: Rate stays within MinimumRate..MaximumRate and is never 0.
  mpris().notifyRateChange(1.5);
  QCOMPARE(mpris().rate(), 1.5);
  mpris().notifyRateChange(0.0);
  QCOMPARE(mpris().rate(), 1.5);
  mpris().notifyRateChange(-1.0);
  QCOMPARE(mpris().rate(), 1.5);
  mpris().notifyRateChange(16.0);
  QCOMPARE(mpris().rate(), mpris().maximumRate());
  mpris().notifyRateChange(0.01);
  QCOMPARE(mpris().rate(), mpris().minimumRate());
}

void TestMpris::testArtworkDownloadDoesNotOutliveItem()
{
  // A server that holds the artwork response until told to send it.
  QTcpServer server;
  QVERIFY(server.listen(QHostAddress::LocalHost));
  QTcpSocket* client = nullptr;
  connect(&server, &QTcpServer::newConnection, this, [&] { client = server.nextPendingConnection(); });

  AlbumArtProvider provider;
  QSignalSpy ready(&provider, &AlbumArtProvider::artworkReady);
  QSignalSpy unavailable(&provider, &AlbumArtProvider::artworkUnavailable);

  // Item A has artwork; its download is still running...
  const QVariantMap itemA{{"Id", "A"}, {"Type", "Audio"}, {"MediaType", "Audio"},
                          {"AlbumId", "album"}, {"AlbumPrimaryImageTag", "tag"}};
  provider.requestArtwork(itemA, QUrl(QString("http://127.0.0.1:%1/").arg(server.serverPort())));
  QTRY_VERIFY(client != nullptr);

  // ...when item B, which has none, starts.
  provider.requestArtwork(QVariantMap{{"Id", "B"}, {"Type", "Audio"}}, QUrl());
  QCOMPARE(unavailable.count(), 1);

  // A's artwork arriving now must not be reported for B.
  static const QByteArray png = QByteArray::fromHex("89504e470d0a1a0a0000000d49484452000000010000000108060000001f15c489");
  if (client->state() == QAbstractSocket::ConnectedState)
  {
    client->write("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: "
                  + QByteArray::number(png.size()) + "\r\n\r\n" + png);
    client->flush();
  }
  QTest::qWait(300);
  QCOMPARE(ready.count(), 0);
  QCOMPARE(unavailable.count(), 1);
}

void TestMpris::testArtworkFileReplacesOld()
{
  // One file per image, named by its hash, with the image's extension; the
  // previous item's file is deleted once the next one is written.
  const QDir artDir(m_cacheDir.filePath("mpris-art"));
  playerLoads("F");
  pageSends("F");
  artworkArrives("art-F");
  QVERIFY(artIs("art-F"));
  QVERIFY(artUrl().endsWith(".png"));
  const QString first = QUrl(artUrl()).toLocalFile();

  playerLoads("G");
  pageSends("G");
  artworkArrives("art-G");
  QVERIFY(artIs("art-G"));
  QVERIFY(QUrl(artUrl()).toLocalFile() != first);
  QVERIFY(!QFile::exists(first));
  QCOMPARE(artDir.entryList(QDir::Files).size(), 1);

  // The same image again keeps the same file and URL.
  const QString url = artUrl();
  playerLoads("H");
  pageSends("H");
  artworkArrives("art-G");
  QCOMPARE(artUrl(), url);
}

void TestMpris::testArtworkFallsBackToDataUri()
{
  // If the artwork cannot be saved (here a file is in the folder's place),
  // it is still shown, as a data: URI.
  const QString artPath = m_cacheDir.filePath("mpris-art");
  QDir(artPath).removeRecursively();
  QFile blocker(artPath);
  QVERIFY(blocker.open(QIODevice::WriteOnly));
  blocker.close();

  playerLoads("I");
  pageSends("I");
  artworkArrives("art-I");
  QCOMPARE(artUrl(), QString("data:image/png;base64,") + QString::fromLatin1(QByteArray("art-I").toBase64()));
  QFile::remove(artPath);
}

QTEST_GUILESS_MAIN(TestMpris)
#include "test_mpris.moc"
