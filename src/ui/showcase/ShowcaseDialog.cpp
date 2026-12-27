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

QString kindLabel(LayerKind kind) {
    switch (kind) {
    case LayerKind::Background: return T("Background");
    case LayerKind::Particles: return T("Particles");
    case LayerKind::Vignette: return T("Dark corners");
    case LayerKind::Visualizer: return T("Visualizer");
    case LayerKind::Singer: return T("Singer");
    case LayerKind::PianoRoll: return T("Piano Roll");
    case LayerKind::Lyrics: return T("Lyrics");
    case LayerKind::Title: return T("Title");
    case LayerKind::Progress: return T("Progress bar");
    case LayerKind::Image: return T("Picture");
    case LayerKind::Text: return T("Text");
    }
    return {};
}

QString layerLabel(const ShowcaseLayer& layer) {
    if (!layer.name.isEmpty()) return layer.name;
    if (layer.kind == LayerKind::Text && !layer.text.isEmpty()) return layer.text;
    if (layer.kind == LayerKind::Image && !layer.path.isEmpty()) return QFileInfo(layer.path).completeBaseName();
    return kindLabel(layer.kind);
}

constexpr int kNameWidth = 150; ///< Of the timeline's names, with the dot that shows the layer
constexpr int kRuler = 22;
int rowHeight() { return phoneUi() ? 36 : 24; }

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
    setMouseTracking(true); // the cursor tells what can be dragged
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
    m_origin = at;
    m_scale = scale;
    p.translate(at);
    p.setClipRect(QRectF(QPointF(0, 0), size));
    m_scene.paint(p, size, m_time);

    const auto& layers = m_scene.style().layers;
    if (m_selected < 0 || m_selected >= static_cast<int>(layers.size()) || !layers[static_cast<size_t>(m_selected)].activeAt(m_time)) return;
    const QRectF place = m_scene.hitRect(m_selected, size);
    if (place.isEmpty()) return;
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0, 0, 0, 160), 3.0));
    p.drawRect(place);
    p.setPen(QPen(Qt::white, 1.0, layers[static_cast<size_t>(m_selected)].locked ? Qt::DotLine : Qt::DashLine));
    p.drawRect(place);
}

void ShowcasePreview::setSelected(int index) {
    m_selected = index;
    update();
}

QPointF ShowcasePreview::toFrame(const QPointF& widget) const { return (widget - m_origin) / std::max(m_scale, 1e-6); }

int ShowcasePreview::layerAt(const QPointF& frame) const {
    const ShowcaseStyle& style = m_scene.style();
    const QSizeF size(style.frameSize());
    for (int i = static_cast<int>(style.layers.size()) - 1; i >= 0; --i) {
        const ShowcaseLayer& layer = style.layers[static_cast<size_t>(i)];
        if (layer.activeAt(m_time) && m_scene.hitRect(i, size).contains(frame)) return i;
    }
    return -1;
}

void ShowcasePreview::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    const QPointF frame = toFrame(event->position());
    const int hit = layerAt(frame);
    if (hit < 0) return;
    emit layerPicked(hit);
    const ShowcaseLayer& layer = m_scene.style().layers[static_cast<size_t>(hit)];
    if (layer.locked) return;
    m_drag = hit;
    m_grab = frame;
    m_grabStart = QPointF(layer.offsetX, layer.offsetY);
    setCursor(Qt::ClosedHandCursor);
}

void ShowcasePreview::mouseMoveEvent(QMouseEvent* event) {
    const QPointF frame = toFrame(event->position());
    if (m_drag < 0) {
        const int hit = layerAt(frame);
        const bool movable = hit >= 0 && !m_scene.style().layers[static_cast<size_t>(hit)].locked;
        setCursor(movable ? Qt::OpenHandCursor : Qt::ArrowCursor);
        return;
    }
    const QSizeF size(m_scene.style().frameSize());
    const QPointF moved = frame - m_grab;
    const auto tenth = [](double v) { return std::round(v * 10.0) / 10.0; };
    emit layerMoved(m_drag, tenth(m_grabStart.x() + moved.x() * 100.0 / size.width()),
                    tenth(m_grabStart.y() + moved.y() * 100.0 / size.height()));
}

void ShowcasePreview::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    m_drag = -1;
    setCursor(Qt::ArrowCursor);
}

ShowcaseTimeline::ShowcaseTimeline(QWidget* parent) : QWidget(parent) {
    setMouseTracking(true);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
    setFixedHeight(kRuler + rowHeight());
}

void ShowcaseTimeline::setLayers(const std::vector<ShowcaseLayer>& layers, double duration, int selected) {
    m_layers = layers;
    m_duration = std::max(1.0, duration);
    m_selected = selected;
    setFixedHeight(kRuler + rowHeight() * std::max(1, static_cast<int>(m_layers.size())));
    update();
}

void ShowcaseTimeline::setTime(double seconds) {
    if (seconds == m_time) return;
    m_time = seconds;
    update();
}

double ShowcaseTimeline::xAt(double seconds) const {
    const double x0 = kNameWidth + 6.0, x1 = std::max(x0 + 1.0, width() - 12.0);
    return x0 + (x1 - x0) * seconds / m_duration;
}

double ShowcaseTimeline::secondsAt(double x) const {
    const double x0 = kNameWidth + 6.0, x1 = std::max(x0 + 1.0, width() - 12.0);
    return std::clamp((x - x0) / (x1 - x0), 0.0, 1.0) * m_duration;
}

int ShowcaseTimeline::stackIndexAt(double y) const {
    if (y < kRuler) return -1;
    const int row = static_cast<int>((y - kRuler) / rowHeight());
    const int count = static_cast<int>(m_layers.size());
    return row < count ? count - 1 - row : -1; // the front one is the first row
}

QRectF ShowcaseTimeline::barOf(const ShowcaseLayer& layer, int row) const {
    const double end = layer.end > layer.start ? std::min(layer.end, m_duration) : m_duration;
    const double left = xAt(layer.start), right = std::max(left + 3.0, xAt(end));
    return QRectF(left, kRuler + row * rowHeight() + 5.0, right - left, rowHeight() - 10.0);
}

void ShowcaseTimeline::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const QPalette& pal = palette();
    const QColor accent = pal.color(QPalette::Highlight), muted = pal.color(QPalette::Mid), text = pal.color(QPalette::Text);
    p.fillRect(rect(), pal.color(QPalette::Base));

    // The ruler: a tick every step that gives about ten of them.
    double step = 300.0;
    for (double candidate : {1.0, 2.0, 5.0, 10.0, 15.0, 30.0, 60.0, 120.0}) {
        if (m_duration / candidate <= 10.0) {
            step = candidate;
            break;
        }
    }
    p.setPen(pal.color(QPalette::PlaceholderText));
    double free = 0.0; // where the last label ends
    for (double sec = 0.0; sec <= m_duration; sec += step) {
        const double x = xAt(sec);
        p.drawLine(QPointF(x, kRuler - 6), QPointF(x, kRuler));
        const QString label = timeText(sec);
        const double end = x + 3 + p.fontMetrics().horizontalAdvance(label);
        if (x < free || end > width()) continue;
        p.drawText(QPointF(x + 3, kRuler - 7), label);
        free = end + 4.0;
    }

    const int count = static_cast<int>(m_layers.size());
    for (int row = 0; row < count; ++row) {
        const int index = count - 1 - row;
        const ShowcaseLayer& layer = m_layers[static_cast<size_t>(index)];
        const QRectF line(0, kRuler + row * rowHeight(), width(), rowHeight());
        if (index == m_selected) {
            QColor c = accent;
            c.setAlphaF(0.14);
            p.fillRect(line, c);
        }
        // The dot: filled when the layer shows.
        const QPointF dot(11.0, line.center().y());
        p.setPen(QPen(layer.visible ? accent : muted, 1.5));
        p.setBrush(layer.visible ? accent : Qt::NoBrush);
        p.drawEllipse(dot, 4.0, 4.0);
        p.setBrush(Qt::NoBrush);
        p.setPen(layer.visible ? text : muted);
        p.drawText(QRectF(22, line.top(), kNameWidth - 26, rowHeight()), Qt::AlignVCenter,
                   p.fontMetrics().elidedText(layerLabel(layer), Qt::ElideRight, kNameWidth - 30));

        // The bar: where the layer shows. Dashed when locked, outlined when selected.
        QColor fill = layer.visible ? accent : muted;
        fill.setAlphaF(layer.visible ? 0.7 : 0.3);
        QPen edge(Qt::NoPen);
        if (index == m_selected) edge = QPen(text, 1.5);
        if (layer.locked) edge = QPen(text, 1.0, Qt::DashLine);
        p.setPen(edge);
        p.setBrush(fill);
        p.drawRoundedRect(barOf(layer, row), 4, 4);
    }
    p.setPen(QPen(QColor(255, 80, 80), 1.5));
    p.drawLine(QPointF(xAt(m_time), kRuler), QPointF(xAt(m_time), height()));
}

void ShowcaseTimeline::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    const QPointF pos = event->position();
    if (pos.y() < kRuler) {
        emit seekRequested(secondsAt(pos.x()));
        return;
    }
    const int index = stackIndexAt(pos.y());
    if (index < 0) return;
    if (pos.x() < 22) {
        emit shownToggled(index);
        return;
    }
    emit selected(index);
    if (pos.x() < kNameWidth) return;

    const ShowcaseLayer& layer = m_layers[static_cast<size_t>(index)];
    const QRectF bar = barOf(layer, static_cast<int>(m_layers.size()) - 1 - index);
    constexpr double edge = 6.0;
    if (std::abs(pos.x() - bar.left()) <= edge) m_drag = Drag::Start;
    else if (std::abs(pos.x() - bar.right()) <= edge) m_drag = Drag::End;
    else if (bar.contains(pos)) m_drag = Drag::Move;
    else {
        emit seekRequested(secondsAt(pos.x()));
        return;
    }
    if (layer.locked) {
        m_drag = Drag::None;
        return;
    }
    m_dragIndex = index;
    m_grabSeconds = secondsAt(pos.x());
    m_origStart = layer.start;
    m_origEnd = layer.end;
}

void ShowcaseTimeline::mouseMoveEvent(QMouseEvent* event) {
    const QPointF pos = event->position();
    if (m_drag == Drag::None) {
        Qt::CursorShape shape = Qt::ArrowCursor;
        const int index = stackIndexAt(pos.y());
        if (index >= 0 && pos.x() >= kNameWidth && !m_layers[static_cast<size_t>(index)].locked) {
            const QRectF bar = barOf(m_layers[static_cast<size_t>(index)], static_cast<int>(m_layers.size()) - 1 - index);
            if (std::abs(pos.x() - bar.left()) <= 6.0 || std::abs(pos.x() - bar.right()) <= 6.0) shape = Qt::SizeHorCursor;
            else if (bar.contains(pos)) shape = Qt::SizeAllCursor;
        }
        setCursor(shape);
        return;
    }
    // Every step is worked out from where the drag began, so that it never drifts.
    const double now = secondsAt(pos.x());
    const bool unbounded = m_origEnd <= m_origStart;
    switch (m_drag) {
    case Drag::Move: {
        if (unbounded) {
            emit timingChanged(m_dragIndex, std::clamp(m_origStart + now - m_grabSeconds, 0.0, m_duration), 0.0);
        } else {
            const double len = m_origEnd - m_origStart;
            const double start = std::clamp(m_origStart + now - m_grabSeconds, 0.0, std::max(0.0, m_duration - len));
            emit timingChanged(m_dragIndex, start, start + len);
        }
        break;
    }
    case Drag::Start: {
        const double end = unbounded ? m_duration : m_origEnd;
        emit timingChanged(m_dragIndex, std::clamp(now, 0.0, std::max(0.0, end - 0.1)), m_origEnd);
        break;
    }
    case Drag::End:
        emit timingChanged(m_dragIndex, m_origStart, std::max(m_origStart + 0.1, std::min(now, m_duration)));
        break;
    case Drag::None: break;
    }
}

void ShowcaseTimeline::mouseReleaseEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton) return;
    m_drag = Drag::None;
    m_dragIndex = -1;
}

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

QWidget* ShowcaseDialog::buildLayers() {
    auto* box = new QWidget(this);
    auto* col = new QVBoxLayout(box);
    col->setContentsMargins(0, 0, 0, 0);

    auto* bar = new QHBoxLayout();
    m_addText = new QPushButton(T("Add Text"), box);
    m_addText->setToolTip(T("A text on the video, from the time shown, for 4 seconds"));
    m_addImage = new QPushButton(T("Add Picture..."), box);
    m_addImage->setToolTip(T("A picture on the video, from the time shown, to the end"));
    m_backward = new QPushButton(T("Backward"), box);
    m_backward->setToolTip(T("Send the selected layer behind the one below it"));
    m_forward = new QPushButton(T("Forward"), box);
    m_forward->setToolTip(T("Bring the selected layer in front of the one above it"));
    m_removeLayer = new QPushButton(T("Remove"), box);
    m_removeLayer->setToolTip(T("Remove the selected text or picture. The built-in layers can only be hidden"));
    const auto stepButton = [this, box](const QString& text, const QKeySequence& key, void (ShowcaseDialog::*step)()) {
        auto* b = new QPushButton(text, box);
        b->setToolTip(QStringLiteral("%1 (%2)").arg(text, key.toString(QKeySequence::NativeText)));
        b->setFocusPolicy(Qt::NoFocus); // a box being typed in keeps the focus
        b->setEnabled(false);
        connect(b, &QPushButton::clicked, this, step);
        return b;
    };
    m_undoBtn = stepButton(T("Undo"), QKeySequence(QKeySequence::Undo), &ShowcaseDialog::undo);
    m_redoBtn = stepButton(T("Redo"), redoShortcuts().constFirst(), &ShowcaseDialog::redo);
    for (QPushButton* b : {m_undoBtn, m_redoBtn, m_addText, m_addImage, m_backward, m_forward, m_removeLayer}) bar->addWidget(b);
    bar->addStretch(1);
    col->addLayout(bar);

    m_timeline = new ShowcaseTimeline(box);
    auto* scroll = new QScrollArea(box);
    scroll->setWidget(m_timeline);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setFixedHeight(kRuler + rowHeight() * 7 + 4);
    col->addWidget(scroll);

    m_layerBox = new QGroupBox(T("Selected Layer"), box);
    auto* rows = new QVBoxLayout(m_layerBox);
    m_layerName = new QLineEdit(m_layerBox);
    m_layerLocked = new QCheckBox(T("Locked"), m_layerBox);
    m_layerLocked->setToolTip(T("A locked layer is not moved, trimmed or removed"));
    m_layerStart = new QDoubleSpinBox(m_layerBox);
    m_layerEnd = new QDoubleSpinBox(m_layerBox);
    for (QDoubleSpinBox* box2 : {m_layerStart, m_layerEnd}) {
        box2->setRange(0.0, std::max(0.5, m_src->duration));
        box2->setDecimals(1);
        box2->setSingleStep(0.5);
        box2->setSuffix(QStringLiteral(" s"));
    }
    m_layerEnd->setSpecialValueText(T("End"));
    m_layerOpacity = percentSlider(0, 100, 100, m_layerBox);
    m_layerScale = new QSpinBox(m_layerBox);
    m_layerScale->setRange(20, 300);
    m_layerScale->setSuffix(QStringLiteral(" %"));
    m_layerX = new QDoubleSpinBox(m_layerBox);
    m_layerY = new QDoubleSpinBox(m_layerBox);
    for (QDoubleSpinBox* box2 : {m_layerX, m_layerY}) {
        box2->setRange(-100.0, 100.0);
        box2->setDecimals(1);
        box2->setSuffix(QStringLiteral(" %"));
    }
    m_layerText = new QLineEdit(m_layerBox);
    m_layerImage = new QPushButton(T("Choose Picture..."), m_layerBox);
    m_layerReset = new QPushButton(T("Reset Position"), m_layerBox);
    m_layerReset->setToolTip(T("Back to where the layer is in the picture, at its own size"));
    m_layerColor = new QPushButton(m_layerBox);
    m_layerColor->setFixedSize(48, 22);
    m_layerVideoColor = new QPushButton(T("Video's Color"), m_layerBox);
    m_layerVideoColor->setToolTip(T("Use the text color of the video again"));
    const auto row = [this, rows](std::initializer_list<std::pair<QString, QWidget*>> items, QWidget* wide) {
        auto* line = new QHBoxLayout();
        for (const auto& [label, widget] : items) {
            if (!label.isEmpty()) line->addWidget(new QLabel(label, m_layerBox));
            line->addWidget(widget, widget == wide ? 1 : 0);
        }
        if (!wide) line->addStretch(1);
        rows->addLayout(line);
    };
    row({{T("Name:"), m_layerName}, {{}, m_layerLocked}, {{}, m_layerReset}}, m_layerName);
    row({{T("From:"), m_layerStart}, {T("To:"), m_layerEnd}, {T("Opacity:"), m_layerOpacity}}, m_layerOpacity);
    row({{T("Size:"), m_layerScale}, {T("Move:"), m_layerX}, {{}, m_layerY}}, nullptr);
    row({{T("Text:"), m_layerText}, {{}, m_layerColor}, {{}, m_layerVideoColor}, {{}, m_layerImage}}, m_layerText);
    col->addWidget(m_layerBox);

    connect(m_addText, &QPushButton::clicked, this, [this]() {
        ShowcaseLayer layer;
        layer.kind = LayerKind::Text;
        layer.text = T("Text");
        layer.start = m_time;
        layer.end = m_time + 4.0 < m_src->duration ? m_time + 4.0 : 0.0;
        addLayer(layer);
    });
    connect(m_addImage, &QPushButton::clicked, this, [this]() {
        const QString path = utau::ui::getOpenFileName(this, T("Picture"), QString(),
                                                          T("Images") + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.bmp)"));
        if (path.isEmpty()) return;
        ShowcaseLayer layer;
        layer.kind = LayerKind::Image;
        layer.path = path;
        layer.start = m_time;
        addLayer(layer);
    });
    connect(m_removeLayer, &QPushButton::clicked, this, &ShowcaseDialog::removeLayer);
    connect(m_forward, &QPushButton::clicked, this, [this]() { moveLayer(1); });
    connect(m_backward, &QPushButton::clicked, this, [this]() { moveLayer(-1); });

    // Every choice of the selected layer goes through here.
    const auto edit = [this](std::function<void(ShowcaseLayer&)> change) {
        if (m_selected >= 0) changeLayer(m_selected, change);
    };
    connect(m_timeline, &ShowcaseTimeline::selected, this, &ShowcaseDialog::selectLayer);
    connect(m_timeline, &ShowcaseTimeline::shownToggled, this, [this](int index) {
        changeLayer(index, [](ShowcaseLayer& l) { l.visible = !l.visible; });
    });
    connect(m_timeline, &ShowcaseTimeline::timingChanged, this, [this](int index, double start, double end) {
        changeLayer(index, [start, end](ShowcaseLayer& l) {
            l.start = start;
            l.end = end;
        });
    });
    connect(m_timeline, &ShowcaseTimeline::seekRequested, this, [this](double seconds) {
        stopPlay();
        seek(seconds);
    });
    connect(m_preview, &ShowcasePreview::layerPicked, this, &ShowcaseDialog::selectLayer);
    connect(m_preview, &ShowcasePreview::layerMoved, this, [this](int index, double x, double y) {
        changeLayer(index, [x, y](ShowcaseLayer& l) {
            l.offsetX = x;
            l.offsetY = y;
        });
    });

    connect(m_layerName, &QLineEdit::textEdited, this, [edit](const QString& t) { edit([&t](ShowcaseLayer& l) { l.name = t; }); });
    connect(m_layerText, &QLineEdit::textEdited, this, [edit](const QString& t) { edit([&t](ShowcaseLayer& l) { l.text = t; }); });
    connect(m_layerLocked, &QCheckBox::toggled, this, [edit](bool on) { edit([on](ShowcaseLayer& l) { l.locked = on; }); });
    connect(m_layerStart, &QDoubleSpinBox::valueChanged, this, [edit](double v) {
        edit([v](ShowcaseLayer& l) {
            l.start = v;
            if (l.end > 0.0 && l.end <= v) l.end = v + 0.1; // a layer cannot end before it starts
        });
    });
    connect(m_layerEnd, &QDoubleSpinBox::valueChanged, this, [edit](double v) {
        edit([v](ShowcaseLayer& l) { l.end = v > 0.0 && v <= l.start ? l.start + 0.1 : v; });
    });
    connect(m_layerOpacity, &QSlider::valueChanged, this, [edit](int v) { edit([v](ShowcaseLayer& l) { l.opacity = v; }); });
    connect(m_layerScale, &QSpinBox::valueChanged, this, [edit](int v) { edit([v](ShowcaseLayer& l) { l.scale = v; }); });
    connect(m_layerX, &QDoubleSpinBox::valueChanged, this, [edit](double v) { edit([v](ShowcaseLayer& l) { l.offsetX = v; }); });
    connect(m_layerY, &QDoubleSpinBox::valueChanged, this, [edit](double v) { edit([v](ShowcaseLayer& l) { l.offsetY = v; }); });
    connect(m_layerImage, &QPushButton::clicked, this, [this, edit]() {
        const QString path = utau::ui::getOpenFileName(this, T("Picture"), QString(),
                                                          T("Images") + QStringLiteral(" (*.png *.jpg *.jpeg *.webp *.bmp)"));
        if (!path.isEmpty()) edit([&path](ShowcaseLayer& l) { l.path = path; });
    });
    connect(m_layerColor, &QPushButton::clicked, this, [this, edit]() {
        const auto& layers = m_scene.style().layers;
        if (m_selected < 0 || m_selected >= static_cast<int>(layers.size())) return;
        const QColor now = layers[static_cast<size_t>(m_selected)].color;
        const QColor chosen = QColorDialog::getColor(now.isValid() ? now : m_scene.style().textColor, this, T("Text Color"));
        if (chosen.isValid()) edit([chosen](ShowcaseLayer& l) { l.color = chosen; });
    });
    connect(m_layerVideoColor, &QPushButton::clicked, this, [edit]() { edit([](ShowcaseLayer& l) { l.color = QColor(); }); });
    connect(m_layerReset, &QPushButton::clicked, this, [edit]() {
        edit([](ShowcaseLayer& l) {
            l.offsetX = l.offsetY = 0.0;
            l.scale = 100;
        });
    });
    return box;
}

void ShowcaseDialog::applyStyle(const ShowcaseStyle& s) {
    const bool changed = s != m_scene.style();
    m_scene.setStyle(s);
    if (!changed || !m_timer) return; // no timer yet: the window is being built from the saved choices
    m_saveTimer->start(); // not at every step of a drag
    m_stepTimer->start();
    showHistory();
    emit styleChanged();
}

void ShowcaseDialog::commitStep() {
    m_stepTimer->stop();
    m_history.commit(m_scene.style());
}

void ShowcaseDialog::showHistory() {
    m_undoBtn->setEnabled(m_history.canUndo(m_scene.style()));
    m_redoBtn->setEnabled(m_history.canRedo(m_scene.style()));
}

void ShowcaseDialog::undo() {
    if (QApplication::mouseButtons() != Qt::NoButton) return; // in the middle of a drag
    if (const auto s = m_history.undo(m_scene.style())) restoreStyle(*s);
}

void ShowcaseDialog::redo() {
    if (QApplication::mouseButtons() != Qt::NoButton) return;
    if (const auto s = m_history.redo(m_scene.style())) restoreStyle(*s);
}

void ShowcaseDialog::restoreStyle(const ShowcaseStyle& s) {
    // The same layer stays selected, wherever it goes in the stack.
    const auto& old = m_scene.style().layers;
    if (m_selected >= 0 && m_selected < static_cast<int>(old.size())) {
        const auto same = std::find(s.layers.begin(), s.layers.end(), old[static_cast<size_t>(m_selected)]);
        if (same != s.layers.end()) m_selected = static_cast<int>(same - s.layers.begin());
        else if (s.layers.size() != old.size()) m_selected = -1;
    }
    {
        // Blocked: readStyle reads every control, so all of them are set before it does.
        const QList<QWidget*> all{m_theme, m_aspect, m_resolution, m_fps, m_from, m_to, m_title, m_subtitle, m_blur, m_dim,
                                  m_portraitSize, m_portraitSide, m_portraitReact, m_rollSeconds, m_lyricSize, m_lyricLayer, m_bars};
        std::vector<QSignalBlocker> blocked;
        for (QWidget* w : all) blocked.emplace_back(w);
        const auto pick = [](QComboBox* box, const QVariant& data) { box->setCurrentIndex(std::max(0, box->findData(data))); };
        pick(m_theme, s.theme);
        pick(m_aspect, static_cast<int>(s.aspect));
        pick(m_resolution, s.resolution);
        pick(m_fps, s.fps);
        m_from->setValue(s.rangeStart);
        m_to->setValue(s.rangeEnd > 0.0 ? s.rangeEnd : m_to->maximum());
        if (m_title->text() != s.title) m_title->setText(s.title);
        if (m_subtitle->text() != s.subtitle) m_subtitle->setText(s.subtitle);
        m_backgroundPath = s.backgroundPath;
        m_blur->setValue(s.blur);
        m_dim->setValue(s.dim);
        m_portraitPath = s.portraitPath;
        m_portraitSize->setValue(s.portraitSize);
        pick(m_portraitSide, static_cast<int>(s.portraitSide));
        m_portraitReact->setChecked(s.portraitReact);
        m_rollSeconds->setValue(s.rollSeconds);
        m_lyricSize->setValue(s.lyricSize);
        pick(m_lyricLayer, s.lyricLayer);
        m_bars->setValue(s.bars);
        showLook(s);
    }
    applyStyle(s);
    readStyle(); // the same choices: only the labels and what is enabled change
    m_stepTimer->stop();
    showHistory();
}

bool ShowcaseDialog::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::MouseButtonPress) commitStep();
    if (event->type() == QEvent::ShortcutOverride) {
        auto* key = static_cast<QKeyEvent*>(event);
        if (key->matches(QKeySequence::Undo) || key->matches(QKeySequence::Redo)) {
            key->ignore(); // the text box does not keep it: it goes to the window's shortcut
            return true;
        }
    }
    return QDialog::eventFilter(watched, event);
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
    if (phoneUi()) {
        range->setStretch(0, 1);
        range->setStretch(2, 1);
    }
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
    m_glow = new QCheckBox(T("Glow (notes being sung, pulse with the music)"), fx);
    m_glow->setChecked(s.glow);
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
    col->addWidget(fx);
    col->addStretch(1);

    showLook(s);
    connect(m_theme, &QComboBox::currentIndexChanged, this, [this]() {
        const QString id = m_theme->currentData().toString();
        if (id == QStringLiteral("custom")) return; // keeps the choices as they are
        // A theme can also show or hide layers: they are changed first, then the controls follow them.
        m_selected = -1;
        applyStyle(withShowcaseTheme(m_scene.style(), id));
        showLook(m_scene.style());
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
    for (QCheckBox* cb : {m_portraitReact, m_glow, m_customColors, m_outline}) {
        connect(cb, &QCheckBox::toggled, this, changed);
    }
    for (QDoubleSpinBox* d : {m_from, m_to, m_rollSeconds}) connect(d, &QDoubleSpinBox::valueChanged, this, changed);
    connect(m_bars, &QSpinBox::valueChanged, this, changed);
    for (QLineEdit* e : {m_title, m_subtitle}) connect(e, &QLineEdit::textChanged, this, changed);
    readStyle();
    return page;
}

void ShowcaseDialog::readStyle() {
    if (!m_glow) return; // still being built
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
    s.portraitPath = m_portraitPath;
    s.portraitSize = m_portraitSize->value();
    s.portraitSide = static_cast<ShowcaseStyle::Side>(m_portraitSide->currentData().toInt());
    s.portraitReact = m_portraitReact->isChecked();
    s.rollSeconds = m_rollSeconds->value();
    s.lyricSize = m_lyricSize->value();
    s.lyricLayer = m_lyricLayer->currentData().toInt();
    const auto before = s.layers;
    s.setVisualizer(static_cast<ShowcaseStyle::Visualizer>(m_visualizer->currentData().toInt()));
    if (s.layers != before) m_selected = -1; // the stack was put in another order
    s.bars = m_bars->value();
    s.glow = m_glow->isChecked();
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
    keepTheme(s);
    applyStyle(s);

    m_accentBtn->setEnabled(s.customColors);
    m_secondBtn->setEnabled(s.customColors);

    m_backgroundLabel->setText(m_backgroundPath.isEmpty() ? T("No image: a gradient in the color of the layer")
                                                          : QFileInfo(m_backgroundPath).fileName());
    m_portraitLabel->setText(m_portraitPath.isEmpty() ? T("The singer's own picture (character.yaml portrait, else the voicebank image).")
                                                      : QFileInfo(m_portraitPath).fileName());
    m_bars->setEnabled(s.visualizer == ShowcaseStyle::Visualizer::Bars || s.visualizer == ShowcaseStyle::Visualizer::Ring);
    m_preview->update();
    refreshLayers();
}

void ShowcaseDialog::keepTheme(ShowcaseStyle& s) {
    // The theme stays chosen while its choices do; a change of any of them makes it the user's own.
    const QString theme = m_theme->currentData().toString();
    s.theme = matchesShowcaseTheme(s, theme) ? theme : QStringLiteral("custom");
    if (s.theme != theme) {
        const QSignalBlocker block(m_theme);
        m_theme->setCurrentIndex(m_theme->findData(s.theme));
    }
}

void ShowcaseDialog::changeLayer(int index, const std::function<void(ShowcaseLayer&)>& edit) {
    ShowcaseStyle s = m_scene.style();
    if (index < 0 || index >= static_cast<int>(s.layers.size())) return;
    edit(s.layers[static_cast<size_t>(index)]);
    s.limit();
    keepTheme(s); // a theme can turn layers off: its name stays only while its choices do
    applyStyle(s);
    refreshLayers();
}

void ShowcaseDialog::selectLayer(int index) {
    const int count = static_cast<int>(m_scene.style().layers.size());
    m_selected = index >= 0 && index < count ? index : -1;
    refreshLayers();
}

void ShowcaseDialog::refreshLayers() {
    if (!m_timeline) return;
    m_timeline->setLayers(m_scene.style().layers, m_src->duration, m_selected);
    m_preview->setSelected(m_selected);
    const bool particles = m_scene.style().shows(LayerKind::Particles);
    m_particleShape->setEnabled(particles);
    m_particleAmount->setEnabled(particles);
    showLayer();
}

void ShowcaseDialog::showLayer() {
    const auto& layers = m_scene.style().layers;
    const int count = static_cast<int>(layers.size());
    const bool has = m_selected >= 0 && m_selected < count;
    const ShowcaseLayer l = has ? layers[static_cast<size_t>(m_selected)] : ShowcaseLayer();
    m_layerBox->setEnabled(has);
    const QList<QWidget*> all{m_layerName, m_layerLocked, m_layerStart, m_layerEnd, m_layerOpacity, m_layerScale, m_layerX, m_layerY, m_layerText};
    for (QWidget* w : all) w->blockSignals(true);
    // Only what differs is set: a box being typed in keeps its cursor.
    const auto put = [](auto* box, auto value) {
        if (box->value() != value) box->setValue(value);
    };
    if (m_layerName->text() != l.name) m_layerName->setText(l.name);
    m_layerName->setPlaceholderText(has ? layerLabel(l) : QString());
    m_layerLocked->setChecked(l.locked);
    put(m_layerStart, l.start);
    put(m_layerEnd, l.end > l.start ? l.end : 0.0);
    put(m_layerOpacity, l.opacity);
    put(m_layerScale, l.scale);
    put(m_layerX, l.offsetX);
    put(m_layerY, l.offsetY);
    if (m_layerText->text() != l.text) m_layerText->setText(l.text);
    for (QWidget* w : all) w->blockSignals(false);
    paintSwatch(m_layerColor, l.color.isValid() ? l.color : m_scene.style().textColor);

    const bool free = has && !l.locked;
    const bool placed = free && !m_scene.hitRect(m_selected, QSizeF(m_scene.style().frameSize())).isEmpty();
    for (QWidget* w : QList<QWidget*>{m_layerStart, m_layerEnd}) w->setEnabled(free);
    for (QWidget* w : QList<QWidget*>{m_layerScale, m_layerX, m_layerY, m_layerReset}) w->setEnabled(placed);
    const bool isText = has && l.kind == LayerKind::Text;
    m_layerText->setEnabled(isText);
    m_layerColor->setEnabled(isText);
    m_layerVideoColor->setEnabled(isText && l.color.isValid());
    m_layerImage->setEnabled(has && l.kind == LayerKind::Image);
    m_removeLayer->setEnabled(free && !l.builtIn());
    m_forward->setEnabled(has && m_selected < count - 1);
    m_backward->setEnabled(has && m_selected > 0);
    const bool room = count < static_cast<int>(ShowcaseStyle::kMaxLayers);
    m_addText->setEnabled(room);
    m_addImage->setEnabled(room);
}

void ShowcaseDialog::addLayer(ShowcaseLayer layer) {
    ShowcaseStyle s = m_scene.style();
    if (s.layers.size() >= ShowcaseStyle::kMaxLayers) return;
    s.layers.push_back(std::move(layer)); // on top, where it is seen
    applyStyle(s);
    selectLayer(static_cast<int>(s.layers.size()) - 1);
}

void ShowcaseDialog::moveLayer(int delta) {
    ShowcaseStyle s = m_scene.style();
    const int to = m_selected + delta;
    if (m_selected < 0 || to < 0 || to >= static_cast<int>(s.layers.size())) return;
    std::swap(s.layers[static_cast<size_t>(m_selected)], s.layers[static_cast<size_t>(to)]);
    applyStyle(s);
    selectLayer(to);
}

void ShowcaseDialog::removeLayer() {
    ShowcaseStyle s = m_scene.style();
    if (m_selected < 0 || m_selected >= static_cast<int>(s.layers.size())) return;
    const ShowcaseLayer& layer = s.layers[static_cast<size_t>(m_selected)];
    if (layer.builtIn() || layer.locked) return; // the built-in ones are hidden instead
    s.layers.erase(s.layers.begin() + m_selected);
    applyStyle(s);
    selectLayer(-1);
}

void ShowcaseDialog::showLook(const ShowcaseStyle& s) {
    // Blocked, so that the theme is read once, after all of them are set.
    const QSignalBlocker b1(m_customColors), b2(m_font), b3(m_titleSize), b4(m_outline), b5(m_lyricEffect),
        b6(m_particleShape), b7(m_particleAmount), b8(m_vignette), b9(m_rollOpacity), b10(m_noteRound), b12(m_glow),
        b13(m_visualizer);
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
