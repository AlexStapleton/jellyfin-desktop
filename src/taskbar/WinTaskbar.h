#ifndef WINTASKBAR_H
#define WINTASKBAR_H

// Windows taskbar integration for one window: a progress bar on the taskbar button
// and Previous / Play-Pause / Next buttons in the window's thumbnail toolbar.
//
// Qt 5 had QWinTaskbarButton and QWinThumbnailToolBar (QtWinExtras); Qt 6 dropped
// them, and this replaces them with the Windows API they wrapped, ITaskbarList3.
//
// The taskbar only accepts thumbnail buttons once it has created the window's
// taskbar button, which it announces with the registered "TaskbarButtonCreated"
// message (sent again if Explorer restarts). Clicks arrive as WM_COMMAND with
// THBN_CLICKED. Both reach Qt's window procedure, so a native event filter sees them.

#include <QObject>
#include <QAbstractNativeEventFilter>
#include <QIcon>
#include <QString>

#include <windows.h>
#include <shobjidl.h>
#include <wrl/client.h>

class QWindow;

class WinTaskbar : public QObject, public QAbstractNativeEventFilter
{
  Q_OBJECT
public:
  enum Button
  {
    Previous = 0,
    PlayPause,
    Next,
    ButtonCount
  };

  explicit WinTaskbar(QWindow* window, QObject* parent = nullptr);
  ~WinTaskbar() override;

  // Thumbnail buttons and the progress bar are shown only while something plays.
  void setPlaybackActive(bool active);
  // Switches the middle button between Pause and Play and marks the progress paused.
  void setPaused(bool paused);
  // Progress of the current item, 0..1000.
  void setProgress(int permille);

  bool nativeEventFilter(const QByteArray& eventType, void* message, qintptr* result) override;

signals:
  void buttonClicked(WinTaskbar::Button button);

private:
  void taskbarCreated();
  void addButtons();
  void updateButtons();
  void updateProgress();
  void fillButton(THUMBBUTTON& button, Button which) const;
  HICON makeIcon(const QIcon& icon, int size) const;

  HWND m_hwnd = nullptr;
  UINT m_taskbarCreatedMessage = 0;
  Microsoft::WRL::ComPtr<ITaskbarList3> m_taskbar;
  bool m_buttonsAdded = false;

  bool m_active = false;
  bool m_paused = false;
  int m_permille = 0;

  HICON m_previousIcon = nullptr;
  HICON m_nextIcon = nullptr;
  HICON m_playIcon = nullptr;
  HICON m_pauseIcon = nullptr;
};

#endif // WINTASKBAR_H
