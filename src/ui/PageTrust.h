#ifndef PAGETRUST_H
#define PAGETRUST_H

#include <QUrl>

#include "core/ComponentManager.h"

///////////////////////////////////////////////////////////////////////////////////////////////////
// Decides which pages in the web view may use the app: the pages bundled with it and those of
// the server the user chose. Only they get the native objects (WebChannel) and the native shell
// script. Used by webview.qml; pages can't reach it.
//
// A server is known by its origin (scheme, host and port), so every page on it is trusted,
// whatever its path.
class PageTrust : public ComponentBase
{
  Q_OBJECT
  DEFINE_SINGLETON(PageTrust);

  Q_PROPERTY(QString serverOrigin READ serverOrigin NOTIFY serverOriginChanged)

public:
  bool componentInitialize() override { return true; }
  const char* componentName() override { return "pageTrust"; }
  bool componentExport() override { return false; }

  explicit PageTrust(QObject* parent = nullptr) : ComponentBase(parent) {}

  // The page the app starts with. A web address set in the config (path.startupurl_desktop)
  // instead of the bundled chooser counts as the user's server.
  Q_INVOKABLE void setStartPage(const QUrl& url);

  // Call for every navigation of the main frame, before it is accepted. The place the bundled
  // server chooser goes to is the user's server.
  Q_INVOKABLE void navigationRequested(const QUrl& target, const QUrl& current, bool isRedirect);

  Q_INVOKABLE bool isTrusted(const QUrl& url) const;

  // Whether a clicked link leaves the app: it goes to another site.
  Q_INVOKABLE bool linkOpensInSystemBrowser(const QUrl& target, const QUrl& current) const;

  // User script header that limits a script to trusted pages.
  Q_INVOKABLE QString userScriptHeader() const;

  QString serverOrigin() const { return m_serverOrigin; }

  // scheme://host[:port] as Chromium writes it: lower case, punycode, no default port.
  // Empty for a URL without a host.
  static QString originOf(const QUrl& url);
  static bool isBundledPage(const QUrl& url);

Q_SIGNALS:
  void serverOriginChanged();

private:
  void setServerOrigin(const QString& origin);

  QString m_serverOrigin;
};

#endif // PAGETRUST_H
