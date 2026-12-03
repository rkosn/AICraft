#include "ui/mainwindow.h"
#include <QApplication>
int main(int argc, char **argv) { QApplication app(argc, argv);app.setOrganizationName("AICraft");app.setApplicationName("Downloader"); MainWindow window; app.setWindowIcon(window.windowIcon()); window.show(); return app.exec(); }