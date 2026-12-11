#include <QDebug>
#include <QGuiApplication>
#include <utility>
#include "InputComponent.h"

#include <QSet>
#include "settings/SettingsComponent.h"
#include "system/SystemComponent.h"
#include "power/PowerComponent.h"
#include "InputKeyboard.h"
#include "InputSocket.h"

#ifdef Q_OS_MAC
#include "apple/InputAppleRemote.h"
#include "apple/InputAppleMediaKeys.h"
#endif

#ifdef HAVE_SDL
#include "InputSDL.h"
#endif

#ifdef HAVE_LIRC
#include "InputLIRC.h"
#endif

#ifdef HAVE_CEC
#include "InputCEC.h"
#endif

#define LONG_HOLD_MSEC 500
#define INITAL_AUTOREPEAT_MSEC 650

// Synthetic key repeat events are emitted at 60ms intervals. The interval is
// half of the fastest press-and-release time. Empirical key repeat intervals:
//   * Key hold on macOS wireless USB keyboard with fastest key repeat preference: ~35s
//   * Press and release on macOS wireless USB keyboard (like a meth monkey): ~120ms
//   * Key hold on macOS Apple TV IR remote + FLiRC (3.8 firmware) with fastest key repeat preference: ~35s
//   * Press and release on macOS Apple TV IR remote + FLiRC (3.8 firmware): ~150ms
//
#define AUTOREPEAT_MSEC 60

///////////////////////////////////////////////////////////////////////////////////////////////////
InputComponent::InputComponent(QObject* parent) : ComponentBase(parent)
{
  m_mappings = new InputMapping(this);

  // for auto-repeating inputs
  //
  m_autoRepeatTimer = new QTimer(this);
  connect(m_autoRepeatTimer, &QTimer::timeout, this, [this]()
  {
    if (!m_autoRepeatActions.isEmpty())
    {
      qDebug() << "Emit input action (autorepeat):" << m_autoRepeatActions;
      dispatchMappedActions(m_autoRepeatActions, /*forwardToWeb=*/true, /*repeating=*/true);
    }

    m_autoRepeatTimer->setInterval(AUTOREPEAT_MSEC);
  });
}

///////////////////////////////////////////////////////////////////////////////////////////////////
bool InputComponent::addInput(InputBase* base)
{
  if (!base->initInput())
  {
    qWarning() << "Failed to init input:" << base->inputName();
    return false;
  }

  qInfo() << "Successfully inited input:" << base->inputName();
  m_inputs.push_back(base);

  // we connect to the provider receivedInput signal, then we check if the name
  // needs to be remaped in remapInput and then finally send it out to JS land.
  //
  connect(base, &InputBase::receivedInput, this, &InputComponent::remapInput);

  return true;
}

///////////////////////////////////////////////////////////////////////////////////////////////////
bool InputComponent::componentInitialize()
{
  // load our input mappings
  m_mappings->loadMappings();

  // A key held while the window loses focus (Alt-Tab) never sends its release to us, so
  // the auto-repeat would run until the next key release.
  if (qGuiApp)
  {
    connect(qGuiApp, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state)
    {
      if (state != Qt::ApplicationActive)
        cancelHeldInput();
    });
  }

  addInput(&InputKeyboard::Get());
  addInput(new InputSocket(this));

#ifdef Q_OS_MAC
  addInput(new InputAppleRemote(this));
  addInput(new InputAppleMediaKeys(this));
#endif
#ifdef HAVE_SDL
  if (SettingsComponent::Get().value(SETTINGS_SECTION_MAIN, "sdlEnabled").toBool())
    addInput(new InputSDL(this));
#endif
#ifdef HAVE_LIRC
  addInput(new InputLIRC(this));
#endif
#ifdef HAVE_CEC
  if (SettingsComponent::Get().value(SETTINGS_SECTION_CEC, "enable").toBool())
    addInput(new InputCEC(this));
#endif

  return true;
}

/////////////////////////////////////////////////////////////////////////////////////////
bool InputComponent::handleHostAction(const QString& action, bool forwardToWeb, bool repeating)
{
  if (action.startsWith("host:"))
  {
    QStringList argList = action.mid(5).split(" ");
    QString hostCommand = argList.value(0);
    QString hostArguments;

    if (argList.size() > 1)
    {
      argList.pop_front();
      hostArguments = argList.join(" ");
    }

    const auto nativeCommand = m_nativeHostCommands.constFind(hostCommand);
    if (nativeCommand != m_nativeHostCommands.cend())
    {
      // A held key should not repeatedly start a native script.
      if (!repeating)
        nativeCommand.value()(hostArguments);
      return true;
    }

    if (forwardToWeb)
      return false;

    qDebug() << "Got host command:" << hostCommand << "arguments:" << hostArguments;
    if (m_hostCommands.contains(hostCommand))
    {
      ReceiverSlot* recvSlot = m_hostCommands.value(hostCommand);
      if (recvSlot)
      {
        if (recvSlot->m_function)
        {
          qDebug() << "Invoking anonymous function";
          recvSlot->m_function();
        }
        else
        {
          qDebug() << "Invoking slot" << qPrintable(recvSlot->m_slot.data());

          bool success;
          if (recvSlot->m_hasArguments)
          {
            success = QMetaObject::invokeMethod(recvSlot->m_receiver, recvSlot->m_slot.data(),
                                                Qt::AutoConnection, Q_ARG(const QString&, hostArguments));
          }
          else
          {
            success = QMetaObject::invokeMethod(recvSlot->m_receiver, recvSlot->m_slot.data(),
                                                Qt::AutoConnection);
          }

          if (!success)
          {
            qCritical() << "Invoking slot" << qPrintable(recvSlot->m_slot.data()) << "failed!";
          }
        }
      }
    }
    else
    {
      qWarning() << "No such host command:" << hostCommand;
    }
    return true;
  }
  return false;
}

///////////////////////////////////////////////////////////////////////////////////////////////////
void InputComponent::remapInput(const QString &source, const QString &keycode, InputBase::InputkeyState keyState)
{
  qDebug() << "Input received: source:" << source << "keycode:" << keycode << ":" << keyState;

  emit receivedInput();

  if (keyState == InputBase::KeyUp)
  {
    cancelAutoRepeat();

    if (!m_currentLongPressAction.isEmpty())
    {
      QString type;
      if (m_longHoldTimer.elapsed() > LONG_HOLD_MSEC)
        type = "long";
      else
        type = "short";

      QString action = m_currentLongPressAction.value(type).toString();

      m_currentLongPressAction.clear();

      qDebug() << "Emit input action (" + type + "):" << action;
      dispatchMappedActions(QStringList{action}, /*forwardToWeb=*/true);
    }

    return;
  }

  QStringList queuedActions;
  m_autoRepeatActions.clear();

  auto actions = m_mappings->mapToAction(source, keycode);
  for (const auto& action : actions)
  {
    if (action.typeId() == QMetaType::QString)
    {
      queuedActions.append(action.toString());
      if (isRepeatableAction(action.toString()))
        m_autoRepeatActions.append(action.toString());
    }
    else if (action.typeId() == QMetaType::QVariantMap)
    {
      QVariantMap map = action.toMap();
      if (map.contains("long"))
      {
        // Don't overwrite long actions if there was no key up event yet.
        // (It could be a key autorepeated by Qt.)
        if (m_currentLongPressAction.isEmpty())
        {
          m_longHoldTimer.start();
          m_currentLongPressAction = map;
        }
      }
      else if (map.contains("short"))
      {
        queuedActions.append(map.value("short").toString());
      }
    }
    else if (action.typeId() == QMetaType::QVariantList)
    {
      queuedActions.append(action.toStringList());
    }
  }

  if (!m_autoRepeatActions.isEmpty() && keyState != InputBase::KeyPressed
      && SettingsComponent::Get().value(SETTINGS_SECTION_MAIN, "enableInputRepeat").toBool())
    m_autoRepeatTimer->start(INITAL_AUTOREPEAT_MSEC);

  dispatchMappedActions(queuedActions, SystemComponent::Get().isWebClientConnected());
}

/////////////////////////////////////////////////////////////////////////////////////////
void InputComponent::dispatchMappedActions(const QStringList& actions, bool forwardToWeb, bool repeating)
{
  QStringList webActions;
  for (const auto& action : actions)
  {
    if (!handleHostAction(action, forwardToWeb, repeating) && forwardToWeb)
      webActions.append(action);
  }

  if (!webActions.isEmpty())
    emit hostInput(webActions);
}

/////////////////////////////////////////////////////////////////////////////////////////
void InputComponent::sendAction(const QString action)
{
  QStringList actionsToSend;
  actionsToSend.append(action);
  emit hostInput(actionsToSend);
}

/////////////////////////////////////////////////////////////////////////////////////////
void InputComponent::setVolume(int volume)
{
  qDebug() << "InputComponent: setVolume" << volume;
  emit volumeChanged(volume);
}

/////////////////////////////////////////////////////////////////////////////////////////
void InputComponent::seekTo(qint64 position)
{
  qDebug() << "InputComponent: seekTo" << position << "ms";
  emit positionSeek(position);
}

/////////////////////////////////////////////////////////////////////////////////////////
void InputComponent::setRate(double rate)
{
  qDebug() << "InputComponent: setRate" << rate;
  emit rateChanged(rate);
}

/////////////////////////////////////////////////////////////////////////////////////////
void InputComponent::registerHostCommand(const QString& command, QObject* receiver, const char* slot)
{
  auto  recvSlot = new ReceiverSlot;
  recvSlot->m_receiver = receiver;
  recvSlot->m_slot = QMetaObject::normalizedSignature(slot);
  recvSlot->m_hasArguments = false;

  qDebug() << "Adding host command:" << qPrintable(command) << "mapped to"
               << qPrintable(QString(receiver->metaObject()->className()) + "::" + recvSlot->m_slot);

  m_hostCommands.insert(command, recvSlot);

  auto slotWithArgs = QString("%1(QString)").arg(QString::fromLatin1(recvSlot->m_slot)).toLatin1();
  auto slotWithoutArgs = QString("%1()").arg(QString::fromLatin1(recvSlot->m_slot)).toLatin1();
  if (recvSlot->m_receiver->metaObject()->indexOfMethod(slotWithArgs.data()) != -1)
  {
    qDebug() << "Host command maps to method with an argument.";
    recvSlot->m_hasArguments = true;
  }
  else if (recvSlot->m_receiver->metaObject()->indexOfMethod(slotWithoutArgs.data()) != -1)
  {
    qDebug() << "Host command maps to method without arguments.";
  }
  else
  {
    qCritical() << "Slot for host command" << command << "missing, or has incorrect signature:"
                << receiver->metaObject()->className() << "::" << slot;
  }
}

/////////////////////////////////////////////////////////////////////////////////////////
void InputComponent::registerHostCommand(const QString& command, std::function<void(void)> function)
{
  auto recvSlot = new ReceiverSlot;
  recvSlot->m_function = function;
  qDebug() << "Adding host command:" << qPrintable(command) << "mapped to anonymous function";
  m_hostCommands.insert(command, recvSlot);
}

/////////////////////////////////////////////////////////////////////////////////////////
void InputComponent::registerNativeHostCommand(const QString& command, std::function<void(const QString&)> function)
{
  m_nativeHostCommands.insert(command, std::move(function));
}

/////////////////////////////////////////////////////////////////////////////////////////
bool InputComponent::isRepeatableAction(const QString& action)
{
  static const QSet<QString> repeatable = {
    "up", "down", "left", "right",
    "seek_forward", "seek_backward", "step_forward", "step_backward",
    "increase_volume", "decrease_volume",
    "increase_audio_delay", "decrease_audio_delay",
    "increase_subtitles_delay", "decrease_subtitles_delay",
  };
  return repeatable.contains(action);
}

/////////////////////////////////////////////////////////////////////////////////////////
void InputComponent::cancelAutoRepeat()
{
  m_autoRepeatTimer->stop();
  m_autoRepeatActions.clear();
}

/////////////////////////////////////////////////////////////////////////////////////////
void InputComponent::cancelHeldInput()
{
  cancelAutoRepeat();
  m_currentLongPressAction.clear();
}
