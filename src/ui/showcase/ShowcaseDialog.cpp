// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/showcase/ShowcaseDialog.hpp"

#include "audio/playback/AudioPlayer.hpp"
#include "core/tools/Showcase.hpp"
#include "core/system/TempFiles.hpp"
#include "core/formats/WavFile.hpp"
#include "ui/app/RedoKey.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"

#include <QApplication>
#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QCoreApplication>
#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFile>
#include <QFileDialog>
#include "ui/app/FileDialogs.hpp"
#include <QFileInfo>
#include <QFontDatabase>
#include <QFormLayout>
#include <QFrame>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QImage>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QLineEdit>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QProgressDialog>
#include <QPushButton>
#include <QScreen>
#include <QScrollArea>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSlider>
#include <QSpinBox>
#include <QHeaderView>
#include <QTableWidget>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <utility>
#include "ui/showcase/ShowcaseDialogShared.hpp"

namespace utau::ui {

using namespace utau::ui::dialog;

namespace {

} // namespace

ShowcaseDialog::ShowcaseDialog(std::shared_ptr<const ShowcaseSource> source, audio::AudioPlayer& player, QString ffmpeg,
                               QString folder, const std::optional<ShowcaseStyle>& saved, QWidget* parent)
    : QDialog(parent), m_src(std::move(source)), m_player(player), m_ffmpeg(std::move(ffmpeg)), m_folder(std::move(folder)),
      m_scene(m_src) {
    setWindowTitle(T("Showcase - UTAU FLOSS"));
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    const QScreen* on = this->screen();
    resize(1180, std::min(900, on ? on->availableGeometry().height() - 60 : 900));

    ShowcaseStyle style = saved ? *saved : ShowcaseStyle::load();
    if (!style.ownTitle) style.title = m_src->projectName;
    if (!style.ownSubtitle) style.subtitle = defaultSubtitle();
    m_scene.setStyle(style);
    m_backgroundPath = style.backgroundPath;
    m_portraitPath = style.portraitPath;

    auto* root = new QHBoxLayout(this);

    auto* left = new QVBoxLayout();
    m_preview = new ShowcasePreview(m_scene, this);
    left->addWidget(m_preview, 1);
    auto* transport = new QHBoxLayout();
    if (phoneUi()) { // the video and its playback stay in sight over the controls
        auto* bar = new QWidget(this);
        bar->setLayout(transport);
        for (QWidget* w : {static_cast<QWidget*>(m_preview), bar}) w->setProperty("utauPhonePinned", true);
        left->addWidget(bar);
    } else {
        left->addLayout(transport);
    }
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
    left->addWidget(buildLayers(), 0);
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

    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(600);
    connect(m_saveTimer, &QTimer::timeout, this, [this]() { m_scene.style().save(); });

    m_timer = new QTimer(this);
    m_timer->setInterval(16);
    connect(m_timer, &QTimer::timeout, this, &ShowcaseDialog::onTick);

    // Starts a little before the first line, where there is something to see.
    double first = 0.0;
    if (!m_src->notes.empty()) first = std::max(0.0, m_src->notes.front().start - 0.5);
    seek(first);
    refreshLayers();

    m_stepTimer = new QTimer(this);
    m_stepTimer->setSingleShot(true);
    m_stepTimer->setInterval(600);
    connect(m_stepTimer, &QTimer::timeout, this, [this]() {
        if (QApplication::mouseButtons() != Qt::NoButton) m_stepTimer->start(); // a drag that paused
        else commitStep();
    });
    m_history.reset(m_scene.style());
    auto* undoKey = new QShortcut(this);
    undoKey->setKeys(QKeySequence::Undo);
    connect(undoKey, &QShortcut::activated, this, &ShowcaseDialog::undo);
    auto* redoKey = new QShortcut(this);
    redoKey->setKeys(redoShortcuts());
    connect(redoKey, &QShortcut::activated, this, &ShowcaseDialog::redo);
    for (QWidget* w : findChildren<QWidget*>()) w->installEventFilter(this);
}

ShowcaseDialog::~ShowcaseDialog() {
    if (m_saveTimer->isActive()) m_scene.style().save();
    m_player.stop();
}

QString ShowcaseDialog::defaultSubtitle() const {
    QStringList singers;
    for (const auto& l : m_src->layers) {
        if (!l.singer.isEmpty() && !singers.contains(l.singer)) singers << l.singer;
    }
    return singers.join(QStringLiteral(" · "));
}

double ShowcaseDialog::rangeStart() const { return m_from->value(); }

double ShowcaseDialog::rangeEnd() const {
    return m_to->value() > m_from->value() + 0.4 ? m_to->value() : m_src->duration;
}

void ShowcaseDialog::seek(double seconds) {
    m_time = std::clamp(seconds, 0.0, m_src->duration);
    m_preview->setTime(m_time);
    if (m_timeline) m_timeline->setTime(m_time);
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
    if (event->key() == Qt::Key_Delete || event->key() == Qt::Key_Backspace) {
        removeLayer(); // a box being typed in takes the key before it gets here
        return;
    }
    QDialog::keyPressEvent(event);
}

void ShowcaseDialog::reject() {
    stopPlay();
    QDialog::reject();
}

} // namespace utau::ui
