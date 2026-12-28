import QtQuick
import Konvergo 1.0
import QtWebEngine
import QtWebChannel
import QtQuick.Window
import QtQuick.Controls
import Qt.labs.platform as Labs

Window
{
  id: mainWindow
  title: "Jellyfin Desktop"
  objectName: "mainWindow"
  width: 1280
  height: 720
  minimumWidth: 213
  minimumHeight: 120
  visible: true
  color: "#000000"

  // Properties previously from KonvergoWindow
  property bool webDesktopMode: true
  property bool showDebugLayer: false
  property string debugInfo: ""
  property string videoInfo: ""
  property string webUrl: ""

  property bool showSystemTrayIcon: webDesktopMode && components.system.isWindows &&
                                    components.settings.windowsTrayIcon

  signal reloadWebClient()

  Component.onCompleted: {
    if (components && components.settings) {
      var startPage = components.settings.getWebClientUrl(webDesktopMode)
      components.pageTrust.setStartPage(startPage)
      webUrl = startPage
    }
  }

  onClosing: function(close) {
    if (showSystemTrayIcon) {
      // Minimize to tray on close.
      close.accepted = false
      mainWindow.hide()
    }
  }

  // Fullscreen changes go through the window component so it can restore a
  // maximized window on the way out and keep the "fullscreen" setting in step.
  function toggleFullscreen() {
    components.window.setFullScreen(visibility !== Window.FullScreen)
  }

  function toggleDebug() {
    showDebugLayer = !showDebugLayer
  }

  function setFullScreen(enable) {
    components.window.setFullScreen(enable)
  }

  function minimizeWindow() {
    if (visibility !== Window.FullScreen)
      visibility = Window.Minimized
  }

  function restoreWindow() {
    // Keeps a maximized or fullscreen window that way, unlike mainWindow.show().
    components.window.raiseWindow()
  }

  function runWebAction(action)
  {
    if (mainWindow.webDesktopMode)
      web.triggerWebAction(action)
  }

  Action
  {
    enabled: mainWindow.webDesktopMode
    shortcut:
    {
      if (components.system.isMacos) return "Ctrl+Meta+F"
      return "F11"
    }
    onTriggered: mainWindow.toggleFullscreen()
  }

  Action
  {
    shortcut: "Alt+Return"
    enabled:
    {
      if (mainWindow.webDesktopMode && components.system.isWindows)
        return true;
      return false;
    }
    onTriggered: mainWindow.toggleFullscreen()
  }

  Action
  {
    enabled:
    {
      if (mainWindow.webDesktopMode
          && mainWindow.visibility === Window.FullScreen
          && components.player.videoWindowVisible)
        return true;
      return false;
    }
    shortcut: "Escape"
    onTriggered: components.window.setFullScreen(false)
  }

  Action
  {
    enabled: mainWindow.webDesktopMode
    shortcut: StandardKey.Close
    onTriggered: mainWindow.close()
  }

  Action
  {
    enabled: mainWindow.webDesktopMode
    shortcut: {
      if (components.system.isMacos) return "Ctrl+M";
      return "Meta+Down";
    }
    onTriggered: mainWindow.minimizeWindow()
  }

  Action
  {
    enabled: mainWindow.webDesktopMode
    shortcut: components.system.isWindows ? "Ctrl+Q" : StandardKey.Quit
    onTriggered: Qt.quit()
  }

  Action
  {
    shortcut: "Ctrl+Shift+D"
    enabled: mainWindow.webDesktopMode
    onTriggered: mainWindow.toggleDebug()
  }

  Action
  {
    shortcut: StandardKey.Copy
    onTriggered: runWebAction(WebEngineView.Copy)
    id: action_copy
  }

  Action
  {
    shortcut: StandardKey.Cut
    onTriggered: runWebAction(WebEngineView.Cut)
    id: action_cut
  }

  Action
  {
    shortcut: StandardKey.Paste
    onTriggered: runWebAction(WebEngineView.Paste)
    id: action_paste
  }

  Action
  {
    shortcut: StandardKey.SelectAll
    onTriggered: runWebAction(WebEngineView.SelectAll)
    id: action_selectall
  }

  Action
  {
    shortcut: StandardKey.Undo
    onTriggered: runWebAction(WebEngineView.Undo)
    id: action_undo
  }

  Action
  {
    shortcut: StandardKey.Redo
    onTriggered: runWebAction(WebEngineView.Redo)
    id: action_redo
  }

  Action
  {
    shortcut: StandardKey.Back
    onTriggered: runWebAction(WebEngineView.Back)
    id: action_back
  }

  Action
  {
    shortcut: StandardKey.Forward
    onTriggered: runWebAction(WebEngineView.Forward)
    id: action_forward
  }

  Action
  {
    enabled: mainWindow.webDesktopMode
    shortcut: "Ctrl+0"
    onTriggered: web.zoomFactor = 1.0
  }

  // The native objects pages may use. Only connected to the view while it shows a
  // trusted page (PageTrust.h); other pages get the empty channel below.
  WebChannel
  {
    id: webChannelObject
  }

  // Nothing is registered here. A view without any channel would not do: a page then
  // has no transport (qt.webChannelTransport) when its first scripts run, so the
  // server's page could not connect.
  WebChannel
  {
    id: emptyWebChannel
  }

  Binding
  {
    target: web
    property: "zoomFactor"
    value: 1.0
    when: !components.settings.allowBrowserZoom()
  }

  MpvVideoItem
  {
    id: video
    objectName: "video"
    enabled: true

    width: mainWindow.contentItem.width
    height: mainWindow.contentItem.height
    anchors.left: mainWindow.contentItem.left
    anchors.right: mainWindow.contentItem.right
    anchors.top: mainWindow.contentItem.top

    Component.onCompleted: {
      console.log("MpvVideoItem size:", width, "x", height, "visible:", visible)
    }
    onWidthChanged: console.log("MpvVideoItem width changed:", width)
    onHeightChanged: console.log("MpvVideoItem height changed:", height)
  }

  WebEngineView
  {
    id: web
    objectName: "web"
    width: mainWindow.width
    height: mainWindow.height
    z: 100
    backgroundColor: "transparent"

    // this is needed to prevent intermittent(?) black screens when unminizing
    // or resumsing from suspend (linux/{x11/wayland}, possibly others).
    layer.enabled: true

    webChannel: webChannelObject   // the first page is bundled; see connectNativeObjects
    settings.errorPageEnabled: false
    settings.localContentCanAccessRemoteUrls: true
    settings.localContentCanAccessFileUrls: true
    // A page loaded over HTTPS may not load scripts or data over HTTP, as in a browser. A
    // server used over HTTP is not affected, and mpv loads the videos itself.
    settings.allowRunningInsecureContent: false
    settings.playbackRequiresUserGesture: false
    // Lets the page write to the clipboard after a click ("Copy Stream URL"). Without it
    // Chromium asks for a permission nobody answers and the copy hangs without a message.
    // Reading the clipboard stays blocked: that also needs javascriptCanPaste.
    settings.javascriptCanAccessClipboard: true
    profile.httpUserAgent: components.system.getUserAgent()
    profile.httpCacheType: WebEngineProfile.DiskHttpCache
    url: mainWindow.webUrl
    focus: true
    profile.persistentCookiesPolicy: WebEngineProfile.AllowPersistentCookies
    profile.offTheRecord: false
    profile.storageName: "JellyfinDesktopStorage"

    Component.onCompleted:
    {
      console.log("WebEngineView size:", width, "x", height, "backgroundColor:", backgroundColor)
      forceActiveFocus()
      mainWindow.reloadWebClient.connect(reload)

      updateNativeShell()
    }

    // Puts the native shell script into trusted pages only.
    function updateNativeShell()
    {
      var nativeshell =
      {
        sourceCode: components.pageTrust.userScriptHeader() + components.system.getNativeShellScript(),
        injectionPoint: WebEngineScript.DocumentCreation,
        worldId: WebEngineScript.MainWorld
      }

      web.profile.userScripts.collection = [ nativeshell ];
    }

    Connections
    {
      target: components.pageTrust
      function onServerOriginChanged() { web.updateNativeShell() }
    }

    // Connects the native objects to trusted pages only. The rules are not the same in both
    // directions, because the old page keeps running until the new one is in place, and Qt
    // reports the new URL only after the new page's first messages:
    // - Going to another site disconnects them at once, in onNavigationRequested.
    // - Going to a trusted page connects them when it is in place. The native shell script
    //   waits for that (createApi in nativeshell.js).
    function connectNativeObjects(connect)
    {
      var channel = connect ? webChannelObject : emptyWebChannel;
      if (web.webChannel === channel)
        return;
      console.log(connect ? "Native objects connected to the page" : "Native objects disconnected from the page");
      web.webChannel = channel;
    }

    onUrlChanged:
    {
      if (!components.pageTrust.isTrusted(web.url))
        connectNativeObjects(false);
      else if (web.loading)   // else the app only asked for this URL: the old page is still there
        connectNativeObjects(true);
    }

    // The cross-origin navigation from the bundled find-webclient page to the server web
    // client moves the view to a new renderer process. Like the user script above, the
    // view's transparent background is not always applied to it (e.g. after connecting
    // manually on first launch): the page is then painted opaque white over the mpv video.
    // Changing the color forces Qt WebEngine to send it to the current renderer again.
    // Chromium only accepts fully opaque or fully transparent background colors (anything
    // else hits a CHECK), so go through opaque black, which is the window color anyway.
    function reapplyTransparentBackground()
    {
      web.backgroundColor = "#000000";
      web.backgroundColor = "transparent";
    }

    onRenderProcessPidChanged: function(pid)
    {
      console.log("Render process changed to", pid, "- re-applying transparent background");
      Qt.callLater(reapplyTransparentBackground);
    }

    onLoadingChanged: function(loadingInfo)
    {
      // we use a timer here to switch to the webview since
      // it take a few moments for the webview to render
      // after it has loaded.
      //
      if (loadingInfo.status != WebEngineView.LoadStartedStatus)
        connectNativeObjects(components.pageTrust.isTrusted(web.url));

      if (loadingInfo.status == WebEngineView.LoadStartedStatus)
      {
        console.log("WebEngineLoadRequest starting: " + loadingInfo.url);
      }
      else if (loadingInfo.status == WebEngineView.LoadSucceededStatus)
      {
        console.log("WebEngineLoadRequest success: " + loadingInfo.url);
        loadError.visible = false
        Qt.callLater(reapplyTransparentBackground);
      }
      else if (loadingInfo.status == WebEngineView.LoadFailedStatus)
      {
        console.log("WebEngineLoadRequest failure: " + loadingInfo.url + " error code: " + loadingInfo.errorCode);
        // -3 is Chromium's ERR_ABORTED: another navigation replaced this one.
        if (loadingInfo.errorCode === -3)
          return;
        loadError.details = loadingInfo.errorString + " [" + loadingInfo.errorCode + "]"
        console.log("Showing the page load error: " + loadError.details)
        loadError.visible = true
        reloadButton.forceActiveFocus()
      }
    }

    // A link in server content (an item's homepage, an overview) must not take the view to
    // another site, so clicked links to a different origin open in the system browser instead.
    // The server itself can redirect the view to another site, for example to sign in (SSO).
    // That page stays in the window without access to the app.
    onNavigationRequested: function(request)
    {
      if (request.isMainFrame)
      {
        components.pageTrust.navigationRequested(request.url, web.url,
            request.navigationType === WebEngineNavigationRequest.RedirectNavigation);

        if (request.navigationType === WebEngineNavigationRequest.LinkClickedNavigation &&
            components.pageTrust.linkOpensInSystemBrowser(request.url, web.url))
        {
          console.log("Opening link to another site in the system browser");
          request.reject();
          components.system.openExternalUrl(String(request.url));
          return;
        }

        if (!components.pageTrust.isTrusted(request.url))
          connectNativeObjects(false);
      }
      request.accept();
    }

    onNewWindowRequested: function(request)
    {
      if (request.userInitiated)
      {
        console.log("Opening a new-window link in the system browser");
        components.system.openExternalUrl(String(request.requestedUrl))
      }
    }

    onFullScreenRequested:
    {
      console.log("Request fullscreen: " + request.toggleOn)
      mainWindow.setFullScreen(request.toggleOn)
      request.accept()
    }

    onJavaScriptConsoleMessage: function(level, message, lineNumber, sourceID)
    {
      components.system.jsLog(level, sourceID + ":" + lineNumber + " " + message);
    }

    onCertificateError: function(error)
    {
      console.log(error.url + " :" + error.description + error.error)
      if (components.settings.ignoreSSLErrors()) {
        error.acceptCertificate()
      }
    }
  }

  // Shown when a page cannot be loaded at all (the server went away mid-session, or a
  // network error). The connection screen handles servers that cannot be reached.
  Rectangle
  {
    id: loadError
    z: 150   // above the web view (z 100)
    anchors.fill: parent
    color: "#101010"
    visible: false
    property string details: ""

    Column
    {
      anchors.centerIn: parent
      width: Math.min(parent.width - 48, 560)
      spacing: 16

      Text
      {
        width: parent.width
        color: "#dddddd"
        font.pixelSize: 24
        wrapMode: Text.Wrap
        text: "The page could not be loaded"
      }
      Text
      {
        width: parent.width
        color: "#bbbbbb"
        font.pixelSize: 16
        wrapMode: Text.Wrap
        text: "Check that the server is running and this computer is online, then reload. " +
              "If it keeps happening, include the log file from the app's logs folder " +
              "when asking for help."
      }
      Text
      {
        width: parent.width
        color: "#999999"
        font.pixelSize: 14
        font.family: "monospace"
        wrapMode: Text.WrapAnywhere
        text: loadError.details
      }
      Row
      {
        spacing: 12
        Button
        {
          id: reloadButton
          text: "Reload"
          KeyNavigation.right: changeServerButton
          onClicked: { loadError.visible = false; web.reload() }
          Keys.onReturnPressed: clicked()
          Keys.onEnterPressed: clicked()
        }
        Button
        {
          id: changeServerButton
          text: "Change server"
          KeyNavigation.left: reloadButton
          onClicked: { loadError.visible = false; components.window.showServerSelection() }
          Keys.onReturnPressed: clicked()
          Keys.onEnterPressed: clicked()
        }
      }
    }
  }


  Rectangle
  {
    id: debug
    color: "black"
    z: 10
    anchors.centerIn: parent
    width: parent.width
    height: parent.height
    opacity: 0.7
    visible: mainWindow.showDebugLayer

    Text
    {
      id: debugLabel
      width: (parent.width - 50) / 2
      height: parent.height - 25
      anchors.left: parent.left
      anchors.leftMargin: 64
      anchors.top: parent.top
      anchors.topMargin: 54
      anchors.bottomMargin: 54
      color: "white"
      font.pixelSize: Math.round(height / 65)
      wrapMode: Text.WrapAnywhere

      function windowDebug()
      {
        var dbg = mainWindow.debugInfo + "Window and web\n";
        dbg += "  Window size: " + parent.width + "x" + parent.height + " - " + web.width + "x" + web.height + "\n";
        dbg += "  DevicePixel ratio: " + Screen.devicePixelRatio + "\n";

        return dbg;
      }

      text: windowDebug()
    }

    Text
    {
      id: videoLabel
      width: (parent.width - 50) / 2
      height: parent.height - 25
      anchors.right: parent.right
      anchors.left: debugLabel.right
      anchors.rightMargin: 64
      anchors.top: parent.top
      anchors.topMargin: 54
      anchors.bottomMargin: 54
      color: "white"
      font.pixelSize: Math.round(height / 65)
      wrapMode: Text.WrapAnywhere

      text: mainWindow.videoInfo
    }
  }

  property QtObject webChannel: webChannelObject

  Labs.SystemTrayIcon {
    visible: showSystemTrayIcon
    icon.source: "qrc:/images/icon.png"
    tooltip: "Jellyfin Desktop"

    onActivated: function(reason) {
      if (reason === Labs.SystemTrayIcon.Context) {
        // Right click: open context menu
        contextMenu.open()
        components.window.setCursorVisibility(true)
      } else {
        // All other clicks: restore window
        restoreWindow()
      }
    }

    menu: Labs.Menu {
      id: contextMenu
      Labs.MenuItem {
        text: qsTr("Restore")
        onTriggered: restoreWindow()
      }
      Labs.MenuSeparator {}
      Labs.MenuItem {
        text: qsTr("Quit")
        onTriggered: Qt.quit()
      }
    }
  }
}
