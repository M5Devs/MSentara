// MSentara — cross-platform 2D/3D animation studio
// Copyright (C) 2026 The MSentara Authors
//
// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, either version 3 of the License, or
// (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// You should have received a copy of the GNU General Public License
// along with this program.  If not, see <https://www.gnu.org/licenses/>.

#include <cstdio>

#include <QApplication>
#include <QFile>
#include <QImage>
#include <QScreen>
#include <QString>
#include <QSurfaceFormat>
#include <QTimer>

#include "qt_ui/MainWindow.hpp"
#include "qt_ui/ViewportWidget.hpp"

namespace {

// A tiny hand-rolled parser: the Qt frontend takes the same three inputs as the
// sokol app (--pmx/--vmd/--project) plus the headless verification hooks.
struct Options {
    QString pmx;
    QString vmd;
    QString project;
    QString image;
    QString preset;
    QString screenshot;
    QString export_gif;
    QString export_sequence;
    QString export_png;
    QString bone;
    int quit_after_ms = 0;
};

bool wants_help(int argc, char** argv) {
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QStringLiteral("--help") || arg == QStringLiteral("-h")) {
            return true;
        }
    }
    return false;
}

void print_usage() {
    std::printf(
        "MSentaraQt - Qt 6 desktop frontend\n"
        "\n"
        "Usage: MSentaraQt [options]\n"
        "\n"
        "  --pmx <path>          Load a PMX model\n"
        "  --vmd <path>          Load a VMD motion\n"
        "  --project <path>      Open a .msentara project\n"
        "  --image <path>        2D mode: add an image layer\n"
        "  --preset <path>       2D mode: import a .mschar2d character preset\n"
        "  --export-gif <path>   Render the frame range to an animated GIF\n"
        "  --export-sequence <d> Render the frame range to frame_NNNN.png\n"
        "  --bone <name|index>   Select and frame a bone on startup\n"
        "  --screenshot <png>    Save a window screenshot, then quit\n"
        "  --export-png <png>    Save the viewport framebuffer, then quit\n"
        "  --quit-after <ms>     Quit after N milliseconds\n"
        "  -h, --help            Show this help\n"
        "\n"
        "Environment fallbacks: MSENTARA_PMX, MSENTARA_VMD,\n"
        "MSENTARA_PROJECT, MSENTARA_QT_SCREENSHOT, MSENTARA_QT_QUIT_MS.\n");
}

bool take_value(int argc, char** argv, int& index, QString& out) {
    if (index + 1 >= argc) {
        return false;
    }
    out = QString::fromLocal8Bit(argv[++index]);
    return true;
}

Options parse_options(int argc, char** argv) {
    Options options;
    for (int i = 1; i < argc; ++i) {
        const QString arg = QString::fromLocal8Bit(argv[i]);
        if (arg == QStringLiteral("--pmx")) {
            take_value(argc, argv, i, options.pmx);
        } else if (arg == QStringLiteral("--vmd")) {
            take_value(argc, argv, i, options.vmd);
        } else if (arg == QStringLiteral("--project")) {
            take_value(argc, argv, i, options.project);
        } else if (arg == QStringLiteral("--image")) {
            take_value(argc, argv, i, options.image);
        } else if (arg == QStringLiteral("--preset")) {
            take_value(argc, argv, i, options.preset);
        } else if (arg == QStringLiteral("--export-gif")) {
            take_value(argc, argv, i, options.export_gif);
        } else if (arg == QStringLiteral("--export-sequence")) {
            take_value(argc, argv, i, options.export_sequence);
        } else if (arg == QStringLiteral("--screenshot")) {
            take_value(argc, argv, i, options.screenshot);
        } else if (arg == QStringLiteral("--export-png")) {
            take_value(argc, argv, i, options.export_png);
        } else if (arg == QStringLiteral("--bone")) {
            take_value(argc, argv, i, options.bone);
        } else if (arg == QStringLiteral("--quit-after")) {
            QString value;
            if (take_value(argc, argv, i, value)) {
                options.quit_after_ms = value.toInt();
            }
        } else if (arg.startsWith(QStringLiteral("--pmx="))) {
            options.pmx = arg.mid(6);
        } else if (arg.startsWith(QStringLiteral("--vmd="))) {
            options.vmd = arg.mid(6);
        } else if (arg.startsWith(QStringLiteral("--project="))) {
            options.project = arg.mid(10);
        } else if (arg.startsWith(QStringLiteral("--image="))) {
            options.image = arg.mid(8);
        } else if (arg.startsWith(QStringLiteral("--preset="))) {
            options.preset = arg.mid(9);
        } else if (arg.startsWith(QStringLiteral("--export-gif="))) {
            options.export_gif = arg.mid(13);
        } else if (arg.startsWith(QStringLiteral("--export-sequence="))) {
            options.export_sequence = arg.mid(18);
        } else if (arg.startsWith(QStringLiteral("--screenshot="))) {
            options.screenshot = arg.mid(13);
        } else if (arg.startsWith(QStringLiteral("--export-png="))) {
            options.export_png = arg.mid(15);
        } else if (arg.startsWith(QStringLiteral("--bone="))) {
            options.bone = arg.mid(7);
        }
    }

    // Environment fallbacks mirror the sokol app's MSENTARA_PMX/... names so a
    // CI harness can drive either frontend the same way.
    if (options.pmx.isEmpty()) {
        options.pmx = qEnvironmentVariable("MSENTARA_PMX");
    }
    if (options.vmd.isEmpty()) {
        options.vmd = qEnvironmentVariable("MSENTARA_VMD");
    }
    if (options.project.isEmpty()) {
        options.project = qEnvironmentVariable("MSENTARA_PROJECT");
    }
    if (options.image.isEmpty()) {
        options.image = qEnvironmentVariable("MSENTARA_IMAGE");
    }
    if (options.preset.isEmpty()) {
        options.preset = qEnvironmentVariable("MSENTARA_PRESET");
    }
    if (options.screenshot.isEmpty()) {
        options.screenshot = qEnvironmentVariable("MSENTARA_QT_SCREENSHOT");
    }
    if (options.quit_after_ms <= 0) {
        options.quit_after_ms = qEnvironmentVariableIntValue("MSENTARA_QT_QUIT_MS");
    }
    return options;
}

}  // namespace

int main(int argc, char** argv) {
    // Answered before the QApplication exists so the text reaches a terminal
    // (and a headless run does not need a display at all).
    if (wants_help(argc, argv)) {
        print_usage();
        return 0;
    }

    // The viewport is a core-profile GL 3.3 surface; ask for it before any
    // widget (and therefore any context) exists.
    QSurfaceFormat format;
    format.setVersion(3, 3);
    format.setProfile(QSurfaceFormat::CoreProfile);
    format.setDepthBufferSize(24);
    format.setStencilBufferSize(8);
    format.setSamples(4);
    format.setSwapBehavior(QSurfaceFormat::DoubleBuffer);
    QSurfaceFormat::setDefaultFormat(format);

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("MSentaraQt"));
    app.setApplicationDisplayName(QStringLiteral("MSentara Qt"));
    app.setOrganizationName(QStringLiteral("MSentara"));

    QFile theme(QStringLiteral(":/DarkTheme.qss"));
    if (theme.open(QIODevice::ReadOnly | QIODevice::Text)) {
        app.setStyleSheet(QString::fromUtf8(theme.readAll()));
    }

    const Options options = parse_options(argc, argv);

    MainWindow window;
    window.resize(1560, 940);
    window.show();

    if (!options.project.isEmpty()) {
        window.open_project(options.project);
    } else {
        if (!options.pmx.isEmpty()) {
            window.open_model(options.pmx);
        }
        if (!options.vmd.isEmpty()) {
            window.open_motion(options.vmd);
        }
    }
    if (!options.preset.isEmpty()) {
        window.open_2d_preset_from_args(options.preset);
    }
    if (!options.image.isEmpty()) {
        window.open_2d_image(options.image);
    }

    if (!options.bone.isEmpty()) {
        window.select_bone(options.bone);
    }

    if (!options.export_gif.isEmpty() || !options.export_sequence.isEmpty()) {
        // Exports need a live context, so they run once the first frames have
        // been presented.
        const int delay = options.quit_after_ms > 0 ? options.quit_after_ms : 1500;
        QTimer::singleShot(delay, &app, [&window, &app, gif = options.export_gif,
                                         sequence = options.export_sequence,
                                         screenshot = options.screenshot] {
            if (!gif.isEmpty()) {
                window.export_gif_to(gif);
            }
            if (!sequence.isEmpty()) {
                window.export_png_sequence_to(sequence);
            }
            if (!screenshot.isEmpty()) {
                QScreen* screen = window.screen();
                QImage image;
                if (screen != nullptr) {
                    image = screen->grabWindow(window.winId()).toImage();
                }
                if (image.isNull()) {
                    image = window.grab().toImage();
                }
                if (!image.isNull()) {
                    image.save(screenshot);
                }
            }
            QCoreApplication::quit();
        });
    } else if (!options.screenshot.isEmpty() || !options.export_png.isEmpty()) {
        const int delay = options.quit_after_ms > 0 ? options.quit_after_ms : 2500;
        QTimer::singleShot(
            delay, &app,
            [&window, screenshot = options.screenshot,
             export_png = options.export_png] {
                if (!export_png.isEmpty()) {
                    // The same framebuffer path the PNG/GIF exporters use.
                    window.viewport()->grab_frame().save(export_png);
                }
                if (!screenshot.isEmpty()) {
                    QScreen* screen = window.screen();
                    QImage image;
                    if (screen != nullptr) {
                        image = screen->grabWindow(window.winId()).toImage();
                    }
                    if (image.isNull()) {
                        image = window.grab().toImage();
                    }
                    if (!image.isNull()) {
                        image.save(screenshot);
                    }
                }
                QCoreApplication::quit();
            });
    } else if (options.quit_after_ms > 0) {
        QTimer::singleShot(options.quit_after_ms, &app,
                           &QCoreApplication::quit);
    }

    return app.exec();
}
