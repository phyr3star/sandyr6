#include "core/obj_io.hpp"
#include "ui/main_window.hpp"

#include <QApplication>
#include <QFileInfo>
#include <QSurfaceFormat>

#include <clocale>
#include <cstdlib>
#include <cstring>
#include <iostream>

int main(int argc, char* argv[]) {
    // Headless CLI mode: sandyr6 --convert-obj-to-stl <in.obj> <out.stl> [--ascii] [--y-up] [--scale <f>]
    if (argc >= 4 && std::strcmp(argv[1], "--convert-obj-to-stl") == 0) {
        std::string obj_path = argv[2];
        std::string stl_path = argv[3];
        sandyr6::StlFormat fmt = sandyr6::StlFormat::Binary;
        sandyr6::ObjImportOptions opts;
        for (int i = 4; i < argc; ++i) {
            if (std::strcmp(argv[i], "--ascii") == 0) fmt = sandyr6::StlFormat::Ascii;
            else if (std::strcmp(argv[i], "--y-up") == 0) opts.convert_y_up_to_z_up = true;
            else if (std::strcmp(argv[i], "--scale") == 0 && i + 1 < argc) {
                opts.scale_factor = std::strtof(argv[++i], nullptr);
            }
        }
        auto r = sandyr6::convert_obj_to_stl(obj_path, stl_path, fmt, opts);
        if (!r.ok) {
            std::cerr << "Error: " << r.error << "\n";
            return 1;
        }
        std::cout << "Converted " << obj_path << " -> " << stl_path
                  << " (" << (fmt == sandyr6::StlFormat::Binary ? "Binary" : "ASCII")
                  << " STL, " << r.raw_triangles << " triangles, "
                  << r.welded_vertices << " vertices)\n";
        return 0;
    }

    // Prefer native Wayland under Wayfire on Manjaro Linux (graceful fallback to xcb if needed)
    if (std::getenv("QT_QPA_PLATFORM") == nullptr && std::getenv("WAYLAND_DISPLAY") != nullptr) {
        setenv("QT_QPA_PLATFORM", "wayland;xcb", 0);
    }

    // Request OpenGL 3.3 Core Profile (exact max core version for Intel HD Graphics 3000 / Sandy Bridge)
    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setVersion(3, 3);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setDepthBufferSize(24);
    fmt.setStencilBufferSize(8);
    fmt.setSamples(4);
    fmt.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    QSurfaceFormat::setDefaultFormat(fmt);

    QApplication app(argc, argv);
    // Keep C numeric locale dot-decimal ('.') so 3D file I/O and C numeric formatting stay consistent
    std::setlocale(LC_NUMERIC, "C");
    app.setApplicationName("sandyr6");
    app.setApplicationVersion("0.6rc");
    app.setApplicationDisplayName("SandyR6 v0.6rc — 3D STL/OBJ Modeler, Sculptor, Supports, Resin Lab & Halot R6 Slicer");
    app.setOrganizationName("sandyr6");
    QGuiApplication::setDesktopFileName("sandyr6");

    sandyr6::MainWindow win;
    win.show();

    // Support opening an .stl or Blender .obj file passed via command line or Wayfire file association
    if (argc > 1) {
        QString arg_path = QString::fromLocal8Bit(argv[1]);
        if (QFileInfo::exists(arg_path)) {
            win.open_model_path(arg_path, true /*replace starter cubes*/);
        }
    }

    return app.exec();
}
