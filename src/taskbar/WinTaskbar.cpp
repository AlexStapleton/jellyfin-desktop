#include "WinTaskbar.h"

#include <QApplication>
#include <QCoreApplication>
#include <QDebug>
#include <QImage>
#include <QPixmap>
#include <QStyle>
#include <QWindow>

#include <cwchar>

#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "user32.lib")

using Microsoft::WRL::ComPtr;

namespace
{
// Thumbnail button ids are the Button values; Windows allows up to seven buttons.
constexpr UINT ButtonIds[WinTaskbar::ButtonCount] = {WinTaskbar::Previous, WinTaskbar::PlayPause,
                                                     WinTaskbar::Next};

void copyTip(wchar_t (&target)[260], const QString& text)
{
  const std::wstring wide = text.toStdWString();
  wcsncpy_s(target, wide.c_str(), _TRUNCATE);
}
}

/////////////////////////////////////////////////////////////////////////////////////////
WinTaskbar::WinTaskbar(QWindow* window, QObject* parent) : QObject(parent)
{
  if (!window)
    return;

  m_hwnd = reinterpret_cast<HWND>(window->winId());
  m_taskbarCreatedMessage = RegisterWindowMessageW(L"TaskbarButtonCreated");

  // If the app runs elevated, UIPI would block these from Explorer (a normal process).
  ChangeWindowMessageFilterEx(m_hwnd, m_taskbarCreatedMessage, MSGFLT_ALLOW, nullptr);
  ChangeWindowMessageFilterEx(m_hwnd, WM_COMMAND, MSGFLT_ALLOW, nullptr);

  // Thumbnail buttons use small (16 px at 100 %) icons, scaled with the window's DPI.
  const int iconSize = qMax(16, qRound(16 * window->devicePixelRatio()));
  QStyle* style = QApplication::style();
  m_previousIcon = makeIcon(style->standardIcon(QStyle::SP_MediaSkipBackward), iconSize);
  m_nextIcon = makeIcon(style->standardIcon(QStyle::SP_MediaSkipForward), iconSize);
  m_playIcon = makeIcon(style->standardIcon(QStyle::SP_MediaPlay), iconSize);
  m_pauseIcon = makeIcon(style->standardIcon(QStyle::SP_MediaPause), iconSize);

  QCoreApplication::instance()->installNativeEventFilter(this);

  // The window may already have its taskbar button (it was shown before this ran),
  // in which case "TaskbarButtonCreated" has been missed: try now as well.
  taskbarCreated();
}

/////////////////////////////////////////////////////////////////////////////////////////
WinTaskbar::~WinTaskbar()
{
  if (QCoreApplication::instance())
    QCoreApplication::instance()->removeNativeEventFilter(this);

  if (m_taskbar && m_hwnd && IsWindow(m_hwnd))
    m_taskbar->SetProgressState(m_hwnd, TBPF_NOPROGRESS);
  m_taskbar.Reset();

  for (HICON icon : {m_previousIcon, m_nextIcon, m_playIcon, m_pauseIcon})
  {
    if (icon)
      DestroyIcon(icon);
  }
}

/////////////////////////////////////////////////////////////////////////////////////////
HICON WinTaskbar::makeIcon(const QIcon& icon, int size) const
{
  const QImage image = icon.pixmap(size, size).toImage();
  if (image.isNull())
    return nullptr;
  return image.toHICON();
}

/////////////////////////////////////////////////////////////////////////////////////////
void WinTaskbar::taskbarCreated()
{
  if (!m_hwnd)
    return;

  // A new taskbar (first creation, or Explorer restarted) needs a new interface and
  // accepts the buttons again.
  m_taskbar.Reset();
  m_buttonsAdded = false;

  ComPtr<ITaskbarList3> taskbar;
  HRESULT hr = CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&taskbar));
  if (FAILED(hr) || FAILED(taskbar->HrInit()))
  {
    qWarning() << "Taskbar: ITaskbarList3 unavailable, hr =" << Qt::hex << hr;
    return;
  }
  m_taskbar = taskbar;

  addButtons();
  updateProgress();
}

/////////////////////////////////////////////////////////////////////////////////////////
void WinTaskbar::fillButton(THUMBBUTTON& button, Button which) const
{
  button = {};
  button.dwMask = THB_ICON | THB_TOOLTIP | THB_FLAGS;
  button.iId = ButtonIds[which];
  button.dwFlags = m_active ? THBF_ENABLED : (THBF_HIDDEN | THBF_DISABLED);

  switch (which)
  {
    case Previous:
      button.hIcon = m_previousIcon;
      copyTip(button.szTip, tr("Previous"));
      break;
    case PlayPause:
      button.hIcon = m_paused ? m_playIcon : m_pauseIcon;
      copyTip(button.szTip, m_paused ? tr("Play") : tr("Pause"));
      break;
    case Next:
      button.hIcon = m_nextIcon;
      copyTip(button.szTip, tr("Next"));
      break;
    default:
      break;
  }
}

/////////////////////////////////////////////////////////////////////////////////////////
void WinTaskbar::addButtons()
{
  if (!m_taskbar || m_buttonsAdded)
    return;

  THUMBBUTTON buttons[ButtonCount];
  for (int i = 0; i < ButtonCount; i++)
    fillButton(buttons[i], static_cast<Button>(i));

  // Fails until the taskbar button exists; "TaskbarButtonCreated" then retries.
  // It also fails if this taskbar already has them (the constructor added them and
  // the message came afterwards): then updating them is what is wanted.
  if (SUCCEEDED(m_taskbar->ThumbBarAddButtons(m_hwnd, ButtonCount, buttons)) ||
      SUCCEEDED(m_taskbar->ThumbBarUpdateButtons(m_hwnd, ButtonCount, buttons)))
    m_buttonsAdded = true;
}

/////////////////////////////////////////////////////////////////////////////////////////
void WinTaskbar::updateButtons()
{
  if (!m_taskbar)
    return;
  if (!m_buttonsAdded)
  {
    addButtons();
    return;
  }

  THUMBBUTTON buttons[ButtonCount];
  for (int i = 0; i < ButtonCount; i++)
    fillButton(buttons[i], static_cast<Button>(i));
  m_taskbar->ThumbBarUpdateButtons(m_hwnd, ButtonCount, buttons);
}

/////////////////////////////////////////////////////////////////////////////////////////
void WinTaskbar::updateProgress()
{
  if (!m_taskbar)
    return;

  if (!m_active)
  {
    m_taskbar->SetProgressState(m_hwnd, TBPF_NOPROGRESS);
    return;
  }

  m_taskbar->SetProgressValue(m_hwnd, ULONGLONG(m_permille), 1000);
  m_taskbar->SetProgressState(m_hwnd, m_paused ? TBPF_PAUSED : TBPF_NORMAL);
}

/////////////////////////////////////////////////////////////////////////////////////////
void WinTaskbar::setPlaybackActive(bool active)
{
  if (active == m_active)
    return;
  m_active = active;
  if (!active)
    m_permille = 0;
  updateButtons();
  updateProgress();
}

/////////////////////////////////////////////////////////////////////////////////////////
void WinTaskbar::setPaused(bool paused)
{
  if (paused == m_paused)
    return;
  m_paused = paused;
  updateButtons();
  updateProgress();
}

/////////////////////////////////////////////////////////////////////////////////////////
void WinTaskbar::setProgress(int permille)
{
  permille = qBound(0, permille, 1000);
  // Position updates arrive several times a second; only redraw on a visible change.
  if (permille == m_permille)
    return;
  m_permille = permille;
  if (m_active && m_taskbar)
    m_taskbar->SetProgressValue(m_hwnd, ULONGLONG(m_permille), 1000);
}

/////////////////////////////////////////////////////////////////////////////////////////
bool WinTaskbar::nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result)
{
  if (eventType != "windows_generic_MSG" || !message || !m_hwnd)
    return false;

  const MSG* msg = static_cast<const MSG*>(message);
  if (msg->hwnd != m_hwnd)
    return false;

  if (m_taskbarCreatedMessage && msg->message == m_taskbarCreatedMessage)
  {
    taskbarCreated();
    return false; // let Qt see it too
  }

  if (msg->message == WM_COMMAND && HIWORD(msg->wParam) == THBN_CLICKED)
  {
    const UINT id = LOWORD(msg->wParam);
    if (id < ButtonCount)
    {
      emit buttonClicked(static_cast<Button>(id));
      if (result)
        *result = 0;
      return true;
    }
  }

  return false;
}
