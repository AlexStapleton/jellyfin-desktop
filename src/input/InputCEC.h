#ifndef INPUTCEC_H
#define INPUTCEC_H

#include <QMutex>
#include <QTimer>
#include <atomic>
#include "input/InputComponent.h"
#include <libcec/cec.h>

using namespace CEC;

#define CEC_LONGPRESS_DURATION 1000  // duration after keypress is considerered as long

#define CEC_INPUT_NAME "CEC"

// The adapter is re-checked every CEC_RETRY_MIN_MS; after a failed open the delay doubles
// up to CEC_RETRY_MAX_MS and goes back to the minimum once an adapter opens.
#define CEC_RETRY_MIN_MS (10 * 1000)
#define CEC_RETRY_MAX_MS (5 * 60 * 1000)
#define CEC_OPEN_TIMEOUT_MS 3000

class InputCECWorker;

///////////////////////////////////////////////////////////////////////////////////////////////////
class InputCEC : public InputBase
{
public:
  explicit InputCEC(QObject* parent);
  ~InputCEC();

  const char* inputName() override { return CEC_INPUT_NAME; }
  bool initInput() override;


private:
  QThread* m_cecThread;
  InputCECWorker* m_cecWorker;
};

/////////////////////////////////////////////////////////////////////////////////////////
class InputCECWorker : public QObject
{
Q_OBJECT
public:
  explicit InputCECWorker(QObject* parent = nullptr) : QObject(parent)
  {
  }

  Q_SLOT bool init();
  Q_SIGNAL void receivedInput(const QString& source, const QString& keycode, InputBase::InputkeyState keyState);
  Q_SLOT void closeCec();

public slots:
  void checkAdapter();

private:
  enum class AdapterState { Unknown, NoAdapter, OpenFailed, Opened };

  bool openAdapter();
  void closeAdapter();
  void setAdapterState(AdapterState state, const QString& port);
  void scheduleCheck(int delayMs);

  QString getCommandString(cec_user_control_code code);
  void sendReceivedInput(const QString& source, const QString& keycode, InputBase::InputkeyState keyState);
  QString getCommandParamsList(const cec_command *command);

  // libcec callbacks
  static void CecLogMessage(void* cbParam, const cec_log_message *message);
  static void CecCommand(void* cbParam, const cec_command *command);
  static void CecAlert(void* cbParam, const libcec_alert type, const libcec_parameter param);

  libcec_configuration m_configuration;
  ICECCallbacks m_callbacks;
  ICECAdapter* m_adapter = nullptr;

  // Only touched on the worker thread. libCEC callbacks run on libCEC's own thread and
  // post their work here (or to the GUI thread) instead of touching these.
  QString m_adapterPort;
  QTimer* m_timer = nullptr;
  int m_retryDelayMs = CEC_RETRY_MIN_MS;
  bool m_scannedOnce = false;
  AdapterState m_adapterState = AdapterState::Unknown;
  QString m_adapterStatePort;

  // Written in init() before libCEC is started, read-only afterwards.
  bool m_verboseLogging = false;
  bool m_useKeyUpDown = false;

  // Set while retrying an adapter that already failed, so libCEC's own error lines
  // for the same failure are not logged again on every retry.
  std::atomic<bool> m_quietLibErrors{false};
};

#endif // INPUTCEC_H
