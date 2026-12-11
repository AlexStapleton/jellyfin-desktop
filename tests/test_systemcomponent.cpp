#include <QtTest/QtTest>
#include "../src/input/InputComponent.h"
#include "../src/system/SystemComponent.h"
#include "../src/ui/WindowManager.h"
#include "../src/utils/Utils.h"
#include "../src/settings/SettingsComponent.h"
#include "../src/player/PlayerComponent.h"

class TestSystemComponent : public QObject
{
  Q_OBJECT

private slots:
  void testExtractBaseUrl_data();
  void testExtractBaseUrl();
  void testNativeInputBridgeBoundary();
  void testWebBridgeHidesNativeOnlyMethods();
  void testExternalUrlSchemes_data();
  void testExternalUrlSchemes();
  void testCustomMpvOptions_data();
  void testCustomMpvOptions();
  void testNewestReleaseUrl();
  void testPlaybackArtworkUrl_data();
  void testPlaybackArtworkUrl();
  void testRepeatableActions_data();
  void testRepeatableActions();
};

void TestSystemComponent::testExtractBaseUrl_data()
{
  QTest::addColumn<QString>("input");
  QTest::addColumn<QString>("expected");

  // Standard cases - URLs with /web
  QTest::newRow("https with /web at root")
    << "https://server.com/web/"
    << "https://server.com";

  QTest::newRow("https with /web and custom port")
    << "https://server.com:8096/web/"
    << "https://server.com:8096";

  QTest::newRow("http with /web and port 80")
    << "http://server.com:80/web/"
    << "http://server.com";

  QTest::newRow("https with /web and port 443")
    << "https://server.com:443/web/"
    << "https://server.com";

  QTest::newRow("https with /web at subpath")
    << "https://server.com/jellyfin/web/"
    << "https://server.com/jellyfin";

  QTest::newRow("https with /web, no trailing slash")
    << "https://server.com/jellyfin/web"
    << "https://server.com/jellyfin";

  QTest::newRow("https with nested path before /web")
    << "https://server.com/path/to/jellyfin/web/"
    << "https://server.com/path/to/jellyfin";

  // Case insensitivity
  QTest::newRow("https with /WEB uppercase")
    << "https://server.com/WEB/"
    << "https://server.com";

  QTest::newRow("https with /Web mixed case")
    << "https://server.com/jellyfin/Web/"
    << "https://server.com/jellyfin";

  // Fallback cases - URLs without /web
  QTest::newRow("https root without /web")
    << "https://server.com/"
    << "https://server.com";

  QTest::newRow("https with port, no /web")
    << "https://server.com:8096/"
    << "https://server.com:8096";

  QTest::newRow("http with port 80, no /web")
    << "http://server.com:80/"
    << "http://server.com";

  QTest::newRow("https with port 443, no /web")
    << "https://server.com:443/"
    << "https://server.com";

  QTest::newRow("https with path but no /web")
    << "https://server.com/some/path"
    << "https://server.com";

  QTest::newRow("http root without /web")
    << "http://server.com"
    << "http://server.com";

  // Edge cases - query strings and fragments
  QTest::newRow("https with /web and query string")
    << "https://server.com/web/?foo=bar"
    << "https://server.com";

  QTest::newRow("https with /web and fragment")
    << "https://server.com/web/#section"
    << "https://server.com";

  QTest::newRow("https with /web, query and fragment")
    << "https://server.com/jellyfin/web/?foo=bar#section"
    << "https://server.com/jellyfin";

  // Edge cases - partial matches
  QTest::newRow("https with /website (not /web)")
    << "https://server.com/website/"
    << "https://server.com";

  QTest::newRow("https with /webdav (not /web)")
    << "https://server.com/webdav/"
    << "https://server.com";

  // Edge cases - multiple /web occurrences (should use last)
  QTest::newRow("https with multiple /web - uses last")
    << "https://server.com/web/something/web/"
    << "https://server.com/web/something";

  // Edge cases - localhost and IP addresses
  QTest::newRow("localhost with port")
    << "http://localhost:8096/web/"
    << "http://localhost:8096";

  QTest::newRow("IPv4 address")
    << "http://192.168.1.100:8096/web/"
    << "http://192.168.1.100:8096";

  QTest::newRow("IPv6 address")
    << "http://[::1]:8096/web/"
    << "http://[::1]:8096";

  QTest::newRow("IPv6 ULA address with path")
    << "http://[fd00::10]:8096/jellyfin/web/index.html"
    << "http://[fd00::10]:8096/jellyfin";

  QTest::newRow("IPv6 address without port or /web")
    << "https://[2001:db8::1]/"
    << "https://[2001:db8::1]";

  // Edge cases - malformed/empty
  QTest::newRow("empty string")
    << ""
    << "://";

  QTest::newRow("no scheme")
    << "server.com/web/"
    << "://server.com";

  QTest::newRow("only scheme")
    << "https://"
    << "https://";

  QTest::newRow("no host")
    << "https:///web/"
    << "https://";
}

void TestSystemComponent::testExtractBaseUrl()
{
  QFETCH(QString, input);
  QFETCH(QString, expected);

  QString result = SystemComponent::extractBaseUrl(input);

  QCOMPARE(result, expected);
}

void TestSystemComponent::testNativeInputBridgeBoundary()
{
  QVERIFY(SystemComponent::staticMetaObject.indexOfMethod("runUserScript(QString)") < 0);
  QVERIFY(SystemComponent::staticMetaObject.indexOfMethod("crashApp()") < 0);
  QVERIFY(SystemComponent::staticMetaObject.indexOfMethod("fetchPageForCSPWorkaround(QString)") < 0);
  QVERIFY(InputComponent::staticMetaObject.indexOfMethod("executeActions(QStringList)") < 0);
  QVERIFY(WindowManager::staticMetaObject.indexOfSlot("toggleFullscreen()") >= 0);
}

// QWebChannel publishes only public methods (slots and Q_INVOKABLEs) to the page.
static bool publishedToPage(const QMetaObject& meta, const char* signature)
{
  const int index = meta.indexOfMethod(QMetaObject::normalizedSignature(signature));
  if (index < 0)
    return false;
  const QMetaMethod method = meta.method(index);
  return method.access() == QMetaMethod::Public &&
         (method.methodType() == QMetaMethod::Slot || method.methodType() == QMetaMethod::Method);
}

void TestSystemComponent::testWebBridgeHidesNativeOnlyMethods()
{
  // Passes text straight to mpv, whose "run" command starts programs.
  QVERIFY(!publishedToPage(PlayerComponent::staticMetaObject, "userCommand(QString)"));
  // ...but input maps must still find it by name.
  QVERIFY(PlayerComponent::staticMetaObject.indexOfMethod("userCommand(QString)") >= 0);

  // Settings writes other than the checked setValue.
  QVERIFY(!publishedToPage(SettingsComponent::staticMetaObject, "setValues(QVariantMap)"));
  QVERIFY(!publishedToPage(SettingsComponent::staticMetaObject, "removeValue(QString)"));
  QVERIFY(!publishedToPage(SettingsComponent::staticMetaObject, "resetToDefault(QString)"));
  QVERIFY(!publishedToPage(SettingsComponent::staticMetaObject, "resetToDefaultAll()"));
  QVERIFY(!publishedToPage(SettingsComponent::staticMetaObject, "setSettingCommand(QString)"));
  QVERIFY(!publishedToPage(SettingsComponent::staticMetaObject, "cycleSettingCommand(QString)"));
  QVERIFY(SettingsComponent::staticMetaObject.indexOfMethod("setSettingCommand(QString)") >= 0);
  QVERIFY(publishedToPage(SettingsComponent::staticMetaObject, "setValue(QString,QString,QVariant)"));

  // Local paths and LAN addresses.
  QVERIFY(!publishedToPage(SystemComponent::staticMetaObject, "debugInformation()"));
  QVERIFY(!publishedToPage(SystemComponent::staticMetaObject, "networkAddresses()"));
}

void TestSystemComponent::testExternalUrlSchemes_data()
{
  QTest::addColumn<QString>("url");
  QTest::addColumn<bool>("allowed");
  QTest::newRow("https") << "https://www.imdb.com/title/tt0000001/" << true;
  QTest::newRow("http") << "http://example.test/" << true;
  QTest::newRow("mailto") << "mailto:someone@example.test" << true;
  QTest::newRow("upper-case scheme") << "HTTPS://example.test/" << true;
  QTest::newRow("space and pipe in path") << "https://example.test/a b|c" << true;
  QTest::newRow("stray percent") << "https://example.test/100%" << true;
  QTest::newRow("ms-msdt with spaces") << "ms-msdt:/id PCWDiagnostic /skip force" << false;
  QTest::newRow("file share program") << "file://server/share/setup.exe" << false;
  QTest::newRow("local file") << "file:///C:/Windows/System32/calc.exe" << false;
  QTest::newRow("ms-msdt") << "ms-msdt:/id PCWDiagnostic" << false;
  QTest::newRow("search-ms") << "search-ms:query=x&crumb=location:\\\\server\\share" << false;
  QTest::newRow("javascript") << "javascript:alert(1)" << false;
  QTest::newRow("no host") << "https:///path" << false;
  QTest::newRow("empty") << "" << false;
}

void TestSystemComponent::testExternalUrlSchemes()
{
  QFETCH(QString, url);
  QFETCH(bool, allowed);
  QCOMPARE(SystemComponent::isAllowedExternalUrl(url), allowed);
}

void TestSystemComponent::testCustomMpvOptions_data()
{
  QTest::addColumn<QString>("key");
  QTest::addColumn<QString>("value");
  QTest::addColumn<bool>("allowed");

  // Video, audio and subtitle tuning is accepted.
  QTest::newRow("deband") << "deband" << "yes" << true;
  QTest::newRow("--deband") << "--deband" << "yes" << true;
  QTest::newRow("scale") << "scale" << "ewa_lanczossharp" << true;
  QTest::newRow("scale-antiring") << "scale-antiring" << "0.7" << true;
  QTest::newRow("tone-mapping") << "tone-mapping" << "bt.2390" << true;
  QTest::newRow("sub-border-size") << "sub-border-size" << "5" << true;
  QTest::newRow("sub-font-size") << "Sub-Font-Size " << "40" << true;
  QTest::newRow("hwdec") << "hwdec" << "auto" << true;
  QTest::newRow("volume-max") << "volume-max" << "150" << true;
  QTest::newRow("icc-profile-auto") << "icc-profile-auto" << "yes" << true;
  QTest::newRow("cache-secs") << "cache-secs" << "60" << true;
  QTest::newRow("profile builtin") << "profile" << "high-quality" << true;
  QTest::newRow("profile gpu-hq") << "profile" << "gpu-hq" << true;
  QTest::newRow("profile list") << "profile" << "fast,sw-fast" << true;

  // Property paths reach any option.
  QTest::newRow("options/") << "options/input-ipc-server" << "/tmp/x" << false;
  QTest::newRow("file-local-options/") << "file-local-options/stream-record" << "/tmp/x" << false;
  QTest::newRow("options/deband") << "options/deband" << "yes" << false;
  // Programs, scripts, control channels, file output, filter graphs, config files.
  for (const char* bad : {"stream-dump", "stream-record", "ao", "ao-pcm-file", "vo", "vo-image-outdir",
                          "vf", "af", "lavfi-complex", "demuxer-cache-dir", "cache-on-disk",
                          "input-file", "input-ipc-server", "--input-commands", "screenshot-template",
                          "screenshot-directory", "script", "scripts", "Scripts-Append", "script-opts",
                          "ytdl", "ytdl-path", "log-file", "include", "config-dir", "sub-file-paths",
                          "sub-files", "sub-ass-styles", "sub-fonts-dir", "vd-lavc-o", "ad-lavc-o",
                          "demuxer-lavf-o", "icc-profile", "icc-cache-dir", "gpu-shader-cache-dir",
                          "glsl-shaders", "watch-later-dir", " load-scripts ", "o", "audio-device",
                          "", "--"})
    QTest::newRow(bad) << bad << "x" << false;
  QTest::newRow("profile custom") << "profile" << "my-profile" << false;
  QTest::newRow("profile pseudo-gui") << "profile" << "pseudo-gui" << false;
  QTest::newRow("profile mixed") << "profile" << "high-quality,my-profile" << false;
  QTest::newRow("profile empty") << "profile" << "" << false;
}

void TestSystemComponent::testCustomMpvOptions()
{
  QFETCH(QString, key);
  QFETCH(QString, value);
  QFETCH(bool, allowed);
  QCOMPARE(PlayerComponent::isAllowedCustomMpvOption(key, value), allowed);
}

void TestSystemComponent::testNewestReleaseUrl()
{
  const QString repo = "Owner/app";
  // Newest first, as the API returns them; drafts and foreign URLs are skipped.
  const QByteArray json = R"([
    {"draft": true,  "html_url": "https://github.com/Owner/app/releases/tag/untagged-1"},
    {"draft": false, "html_url": "https://evil.test/Owner/app/releases/tag/v9"},
    {"draft": false, "prerelease": true, "html_url": "https://github.com/Owner/app/releases/tag/v2.1.0-pre2-fork.3"},
    {"draft": false, "html_url": "https://github.com/Owner/app/releases/tag/v2.1.0-pre2-fork.2"}
  ])";
  QCOMPARE(SystemComponent::newestReleaseUrl(json, repo),
           QString("https://github.com/Owner/app/releases/tag/v2.1.0-pre2-fork.3"));
  QCOMPARE(SystemComponent::newestReleaseUrl("[]", repo), QString());
  QCOMPARE(SystemComponent::newestReleaseUrl("{\"message\": \"rate limited\"}", repo), QString());
  QCOMPARE(SystemComponent::newestReleaseUrl("not json", repo), QString());
}

void TestSystemComponent::testPlaybackArtworkUrl_data()
{
  QTest::addColumn<QString>("stream");
  QTest::addColumn<QString>("server");
  QTest::addColumn<QString>("expected");

  QTest::newRow("reverse proxy with encoded prefix")
    << "https://example.test:8443/my%20server/Videos/id/stream.mp4?api_key=fixture"
    << "https://example.test:8443/my%20server/"
    << "https://example.test:8443/my%20server/Items/id/Images/Primary";
  QTest::newRow("explicit default port")
    << "https://example.test/jellyfin/Audio/id/universal"
    << "https://example.test:443/jellyfin?ignore=1#ignored"
    << "https://example.test/jellyfin/Items/id/Images/Primary";
  QTest::newRow("root server")
    << "http://example.test/Videos/id/stream.mp4"
    << "http://example.test/"
    << "http://example.test/Items/id/Images/Primary";
  QTest::newRow("different server origin")
    << "https://example.test/Videos/id/stream.mp4"
    << "https://other.test/jellyfin"
    << "https://example.test/Items/id/Images/Primary";
  QTest::newRow("no server metadata")
    << "https://example.test/Videos/id/stream.mp4?api_key=fixture"
    << ""
    << "https://example.test/Items/id/Images/Primary";
  QTest::newRow("local playback")
    << "file:///media/test.mp4"
    << "https://example.test/"
    << "";
}

void TestSystemComponent::testPlaybackArtworkUrl()
{
  QFETCH(QString, stream);
  QFETCH(QString, server);
  QFETCH(QString, expected);
  const QUrl base = Utils::playbackServerBaseUrl(QUrl(stream), QUrl(server));
  QCOMPARE(Utils::jellyfinApiUrl(base, "/Items/id/Images/Primary"), QUrl(expected));
}

void TestSystemComponent::testRepeatableActions_data()
{
  QTest::addColumn<QString>("action");
  QTest::addColumn<bool>("repeats");

  // Stepping actions repeat while a button is held.
  for (const char* a : {"up", "down", "left", "right", "seek_forward", "seek_backward",
                        "step_forward", "step_backward", "increase_volume", "decrease_volume",
                        "increase_audio_delay", "decrease_audio_delay",
                        "increase_subtitles_delay", "decrease_subtitles_delay"})
    QTest::newRow(a) << QString(a) << true;

  // Toggles, one-shot actions and host commands happen once per press.
  for (const char* a : {"play_pause", "pause", "play", "stop", "enter", "back", "home",
                        "cycle_audio", "cycle_subtitles", "toggle_watched", "exit",
                        "host:fullscreen", "host:toggleDebug", "host:cycle_setting main.alwaysOnTop",
                        "", "something_new"})
    QTest::newRow(*a ? a : "(empty)") << QString(a) << false;
}

void TestSystemComponent::testRepeatableActions()
{
  QFETCH(QString, action);
  QFETCH(bool, repeats);
  QCOMPARE(InputComponent::isRepeatableAction(action), repeats);
}

QTEST_APPLESS_MAIN(TestSystemComponent)
#include "test_systemcomponent.moc"
