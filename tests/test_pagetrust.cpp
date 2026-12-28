#include <QtTest/QtTest>
#include "ui/PageTrust.h"

static const QUrl Chooser("qrc:///web-client/extension/find-webclient.html");

class TestPageTrust : public QObject
{
  Q_OBJECT

private slots:
  void testOrigin_data()
  {
    QTest::addColumn<QString>("url");
    QTest::addColumn<QString>("origin");

    QTest::newRow("path, query and fragment") << "https://a.example/web/?x=1#/home" << "https://a.example";
    QTest::newRow("port") << "http://a.example:8096/web/" << "http://a.example:8096";
    QTest::newRow("default http port") << "http://a.example:80/" << "http://a.example";
    QTest::newRow("default https port") << "https://a.example:443/" << "https://a.example";
    QTest::newRow("other scheme's port") << "https://a.example:80/" << "https://a.example:80";
    QTest::newRow("upper case") << "HTTPS://A.Example/" << "https://a.example";
    QTest::newRow("user name") << "https://b.example@a.example/" << "https://a.example";
    QTest::newRow("IPv6") << "http://[fd00::1]:8096/" << "http://[fd00::1]:8096";
    QTest::newRow("international name") << QString::fromUtf8("https://bücher.de/") << "https://xn--bcher-kva.de";
    QTest::newRow("bundled") << Chooser.toString() << "";
    QTest::newRow("file") << "file:///etc/passwd" << "";
    QTest::newRow("data") << "data:text/html,x" << "";
    QTest::newRow("blank") << "about:blank" << "";
    QTest::newRow("empty") << "" << "";
  }

  void testOrigin()
  {
    QFETCH(QString, url);
    QFETCH(QString, origin);
    QCOMPARE(PageTrust::originOf(QUrl(url)), origin);
  }

  void testBeforeAServerIsChosen()
  {
    PageTrust trust;
    QVERIFY(trust.isTrusted(Chooser));
    for (const char* url : {"https://a.example/", "file:///tmp/x.html", "about:blank", "data:text/html,x", ""})
      QVERIFY2(!trust.isTrusted(QUrl(url)), url);
    QVERIFY(!trust.userScriptHeader().contains("http"));
  }

  void testOnlyTheChosenServer()
  {
    PageTrust trust;
    QSignalSpy changed(&trust, &PageTrust::serverOriginChanged);
    trust.navigationRequested(QUrl("https://a.example/jellyfin/web/"), Chooser, false);
    QCOMPARE(changed.count(), 1);
    QVERIFY(trust.isTrusted(QUrl("https://a.example/")));
    QVERIFY(trust.isTrusted(QUrl("https://a.example/jellyfin/web/#/home")));
    for (const char* url : {"http://a.example/", "https://a.example:8443/", "https://a.example.evil.example/",
                            "https://evil.example/?https://a.example/", "https://a.example@evil.example/",
                            "https://sub.a.example/", "file:///tmp/x.html", "about:blank"})
      QVERIFY2(!trust.isTrusted(QUrl(url)), url);
    QVERIFY(trust.userScriptHeader().contains("// @include https://a.example/*\n"));
  }

  void testOtherPagesCannotChooseTheServer()
  {
    PageTrust trust;
    trust.navigationRequested(QUrl("https://a.example/"), Chooser, false);
    trust.navigationRequested(QUrl("https://b.example/"), QUrl("https://a.example/web/"), false);
    trust.navigationRequested(QUrl("https://c.example/"), QUrl("https://b.example/"), true);
    QCOMPARE(trust.serverOrigin(), QString("https://a.example"));
  }

  void testChangingTheServer()
  {
    PageTrust trust;
    trust.navigationRequested(QUrl("https://a.example/"), Chooser, false);
    trust.navigationRequested(Chooser, QUrl("https://a.example/web/"), false);
    QCOMPARE(trust.serverOrigin(), QString("https://a.example"));
    trust.navigationRequested(QUrl("https://b.example/"), Chooser, false);
    QVERIFY(trust.isTrusted(QUrl("https://b.example/")));
    QVERIFY(!trust.isTrusted(QUrl("https://a.example/")));
    QVERIFY(!trust.userScriptHeader().contains("a.example"));
  }

  void testRedirectOfTheFirstRequest_data()
  {
    QTest::addColumn<QString>("server");
    QTest::addColumn<QString>("redirect");
    QTest::addColumn<QString>("origin");

    QTest::newRow("to HTTPS on the same host") << "http://a.example/" << "https://a.example/" << "https://a.example";
    QTest::newRow("to HTTPS on another port") << "http://a.example:8096/" << "https://a.example:8920/" << "https://a.example:8920";
    QTest::newRow("to a sign-in site") << "https://a.example/" << "https://login.example/" << "https://a.example";
    QTest::newRow("from HTTP to a sign-in site") << "http://a.example/" << "https://login.example/" << "http://a.example";
    QTest::newRow("down to HTTP") << "https://a.example/" << "http://a.example/" << "https://a.example";
    QTest::newRow("another port") << "http://a.example:8096/" << "http://a.example:9000/" << "http://a.example:8096";
  }

  void testRedirectOfTheFirstRequest()
  {
    QFETCH(QString, server);
    QFETCH(QString, redirect);
    QFETCH(QString, origin);
    PageTrust trust;
    trust.navigationRequested(QUrl(server), Chooser, false);
    trust.navigationRequested(QUrl(redirect), Chooser, true);
    QCOMPARE(trust.serverOrigin(), origin);
  }

  void testStartPage()
  {
    PageTrust trust;
    trust.setStartPage(Chooser);
    QVERIFY(trust.serverOrigin().isEmpty());
    trust.setStartPage(QUrl("http://localhost:8080/index.html"));
    QVERIFY(trust.isTrusted(QUrl("http://localhost:8080/#/home")));
    QVERIFY(!trust.isTrusted(QUrl("http://localhost:9000/")));
  }

  void testLinks()
  {
    PageTrust trust;
    const QUrl server("https://a.example/web/");
    const QUrl login("https://login.example/start");
    QVERIFY(!trust.linkOpensInSystemBrowser(server, Chooser));
    trust.navigationRequested(server, Chooser, false);
    QVERIFY(!trust.linkOpensInSystemBrowser(QUrl("https://a.example/x"), server));
    QVERIFY(trust.linkOpensInSystemBrowser(QUrl("https://www.imdb.com/"), server));
    // On a sign-in site: its own steps and the way back stay in the window.
    QVERIFY(!trust.linkOpensInSystemBrowser(QUrl("https://login.example/step2"), login));
    QVERIFY(!trust.linkOpensInSystemBrowser(server, login));
    QVERIFY(trust.linkOpensInSystemBrowser(QUrl("https://www.imdb.com/"), login));
  }

  void testPagesCannotReachIt()
  {
    QVERIFY(!PageTrust().componentExport());
  }
};

QTEST_GUILESS_MAIN(TestPageTrust)
#include "test_pagetrust.moc"
