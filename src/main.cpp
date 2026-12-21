// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/AppStyle.hpp"
#include "ui/MainWindow.hpp"
#include "ui/Translator.hpp"

#include <QApplication>
#include <QSettings>
#include <QSurfaceFormat>

int main(int argc, char* argv[]) {
    // Unlock VSync / FPS cap for GPU-accelerated Piano Roll rendering
    // Size of the interface and antialiasing are settings that only take effect at startup.
    const QSettings early("utau-rt", "utau-rt");
    const int scalePercent = early.value("ui/scalePercent", 0).toInt();
    if (scalePercent >= 50 && scalePercent <= 300 && !qEnvironmentVariableIsSet("QT_SCALE_FACTOR")) {
        qputenv("QT_SCALE_FACTOR", QByteArray::number(scalePercent / 100.0, 'f', 2));
    }
    const int samples = early.value("ui/antialiasing", 4).toInt();

    QSurfaceFormat fmt;
    fmt.setSwapInterval(0);
    fmt.setSamples(samples == 0 || samples == 2 || samples == 4 || samples == 8 ? samples : 4);
    QSurfaceFormat::setDefaultFormat(fmt);

    QApplication app(argc, argv);
    app.setApplicationName("utau-rt");
    app.setApplicationVersion("0.1.0");
    // Matches utau-rt.desktop so the taskbar groups the window under its launcher/icon
    app.setDesktopFileName("utau-rt");
    utau::ui::applyAppStyle(app);
    // The language is read before any window exists, so every label is created translated.
    utau::ui::installTranslator(app, QSettings("utau-rt", "utau-rt").value("ui/language").toString());

    utau::ui::MainWindow window;
    // Start maximized: the toolbar and the side panel need the room.
    window.showMaximized();

    return app.exec();
}
