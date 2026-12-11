// MPRIS metadata must describe the current item only: artwork and length from
// the previous item must not carry over (review item P4).
//
// The component is driven directly. Without a D-Bus session bus its
// PropertiesChanged signals go nowhere, which these tests don't need.

#include <QtTest/QtTest>
#include "../src/mpris/MprisComponent.h"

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
  qint64 length() { return mpris().metadata().value("mpris:length").toLongLong(); }

private slots:
  void testArtworkFollowsItem();
  void testMetadataBeforeLoad();
  void testLengthDoesNotCarryOver();
  void testRateStaysInRange();
};

void TestMpris::testArtworkFollowsItem()
{
  playerLoads("A");
  pageSends("A");
  artworkArrives("art-A");
  QVERIFY(artUrl().endsWith(QString::fromLatin1(QByteArray("art-A").toBase64())));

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
  QVERIFY(artUrl().endsWith(QString::fromLatin1(QByteArray("art-B").toBase64())));
}

void TestMpris::testMetadataBeforeLoad()
{
  // The page's metadata can arrive before the player loads the item.
  pageSends("C");
  QVERIFY(artUrl().isEmpty());
  playerLoads("C");
  artworkArrives("art-C");
  QVERIFY(artUrl().endsWith(QString::fromLatin1(QByteArray("art-C").toBase64())));

  // Metadata sent again for the same item keeps its artwork.
  pageSends("C");
  QVERIFY(artUrl().endsWith(QString::fromLatin1(QByteArray("art-C").toBase64())));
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

QTEST_GUILESS_MAIN(TestMpris)
#include "test_mpris.moc"
