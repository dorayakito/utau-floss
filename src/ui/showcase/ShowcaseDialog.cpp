// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/showcase/ShowcaseDialog.hpp"

#include "audio/playback/AudioPlayer.hpp"
#include "core/tools/Showcase.hpp"
#include "core/system/TempFiles.hpp"
#include "core/formats/WavFile.hpp"
#include "ui/app/Translator.hpp"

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
#include <QHeaderView>
#include <QTableWidget>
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

/// The color as the button's face.
void paintSwatch(QPushButton* button, const QColor& color) {
    button->setStyleSheet(QStringLiteral("QPushButton { background: %1; border: 1px solid rgba(128,128,128,0.6); border-radius: 4px; }")
                              .arg(color.name()));
    button->setToolTip(color.name().toUpper());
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
                               QString folder, const std::optional<ShowcaseStyle>& saved, QWidget* parent)
    : QDialog(parent), m_src(std::move(source)), m_player(player), m_ffmpeg(std::move(ffmpeg)), m_folder(std::move(folder)),
      m_scene(m_src) {
    setWindowTitle(T("Showcase - UTAU FLOSS"));
    setWindowFlag(Qt::WindowMaximizeButtonHint, true);
    resize(1180, 800);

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

QString ShowcaseDialog::defaultSubtitle() const {
    QStringList singers;
    for (const auto& l : m_src->layers) {
        if (!l.singer.isEmpty() && !singers.contains(l.singer)) singers << l.singer;
    }
    return singers.join(QStringLiteral(" · "));
}

void ShowcaseDialog::applyStyle(const ShowcaseStyle& s) {
    const bool changed = s != m_scene.style();
    m_scene.setStyle(s);
    if (!changed || !m_timer) return; // no timer yet: the window is being built from the saved choices
    s.save();
    emit styleChanged();
}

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
    m_from->setValue(s.rangeStart);
    m_to->setValue(s.rangeEnd > s.rangeStart ? s.rangeEnd : m_src->duration);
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

    auto* look = new QGroupBox(T("Theme"), page);
    auto* tf = new QFormLayout(look);
    m_theme = new QComboBox(look);
    for (const auto& theme : showcaseThemes()) m_theme->addItem(T(theme.title), theme.id);
    m_theme->addItem(T("Custom"), QStringLiteral("custom"));
    m_theme->setCurrentIndex(std::max(0, m_theme->findData(s.theme)));
    m_theme->setToolTip(T("Colors, font, lyrics, particles and visualizer chosen together; change any of them after"));
    tf->addRow(T("Look:"), m_theme);
    col->addWidget(look);

    auto* colors = new QGroupBox(T("Colors and Text"), page);
    auto* cf = new QFormLayout(colors);
    m_customColors = new QCheckBox(T("My own colors (off: the color of the layer)"), colors);
    cf->addRow(m_customColors);
    m_accentBtn = new QPushButton(colors);
    m_secondBtn = new QPushButton(colors);
    m_textBtn = new QPushButton(colors);
    for (QPushButton* b : {m_accentBtn, m_secondBtn, m_textBtn}) b->setFixedSize(64, 22);
    cf->addRow(T("Highlight:"), m_accentBtn);
    cf->addRow(T("Background:"), m_secondBtn);
    cf->addRow(T("Text:"), m_textBtn);
    connect(m_accentBtn, &QPushButton::clicked, this, [this]() { chooseColor(m_accentColor, T("Highlight Color")); });
    connect(m_secondBtn, &QPushButton::clicked, this, [this]() { chooseColor(m_secondColor, T("Background Color")); });
    connect(m_textBtn, &QPushButton::clicked, this, [this]() { chooseColor(m_textColor, T("Text Color")); });
    m_font = new QComboBox(colors);
    m_font->addItem(T("The system's"), QString());
    for (const QString& family : QFontDatabase::families()) {
        if (!QFontDatabase::isPrivateFamily(family)) m_font->addItem(family, family);
    }
    if (!s.font.isEmpty() && m_font->findData(s.font) < 0) m_font->addItem(s.font, s.font);
    cf->addRow(T("Font:"), m_font);
    m_titleSize = percentSlider(50, 200, s.titleSize, colors);
    cf->addRow(T("Title size:"), m_titleSize);
    m_outline = new QCheckBox(T("Outline around the text (instead of a shadow)"), colors);
    cf->addRow(m_outline);
    col->addWidget(colors);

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
        const QString path = utau::ui::getOpenFileName(this, T("Background Image"), QFileInfo(m_backgroundPath).absolutePath(),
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
        const QString path = utau::ui::getOpenFileName(this, T("Singer Picture"), QFileInfo(m_portraitPath).absolutePath(),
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
    m_rollOpacity = percentSlider(0, 90, s.rollOpacity, roll);
    rf->addRow(T("Panel darkness:"), m_rollOpacity);
    m_noteRound = percentSlider(0, 100, s.noteRound, roll);
    rf->addRow(T("Round notes:"), m_noteRound);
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
    m_lyricLayer->setCurrentIndex(std::max(0, m_lyricLayer->findData(s.lyricLayer)));
    lf->addRow(T("Layer:"), m_lyricLayer);
    m_lyricEffect = new QComboBox(lyrics);
    m_lyricEffect->addItem(T("Karaoke fill"), static_cast<int>(ShowcaseStyle::LyricEffect::Wipe));
    m_lyricEffect->addItem(T("Each syllable lights up"), static_cast<int>(ShowcaseStyle::LyricEffect::Fade));
    m_lyricEffect->addItem(T("Each syllable jumps"), static_cast<int>(ShowcaseStyle::LyricEffect::Bounce));
    lf->addRow(T("Animation:"), m_lyricEffect);
    auto* editLyricsBtn = new QPushButton(T("Edit Lyrics..."), lyrics);
    editLyricsBtn->setToolTip(T("Fix what the video shows, note by note, without changing the project"));
    connect(editLyricsBtn, &QPushButton::clicked, this, &ShowcaseDialog::editLyrics);
    lf->addRow(QString(), editLyricsBtn);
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
    auto* pf = new QFormLayout();
    m_particleShape = new QComboBox(fx);
    m_particleShape->addItem(T("Lights"), static_cast<int>(ShowcaseStyle::Particles::Lights));
    m_particleShape->addItem(T("Stars"), static_cast<int>(ShowcaseStyle::Particles::Stars));
    m_particleShape->addItem(T("Hearts"), static_cast<int>(ShowcaseStyle::Particles::Hearts));
    m_particleShape->addItem(T("Snow"), static_cast<int>(ShowcaseStyle::Particles::Snow));
    m_particleShape->addItem(T("Petals"), static_cast<int>(ShowcaseStyle::Particles::Petals));
    pf->addRow(T("Floating:"), m_particleShape);
    m_particleAmount = percentSlider(0, 300, s.particleAmount, fx);
    pf->addRow(T("How many:"), m_particleAmount);
    m_vignette = percentSlider(0, 100, s.vignette, fx);
    pf->addRow(T("Dark corners:"), m_vignette);
    xf->addLayout(pf);
    xf->addWidget(m_glow);
    xf->addWidget(m_progress);
    col->addWidget(fx);
    col->addStretch(1);

    showLook(s);
    connect(m_theme, &QComboBox::currentIndexChanged, this, [this]() {
        const QString id = m_theme->currentData().toString();
        if (id == QStringLiteral("custom")) return; // keeps the choices as they are
        showLook(withShowcaseTheme(m_scene.style(), id));
        readStyle();
    });
    for (QComboBox* c : {m_aspect, m_resolution, m_fps, m_portraitSide, m_lyricLayer, m_visualizer, m_font, m_lyricEffect,
                         m_particleShape}) {
        connect(c, &QComboBox::currentIndexChanged, this, changed);
    }
    for (QSlider* sl : {m_blur, m_dim, m_portraitSize, m_lyricSize, m_titleSize, m_particleAmount, m_vignette, m_rollOpacity,
                        m_noteRound}) {
        connect(sl, &QSlider::valueChanged, this, changed);
    }
    for (QCheckBox* cb : {m_portrait, m_portraitReact, m_roll, m_lyrics, m_particles, m_glow, m_progress, m_customColors,
                          m_outline}) {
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
    // Up to the end is kept as such: the video still ends with the song after the song grows.
    s.rangeEnd = m_to->value() < m_to->maximum() ? m_to->value() : 0.0;
    s.title = m_title->text();
    s.ownTitle = s.title != m_src->projectName;
    s.subtitle = m_subtitle->text();
    s.ownSubtitle = s.subtitle != defaultSubtitle();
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
    s.customColors = m_customColors->isChecked();
    s.accentColor = m_accentColor;
    s.secondColor = m_secondColor;
    s.textColor = m_textColor;
    s.font = m_font->currentData().toString();
    s.titleSize = m_titleSize->value();
    s.outline = m_outline->isChecked();
    s.lyricEffect = static_cast<ShowcaseStyle::LyricEffect>(m_lyricEffect->currentData().toInt());
    s.particleShape = static_cast<ShowcaseStyle::Particles>(m_particleShape->currentData().toInt());
    s.particleAmount = m_particleAmount->value();
    s.vignette = m_vignette->value();
    s.rollOpacity = m_rollOpacity->value();
    s.noteRound = m_noteRound->value();
    // The theme stays chosen while its choices do; a change of any of them makes it the user's own.
    const QString theme = m_theme->currentData().toString();
    s.theme = matchesShowcaseTheme(s, theme) ? theme : QStringLiteral("custom");
    if (s.theme != theme) {
        const QSignalBlocker block(m_theme);
        m_theme->setCurrentIndex(m_theme->findData(s.theme));
    }
    applyStyle(s);

    m_accentBtn->setEnabled(s.customColors);
    m_secondBtn->setEnabled(s.customColors);
    m_particleShape->setEnabled(s.particles);
    m_particleAmount->setEnabled(s.particles);

    m_backgroundLabel->setText(m_backgroundPath.isEmpty() ? T("No image: a gradient in the color of the layer")
                                                          : QFileInfo(m_backgroundPath).fileName());
    m_portraitLabel->setText(m_portraitPath.isEmpty() ? T("The singer's own picture (character.yaml portrait, else the voicebank image).")
                                                      : QFileInfo(m_portraitPath).fileName());
    m_bars->setEnabled(s.visualizer == ShowcaseStyle::Visualizer::Bars || s.visualizer == ShowcaseStyle::Visualizer::Ring);
    m_preview->update();
}

void ShowcaseDialog::showLook(const ShowcaseStyle& s) {
    // Blocked, so that the theme is read once, after all of them are set.
    const QSignalBlocker b1(m_customColors), b2(m_font), b3(m_titleSize), b4(m_outline), b5(m_lyricEffect),
        b6(m_particleShape), b7(m_particleAmount), b8(m_vignette), b9(m_rollOpacity), b10(m_noteRound), b11(m_particles),
        b12(m_glow), b13(m_visualizer);
    m_customColors->setChecked(s.customColors);
    m_accentColor = s.accentColor;
    m_secondColor = s.secondColor;
    m_textColor = s.textColor;
    paintSwatch(m_accentBtn, m_accentColor);
    paintSwatch(m_secondBtn, m_secondColor);
    paintSwatch(m_textBtn, m_textColor);
    int font = m_font->findData(s.font);
    if (font < 0 && !s.font.isEmpty()) {
        m_font->addItem(s.font, s.font);
        font = m_font->count() - 1;
    }
    m_font->setCurrentIndex(std::max(0, font));
    m_titleSize->setValue(s.titleSize);
    m_outline->setChecked(s.outline);
    m_lyricEffect->setCurrentIndex(std::max(0, m_lyricEffect->findData(static_cast<int>(s.lyricEffect))));
    m_particleShape->setCurrentIndex(std::max(0, m_particleShape->findData(static_cast<int>(s.particleShape))));
    m_particleAmount->setValue(s.particleAmount);
    m_vignette->setValue(s.vignette);
    m_rollOpacity->setValue(s.rollOpacity);
    m_noteRound->setValue(s.noteRound);
    m_particles->setChecked(s.particles);
    m_glow->setChecked(s.glow);
    m_visualizer->setCurrentIndex(std::max(0, m_visualizer->findData(static_cast<int>(s.visualizer))));
}

void ShowcaseDialog::editLyrics() {
    stopPlay();
    using Break = core::ShowcaseSyllable::Break;
    const int layer = m_scene.lyricLayer();
    std::vector<const ShowcaseSource::Note*> notes;
    for (const auto& n : m_src->notes) {
        if (n.layer == layer) notes.push_back(&n);
    }
    ShowcaseLyricEdits edits = m_scene.style().lyricEdits;

    QDialog dlg(this);
    dlg.setWindowTitle(T("Edit Lyrics - Showcase"));
    dlg.resize(560, 620);
    auto* col = new QVBoxLayout(&dlg);
    auto* hint = new QLabel(T("Only the video changes: the notes keep their lyrics. Leave a note empty to join it to the "
                              "syllable before it (\"ka\" + \"ze\" → \"kaze\" + empty)."), &dlg);
    hint->setWordWrap(true);
    col->addWidget(hint);
    auto* table = new QTableWidget(static_cast<int>(notes.size()), 4, &dlg);
    table->setHorizontalHeaderLabels({T("Time"), T("Note"), T("Shown"), T("Line")});
    table->verticalHeader()->setVisible(false);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed |
                           QAbstractItemView::AnyKeyPressed | QAbstractItemView::SelectedClicked);
    col->addWidget(table, 1);

    const auto push = [this, &edits]() {
        ShowcaseStyle s = m_scene.style();
        s.lyricEdits = edits;
        applyStyle(s);
        m_preview->update();
    };
    bool filling = false;
    const auto apply = [&](int row) {
        if (filling || row < 0 || row >= static_cast<int>(notes.size())) return;
        const auto* n = notes[static_cast<size_t>(row)];
        const QString text = table->item(row, 2)->text();
        const auto brk = static_cast<Break>(static_cast<QComboBox*>(table->cellWidget(row, 3))->currentIndex());
        const QString id = ShowcaseSource::noteId(*n);
        if (text == n->lyric && brk == Break::Auto) edits.remove(id);
        else edits.insert(id, {text, brk});
        QFont f = table->item(row, 2)->font();
        f.setBold(edits.contains(id));
        table->item(row, 2)->setFont(f);
        push();
    };
    const auto fill = [&]() {
        filling = true;
        for (int row = 0; row < static_cast<int>(notes.size()); ++row) {
            const auto* n = notes[static_cast<size_t>(row)];
            const auto edit = edits.constFind(ShowcaseSource::noteId(*n));
            const bool edited = edit != edits.constEnd();
            const double sec = n->start;
            auto* time = new QTableWidgetItem(QStringLiteral("%1:%2").arg(static_cast<int>(sec) / 60)
                                                  .arg(std::fmod(sec, 60.0), 4, 'f', 1, QLatin1Char('0')));
            auto* original = new QTableWidgetItem(n->lyric.isEmpty() ? T("(held)") : n->lyric);
            for (QTableWidgetItem* item : {time, original}) item->setFlags(item->flags() & ~Qt::ItemIsEditable);
            original->setForeground(palette().color(QPalette::PlaceholderText));
            auto* shown = new QTableWidgetItem(edited ? edit->text : n->lyric);
            QFont f = shown->font();
            f.setBold(edited);
            shown->setFont(f);
            table->setItem(row, 0, time);
            table->setItem(row, 1, original);
            table->setItem(row, 2, shown);
            auto* line = new QComboBox(table);
            line->addItems({T("Automatic"), T("Starts a line"), T("Same line")});
            line->setCurrentIndex(edited ? static_cast<int>(edit->lineBreak) : 0);
            connect(line, &QComboBox::currentIndexChanged, &dlg, [&, row]() { apply(row); });
            table->setCellWidget(row, 3, line);
        }
        table->resizeColumnToContents(0);
        table->resizeColumnToContents(1);
        table->resizeColumnToContents(3);
        filling = false;
    };
    fill();
    connect(table, &QTableWidget::itemChanged, &dlg, [&](QTableWidgetItem* item) {
        if (item->column() == 2) apply(item->row());
    });
    connect(table, &QTableWidget::currentCellChanged, &dlg, [&](int row) {
        // The preview goes to the note, its line on screen.
        if (row >= 0 && row < static_cast<int>(notes.size())) seek(notes[static_cast<size_t>(row)]->start + 0.02);
    });

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    auto* restore = buttons->addButton(T("Restore All"), QDialogButtonBox::ResetRole);
    restore->setToolTip(T("Show the lyrics of the notes again"));
    connect(restore, &QPushButton::clicked, &dlg, [&]() {
        edits.clear();
        push();
        fill();
    });
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    col->addWidget(buttons);
    // Beside the preview, so that both are seen.
    dlg.move(mapToGlobal(QPoint(width() - dlg.width() - 24, 40)));
    dlg.exec();
}

void ShowcaseDialog::chooseColor(QColor& color, const QString& title) {
    const QColor chosen = QColorDialog::getColor(color, this, title);
    if (!chosen.isValid()) return;
    color = chosen;
    if (&color != &m_textColor && !m_customColors->isChecked()) {
        const QSignalBlocker block(m_customColors);
        m_customColors->setChecked(true); // a color picked is a color wanted
    }
    paintSwatch(m_accentBtn, m_accentColor);
    paintSwatch(m_secondBtn, m_secondColor);
    paintSwatch(m_textBtn, m_textColor);
    readStyle();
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
