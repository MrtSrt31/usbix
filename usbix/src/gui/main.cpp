// Usbix GUI entry point
// Copyright (C) 2026 Usbix contributors. Derived from Rufus (C) Pete Batard. GPLv3.
#include <QApplication>
#include <QIcon>
#include <QTimer>

#include "mainwindow.h"

int main(int argc, char** argv) {
  QApplication app(argc, argv);
  QApplication::setApplicationName("Usbix");
  QApplication::setApplicationVersion(USBIX_VERSION);
  QApplication::setDesktopFileName("usbix");
  QIcon icon(USBIX_ICON_PNG);
  if (icon.isNull()) icon = QIcon(QApplication::applicationDirPath() + "/../Resources/usbix.png");
  if (icon.isNull()) icon = QIcon::fromTheme("usbix");
  QApplication::setWindowIcon(icon);
  MainWindow w;
  w.show();
  // `Usbix image.iso` (or "Open with") preselects the image
  if (argc > 1) w.openImage(QString::fromLocal8Bit(argv[1]));
  // Test hook: save a screenshot of the window and quit
  if (qEnvironmentVariableIsSet("USBIX_SCREENSHOT")) {
    QTimer::singleShot(qEnvironmentVariableIntValue("USBIX_SCREENSHOT_DELAY") > 0 ? qEnvironmentVariableIntValue("USBIX_SCREENSHOT_DELAY") : 2500, [&] {
      w.grab().save(qEnvironmentVariable("USBIX_SCREENSHOT"));
      app.quit();
    });
  }
  return app.exec();
}
