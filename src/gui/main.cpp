#include "solver_main_window.h"
#include <QApplication>
#include <QFile>
#include <QMetaType>
#include <memory>
#include <nlohmann/json.hpp>

int main(int argc, char *argv[]) {
  QApplication app(argc, argv);
  qRegisterMetaType<std::shared_ptr<const nlohmann::json>>(
      "std::shared_ptr<const nlohmann::json>");

  QFile styleFile(":/styles/dark.qss");
  if (styleFile.open(QFile::ReadOnly | QFile::Text)) {
    app.setStyleSheet(QString::fromUtf8(styleFile.readAll()));
  }

  MainWindow mainWindow;
  mainWindow.show();

  return app.exec();
}
