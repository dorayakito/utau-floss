// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "UtauVersion.hpp"
#include "audio/fx/Vst3Host.hpp"
#include "core/system/CrashLog.hpp"
#include "ui/app/AccessibleNames.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/app/RedoKey.hpp"
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/showcase/ShowcaseFile.hpp"
#include "ui/app/Translator.hpp"
#include "update/UpdateChecker.hpp"

#include <QApplication>
#include <QDir>
#include <QObject>
#include <QSettings>
#include <QStandardPaths>
#include <QSysInfo>
#include <QStatusBar>
#include <QSurfaceFormat>
#include <QVector>

#include <clocale>
#include <string_view>

namespace {

QtMessageHandler g_qtHandler = nullptr;

/// Qt's warnings and errors also go to this run's log.
void logQtMessage(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    if (type == QtWarningMsg || type == QtCriticalMsg || type == QtFatalMsg) utau::core::logLine(message.toStdString());
    if (g_qtHandler) g_qtHandler(type, context, message);
}

} // namespace

int main(int argc, char* argv[]) {
    // The VST3 scanner: opens one plugin bundle and prints its effects (see ui/fx/Vst3Catalog). A
    // process of its own, so a plugin that crashes does not take the program with it.
    if (argc == 3 && std::string_view(argv[1]) == "--scan-vst3") return utau::audio::vst3::scanMain(argv[2]);

    // Unlock VSync / FPS cap for GPU-accelerated Piano Roll rendering
    // Size of the interface and antialiasing are settings that only take effect at startup.
    const QSettings early("utau-rt", "utau-rt");
    const int scalePercent = early.value("ui/scalePercent", 0).toInt();
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    constexpr int kMinScale = 100; // below it, Qt on Linux repaints only parts of the window
#else
    constexpr int kMinScale = 50;
#endif
    if (scalePercent >= kMinScale && scalePercent <= 300 && !qEnvironmentVariableIsSet("QT_SCALE_FACTOR")) {
        qputenv("QT_SCALE_FACTOR", QByteArray::number(scalePercent / 100.0, 'f', 2));
    }
    const int samples = early.value("ui/antialiasing", 4).toInt();

    QSurfaceFormat fmt;
    fmt.setSwapInterval(0);
    fmt.setSamples(samples == 0 || samples == 2 || samples == 4 || samples == 8 ? samples : 4);
    QSurfaceFormat::setDefaultFormat(fmt);

    QApplication app(argc, argv);
    // Qt on Linux takes the system's language for the C functions too, and std::to_string and strtod would
    // then use a decimal comma. Files and external programs always want a point.
    std::setlocale(LC_NUMERIC, "C");
    app.setApplicationName("utau-rt");
    app.setApplicationVersion(UTAU_VERSION);
    // Matches utau-rt.desktop so the taskbar groups the window under its launcher/icon
    app.setDesktopFileName("utau-rt");
    const QString logs = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/logs");
    utau::core::startCrashLog(QDir::toNativeSeparators(logs).toStdString(),
                              QStringLiteral("UTAU FLOSS %1 | %2 | %3 | Qt %4")
                                  .arg(UTAU_VERSION, QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture(),
                                       QString::fromLatin1(qVersion()))
                                  .toStdString());
    g_qtHandler = qInstallMessageHandler(logQtMessage);
    utau::ui::applyAppStyle(app);
#if defined(Q_OS_MACOS)
    utau::ui::moveOldPreferences(QSettings());
#endif
    // The language is read before any window exists, so every label is created translated.
    utau::ui::installTranslator(app, QSettings("utau-rt", "utau-rt").value("ui/language").toString());
    utau::ui::installAccessibleNames(app);
    utau::ui::installRedoKey(app);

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

    const int result = app.exec();
    utau::core::closeCrashLog();
    return result;
}
