#include "PageTrust.h"

#include <QDebug>

///////////////////////////////////////////////////////////////////////////////////////////////////
QString PageTrust::originOf(const QUrl& url)
{
  const QString scheme = url.scheme().toLower();
  if ((scheme != "http" && scheme != "https") || url.host().isEmpty())
    return QString();

  QUrl origin;
  origin.setScheme(scheme);
  origin.setHost(url.host());
  const int port = url.port();
  if (port != -1 && port != (scheme == "https" ? 443 : 80))
    origin.setPort(port);
  return origin.toString(QUrl::FullyEncoded);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
bool PageTrust::isBundledPage(const QUrl& url)
{
  return url.scheme().compare("qrc", Qt::CaseInsensitive) == 0;
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void PageTrust::setStartPage(const QUrl& url)
{
  if (!isBundledPage(url))
    setServerOrigin(originOf(url));
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void PageTrust::navigationRequested(const QUrl& target, const QUrl& current, bool isRedirect)
{
  if (!isBundledPage(current))
    return;

  const QString origin = originOf(target);
  if (origin.isEmpty())
    return;

  if (!isRedirect)
  {
    setServerOrigin(origin);
    return;
  }

  // The chosen server may send the first request on to HTTPS on the same host. It may also send
  // it to another site to sign in, which does not make that site the server.
  const QUrl server(m_serverOrigin);
  if (server.scheme() == "http" && target.scheme() == "https" && QUrl(origin).host() == server.host())
    setServerOrigin(origin);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
bool PageTrust::isTrusted(const QUrl& url) const
{
  return isBundledPage(url) || (!m_serverOrigin.isEmpty() && originOf(url) == m_serverOrigin);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
bool PageTrust::linkOpensInSystemBrowser(const QUrl& target, const QUrl& current) const
{
  // Chromium reports a script navigation (window.location = ...) as a clicked link too. The
  // bundled chooser goes to the server that way, and a sign-in page on another site (SSO) sends
  // the user back to it.
  return !isBundledPage(current) && !isTrusted(target) && originOf(target) != originOf(current);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
QString PageTrust::userScriptHeader() const
{
  QString header = "// ==UserScript==\n"
                   "// @run-at document-start\n"
                   "// @include qrc:*\n";
  if (!m_serverOrigin.isEmpty())
    header += "// @include " + m_serverOrigin + "/*\n";
  return header + "// ==/UserScript==\n";
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void PageTrust::setServerOrigin(const QString& origin)
{
  if (origin == m_serverOrigin)
    return;
  m_serverOrigin = origin;
  emit serverOriginChanged();
}
