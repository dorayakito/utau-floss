// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/showcase/ShowcaseDialog.hpp"

#include "audio/playback/AudioPlayer.hpp"
#include "core/tools/Showcase.hpp"
#include "core/system/TempFiles.hpp"
#include "core/formats/WavFile.hpp"
#include "ui/app/Translator.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <filesystem>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace utau::ui {

namespace {

QString timeText(double seconds) {
    const int total = std::max(0, static_cast<int>(seconds));
    return QStringLiteral("%1:%2").arg(total / 60).arg(total % 60, 2, 10, QLatin1Char('0'));
}

QSlider* percentSlider(int min, int max, int value, QWidget* parent) {
    auto* s = new QSlider(Qt::Horizontal, parent);
    s->setRange(min, max);
    s->setValue(value);
    return s;
}

/// FFmpeg runs without a console window on Windows.
void hideConsole(QProcess& process) {
#ifdef Q_OS_WIN
    process.setCreateProcessArgumentsModifier(
        [](QProcess::CreateProcessArguments* args) { args->flags |= CREATE_NO_WINDOW; });
#else
    (void)process;
#endif
}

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

ShowcasePreview::ShowcasePreview(ShowcaseScene& scene, QWidget* parent) : QWidget(parent), m_scene(scene) {
    setMinimumSize(240, 240);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void ShowcasePreview::setTime(double seconds) {
    m_time = seconds;
    update();
}

void ShowcasePreview::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), Qt::black);
    const QSizeF frame = m_scene.style().frameSize();
    const double scale = std::min(width() / frame.width(), height() / frame.height());
    const QSizeF size(frame.width() * scale, frame.height() * scale);
    const QPointF at((width() - size.width()) / 2, (height() - size.height()) / 2);
    p.translate(at);
    p.setClipRect(QRectF(QPointF(0, 0), size));
    m_scene.paint(p, size, m_time);
}

ShowcaseDialog::ShowcaseDialog(std::shared_ptr<const ShowcaseSource> source, audio::AudioPlayer& player, QString ffmpeg,
                               QString folder, QWidget* parent)
    : QDialog(parent), m_src(std::move(source)), m_player(player), m_ffmpeg(std::move(ffmpeg)), m_folder(std::move(folder)),
      m_scene(m_src) {
    setWindowTitle(T("Showcase - UTAU FLOSS"));
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    resize(1180, 800);

    ShowcaseStyle style = ShowcaseStyle::load();
    style.title = m_src->projectName;
    if (!m_src->layers.empty()) {
        QStringList singers;
        for (const auto& l : m_src->layers) {
            if (!l.singer.isEmpty() && !singers.contains(l.singer)) singers << l.singer;
        }
        if (!singers.isEmpty()) style.subtitle = singers.join(QStringLiteral(" · "));
    }
    style.rangeStart = 0.0;
    style.rangeEnd = m_src->duration;
    m_scene.setStyle(style);
    m_backgroundPath = style.backgroundPath;
    m_portraitPath = style.portraitPath;

    auto* root = new QHBoxLayout(this);

    auto* left = new QVBoxLayout();
    m_preview = new ShowcasePreview(m_scene, this);
    left->addWidget(m_preview, 1);
    auto* transport = new QHBoxLayout();
    m_playBtn = new QPushButton(T("Play"), this);
    m_playBtn->setToolTip(T("Play or pause the preview (Space)"));
    connect(m_playBtn, &QPushButton::clicked, this, &ShowcaseDialog::togglePlay);
    m_slider = new QSlider(Qt::Horizontal, this);
    m_slider->setRange(0, std::max(1, static_cast<int>(m_src->duration * 1000)));
    connect(m_slider, &QSlider::valueChanged, this, [this](int ms) {
        if (!m_playing) seek(ms / 1000.0);
    });
    connect(m_slider, &QSlider::sliderPressed, this, &ShowcaseDialog::stopPlay);
    m_timeLabel = new QLabel(this);
    transport->addWidget(m_playBtn);
    transport->addWidget(m_slider, 1);
    transport->addWidget(m_timeLabel);
    left->addLayout(transport);
    root->addLayout(left, 1);

    auto* right = new QVBoxLayout();
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setWidget(buildControls());
    scroll->setMinimumWidth(380);
    right->addWidget(scroll, 1);
    auto* buttons = new QDialogButtonBox(this);
    auto* exportBtn = buttons->addButton(T("Export Video..."), QDialogButtonBox::AcceptRole);
    exportBtn->setDefault(true);
    buttons->addButton(QDialogButtonBox::Close);
    connect(exportBtn, &QPushButton::clicked, this, &ShowcaseDialog::exportVideo);
    connect(buttons, &QDialogButtonBox::rejected, this, &ShowcaseDialog::reject);
    right->addWidget(buttons);
    root->addLayout(right);

    m_timer = new QTimer(this);
    m_timer->setInterval(16);
    connect(m_timer, &QTimer::timeout, this, &ShowcaseDialog::onTick);

    // Starts a little before the first line, where there is something to see.
    double first = 0.0;
    if (!m_src->notes.empty()) first = std::max(0.0, m_src->notes.front().start - 0.5);
    seek(first);
}

ShowcaseDialog::~ShowcaseDialog() { m_player.stop(); }

QWidget* ShowcaseDialog::buildControls() {
    auto* page = new QWidget(this);
    auto* col = new QVBoxLayout(page);
    const ShowcaseStyle& s = m_scene.style();
    const auto changed = [this]() { readStyle(); };

    auto* format = new QGroupBox(T("Video"), page);
    auto* ff = new QFormLayout(format);
    m_aspect = new QComboBox(format);
    m_aspect->addItem(T("Vertical 9:16 (TikTok, Reels, Shorts)"), static_cast<int>(ShowcaseStyle::Aspect::Vertical));
    m_aspect->addItem(T("Horizontal 16:9 (YouTube)"), static_cast<int>(ShowcaseStyle::Aspect::Horizontal));
    m_aspect->addItem(T("Square 1:1"), static_cast<int>(ShowcaseStyle::Aspect::Square));
    m_aspect->setCurrentIndex(m_aspect->findData(static_cast<int>(s.aspect)));
    ff->addRow(T("Shape:"), m_aspect);
    m_resolution = new QComboBox(format);
    for (int r : {720, 1080, 1440, 2160}) m_resolution->addItem(r == 2160 ? QStringLiteral("4K (2160p)") : QStringLiteral("%1p").arg(r), r);
    m_resolution->setCurrentIndex(std::max(0, m_resolution->findData(s.resolution)));
    ff->addRow(T("Resolution:"), m_resolution);
    m_fps = new QComboBox(format);
    m_fps->addItem(QStringLiteral("30 fps"), 30);
    m_fps->addItem(QStringLiteral("60 fps"), 60);
    m_fps->setCurrentIndex(std::max(0, m_fps->findData(s.fps)));
    ff->addRow(T("Frame rate:"), m_fps);
    auto* range = new QHBoxLayout();
    m_from = new QDoubleSpinBox(format);
    m_to = new QDoubleSpinBox(format);
    for (QDoubleSpinBox* box : {m_from, m_to}) {
        box->setRange(0.0, std::max(0.5, m_src->duration));
        box->setDecimals(1);
        box->setSingleStep(0.5);
        box->setSuffix(QStringLiteral(" s"));
    }
    m_from->setValue(0.0);
    m_to->setValue(m_src->duration);
    auto* whole = new QPushButton(T("Whole Song"), format);
    connect(whole, &QPushButton::clicked, this, [this]() {
        m_from->setValue(0.0);
        m_to->setValue(m_src->duration);
    });
    auto* fromHere = new QPushButton(T("From Here"), format);
    fromHere->setToolTip(T("Start the video at the time shown in the preview"));
    connect(fromHere, &QPushButton::clicked, this, [this]() { m_from->setValue(m_time); });
    range->addWidget(m_from);
    range->addWidget(new QLabel(QStringLiteral("–"), format));
    range->addWidget(m_to);
    ff->addRow(T("From / to:"), range);
    auto* rangeButtons = new QHBoxLayout();
    rangeButtons->addWidget(fromHere);
    rangeButtons->addWidget(whole);
    rangeButtons->addStretch(1);
    ff->addRow(QString(), rangeButtons);
    m_title = new QLineEdit(s.title, format);
    ff->addRow(T("Title:"), m_title);
    m_subtitle = new QLineEdit(s.subtitle, format);
    ff->addRow(T("Subtitle:"), m_subtitle);
    col->addWidget(format);

    auto* bg = new QGroupBox(T("Background"), page);
    auto* bf = new QFormLayout(bg);
    m_backgroundLabel = new QLabel(bg);
    m_backgroundLabel->setWordWrap(true);
    auto* bgButtons = new QHBoxLayout();
    auto* bgChoose = new QPushButton(T("Choose Image..."), bg);
    auto* bgClear = new QPushButton(T("Gradient"), bg);
    bgClear->setToolTip(T("No image: a gradient in the color of the layer"));
    bgButtons->addWidget(bgChoose);
    bgButtons->addWidget(bgClear);
    bgButtons->addStretch(1);
    connect(bgChoose, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(this, T("Background Image"), QFileInfo(m_backgroundPath).absolutePath(),
                                                          T("Images") + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.bmp)"));
        if (path.isEmpty()) return;
        m_backgroundPath = path;
        readStyle();
    });
    connect(bgClear, &QPushButton::clicked, this, [this]() {
        m_backgroundPath.clear();
        readStyle();
    });
    bf->addRow(m_backgroundLabel);
    bf->addRow(bgButtons);
    m_blur = percentSlider(0, 100, s.blur, bg);
    bf->addRow(T("Blur:"), m_blur);
    m_dim = percentSlider(0, 90, s.dim, bg);
    bf->addRow(T("Darken:"), m_dim);
    col->addWidget(bg);

    auto* singer = new QGroupBox(T("Singer"), page);
    auto* sf = new QFormLayout(singer);
    m_portrait = new QCheckBox(T("Show the singer's picture"), singer);
    m_portrait->setChecked(s.portrait);
    sf->addRow(m_portrait);
    m_portraitLabel = new QLabel(singer);
    m_portraitLabel->setWordWrap(true);
    sf->addRow(m_portraitLabel);
    auto* pButtons = new QHBoxLayout();
    auto* pChoose = new QPushButton(T("Choose Image..."), singer);
    auto* pDefault = new QPushButton(T("Singer's Own"), singer);
    pButtons->addWidget(pChoose);
    pButtons->addWidget(pDefault);
    pButtons->addStretch(1);
    connect(pChoose, &QPushButton::clicked, this, [this]() {
        const QString path = QFileDialog::getOpenFileName(this, T("Singer Picture"), QFileInfo(m_portraitPath).absolutePath(),
                                                          T("Images") + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.bmp)"));
        if (path.isEmpty()) return;
        m_portraitPath = path;
        readStyle();
    });
    connect(pDefault, &QPushButton::clicked, this, [this]() {
        m_portraitPath.clear();
        readStyle();
    });
    sf->addRow(pButtons);
    m_portraitSize = percentSlider(20, 150, s.portraitSize, singer);
    sf->addRow(T("Size:"), m_portraitSize);
    m_portraitSide = new QComboBox(singer);
    m_portraitSide->addItem(T("Left"), static_cast<int>(ShowcaseStyle::Side::Left));
    m_portraitSide->addItem(T("Center"), static_cast<int>(ShowcaseStyle::Side::Center));
    m_portraitSide->addItem(T("Right"), static_cast<int>(ShowcaseStyle::Side::Right));
    m_portraitSide->setCurrentIndex(m_portraitSide->findData(static_cast<int>(s.portraitSide)));
    sf->addRow(T("Position:"), m_portraitSide);
    m_portraitReact = new QCheckBox(T("Bounce on each note"), singer);
    m_portraitReact->setChecked(s.portraitReact);
    sf->addRow(m_portraitReact);
    col->addWidget(singer);

    auto* roll = new QGroupBox(T("Piano Roll"), page);
    auto* rf = new QFormLayout(roll);
    m_roll = new QCheckBox(T("Show the notes"), roll);
    m_roll->setChecked(s.roll);
    rf->addRow(m_roll);
    m_rollSeconds = new QDoubleSpinBox(roll);
    m_rollSeconds->setRange(2.0, 20.0);
    m_rollSeconds->setSingleStep(0.5);
    m_rollSeconds->setDecimals(1);
    m_rollSeconds->setSuffix(QStringLiteral(" s"));
    m_rollSeconds->setValue(s.rollSeconds);
    rf->addRow(T("Seconds on screen:"), m_rollSeconds);
    col->addWidget(roll);

    auto* lyrics = new QGroupBox(T("Lyrics"), page);
    auto* lf = new QFormLayout(lyrics);
    m_lyrics = new QCheckBox(T("Show the lyrics, karaoke style"), lyrics);
    m_lyrics->setChecked(s.lyrics);
    lf->addRow(m_lyrics);
    m_lyricSize = percentSlider(50, 200, s.lyricSize, lyrics);
    lf->addRow(T("Size:"), m_lyricSize);
    m_lyricLayer = new QComboBox(lyrics);
    m_lyricLayer->addItem(T("Automatic (the layer with the most notes)"), -1);
    for (int i = 0; i < static_cast<int>(m_src->layers.size()); ++i) m_lyricLayer->addItem(m_src->layers[static_cast<size_t>(i)].name, i);
    lf->addRow(T("Layer:"), m_lyricLayer);
    col->addWidget(lyrics);

    auto* viz = new QGroupBox(T("Audio Visualizer"), page);
    auto* vf = new QFormLayout(viz);
    m_visualizer = new QComboBox(viz);
    m_visualizer->addItem(T("Off"), static_cast<int>(ShowcaseStyle::Visualizer::Off));
    m_visualizer->addItem(T("Spectrum bars"), static_cast<int>(ShowcaseStyle::Visualizer::Bars));
    m_visualizer->addItem(T("Wave"), static_cast<int>(ShowcaseStyle::Visualizer::Wave));
    m_visualizer->addItem(T("Ring around the singer"), static_cast<int>(ShowcaseStyle::Visualizer::Ring));
    m_visualizer->setCurrentIndex(m_visualizer->findData(static_cast<int>(s.visualizer)));
    vf->addRow(T("Style:"), m_visualizer);
    m_bars = new QSpinBox(viz);
    m_bars->setRange(8, 128);
    m_bars->setValue(s.bars);
    vf->addRow(T("Bars:"), m_bars);
    col->addWidget(viz);

    auto* fx = new QGroupBox(T("Effects"), page);
    auto* xf = new QVBoxLayout(fx);
    m_particles = new QCheckBox(T("Particles (sparks on each note, floating lights)"), fx);
    m_particles->setChecked(s.particles);
    m_glow = new QCheckBox(T("Glow (notes being sung, pulse with the music)"), fx);
    m_glow->setChecked(s.glow);
    m_progress = new QCheckBox(T("Progress bar"), fx);
    m_progress->setChecked(s.progress);
    xf->addWidget(m_particles);
    xf->addWidget(m_glow);
    xf->addWidget(m_progress);
    col->addWidget(fx);
    col->addStretch(1);

    for (QComboBox* c : {m_aspect, m_resolution, m_fps, m_portraitSide, m_lyricLayer, m_visualizer}) {
        connect(c, &QComboBox::currentIndexChanged, this, changed);
    }
    for (QSlider* sl : {m_blur, m_dim, m_portraitSize, m_lyricSize}) connect(sl, &QSlider::valueChanged, this, changed);
    for (QCheckBox* cb : {m_portrait, m_portraitReact, m_roll, m_lyrics, m_particles, m_glow, m_progress}) {
        connect(cb, &QCheckBox::toggled, this, changed);
    }
    for (QDoubleSpinBox* d : {m_from, m_to, m_rollSeconds}) connect(d, &QDoubleSpinBox::valueChanged, this, changed);
    connect(m_bars, &QSpinBox::valueChanged, this, changed);
    for (QLineEdit* e : {m_title, m_subtitle}) connect(e, &QLineEdit::textChanged, this, changed);
    readStyle();
    return page;
}

void ShowcaseDialog::readStyle() {
    if (!m_progress) return; // still being built
    ShowcaseStyle s = m_scene.style();
    s.aspect = static_cast<ShowcaseStyle::Aspect>(m_aspect->currentData().toInt());
    s.resolution = m_resolution->currentData().toInt();
    s.fps = m_fps->currentData().toInt();
    s.rangeStart = m_from->value();
    s.rangeEnd = m_to->value();
    s.title = m_title->text();
    s.subtitle = m_subtitle->text();
    s.backgroundPath = m_backgroundPath;
    s.blur = m_blur->value();
    s.dim = m_dim->value();
    s.portrait = m_portrait->isChecked();
    s.portraitPath = m_portraitPath;
    s.portraitSize = m_portraitSize->value();
    s.portraitSide = static_cast<ShowcaseStyle::Side>(m_portraitSide->currentData().toInt());
    s.portraitReact = m_portraitReact->isChecked();
    s.roll = m_roll->isChecked();
    s.rollSeconds = m_rollSeconds->value();
    s.lyrics = m_lyrics->isChecked();
    s.lyricSize = m_lyricSize->value();
    s.lyricLayer = m_lyricLayer->currentData().toInt();
    s.visualizer = static_cast<ShowcaseStyle::Visualizer>(m_visualizer->currentData().toInt());
    s.bars = m_bars->value();
    s.particles = m_particles->isChecked();
    s.glow = m_glow->isChecked();
    s.progress = m_progress->isChecked();
    m_scene.setStyle(s);
    s.save();

    m_backgroundLabel->setText(m_backgroundPath.isEmpty() ? T("No image: a gradient in the color of the layer")
                                                          : QFileInfo(m_backgroundPath).fileName());
    m_portraitLabel->setText(m_portraitPath.isEmpty() ? T("The singer's own picture (character.yaml portrait, else the voicebank image).")
                                                      : QFileInfo(m_portraitPath).fileName());
    m_bars->setEnabled(s.visualizer == ShowcaseStyle::Visualizer::Bars || s.visualizer == ShowcaseStyle::Visualizer::Ring);
    m_preview->update();
}

double ShowcaseDialog::rangeStart() const { return m_from->value(); }

double ShowcaseDialog::rangeEnd() const {
    return m_to->value() > m_from->value() + 0.4 ? m_to->value() : m_src->duration;
}

void ShowcaseDialog::seek(double seconds) {
    m_time = std::clamp(seconds, 0.0, m_src->duration);
    m_preview->setTime(m_time);
    m_timeLabel->setText(timeText(m_time) + QStringLiteral(" / ") + timeText(m_src->duration));
    const QSignalBlocker block(m_slider);
    m_slider->setValue(static_cast<int>(m_time * 1000));
}

void ShowcaseDialog::togglePlay() {
    if (m_playing) {
        stopPlay();
        return;
    }
    double from = m_time;
    if (from < rangeStart() || from >= rangeEnd() - 0.05) from = rangeStart();
    const int rate = m_src->sampleRate;
    const auto first = static_cast<size_t>(std::llround(from * rate));
    const auto last = std::min(m_src->stereo.size() / 2, static_cast<size_t>(std::llround(rangeEnd() * rate)));
    if (first >= last) return;
    std::vector<float> slice(m_src->stereo.begin() + static_cast<std::ptrdiff_t>(first * 2),
                             m_src->stereo.begin() + static_cast<std::ptrdiff_t>(last * 2));
    m_player.setBackings({}); // the instrumental is already in the mix
    if (!m_player.playBuffer(std::move(slice), rate, 2)) return;
    m_playing = true;
    m_playFrom = from;
    m_playBtn->setText(T("Pause"));
    m_timer->start();
}

void ShowcaseDialog::stopPlay() {
    if (!m_playing) return;
    m_playing = false;
    m_timer->stop();
    m_player.stop();
    m_playBtn->setText(T("Play"));
}

void ShowcaseDialog::onTick() {
    if (!m_player.isPlaying()) {
        stopPlay();
        return;
    }
    seek(m_playFrom + m_player.currentFrame() / static_cast<double>(m_src->sampleRate));
}

void ShowcaseDialog::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Space && !qobject_cast<QLineEdit*>(focusWidget())) {
        togglePlay();
        return;
    }
    QDialog::keyPressEvent(event);
}

void ShowcaseDialog::reject() {
    stopPlay();
    QDialog::reject();
}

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
    QString out = QFileDialog::getSaveFileName(this, T("Export Video"), suggested, T("MP4 video") + QStringLiteral(" (*.mp4)"));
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
