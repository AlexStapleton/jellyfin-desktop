
#include <QCoreApplication>
#include <QDebug>
#include "InputCEC.h"
#include "settings/SettingsComponent.h"
#include "power/PowerComponent.h"

struct KeyAction
{
  QString action;
  bool hasLongPress;
};

static QMap<int, KeyAction> g_cecKeyMap   { \
                                        { CEC_USER_CONTROL_CODE_SELECT , { INPUT_KEY_SELECT , false } } , \
                                        { CEC_USER_CONTROL_CODE_UP , { INPUT_KEY_UP , false } } , \
                                        { CEC_USER_CONTROL_CODE_DOWN , { INPUT_KEY_DOWN , false } } , \
                                        { CEC_USER_CONTROL_CODE_LEFT , { INPUT_KEY_LEFT , false } } , \
                                        { CEC_USER_CONTROL_CODE_RIGHT , { INPUT_KEY_RIGHT , false } } , \
                                        { CEC_USER_CONTROL_CODE_SETUP_MENU , { INPUT_KEY_MENU , false } } , \
                                        { CEC_USER_CONTROL_CODE_PLAY , { INPUT_KEY_PLAY , false } } , \
                                        { CEC_USER_CONTROL_CODE_PAUSE , { INPUT_KEY_PAUSE , false } } , \
                                        { CEC_USER_CONTROL_CODE_STOP , { INPUT_KEY_STOP , false } } , \
                                        { CEC_USER_CONTROL_CODE_EXIT , { INPUT_KEY_BACK , false } } , \
                                        { CEC_USER_CONTROL_CODE_FAST_FORWARD , { INPUT_KEY_SEEKFWD , false } } , \
                                        { CEC_USER_CONTROL_CODE_REWIND , { INPUT_KEY_SEEKBCK , false } } , \
                                        { CEC_USER_CONTROL_CODE_DISPLAY_INFORMATION , { INPUT_KEY_INFO , false } } , \
                                        { CEC_USER_CONTROL_CODE_FORWARD , { INPUT_KEY_NEXT , false } } , \
                                        { CEC_USER_CONTROL_CODE_BACKWARD , { INPUT_KEY_PREV , false } } , \
                                        { CEC_USER_CONTROL_CODE_F1_BLUE , { INPUT_KEY_BLUE , false } } , \
                                        { CEC_USER_CONTROL_CODE_F2_RED , { INPUT_KEY_RED , false } } , \
                                        { CEC_USER_CONTROL_CODE_F3_GREEN , { INPUT_KEY_GREEN , false } } , \
                                        { CEC_USER_CONTROL_CODE_F4_YELLOW , { INPUT_KEY_YELLOW , false } } , \
                                        { CEC_USER_CONTROL_CODE_SUB_PICTURE, { INPUT_KEY_SUBTITLES , false } } , \
                                        { CEC_USER_CONTROL_CODE_ROOT_MENU, { INPUT_KEY_HOME , false } }, \
                                        { CEC_USER_CONTROL_CODE_NUMBER0, { INPUT_KEY_0 , false } } ,  \
                                        { CEC_USER_CONTROL_CODE_NUMBER1, { INPUT_KEY_1 , false } } , \
                                        { CEC_USER_CONTROL_CODE_NUMBER2, { INPUT_KEY_2 , false } } , \
                                        { CEC_USER_CONTROL_CODE_NUMBER3, { INPUT_KEY_3 , false } } , \
                                        { CEC_USER_CONTROL_CODE_NUMBER4, { INPUT_KEY_4 , false } } , \
                                        { CEC_USER_CONTROL_CODE_NUMBER5, { INPUT_KEY_5 , false } } , \
                                        { CEC_USER_CONTROL_CODE_NUMBER6, { INPUT_KEY_6 , false } } , \
                                        { CEC_USER_CONTROL_CODE_NUMBER7, { INPUT_KEY_7 , false } } , \
                                        { CEC_USER_CONTROL_CODE_NUMBER8, { INPUT_KEY_8 , false } } , \
                                        { CEC_USER_CONTROL_CODE_NUMBER9, { INPUT_KEY_9 , false } } , \
                                        { CEC_USER_CONTROL_CODE_ELECTRONIC_PROGRAM_GUIDE, { INPUT_KEY_GUIDE , false } } \
                                        };

//////////////////////////////////////////////////////////////////////////////////////////////////
InputCEC::InputCEC(QObject *parent) : InputBase(parent)
{
  m_cecThread = new QThread(this);
  m_cecThread->setObjectName("InputCEC");

  m_cecWorker = new InputCECWorker(nullptr);
  m_cecWorker->moveToThread(m_cecThread);

  m_cecThread->start(QThread::LowPriority);
  connect(m_cecWorker, &InputCECWorker::receivedInput, this, &InputCEC::receivedInput);
}

//////////////////////////////////////////////////////////////////////////////////////////////////
bool InputCEC::initInput()
{
  return QMetaObject::invokeMethod(m_cecWorker, "init", Qt::QueuedConnection);
}

/////////////////////////////////////////////////////////////////////////////////////////
InputCEC::~InputCEC()
{
  QMetaObject::invokeMethod(m_cecWorker, "closeCec", Qt::BlockingQueuedConnection);

  m_cecThread->exit(0);
  m_cecThread->wait();

  delete m_cecWorker;
}

/////////////////////////////////////////////////////////////////////////////////////////
bool InputCECWorker::init()
{
  m_configuration.Clear();
  m_callbacks.Clear();

  m_verboseLogging = SettingsComponent::Get().value(SETTINGS_SECTION_CEC, "verbose_logging").toBool();
  // CecCommand() runs on libCEC's thread, where SettingsComponent must not be read.
  m_useKeyUpDown = SettingsComponent::Get().value(SETTINGS_SECTION_CEC, "usekeyupdown").toBool();

  m_configuration.clientVersion = LIBCEC_VERSION_CURRENT;
  qstrcpy(m_configuration.strDeviceName, "Jellyfin");
  m_configuration.bActivateSource = 0;
  m_callbacks.logMessage = &CecLogMessage;
  m_callbacks.commandReceived = &CecCommand;
  m_callbacks.alert = &CecAlert;
  m_configuration.callbackParam = this;
  m_configuration.callbacks = &m_callbacks;
  m_configuration.deviceTypes.Add(CEC_DEVICE_TYPE_RECORDING_DEVICE);
  m_configuration.bAutodetectAddress =  CEC_DEFAULT_SETTING_AUTODETECT_ADDRESS;
  m_configuration.iPhysicalAddress = CEC_PHYSICAL_ADDRESS_TV;
  m_configuration.baseDevice = CECDEVICE_AUDIOSYSTEM;
  m_configuration.bActivateSource = static_cast<uint8_t>(SettingsComponent::Get().value(SETTINGS_SECTION_CEC, "activatesource").toBool());
  m_configuration.iHDMIPort = static_cast<quint8>(SettingsComponent::Get().value(SETTINGS_SECTION_CEC, "hdmiport").toInt());

  // open libcec
  m_adapter = static_cast<ICECAdapter*>(CECInitialise(&m_configuration));
  if (!m_adapter)
  {
    qCritical() << "Unable to initialize libCEC.";
    return false;
  }

  qInfo() << "libCEC was successfully initialized, found version"
              << m_configuration.serverVersion;

  // init video on targets that need this
  m_adapter->InitVideoStandalone();

  // Keep track of attached/removed adapters. The timer is single-shot so the delay can
  // back off while no adapter can be opened.
  m_timer = new QTimer(this);
  m_timer->setSingleShot(true);
  connect(m_timer, &QTimer::timeout, this, &InputCECWorker::checkAdapter);

  // check for attached adapters
  checkAdapter();

  return true;
}

//////////////////////////////////////////////////////////////////////////////////////////////////
void InputCECWorker::closeCec()
{
  if (m_timer)
  {
    m_timer->stop();
    delete m_timer;
    m_timer = nullptr;
  }

  if (m_adapter)
  {
    qDebug() << "Closing libCEC.";
    m_adapterPort.clear();
    CECDestroy(m_adapter);
    m_adapter = nullptr;
  }
}

//////////////////////////////////////////////////////////////////////////////////////////////////
void InputCECWorker::setAdapterState(AdapterState state, const QString& port)
{
  // Retries can run for as long as the app does (TV off, adapter unplugged), so only log
  // when the outcome changes, not on every attempt.
  bool changed = (state != m_adapterState) || (port != m_adapterStatePort);
  m_adapterState = state;
  m_adapterStatePort = port;

  // libCEC logs its own errors for a failed open; after the first failure, keep them
  // quiet on the retries until the adapter opens or goes away.
  m_quietLibErrors = (state == AdapterState::OpenFailed);

  if (!changed)
    return;

  switch (state)
  {
    case AdapterState::NoAdapter:
      qInfo() << "libCEC found no CEC adapter; will keep looking.";
      break;

    case AdapterState::OpenFailed:
      qCritical() << "Opening CEC device" << port << "failed; will retry with back-off.";
      break;

    case AdapterState::Opened:
      qInfo() << "CEC device" << port << "was successfully opened";
      break;

    default:
      break;
  }
}

//////////////////////////////////////////////////////////////////////////////////////////////////
void InputCECWorker::scheduleCheck(int delayMs)
{
  if (m_timer)
    m_timer->start(delayMs);
}

//////////////////////////////////////////////////////////////////////////////////////////////////
bool InputCECWorker::openAdapter()
{
  // try to find devices. The first scan is a full one; later ones run while retrying, so
  // use a quick scan that doesn't open each adapter.
  cec_adapter_descriptor devices[10];
  int devicesCount = m_adapter->DetectAdapters(devices, 10, nullptr, m_scannedOnce);
  m_scannedOnce = true;

  if (devicesCount <= 0)
  {
    setAdapterState(AdapterState::NoAdapter, QString());
    return false;
  }

  QString port = QString::fromUtf8(devices[0].strComName);
  if (m_adapterState != AdapterState::OpenFailed || port != m_adapterStatePort)
    qInfo() << "libCEC found" << devicesCount << "CEC adapters.";

  // open first adapter
  if (m_adapter->Open(port.toStdString().c_str(), CEC_OPEN_TIMEOUT_MS))
  {
    m_adapterPort = port;
    setAdapterState(AdapterState::Opened, port);
    return true;
  }

  // Leave the port empty so checkAdapter() tries again later (the TV may be off or the
  // port busy at startup); otherwise CEC stayed dead until a restart.
  m_adapterPort.clear();
  setAdapterState(AdapterState::OpenFailed, port);
  return false;
}

//////////////////////////////////////////////////////////////////////////////////////////////////
void InputCECWorker::closeAdapter()
{
  // Called on the worker thread (CecAlert posts it here). libCEC can also raise these
  // alerts while a retry fails to open the port; that retry is already scheduled with
  // back-off, so only react when an adapter was actually open.
  if (m_adapterPort.isEmpty())
    return;

  m_adapterPort.clear();
  m_retryDelayMs = CEC_RETRY_MIN_MS;
  scheduleCheck(m_retryDelayMs);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void InputCECWorker::checkAdapter()
{
  if (!m_adapter)
    return;

  if (m_adapterPort.isEmpty())
  {
    m_adapter->Close();

    if (openAdapter())
    {
      m_retryDelayMs = CEC_RETRY_MIN_MS;
    }
    else
    {
      // Back off: 10 s, 20 s, 40 s ... up to 5 minutes.
      scheduleCheck(m_retryDelayMs);
      m_retryDelayMs = qMin(m_retryDelayMs * 2, CEC_RETRY_MAX_MS);
      return;
    }
  }

  scheduleCheck(CEC_RETRY_MIN_MS);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void InputCECWorker::sendReceivedInput(const QString &source, const QString &keycode, InputBase::InputkeyState keyState)
{
  emit receivedInput(source, keycode, keyState);
}

///////////////////////////////////////////////////////////////////////////////////////////////////
QString InputCECWorker::getCommandString(cec_user_control_code code)
{
  QString key;

  if (g_cecKeyMap.contains(code))
  {
    KeyAction keyaction = g_cecKeyMap[code];
    key = keyaction.action;
  }

  return key;
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void InputCECWorker::CecLogMessage(void* cbParam, const cec_log_message *message)
{
  auto *cec = static_cast<InputCECWorker*>(cbParam);

  Q_ASSERT(cec);

  switch (message->level)
  {
    case CEC_LOG_ERROR:
      if (!cec->m_quietLibErrors)
        qCritical() << "libCEC ERROR:" << message->message;
      else if (cec->m_verboseLogging)
        qDebug() << "libCEC ERROR (repeated):" << message->message;
      break;

    case CEC_LOG_WARNING:
      qWarning() << "libCEC WARNING:" << message->message;
      break;

    case CEC_LOG_NOTICE:
      qInfo() << "libCEC NOTICE:" << message->message;
      break;

    case CEC_LOG_DEBUG:
      if (cec->m_verboseLogging)
      {
        qDebug() << "libCEC DEBUG:" << message->message;
      }
      break;

    case CEC_LOG_TRAFFIC:
      break;

    default:
      break;
  }

  return;
}

///////////////////////////////////////////////////////////////////////////////////////////////////
QString InputCECWorker::getCommandParamsList(const cec_command *command)
{
  QString output = QString("%1 parameter(s) :").arg(command->parameters.size);

  if (command->parameters.size)
  {
    for (int i=0; i<command->parameters.size; i++)
      output += QString("[%1]=%2").arg(i).arg(QString::number(command->parameters[i], 16).toUpper());
  }

  return output;
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void InputCECWorker::CecCommand(void *cbParam, const cec_command *command)
{
  // Runs on libCEC's thread: only read members that are fixed after init(), and post
  // anything else to the thread that owns it. receivedInput is delivered queued.
  QString cmdString, keyCode;
  auto cec = static_cast<InputCECWorker*>(cbParam);
  Q_ASSERT(cec);
  bool useUpDown = cec->m_useKeyUpDown;

  if (cec->m_verboseLogging)
  {
    qDebug() << "CecCommand received " << QString::number(command->opcode, 16).toUpper() << "," << cec->getCommandParamsList(command);
  }

  switch(command->opcode)
  {
    case CEC_OPCODE_PLAY:
      cec->sendReceivedInput(CEC_INPUT_NAME, INPUT_KEY_PLAY, InputBase::KeyPressed);
      break;

    case CEC_OPCODE_DECK_CONTROL:
      if (command->parameters.size)
      {
        switch(command->parameters[0])
        {
          case CEC_DECK_CONTROL_MODE_SKIP_FORWARD_WIND:
            keyCode = INPUT_KEY_SEEKFWD;
            break;

          case CEC_DECK_CONTROL_MODE_SKIP_REVERSE_REWIND:
            keyCode = INPUT_KEY_SEEKBCK;
            break;

          case CEC_DECK_CONTROL_MODE_STOP:
            keyCode = INPUT_KEY_STOP;
            break;

          default:
            break;
        }

        if (!keyCode.isEmpty())
        {
          // We don't have up & down events for those special keys
          // so we just fake them
          cec->sendReceivedInput(CEC_INPUT_NAME, keyCode, InputBase::KeyPressed);
        }
      }
      break;

    case CEC_OPCODE_VENDOR_REMOTE_BUTTON_DOWN:
    case CEC_OPCODE_USER_CONTROL_PRESSED:
    case CEC_OPCODE_USER_CONTROL_RELEASE:
    case CEC_OPCODE_VENDOR_REMOTE_BUTTON_UP:
    {
      bool down = (command->opcode == CEC_OPCODE_VENDOR_REMOTE_BUTTON_DOWN) ||
                  (command->opcode == CEC_OPCODE_USER_CONTROL_PRESSED);


      if (cec->m_verboseLogging)
      {
        qDebug() << "CecCommand button (Down= " << down << ")" << cec->getCommandParamsList(command);
      }

      if (command->parameters.size && down)
      {
        switch(command->parameters[0])
        {
          // samsung Return key
          case CEC_USER_CONTROL_CODE_AN_RETURN:
            if (useUpDown)
              cec->sendReceivedInput(CEC_INPUT_NAME, INPUT_KEY_BACK, down ? InputBase::KeyDown : InputBase::KeyUp);
            else if (down)
              cec->sendReceivedInput(CEC_INPUT_NAME, INPUT_KEY_BACK, InputBase::KeyPressed);

            return;
            break;

          default:
            break;
        }
      }

      cmdString = cec->getCommandString(static_cast<cec_user_control_code>(command->parameters[0]));

      if (!cmdString.isEmpty())
      {
        if (useUpDown)
          cec->sendReceivedInput(CEC_INPUT_NAME, cmdString, down ? InputBase::KeyDown : InputBase::KeyUp);
        else if (down)
          cec->sendReceivedInput(CEC_INPUT_NAME, cmdString, InputBase::KeyPressed);
      }
    }
      break;

    case CEC_OPCODE_GIVE_OSD_NAME:          // ignore those known commands (only pollng from TV)
    case CEC_OPCODE_GIVE_PHYSICAL_ADDRESS:
      break;

    case CEC_OPCODE_STANDBY:
      qDebug() << "CecCommand : Got a standby Request";
      // Settings and PowerComponent live on the GUI thread.
      QMetaObject::invokeMethod(qApp, []()
      {
        if ((SettingsComponent::Get().value(SETTINGS_SECTION_CEC, "suspendonstandby").toBool()) && PowerComponent::Get().canSuspend())
        {
          PowerComponent::Get().Suspend();
        }
        else if ((SettingsComponent::Get().value(SETTINGS_SECTION_CEC, "poweroffonstandby").toBool()) && PowerComponent::Get().canPowerOff())
        {
          PowerComponent::Get().PowerOff();
        }
      }, Qt::QueuedConnection);
      break;

    default:
      qDebug() << "Unhandled CEC command " << command->opcode << ", " << cec->getCommandParamsList(command);
      break;
  }

  return;
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void InputCECWorker::CecAlert(void *cbParam, const libcec_alert type, const libcec_parameter param)
{
  (void)param;
  bool reopen = false;

  switch (type)
  {
    case CEC_ALERT_SERVICE_DEVICE:
      qCritical() << "libCEC : Alert CEC_ALERT_SERVICE_DEVICE";
      break;

    case CEC_ALERT_CONNECTION_LOST:
      qCritical() << "libCEC : Alert CEC_ALERT_CONNECTION_LOST";
      reopen = true;
      break;

    case CEC_ALERT_PERMISSION_ERROR:
      qCritical() << "libCEC : Alert CEC_ALERT_PERMISSION_ERROR";
      reopen = true;
      break;

    case CEC_ALERT_PORT_BUSY:
      qCritical() << "libCEC : Alert CEC_ALERT_PORT_BUSY";
      reopen = true;
      break;

    default:
      break;
  }

  if (reopen)
  {
    qDebug() << "libCEC : Reopening adapter";
    auto cec = static_cast<InputCECWorker*>(cbParam);
    // Runs on libCEC's thread; m_adapterPort belongs to the worker thread.
    if (cec)
      QMetaObject::invokeMethod(cec, [cec]() { cec->closeAdapter(); }, Qt::QueuedConnection);
  }

  return;
}
