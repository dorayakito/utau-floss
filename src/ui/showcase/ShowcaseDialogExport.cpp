// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// ShowcaseDialog: writing the video with FFmpeg.
#include "ui/showcase/ShowcaseDialog.hpp"

#include "audio/playback/AudioPlayer.hpp"
#include "core/tools/Showcase.hpp"
#include "core/system/TempFiles.hpp"
#include "core/formats/WavFile.hpp"
#include "ui/app/RedoKey.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include "ui/app/FileDialogs.hpp"
#include <QFileInfo>
#include <QImage>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QProgressDialog>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>
#include "ui/showcase/ShowcaseDialogShared.hpp"

namespace utau::ui {

using namespace utau::ui::dialog;

namespace {

QString encoderOf(const QString& ffmpeg) {
    QProcess p;
    hideConsole(p);
    p.start(ffmpeg, {QStringLiteral("-hide_banner"), QStringLiteral("-encoders")});
    if (!p.waitForFinished(15000)) {
        p.kill();
        return {};
    }
    return QString::fromStdString(core::pickShowcaseEncoder(p.readAllStandardOutput().toStdString()));
}

} // namespace

void ShowcaseDialog::exportVideo() {
    stopPlay();
    if (m_ffmpeg.isEmpty()) {
        QMessageBox::information(this, T("Export Video"), T("Videos are made with FFmpeg. Install it in the Features menu, then try again."));
        return;
    }
    const ShowcaseStyle style = m_scene.style();
    const QString shape = style.aspect == ShowcaseStyle::Aspect::Vertical     ? QStringLiteral("vertical")
                          : style.aspect == ShowcaseStyle::Aspect::Horizontal ? QStringLiteral("horizontal")
                                                                              : QStringLiteral("square");
    QDir().mkpath(m_folder);
    const QString suggested = m_folder + QLatin1Char('/') + m_src->projectName + QLatin1Char('-') + shape + QStringLiteral(".mp4");
    QString out = utau::ui::getSaveFileName(this, T("Export Video"), suggested, T("MP4 video") + QStringLiteral(" (*.mp4)"));
    if (out.isEmpty()) return;
    if (!out.endsWith(QStringLiteral(".mp4"), Qt::CaseInsensitive)) out += QStringLiteral(".mp4");

    const QString encoder = encoderOf(m_ffmpeg);
    if (encoder.isEmpty()) {
        QMessageBox::warning(this, T("Export Video"), T("This FFmpeg has no video encoder that can write MP4 (H.264)."));
        return;
    }

    // The audio of the range, in a WAV that FFmpeg reads beside the frames.
    const double from = rangeStart(), to = rangeEnd();
    const int rate = m_src->sampleRate;
    const auto first = static_cast<size_t>(std::llround(from * rate));
    const auto last = std::min(m_src->stereo.size() / 2, static_cast<size_t>(std::llround(to * rate)));
    std::vector<float> audio;
    if (last > first) {
        audio.assign(m_src->stereo.begin() + static_cast<std::ptrdiff_t>(first * 2),
                     m_src->stereo.begin() + static_cast<std::ptrdiff_t>(last * 2));
    }
    audio.resize(static_cast<size_t>(std::llround((to - from) * rate)) * 2, 0.0f);
    const std::filesystem::path wav = core::uniqueTempPath("showcase-", ".wav");
    std::string err;
    if (wav.empty() || !core::saveWav(wav.string(), rate, audio, core::WavFormat::Pcm24, &err, 2)) {
        QMessageBox::warning(this, T("Export Video"), T("The audio could not be written: %1").arg(QString::fromStdString(err)));
        return;
    }
    const auto removeWav = [&wav]() {
        std::error_code ec;
        std::filesystem::remove(wav, ec);
    };

    const QSize size = style.frameSize();
    core::ShowcaseVideoJob job;
    job.ffmpeg = m_ffmpeg.toStdString();
    job.encoder = encoder.toStdString();
    job.width = size.width();
    job.height = size.height();
    job.fps = style.fps;
    job.wavPath = wav.string();
    job.outPath = QDir::toNativeSeparators(out).toStdString();
    const std::vector<std::string> args = core::showcaseVideoArgs(job);
    QStringList qargs;
    for (size_t i = 1; i < args.size(); ++i) qargs << QString::fromStdString(args[i]);

    QProcess ffmpeg;
    hideConsole(ffmpeg);
    ffmpeg.setProcessChannelMode(QProcess::SeparateChannels);
    ffmpeg.start(m_ffmpeg, qargs);
    if (!ffmpeg.waitForStarted(10000)) {
        removeWav();
        QMessageBox::warning(this, T("Export Video"), T("FFmpeg could not be started."));
        return;
    }

    // A scene of its own: the preview's keeps its pictures at the preview's size.
    ShowcaseScene scene(m_src);
    scene.setStyle(style);
    const int frames = std::max(1, static_cast<int>(std::ceil((to - from) * style.fps)));
    QProgressDialog progress(T("Making the video..."), T("Cancel"), 0, frames, this);
    progress.setWindowTitle(T("Export Video"));
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    QImage image(size, QImage::Format_RGBA8888);
    bool failed = false;
    for (int i = 0; i < frames; ++i) {
        if (progress.wasCanceled()) break;
        if (ffmpeg.state() != QProcess::Running) {
            failed = true;
            break;
        }
        image.fill(Qt::black);
        {
            QPainter p(&image);
            scene.paint(p, QSizeF(size), from + static_cast<double>(i) / style.fps);
        }
        ffmpeg.write(reinterpret_cast<const char*>(image.constBits()), image.sizeInBytes());
        // FFmpeg encodes while we draw; wait when it is more than a few frames behind.
        while (ffmpeg.bytesToWrite() > image.sizeInBytes() * 3 && ffmpeg.state() == QProcess::Running) {
            ffmpeg.waitForBytesWritten(50);
        }
        if (i % 2 == 0) {
            progress.setValue(i);
            progress.setLabelText(T("Making the video... %1 of %2").arg(timeText(static_cast<double>(i) / style.fps), timeText(to - from)));
            QCoreApplication::processEvents();
        }
    }
    const bool cancelled = progress.wasCanceled();
    if (cancelled) {
        ffmpeg.kill();
        ffmpeg.waitForFinished(5000);
    } else {
        ffmpeg.closeWriteChannel();
        progress.setLabelText(T("Finishing the video..."));
        while (!ffmpeg.waitForFinished(50)) {
            QCoreApplication::processEvents();
            if (ffmpeg.state() == QProcess::NotRunning) break;
        }
    }
    progress.close();
    removeWav();

    if (cancelled) {
        QFile::remove(out);
        return;
    }
    if (failed || ffmpeg.exitStatus() != QProcess::NormalExit || ffmpeg.exitCode() != 0) {
        const QString detail = QString::fromLocal8Bit(ffmpeg.readAllStandardError()).trimmed();
        QMessageBox::warning(this, T("Export Video"), T("FFmpeg could not write the video.") + (detail.isEmpty() ? QString() : QStringLiteral("\n\n") + detail.right(800)));
        return;
    }
    QMessageBox box(QMessageBox::Information, T("Export Video"), T("Video saved to %1").arg(QDir::toNativeSeparators(out)), QMessageBox::Ok, this);
    auto* show = box.addButton(T("Show in Folder"), QMessageBox::ActionRole);
    box.exec();
    if (box.clickedButton() == show) QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(out).absolutePath()));
}

} // namespace utau::ui
