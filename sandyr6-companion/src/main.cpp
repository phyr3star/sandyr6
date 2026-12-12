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
    app.setApplicationName("sandyr6-companion");
    app.setApplicationVersion("0.6rc");
    app.setApplicationDisplayName("SandyR6 Companion v0.6rc");
    app.setOrganizationName("sandyr6");
    QGuiApplication::setDesktopFileName("sandyr6-companion");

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
