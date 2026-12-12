//
// Created by Tobias Hieta on 18/03/16.
//

#include <QCoreApplication>
#include <QPushButton>
#include <QDesktopServices>

#include "system/SystemComponent.h"
#include "settings/SettingsComponent.h"
#include "ErrorMessage.h"

/////////////////////////////////////////////////////////////////////////////////////////
ErrorMessage::ErrorMessage(const QString& errorMessage, bool allowResetConfig)
  : QMessageBox(nullptr)
{
  setIcon(Critical);
  setText("Jellyfin Desktop hit an error it cannot recover from and must close.");
  setDetailedText(errorMessage);
  QString info = "Help opens the Jellyfin website.";
  if (allowResetConfig)
    info += " Reset saves your current settings to a backup file, restores the defaults "
            "and starts the app again.";
  info += " Abort closes the app.";
  setInformativeText(info);
  setWindowTitle("Jellyfin Desktop error");

  auto exitButton = addButton(Abort);
  auto helpButton = addButton(Help);

  QPushButton* resetButton = nullptr;
  if (allowResetConfig)
    resetButton = addButton(Reset);

  connect(this, &QMessageBox::buttonClicked, [=](QAbstractButton* button)
  {
    if (button == exitButton)
    {
      qApp->quit();
    }
    else if (button == resetButton)
    {
      SettingsComponent::resetAndSaveOldConfiguration();
      SystemComponent::restart();
    }
    else if (button == helpButton)
    {
      QDesktopServices::openUrl(QUrl("https://jellyfin.org"));
    }
  });
}


