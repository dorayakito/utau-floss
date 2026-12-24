// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "audio/fx/Vst3Host.hpp"
#include "ui/app/AccessibleNames.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/app/Translator.hpp"
#include "update/UpdateChecker.hpp"

#include <QApplication>
#include <QObject>
#include <QSettings>
#include <QStatusBar>
#include <QSurfaceFormat>
#include <QVector>

#include <string_view>

int main(int argc, char* argv[]) {
    // The VST3 scanner: opens one plugin bundle and prints its effects (see ui/fx/Vst3Catalog). A
    // process of its own, so a plugin that crashes does not take the program with it.
    if (argc == 3 && std::string_view(argv[1]) == "--scan-vst3") return utau::audio::vst3::scanMain(argv[2]);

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
    app.setApplicationVersion(UTAU_VERSION);
    // Matches utau-rt.desktop so the taskbar groups the window under its launcher/icon
    app.setDesktopFileName("utau-rt");
    utau::ui::applyAppStyle(app);
    // The language is read before any window exists, so every label is created translated.
    utau::ui::installTranslator(app, QSettings("utau-rt", "utau-rt").value("ui/language").toString());
    utau::ui::installAccessibleNames(app);

    utau::ui::MainWindow window;
    // Start maximized: the toolbar and the side panel need the room.
    window.showMaximized();

    // Look for a newer version in the background, unless the user turned it off in Settings > Updates.
    auto* updates = new utau::update::UpdateChecker(&app);
    const QSettings settings("utau-rt", "utau-rt");
    if (settings.value("updates/autoCheck", true).toBool()) {
        const bool experimental = settings.value("updates/channel").toString() == QLatin1String("experimental");
        QObject::connect(updates, &utau::update::UpdateChecker::checked, &window,
            [&window](bool, const utau::update::Release& latest, const QVector<utau::update::Release>& newer) {
                if (!newer.isEmpty()) {
                    window.statusBar()->showMessage(
                        utau::ui::T("Version %1 is available. See Settings > Updates.").arg(latest.tag));
                }
            });
        updates->check(experimental ? utau::update::Channel::Experimental : utau::update::Channel::Stable);
    }

    return app.exec();
}
