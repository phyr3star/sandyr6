#include "companion_window.hpp"

#include <QApplication>
#include <QFileInfo>
#include <QGuiApplication>
#include <clocale>
#include <cstdlib>

int main(int argc, char* argv[]) {
    if (!std::getenv("QT_QPA_PLATFORM")) {
        setenv("QT_QPA_PLATFORM", "wayland;xcb", 0);
    }

    QApplication app(argc, argv);
    std::setlocale(LC_NUMERIC, "C");
    app.setApplicationName("halot-r6-companion");
    app.setApplicationVersion("0.4-r1");
    app.setApplicationDisplayName("Halot R6 Offline WiFi Companion (STL-CLO v0.4-r1)");
    app.setOrganizationName("stl-clo");
    QGuiApplication::setDesktopFileName("halot-r6-companion");

    halot::CompanionWindow win;
    win.show();

    if (argc > 1) {
        const QString p = QString::fromLocal8Bit(argv[1]);
        if (QFileInfo::exists(p)) {
            win.open_cxdlpv4_path(p);
        }
    }

    return app.exec();
}
