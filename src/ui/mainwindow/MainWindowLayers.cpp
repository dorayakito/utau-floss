// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/widgets/ButtonWidth.hpp"
#include "ui/app/Translator.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/widgets/PhoneMenu.hpp"
#include "ui/widgets/KnobWidget.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/AppStyle.hpp"
#include "core/model/LayerColors.hpp"
#include "core/model/TempoMap.hpp"
#include "ui/pianoroll/ArrangementWidget.hpp"
#include "ui/pianoroll/MinimapWidget.hpp"

#include <QAction>
#include <QColorDialog>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QGridLayout>
#include <QMessageBox>
#include <QSlider>
#include <QTimer>
#include <QStatusBar>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPixmap>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>
#include <QToolButton>
#include <QWidgetAction>

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <functional>

namespace utau::ui {

namespace {

class LayerListWidget final : public QListWidget {
public:
    using QListWidget::QListWidget;
    std::function<void()> onOrderChanged;
    std::function<void(int row)> onSwatchClicked; ///< Left click on an item's color square

protected:
    void mousePressEvent(QMouseEvent* event) override {
        // The color square opens the picker directly instead of selecting or dragging the row.
        if (event->button() == Qt::LeftButton && onSwatchClicked) {
            if (QListWidgetItem* it = itemAt(event->pos())) {
                const QRect r = visualItemRect(it);
                const int swatchEdge = r.left() + std::max(iconSize().width(), 12) + 10;
                if (event->pos().x() <= swatchEdge) {
                    onSwatchClicked(row(it));
                    event->accept();
                    return;
                }
            }
        }
        QListWidget::mousePressEvent(event);
    }

    void dropEvent(QDropEvent* event) override {
        const QSignalBlocker blocker(this);
        QListWidget::dropEvent(event);
        if (onOrderChanged) {
            onOrderChanged();
        }
    }
};

QIcon makeLayerSwatchIcon(const std::string& hexColor, double opacity) {
    QPixmap pm(12, 12);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    QColor col(QString::fromStdString(hexColor));
    if (!col.isValid()) col = QColor(0, 165, 225);
    col.setAlphaF(static_cast<float>(std::clamp(opacity, 0.1, 1.0)));
    p.setBrush(col);
    p.setPen(QPen(QColor(80, 90, 105), 1.0));
    p.drawRect(0, 0, 11, 11);
    return QIcon(pm);
}

QString formatPanLabel(int panPct) {
    if (panPct == 0) return T("Pan: Center");
    if (panPct < 0) return T("Pan: L%1").arg(-panPct);
    return T("Pan: R%1").arg(panPct);
}

} // namespace

void MainWindow::showLayerMenu(int idx, const QPoint& globalPos) {
    if (idx < 0 || static_cast<size_t>(idx) >= m_project.tracks.size()) return;

    auto& track = m_project.tracks[static_cast<size_t>(idx)];
    QMenu menu(this);

    // Volume, pan and opacity, side by side
    auto* mixWidget = new QWidget(&menu);
    auto* mixLayout = new QHBoxLayout(mixWidget);
    mixLayout->setContentsMargins(8, 6, 8, 6);
    mixLayout->setSpacing(4);
    const auto addKnob = [&](int min, int max, double value, int defaultValue, QString (*format)(int),
                             std::function<void(core::Track&, int)> apply) {
        auto* column = new QVBoxLayout();
        column->setSpacing(2);
        auto* knob = new KnobWidget(mixWidget);
        knob->setRange(min, max);
        knob->setValue(static_cast<int>(std::lround(value * 100.0)));
        knob->setDefaultValue(defaultValue);
        knob->setToolTip(T("Drag up or down (Shift: finer). Double-click: default"));
        auto* label = new QLabel(format(knob->value()), mixWidget);
        knob->setAccessibleName(label->text());
        label->setAlignment(Qt::AlignCenter);
        // Room for the longest text, so that nothing moves while turning.
        int textWidth = 0;
        for (int v : {min, 0, max}) textWidth = std::max(textWidth, label->fontMetrics().horizontalAdvance(format(v)));
        label->setMinimumWidth(textWidth + 8);
        column->addWidget(knob, 0, Qt::AlignHCenter);
        column->addWidget(label);
        mixLayout->addLayout(column);
        connect(knob, &KnobWidget::valueChanged, this, [this, idx, knob, label, format, apply](int v) {
            if (static_cast<size_t>(idx) >= m_project.tracks.size()) return;
            apply(m_project.tracks[static_cast<size_t>(idx)], v);
            label->setText(format(v));
            knob->setAccessibleName(label->text());
            setDirty(true);
        });
    };
    addKnob(0, 200, track.volume, 100, [](int v) { return T("Volume: %1%").arg(v); },
            [](core::Track& tr, int v) { tr.volume = v / 100.0; });
    addKnob(-100, 100, track.pan, 0, formatPanLabel, [](core::Track& tr, int v) { tr.pan = v / 100.0; });
    addKnob(10, 100, track.opacity, 100, [](int v) { return T("Opacity: %1%").arg(v); },
            [this, idx](core::Track& tr, int v) {
                tr.opacity = v / 100.0;
                if (idx == m_project.activeTrackIndex) {
                    m_pianoRoll->setActiveTrackAppearance(QColor(QString::fromStdString(tr.color)), tr.opacity);
                } else {
                    updateGhostTracks();
                }
            });
    auto* mixAction = new QWidgetAction(&menu);
    mixAction->setDefaultWidget(mixWidget);
    menu.addAction(mixAction);
    menu.addSeparator();

    addLayerVoiceMenus(&menu, idx);
    menu.addSeparator();
    connect(menu.addAction(T("Rename Layer") + QStringLiteral("...")), &QAction::triggered, this, [this, idx]() { renameLayer(idx); });
    QAction* colorAct = menu.addAction(T("Choose Color..."));
    connect(colorAct, &QAction::triggered, this, [this, idx]() { chooseLayerColor(idx); });

    menu.addSeparator();
    QAction* resetMixAct = menu.addAction(T("Reset Volume & Pan").replace("&", "&&")); // a single & marks a shortcut
    connect(resetMixAct, &QAction::triggered, this, [this, idx]() {
        if (static_cast<size_t>(idx) >= m_project.tracks.size()) return;
        m_project.tracks[static_cast<size_t>(idx)].volume = 1.0;
        m_project.tracks[static_cast<size_t>(idx)].pan = 0.0;
        setDirty(true);
    });
    menu.addSeparator();
    addLayerActions(&menu, idx);

    execMenu(menu, globalPos, this, QString::fromStdString(track.name));
    QTimer::singleShot(0, this, [this]() { refreshLayersList(); }); // the row shows the volume and pan too
    pushUndoSnapshot();
}

bool MainWindow::chooseLayerColor(int idx) {
    if (idx < 0 || static_cast<size_t>(idx) >= m_project.tracks.size()) return false;
    auto& tr = m_project.tracks[static_cast<size_t>(idx)];
    const QColor cur(QString::fromStdString(tr.color));
    const QColor chosen = QColorDialog::getColor(cur.isValid() ? cur : QColor(0, 165, 225),
                                                 this, T("Choose Layer Color"));
    if (!chosen.isValid() || chosen == cur) return false;
    tr.color = chosen.name(QColor::HexRgb).toStdString();
    refreshLayersList();
    if (idx == m_project.activeTrackIndex) {
        m_pianoRoll->setActiveTrackAppearance(chosen, tr.opacity);
    } else {
        updateGhostTracks();
    }
    setDirty(true);
    return true;
}

void MainWindow::renameLayer(int idx) {
    if (idx < 0 || static_cast<size_t>(idx) >= m_project.tracks.size()) return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, T("Rename Layer"), T("Layer Name:"),
                                               QLineEdit::Normal,
                                               QString::fromStdString(m_project.tracks[static_cast<size_t>(idx)].name), &ok);
    if (ok && !name.trimmed().isEmpty()) {
        m_project.tracks[static_cast<size_t>(idx)].name = name.trimmed().toStdString();
        refreshLayersList();
        pushUndoSnapshot();
    }
}

QGroupBox* MainWindow::createLayersPanel(QWidget* parent) {
    // Arrangement Layers (Multitrack)
    auto* layersGroup = new QGroupBox(T("Layers (Multitrack)"), parent);
    auto* layersLayout = new QVBoxLayout(layersGroup);
    layersLayout->setContentsMargins(8, 8, 8, 8);
    layersLayout->setSpacing(6);

    auto* intro = new QLabel(T("Each layer is a voice of the song: lead, harmony, a second singer. "
                               "The one picked is edited on the piano roll; the others can be heard and shown behind it."), layersGroup);
    intro->setObjectName("dim");
    intro->setWordWrap(true);
    layersLayout->addWidget(intro);

    auto* layerBtns = new QHBoxLayout();
    layerBtns->setSpacing(3);
    const auto toolButton = [&](const QString& text, const QString& tip) {
        auto* b = new QPushButton(text, layersGroup);
        b->setToolTip(tip);
        b->setFocusPolicy(Qt::NoFocus);
        layerBtns->addWidget(b);
        return b;
    };
    auto* addLayerBtn = toolButton(T("+ New"), T("Add Arrangement Layer"));
    auto* dupLayerBtn = toolButton(T("Duplicate"), T("A copy of the active layer, notes included (to start a harmony)"));
    auto* upLayerBtn = toolButton(QStringLiteral("↑"), T("Move the active layer up"));
    auto* downLayerBtn = toolButton(QStringLiteral("↓"), T("Move the active layer down"));
    auto* delLayerBtn = toolButton(QStringLiteral("🗑"), T("Delete Active Layer"));
    for (QPushButton* b : {upLayerBtn, downLayerBtn, delLayerBtn}) setCompactWidth(b, 30);
    layerBtns->addStretch(1);
    layersLayout->addLayout(layerBtns);
    layersLayout->addWidget(createBackingRow(layersGroup)); // the instrumental, above the layers

    auto* layerList = new LayerListWidget(layersGroup);
    layerList->setDragEnabled(true);
    layerList->setAcceptDrops(true);
    layerList->setDropIndicatorShown(true);
    layerList->setDragDropMode(QAbstractItemView::InternalMove);
    layerList->setDefaultDropAction(Qt::MoveAction);
    layerList->setContextMenuPolicy(Qt::CustomContextMenu);
    layerList->setSpacing(2);
    layerList->setMinimumHeight(220);
    layerList->onOrderChanged = [this]() {
        syncActiveTrackFromRoll();
        const int oldActiveIdx = m_project.activeTrackIndex;
        std::vector<core::Track> reordered;
        reordered.reserve(m_project.tracks.size());
        int newActiveIdx = 0;
        for (int r = 0; r < m_layersList->count(); ++r) {
            const int origIdx = m_layersList->item(r)->data(Qt::UserRole).toInt();
            if (origIdx >= 0 && static_cast<size_t>(origIdx) < m_project.tracks.size()) {
                if (origIdx == oldActiveIdx) {
                    newActiveIdx = static_cast<int>(reordered.size());
                }
                reordered.push_back(std::move(m_project.tracks[static_cast<size_t>(origIdx)]));
            }
        }
        if (reordered.size() == m_project.tracks.size()) {
            m_project.tracks = std::move(reordered);
            m_project.activeTrackIndex = newActiveIdx;
        }
        refreshLayersList();
        updateGhostTracks();
        pushUndoSnapshot();
    };
    m_layersList = layerList;
    m_layersList->viewport()->setProperty("utauHoldMenu", true);

    connect(m_layersList, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row >= 0) {
            // The active row is drawn apart; rebuilt after the list is done with this change.
            QTimer::singleShot(0, this, [this, row]() { editLayer(row); });
        }
    });
    connect(m_layersList, &QListWidget::customContextMenuRequested, this, [this](const QPoint& p) {
        if (auto* item = m_layersList->itemAt(p)) showLayerMenu(m_layersList->row(item), m_layersList->viewport()->mapToGlobal(p));
    });
    connect(m_layersList, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem* item) {
        if (item) renameLayer(m_layersList->row(item));
    });
    layersLayout->addWidget(m_layersList, 1); // fills its side panel tab

    m_layerInfo = new QLabel(layersGroup);
    m_layerInfo->setObjectName("dim");
    m_layerInfo->setWordWrap(true);
    layersLayout->addWidget(m_layerInfo);
    auto* hint = new QLabel(phoneUi() ? T("Hold a layer, or tap its three dots, for opacity, color, order and more.")
                                        : T("Drag to reorder · double-click to rename · right-click for opacity and more · Alt+Up/Down switches layers"), layersGroup);
    hint->setObjectName("dim");
    hint->setWordWrap(true);
    layersLayout->addWidget(hint);

    connect(addLayerBtn, &QPushButton::clicked, this, [this]() { addLayer(false); });
    connect(dupLayerBtn, &QPushButton::clicked, this, [this]() { addLayer(true); });
    connect(upLayerBtn, &QPushButton::clicked, this, [this]() { moveActiveLayer(-1); });
    connect(downLayerBtn, &QPushButton::clicked, this, [this]() { moveActiveLayer(1); });
    connect(delLayerBtn, &QPushButton::clicked, this, [this]() { deleteLayer(m_project.activeTrackIndex); });

    return layersGroup;
}

void MainWindow::addLayer(bool duplicateActive) {
    syncActiveTrackFromRoll();
    core::Track t;
    if (duplicateActive) {
        t = m_project.activeTrack();
        t.name += " " + T("(copy)").toStdString();
        t.solo = false;
    }
    int nextId = 1;
    for (const auto& tr : m_project.tracks) nextId = std::max(nextId, tr.id + 1);
    t.id = nextId;
    if (!duplicateActive) t.name = "Layer " + std::to_string(t.id);
    t.color = core::freeLayerColor(m_project.tracks);
    m_project.tracks.insert(m_project.tracks.begin() + m_project.activeTrackIndex + 1, std::move(t));
    switchActiveTrack(m_project.activeTrackIndex + 1);
    refreshLayersList();
    pushUndoSnapshot();
}

void MainWindow::moveActiveLayer(int step) {
    const int idx = m_project.activeTrackIndex;
    const int to = idx + step;
    if (idx < 0 || to < 0 || to >= static_cast<int>(m_project.tracks.size())) return;
    syncActiveTrackFromRoll();
    std::swap(m_project.tracks[static_cast<size_t>(idx)], m_project.tracks[static_cast<size_t>(to)]);
    m_project.activeTrackIndex = to;
    refreshLayersList();
    updateGhostTracks();
    pushUndoSnapshot();
}

QWidget* MainWindow::makeLayerRow(int index) {
    const auto& t = m_project.tracks[static_cast<size_t>(index)];
    const bool active = index == m_project.activeTrackIndex;
    auto* row = new QWidget();
    row->setAttribute(Qt::WA_TransparentForMouseEvents, false);
    auto* grid = new QGridLayout(row);
    grid->setContentsMargins(6, 4, 6, 4);
    grid->setHorizontalSpacing(4);
    grid->setVerticalSpacing(2);

    // The color: a square that opens the picker.
    auto* swatch = new QPushButton(row);
    swatch->setFixedSize(18, 18);
    swatch->setFocusPolicy(Qt::NoFocus);
    swatch->setToolTip(T("Choose Color..."));
    QColor color(QString::fromStdString(t.color));
    if (!color.isValid()) color = QColor(0, 165, 225);
    swatch->setStyleSheet(QStringLiteral("QPushButton{background:%1;border:1px solid rgba(0,0,0,0.35);border-radius:4px;}")
                              .arg(color.name()));
    connect(swatch, &QPushButton::clicked, this, [this, index]() {
        // After the click: choosing rebuilds the rows, this button with them.
        QTimer::singleShot(0, this, [this, index]() {
            if (chooseLayerColor(index)) pushUndoSnapshot();
        });
    });

    // Its name and what it holds.
    const std::vector<core::Note>& notes = active ? m_pianoRoll->notes() : t.notes;
    int sung = 0;
    for (const auto& n : notes) sung += (n.lyric != "R" && n.lyric != "r") ? 1 : 0;
    auto* name = new QLabel(QString::fromStdString(t.name), row);
    name->setFont(uiFont(12.5, active));
    name->setAttribute(Qt::WA_TransparentForMouseEvents);
    auto* detail = new QLabel(active ? T("%1 notes · editing").arg(sung) : T("%1 notes").arg(sung), row);
    detail->setObjectName("dim");
    detail->setAttribute(Qt::WA_TransparentForMouseEvents);
    // Who sings it: the face and the name of the voicebank.
    auto* singer = new QHBoxLayout();
    singer->setSpacing(4);
    {
        const QString folder = layerSingerFolder(index);
        auto* face = new QLabel(row);
        face->setAttribute(Qt::WA_TransparentForMouseEvents);
        const QPixmap picture = folder.isEmpty() ? QPixmap() : layerFace(index, folder, 16);
        if (!picture.isNull()) {
            face->setPixmap(picture);
            face->setFixedSize(16, 16);
            singer->addWidget(face);
        } else {
            face->deleteLater();
        }
        const QString who = folder.isEmpty() ? T("No voicebank") : singerName(folder);
        auto* singerLabel = new QLabel(who, row);
        singerLabel->setObjectName("dim");
        singerLabel->setAttribute(Qt::WA_TransparentForMouseEvents);
        singerLabel->setToolTip(folder);
        singer->addWidget(singerLabel, 1);
    }

    // Mute, solo, shown behind the active layer.
    const auto toggle = [&](const QString& text, bool on, const QString& tip, std::function<void(core::Track&)> flip) {
        auto* b = new QPushButton(text, row);
        b->setObjectName("toggle"); // tinted when on
        b->setCheckable(true);
        b->setChecked(on);
        setCompactWidth(b, 26); // without it the padding cuts the letter: the M of mute read as a V
        b->setFixedHeight(22);
        b->setFocusPolicy(Qt::NoFocus);
        b->setToolTip(tip);
        connect(b, &QPushButton::clicked, this, [this, index, flip]() {
            if (static_cast<size_t>(index) >= m_project.tracks.size()) return;
            flip(m_project.tracks[static_cast<size_t>(index)]);
            updateGhostTracks();
            pushUndoSnapshot();
            QTimer::singleShot(0, this, [this]() { refreshLayersList(); }); // this button is part of the row
        });
        return b;
    };
    auto* mute = toggle(T("M"), t.muted, T("Toggle Mute"), [](core::Track& tr) { tr.muted = !tr.muted; });
    auto* solo = toggle(T("S"), t.solo, T("Toggle Solo"), [](core::Track& tr) { tr.solo = !tr.solo; });
    auto* shown = toggle(QStringLiteral("👁"), t.visible, T("Toggle Ghost Visibility in Background"),
                         [](core::Track& tr) { tr.visible = !tr.visible; });
    // FX: the layer's effects window; lit while some effect is switched on.
    const int fxOn = static_cast<int>(std::count_if(t.effects.begin(), t.effects.end(), [](const core::EffectSlot& e) { return !e.bypass; }));
    auto* fx = new QPushButton(QStringLiteral("FX"), row);
    fx->setObjectName("toggle");
    fx->setCheckable(true);
    fx->setChecked(fxOn > 0);
    setCompactWidth(fx, 30);
    fx->setFixedHeight(22);
    fx->setFocusPolicy(Qt::NoFocus);
    fx->setToolTip(fxOn > 0 ? T("Effects (%1)...").arg(fxOn) : T("Effects..."));
    connect(fx, &QPushButton::clicked, this, [this, index, fx, fxOn]() {
        fx->setChecked(fxOn > 0); // the button shows the effects, it does not switch them
        QTimer::singleShot(0, this, [this, index]() { openEffects(index); });
    });

    // Volume and pan, at hand.
    auto* volume = new QSlider(Qt::Horizontal, row);
    volume->setRange(0, 200);
    volume->setValue(static_cast<int>(std::lround(t.volume * 100.0)));
    volume->setFocusPolicy(Qt::NoFocus);
    auto* volumeLabel = new QLabel(QStringLiteral("%1%").arg(volume->value()), row);
    volumeLabel->setObjectName("dim");
    volumeLabel->setMinimumWidth(volumeLabel->fontMetrics().horizontalAdvance(QStringLiteral("200%")) + 4);
    volume->setToolTip(T("Volume of the layer"));
    connect(volume, &QSlider::valueChanged, this, [this, index, volumeLabel](int v) {
        if (static_cast<size_t>(index) >= m_project.tracks.size()) return;
        m_project.tracks[static_cast<size_t>(index)].volume = v / 100.0;
        volumeLabel->setText(QStringLiteral("%1%").arg(v));
        setDirty(true);
    });
    connect(volume, &QSlider::sliderReleased, this, [this]() { pushUndoSnapshot(); });
    auto* pan = new QSlider(Qt::Horizontal, row);
    pan->setRange(-100, 100);
    pan->setValue(static_cast<int>(std::lround(t.pan * 100.0)));
    pan->setFocusPolicy(Qt::NoFocus);
    pan->setMaximumWidth(64);
    pan->setToolTip(formatPanLabel(pan->value()));
    connect(pan, &QSlider::valueChanged, this, [this, index, pan](int v) {
        if (static_cast<size_t>(index) >= m_project.tracks.size()) return;
        m_project.tracks[static_cast<size_t>(index)].pan = v / 100.0;
        pan->setToolTip(formatPanLabel(v));
        setDirty(true);
    });
    connect(pan, &QSlider::sliderReleased, this, [this]() { pushUndoSnapshot(); });

    grid->addWidget(swatch, 0, 0, 2, 1, Qt::AlignTop);
    auto* names = new QVBoxLayout();
    names->setSpacing(0);
    names->addWidget(name);
    names->addWidget(detail);
    names->addLayout(singer);
    grid->addLayout(names, 0, 1);
    auto* toggles = new QHBoxLayout();
    toggles->setSpacing(2);
    toggles->addWidget(fx);
    toggles->addWidget(mute);
    toggles->addWidget(solo);
    toggles->addWidget(shown);
    if (phoneUi()) { // what a right click opens
        QPixmap dots(48, 48);
        dots.fill(Qt::transparent);
        {
            QPainter painter(&dots);
            painter.setRenderHint(QPainter::Antialiasing);
            painter.setPen(Qt::NoPen);
            painter.setBrush(look().ink);
            for (int y : {11, 24, 37}) painter.drawEllipse(QPoint(24, y), 4, 4);
        }
        auto* more = new QToolButton(row);
        more->setIcon(QIcon(dots));
        more->setIconSize(QSize(22, 22));
        more->setFixedSize(40, 40);
        more->setAutoRaise(true);
        more->setFocusPolicy(Qt::NoFocus);
        more->setToolTip(T("More options"));
        connect(more, &QToolButton::clicked, this, [this, index, more]() {
            const QPoint at = more->mapToGlobal(QPoint(0, more->height()));
            QTimer::singleShot(0, this, [this, index, at]() { showLayerMenu(index, at); }); // the menu rebuilds this row
        });
        toggles->addWidget(more, 0, Qt::AlignTop);
    }
    grid->addLayout(toggles, 0, 2, Qt::AlignRight | Qt::AlignTop);
    auto* mix = new QHBoxLayout();
    mix->setSpacing(4);
    mix->addWidget(volume, 1);
    mix->addWidget(volumeLabel);
    auto* panLabel = new QLabel(T("Pan"), row);
    panLabel->setObjectName("dim");
    mix->addWidget(panLabel);
    mix->addWidget(pan);
    grid->addLayout(mix, 1, 1, 1, 2);
    grid->setColumnStretch(1, 1);
    if (t.muted) row->setStyleSheet(QStringLiteral("QLabel{color:%1;font-style:italic;}").arg(look().dim.name()));
    return row;
}

void MainWindow::syncLayerInfo() {
    if (!m_layerInfo) return;
    const auto& notes = m_pianoRoll->notes();
    int endTick = 0;
    for (const auto& n : notes) endTick = std::max(endTick, n.startTick + n.lengthTicks);
    const double seconds = core::tempoMapOf(m_project).secondsAt(endTick);
    bool anySolo = false;
    for (const auto& t : m_project.tracks) anySolo = anySolo || t.solo;
    QString text = T("%1 layers · the active one lasts %2:%3")
                       .arg(m_project.tracks.size())
                       .arg(static_cast<int>(seconds) / 60)
                       .arg(static_cast<int>(seconds) % 60, 2, 10, QLatin1Char('0'));
    if (anySolo) text += QStringLiteral("\n") + T("Solo is on: only the layers marked S are heard.");
    m_layerInfo->setText(text);
}

void MainWindow::syncActiveTrackFromRoll() {
    m_project.activeTrack().notes = m_pianoRoll->notes();
}

void MainWindow::switchActiveTrack(int index) {
    if (index < 0 || static_cast<size_t>(index) >= m_project.tracks.size()) return;
    if (index != m_project.activeTrackIndex &&
        m_project.activeTrackIndex >= 0 &&
        static_cast<size_t>(m_project.activeTrackIndex) < m_project.tracks.size()) {
        m_project.tracks[static_cast<size_t>(m_project.activeTrackIndex)].notes = m_pianoRoll->notes();
    }
    m_project.activeTrackIndex = index;
    const auto& active = m_project.tracks[static_cast<size_t>(index)];
    const bool prevApplying = m_applyingHistory;
    m_applyingHistory = true;
    m_pianoRoll->setNotes(active.notes);
    m_applyingHistory = prevApplying;
    refreshCrossfades();
    syncSingerDisplay();
    m_pianoRoll->setActiveTrackAppearance(QColor(QString::fromStdString(active.color)), active.opacity);
    updateGhostTracks();
}

void MainWindow::refreshLayersList() {
    if (!m_layersList) return;
    m_layersList->blockSignals(true);
    m_layersList->clear();
    // The active row in the tint of what is checked: the full highlight hid its text and sliders.
    QPalette colors = palette();
    colors.setColor(QPalette::Highlight, look().tint);
    colors.setColor(QPalette::HighlightedText, look().onTint);
    m_layersList->setPalette(colors);
    for (size_t i = 0; i < m_project.tracks.size(); ++i) {
        const auto& t = m_project.tracks[i];
        auto* item = new QListWidgetItem(makeLayerSwatchIcon(t.color, t.opacity), QString());
        item->setToolTip(QString::fromStdString(t.name));
        item->setData(Qt::UserRole, static_cast<int>(i));
        m_layersList->addItem(item);
        QWidget* row = makeLayerRow(static_cast<int>(i));
        item->setSizeHint(QSize(0, row->sizeHint().height()));
        m_layersList->setItemWidget(item, row);
    }
    m_layersList->setIconSize(QSize(0, 0)); // the row draws its own color
    if (m_project.activeTrackIndex >= 0 && m_project.activeTrackIndex < m_layersList->count()) {
        m_layersList->setCurrentRow(m_project.activeTrackIndex);
    }
    m_layersList->blockSignals(false);
    syncLayerInfo();
    syncArrangement();
    syncBackingFromProject(); // refreshed on open, undo and redo, like the layers
}

void MainWindow::updateGhostTracks() {
    if (m_project.activeTrackIndex >= 0 &&
        static_cast<size_t>(m_project.activeTrackIndex) < m_project.tracks.size()) {
        const auto& active = m_project.tracks[static_cast<size_t>(m_project.activeTrackIndex)];
        m_pianoRoll->setActiveTrackAppearance(QColor(QString::fromStdString(active.color)), active.opacity);
    }
    std::vector<PianoRollWidget::GhostTrack> ghosts;
    for (size_t i = 0; i < m_project.tracks.size(); ++i) {
        if (static_cast<int>(i) == m_project.activeTrackIndex) continue;
        const auto& t = m_project.tracks[i];
        if (t.visible) {
            PianoRollWidget::GhostTrack gt;
            gt.notes = t.notes;
            gt.color = QColor(QString::fromStdString(t.color));
            gt.opacity = t.opacity;
            gt.layer = static_cast<int>(i);
            gt.name = QString::fromStdString(t.name);
            ghosts.push_back(std::move(gt));
        }
    }
    m_pianoRoll->setGhostTracks(std::move(ghosts));
    syncArrangement();
}

void MainWindow::editLayer(int index) {
    if (index < 0 || static_cast<size_t>(index) >= m_project.tracks.size()) return;
    if (index != m_project.activeTrackIndex) {
        switchActiveTrack(index);
        m_pianoRoll->showNotesOfView();
        // Undoing the next edit goes back to before it on this layer, not to the layer of the edit before.
        m_history.followLayer(index, m_project.tracks.size());
        statusBar()->showMessage(T("Editing the layer %1").arg(QString::fromStdString(m_project.activeTrack().name)), 4000);
    }
    refreshLayersList();
}

void MainWindow::stepLayer(int step) {
    editLayer(m_project.activeTrackIndex + step);
}

void MainWindow::toggleLayer(int index, bool core::Track::* flag) {
    if (index < 0 || static_cast<size_t>(index) >= m_project.tracks.size()) return;
    auto& track = m_project.tracks[static_cast<size_t>(index)];
    track.*flag = !(track.*flag);
    updateGhostTracks();
    pushUndoSnapshot();
    QTimer::singleShot(0, this, [this]() { refreshLayersList(); }); // the button may be part of a row
}

void MainWindow::createArrangement(QWidget* parent) {
    m_arrangement = new ArrangementWidget(m_pianoRoll, parent);
    m_arrangement->hide();
    m_arrangement->setProperty("utauHoldMenu", true);
    connect(m_arrangement, &ArrangementWidget::layerPicked, this, &MainWindow::editLayer);
    connect(m_arrangement, &ArrangementWidget::muteClicked, this, [this](int i) { toggleLayer(i, &core::Track::muted); });
    connect(m_arrangement, &ArrangementWidget::soloClicked, this, [this](int i) { toggleLayer(i, &core::Track::solo); });
    connect(m_arrangement, &ArrangementWidget::fxClicked, this, [this](int i) { openEffects(i); });
    connect(m_arrangement, &ArrangementWidget::renameRequested, this, &MainWindow::renameLayer);
    connect(m_arrangement, &ArrangementWidget::menuRequested, this, &MainWindow::showLayerMenu);
    connect(m_arrangement, &ArrangementWidget::layerMoved, this, &MainWindow::moveLayer);
    m_arrangement->setUserHeight(m_settings.arrangementHeight);
    connect(m_arrangement, &ArrangementWidget::userHeightChanged, this, [this](int px) {
        m_settings.arrangementHeight = px;
        m_settings.save();
    });
    connect(m_arrangement, &ArrangementWidget::emptyMenuRequested, this, [this](const QPoint& globalPos) {
        QMenu menu(this);
        menu.addAction(T("New Layer"), this, [this]() { addLayer(false); });
        menu.addAction(T("Duplicate Layer"), this, [this]() { addLayer(true); });
        execMenu(menu, globalPos, this, T("Layers"));
    });
    connect(m_pianoRoll, &PianoRollWidget::otherLayerPicked, this, [this](int layer, int tick, int noteNum) {
        editLayer(layer);
        for (const auto& n : m_pianoRoll->notes()) {
            if (n.startTick != tick || n.noteNum != noteNum) continue;
            m_pianoRoll->selectNotes({n.id});
            break;
        }
    });
}

void MainWindow::syncArrangement() {
    const bool shown = m_settings.showArrangement && m_project.tracks.size() > 1;
    std::vector<ArrangementWidget::Layer> layers;
    if (shown) {
        layers.reserve(m_project.tracks.size());
        for (size_t i = 0; i < m_project.tracks.size(); ++i) {
            const auto& t = m_project.tracks[i];
            ArrangementWidget::Layer l{QString::fromStdString(t.name), QColor(QString::fromStdString(t.color)), {}, t.muted, t.solo, {}, {}, {}};
            QStringList voice;
            l.effects = static_cast<int>(std::count_if(t.effects.begin(), t.effects.end(), [](const core::EffectSlot& e) { return !e.bypass; }));
            if (const QString folder = layerSingerFolder(static_cast<int>(i)); !folder.isEmpty()) {
                l.singer = singerName(folder);
                l.face = layerFace(static_cast<int>(i), folder, 24);
                voice << T("Singer: %1").arg(l.singer);
            }
            if (!t.phonemizer.empty()) voice << T("Phonemizer: %1").arg(phonemizerLabel(t.phonemizer));
            l.voice = voice.join(QStringLiteral(" · "));
            if (static_cast<int>(i) != m_project.activeTrackIndex) {
                l.notes.reserve(t.notes.size());
                for (const auto& n : t.notes) {
                    if (n.lyric != "R" && n.lyric != "r") l.notes.push_back({n.startTick, n.lengthTicks, n.noteNum});
                }
                std::sort(l.notes.begin(), l.notes.end(), [](const auto& a, const auto& b) { return a.start < b.start; });
            }
            layers.push_back(std::move(l));
        }
    }
    m_arrangement->setLayers(std::move(layers), m_project.activeTrackIndex);
    m_arrangement->setVisible(shown);
    m_minimap->setVisible(m_settings.showMinimap && !shown);
}

} // namespace utau::ui
