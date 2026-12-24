// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The toolbar: its two rows, and the tools each edit mode shows in the second one.
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/dialogs/CommandPalette.hpp"
#include "ui/widgets/ToolBarControls.hpp"
#include "ui/app/Translator.hpp"
#include "core/model/PitchCurve.hpp"
#include "ui/widgets/MetalToolBar.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QFileDialog>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QButtonGroup>
#include <QAbstractItemView>
#include <QTimer>
#include <QFrame>
#include <QPainterPath>
#include <QPushButton>
#include <QShortcut>
#include <QStatusBar>
#include <QVBoxLayout>

#include <algorithm>


namespace utau::ui {

namespace {

struct NoteValueItem {
    const char* label;
    int ticks;
};

// Note values offered by the Quantize and Length combos (ticks at 480 PPQ).
constexpr NoteValueItem kNoteValues[] = {
    {"1/1 Whole (1920)", 1920},  {"1/2 Half (960)", 960},       {"1/4. Dotted (720)", 720},
    {"1/4 Quarter (480)", 480},  {"1/4T Triplet (320)", 320},   {"1/8. Dotted (360)", 360},
    {"1/8 Eighth (240)", 240},   {"1/8T Triplet (160)", 160},   {"1/16. Dotted (180)", 180},
    {"1/16 16th (120)", 120},    {"1/16T Triplet (80)", 80},    {"1/32 32nd (60)", 60},
    {"1/32T Triplet (40)", 40},  {"1/64 64th (30)", 30},        {"Free / Off", 1},
};

// The Length combo has no 1/32T triplet and no "Free / Off" entry.
void populateNoteValues(QComboBox* combo, bool forLength) {
    for (const auto& v : kNoteValues) {
        if (forLength && (v.ticks == 40 || v.ticks == 1)) continue;
        combo->addItem(v.label, v.ticks);
    }
}

} // namespace

namespace {

QLabel* dimLabel(const QString& text, int width, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setFont(uiFont(12));
    label->setObjectName("toolbarText");
    label->setFixedWidth(std::max(width, label->sizeHint().width() + 4));
    return label;
}

/// Button of the second row. Longer texts than the design's make it wider.
/// The icon of a curve shape: a line from the bottom left to the top right, bent as the shape is.
QIcon curveIcon(core::PitchCurveType type, const QColor& color) {
    QPixmap pix(36, 36);
    pix.setDevicePixelRatio(2.0);
    pix.fill(Qt::transparent);
    QPainter p(&pix);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setPen(QPen(color, 1.6, Qt::SolidLine, Qt::RoundCap));
    p.setBrush(Qt::NoBrush);
    QPainterPath path;
    path.moveTo(3, 15);
    switch (type) {
    case core::PitchCurveType::S:
        path.cubicTo(9, 15, 11, 3, 15, 3);
        break;
    case core::PitchCurveType::Linear:
        path.lineTo(15, 3);
        break;
    case core::PitchCurveType::R:
        path.cubicTo(3, 3, 9, 3, 15, 3);
        break;
    case core::PitchCurveType::J:
        path.cubicTo(13, 15, 15, 15, 15, 3);
        break;
    }
    p.drawPath(path);
    return QIcon(pix);
}

/// Data of the last item of the resampler list: it adds an external resampler instead of choosing one.
constexpr int kAddExternalResampler = -1;

/// The name of a resampler mode, as the Resampler list shows it.
QString compareResamplerName(int mode) {
    switch (mode) {
    case 0: return QStringLiteral("Tainah");
    case 1: return QStringLiteral("TD-PSOLA");
    case 2: return QStringLiteral("External");
    case 3: return QStringLiteral("world4utau");
    case 4: return QStringLiteral("macres");
    case 5: return QStringLiteral("hifisampler");
    case 6: return QStringLiteral("neural-resampler");
    default: return QString::number(mode);
    }
}

QPushButton* barButton(const QString& text, int width, const char* kind, QWidget* parent) {
    auto* button = new QPushButton(text, parent);
    button->setObjectName(kind);
    button->setFocusPolicy(Qt::NoFocus);
    button->setFixedSize(std::max(width, QFontMetrics(uiFont(12, true)).horizontalAdvance(text) + 10), 26);
    return button;
}

QWidget* barSeparator(QWidget* parent) {
    auto* line = new QWidget(parent);
    line->setFixedSize(1, 22);
    line->setObjectName("separator");
    line->setAttribute(Qt::WA_StyledBackground);
    return line;
}

QPixmap defaultIcon(qreal dpr);
} // namespace

QPixmap MainWindow::defaultSingerIcon(qreal dpr) { return defaultIcon(dpr); }

namespace {

/// A white note on blue, until a voicebank brings its own picture.
QPixmap defaultIcon(qreal dpr) {
    QPixmap px(QSize(56, 56) * dpr);
    px.setDevicePixelRatio(dpr);
    px.fill(Qt::transparent);
    QPainter p(&px);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QColor(0x6B, 0x74, 0x80));
    p.setBrush(QColor(0x0A, 0x6F, 0xC2));
    p.drawRoundedRect(QRectF(0.5, 0.5, 55, 55), 4, 4);
    p.scale(56.0 / 256.0, 56.0 / 256.0);
    p.setPen(Qt::NoPen);
    p.setBrush(Qt::white);
    p.drawRect(QRectF(128, 62, 18, 118));
    QPainterPath flag(QPointF(146, 62));
    flag.cubicTo(172, 70, 194, 88, 196, 124);
    flag.cubicTo(188, 106, 170, 94, 146, 90);
    flag.closeSubpath();
    p.drawPath(flag);
    p.translate(104, 176);
    p.rotate(-18);
    p.drawEllipse(QPointF(0, 0), 34, 26);
    return px;
}

} // namespace

void MainWindow::setupToolBar() {
    m_toolBar = new MetalToolBar(this);
    m_toolBar->setFixedHeight(88);
    auto* rootH = new QHBoxLayout(m_toolBar);
    rootH->setContentsMargins(12, 12, 14, 12);
    rootH->setSpacing(0);

    m_vbIconLabel = new QLabel(m_toolBar);
    m_vbIconLabel->setFixedSize(56, 56);
    m_vbIconLabel->setScaledContents(true);
    m_vbIconLabel->setPixmap(defaultIcon(devicePixelRatioF()));
    m_vbIconLabel->setCursor(Qt::PointingHandCursor);
    m_vbIconLabel->setToolTip(T("Click to view Voicebank Profile (character.txt / readme.txt)"));
    m_vbIconLabel->installEventFilter(this);
    rootH->addWidget(m_vbIconLabel);
    rootH->addSpacing(14);

    auto* rowsV = new QVBoxLayout();
    rowsV->setContentsMargins(0, 0, 0, 0);
    rowsV->setSpacing(12);
    auto* row1 = new QHBoxLayout();
    auto* row2 = new QHBoxLayout();
    row1->setSpacing(0);
    row2->setSpacing(6);
    m_toolRow1 = row1;
    m_toolRow2 = row2;
    buildToolBarRow1(m_toolBar, row1);
    buildToolBarRow2(m_toolBar, row2);
    rowsV->addLayout(row1);
    rowsV->addLayout(row2);
    rootH->addLayout(rowsV, 1);
}

void MainWindow::buildToolBarRow1(QWidget* headerWidget, QHBoxLayout* row1) {
    m_playKey = new IconKey(IconKey::Icon::Play, false, headerWidget);
    m_playKey->setToolTip(T("Play / Pause"));
    connect(m_playKey, &QAbstractButton::clicked, this, &MainWindow::onPlayToggle);
    row1->addWidget(m_playKey);
    row1->addSpacing(4);
    auto* stopKey = new IconKey(IconKey::Icon::Stop, false, headerWidget);
    stopKey->setToolTip(T("Stop"));
    connect(stopKey, &QAbstractButton::clicked, this, &MainWindow::onStop);
    row1->addWidget(stopKey);
    row1->addSpacing(16);

    row1->addWidget(dimLabel(T("Tempo"), 44, headerWidget));
    m_bpmSpin = new QDoubleSpinBox(headerWidget);
    m_bpmSpin->setObjectName("tempo");
    m_bpmSpin->setButtonSymbols(QAbstractSpinBox::NoButtons);
    m_bpmSpin->setRange(30.0, 300.0);
    m_bpmSpin->setValue(120.0);
    m_bpmSpin->setDecimals(1);
    m_bpmSpin->setFocusPolicy(Qt::ClickFocus);
    m_bpmSpin->setFixedSize(58, 26);
    connect(m_bpmSpin, QOverload<double>::of(&QDoubleSpinBox::valueChanged), [this](double v) {
        m_project.tempo = v; // the first tempo; later changes stay as they are
        m_pianoRoll->setTempoMap(core::tempoMapOf(m_project));
        refreshCrossfades();
        setDirty(true);
    });
    connect(m_bpmSpin, &QAbstractSpinBox::editingFinished, this, [this]() {
        pushUndoSnapshot();
        m_pianoRoll->setFocus(Qt::OtherFocusReason);
    });
    row1->addWidget(m_bpmSpin);
    row1->addSpacing(14);

    row1->addWidget(dimLabel(T("Quantize"), 72, headerWidget));
    m_snapCombo = new ShortCombo(headerWidget);
    populateNoteValues(m_snapCombo, false);
    m_snapCombo->setCurrentIndex(9); // 1/16 (120)
    m_snapCombo->setFixedSize(74, 26);
    m_snapCombo->view()->setMinimumWidth(150);
    connect(m_snapCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), [this](int idx) {
        m_pianoRoll->setSnapTicks(m_snapCombo->itemData(idx).toInt());
    });
    row1->addWidget(m_snapCombo);
    row1->addSpacing(14);

    // Length, Mode2 and the tool combo keep working as they did: the toolbar shows buttons for them,
    // and the same actions live in the menus. They are hidden widgets that the buttons drive.
    m_lengthCombo = new QComboBox(headerWidget);
    populateNoteValues(m_lengthCombo, true);
    m_lengthCombo->setCurrentIndex(3); // 1/4 (480)
    m_lengthCombo->hide();
    connect(m_lengthCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), [this](int idx) {
        m_pianoRoll->setDefaultNoteLengthTicks(m_lengthCombo->itemData(idx).toInt());
    });

    m_toolCombo = new QComboBox(headerWidget);
    m_toolCombo->addItem(T("Arrow"), static_cast<int>(PianoRollWidget::EditTool::Select));
    m_toolCombo->addItem(T("Pencil (Note)"), static_cast<int>(PianoRollWidget::EditTool::DrawNote));
    m_toolCombo->addItem(T("Pencil (Pitch)"), static_cast<int>(PianoRollWidget::EditTool::DrawPitch));
    m_toolCombo->addItem(T("Eraser"), static_cast<int>(PianoRollWidget::EditTool::Erase));
    m_toolCombo->addItem(T("Vibrato brush"), static_cast<int>(PianoRollWidget::EditTool::Vibrato));
    m_toolCombo->addItem(T("Knife"), static_cast<int>(PianoRollWidget::EditTool::Slice));
    m_toolCombo->hide();
    connect(m_toolCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), [this](int idx) {
        m_pianoRoll->setEditTool(static_cast<PianoRollWidget::EditTool>(m_toolCombo->itemData(idx).toInt()));
    });

    // The three edit tools, as icon buttons. They mirror m_toolCombo, which the shortcuts also change.
    auto* toolGroup = new QButtonGroup(headerWidget);
    auto* tools = new QWidget(headerWidget);
    tools->setFixedSize(34 * 6 + 1, 26);
    const QString toolTips[] = {T("Arrow (1)"), T("Pencil: draw notes (2 / B)"), T("Pencil: draw pitch (3 / P)"),
                                T("Eraser: click or drag over notes to delete them (4)"),
                                T("Vibrato brush: paint vibrato on the notes you cross; Alt removes it (5)"),
                                T("Knife: click a note to cut it in two there; the second part sings \"+\" (6 / K)")};
    const IconKey::Icon toolIcons[] = {IconKey::Icon::Arrow, IconKey::Icon::Pencil, IconKey::Icon::PitchCurve,
                                       IconKey::Icon::Eraser, IconKey::Icon::Vibrato, IconKey::Icon::Knife};
    for (int i = 0; i < 6; ++i) {
        auto* btn = new IconKey(toolIcons[i], true, tools);
        btn->move(34 * i, 0);
        btn->setCheckable(true);
        btn->setToolTip(toolTips[i]);
        toolGroup->addButton(btn, i);
        connect(btn, &QAbstractButton::clicked, this, [this, i]() { m_toolCombo->setCurrentIndex(i); });
    }
    const auto syncToolButtons = [toolGroup](int idx) {
        if (auto* b = toolGroup->button(idx)) {
            b->setChecked(true);
            b->raise(); // its blue border covers the neighbours'
        }
    };
    connect(m_toolCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), syncToolButtons);
    syncToolButtons(0);
    row1->addWidget(tools);
    row1->addSpacing(21);

    // Mode2 stays a hidden checkbox; the menu item and key M drive it.
    m_mode2Check = new QCheckBox(T("Mode2"), headerWidget);
    m_mode2Check->setChecked(true);
    m_mode2Check->hide();
    connect(m_mode2Check, &QCheckBox::toggled, [this](bool checked) {
        m_project.mode2 = checked;
        m_pianoRoll->setMode2(checked);
        pushUndoSnapshot();
    });

    // What is being edited: each mode has its own lanes, and Voice opens the oto editor.
    auto* modeStrip = new QFrame(headerWidget);
    modeStrip->setObjectName("modeStrip");
    m_modeGroup = new QButtonGroup(headerWidget);
    const struct { const char* text; int width; } modes[] = {{"Notes", 68}, {"Pitch", 64}, {"Transitions", 96}, {"Voice", 54}};
    int modeX = 0;
    for (int i = 0; i < 4; ++i) {
        // Not T("Pitch"): that one is the pitch of a note.
        const QString text = i == 1 ? QStringLiteral("Pitch") : T(modes[i].text);
        auto* btn = new QPushButton(text, modeStrip);
        btn->setObjectName("segment");
        btn->setCheckable(true);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setGeometry(modeX, 0, modes[i].width, 26);
        modeX += modes[i].width;
        m_modeGroup->addButton(btn, i);
        connect(btn, &QPushButton::clicked, this, [this, i]() { setEditMode(i); });
    }
    modeStrip->setFixedSize(modeX, 26);
    m_modeGroup->button(m_editMode)->setChecked(true);
    // The two pages of the window: the piano roll, or the voice bank.
    auto* pageStrip = new QFrame(headerWidget);
    pageStrip->setObjectName("modeStrip");
    auto* pageRow = new QHBoxLayout(pageStrip);
    pageRow->setContentsMargins(0, 0, 0, 0);
    pageRow->setSpacing(0);
    m_pageRollBtn = new QPushButton(T("Piano Roll"), pageStrip);
    m_pageBankBtn = new QPushButton(T("Voice bank"), pageStrip);
    for (auto* b : {m_pageRollBtn, m_pageBankBtn}) {
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setFixedSize(b == m_pageRollBtn ? 98 : 110, 26);
        b->setCursor(Qt::PointingHandCursor);
    }
    m_pageRollBtn->setObjectName("segmentLeft");
    m_pageBankBtn->setObjectName("segmentRight");
    m_pageRollBtn->setChecked(true);
    connect(m_pageRollBtn, &QPushButton::clicked, this, [this]() { showPage(0); });
    connect(m_pageBankBtn, &QPushButton::clicked, this, [this]() { showPage(1); });
    pageRow->addWidget(m_pageRollBtn);
    pageRow->addWidget(m_pageBankBtn);
    row1->addWidget(pageStrip);
    row1->addSpacing(16);
    row1->addWidget(modeStrip);
    row1->addSpacing(16);
    row1->addStretch(1);

    // Command search (Ctrl+K): a panel with the commands, the junctions and the settings.
    auto* search = new SearchField(headerWidget);
    search->setPlaceholderText(T("Search command"));
    search->setFixedHeight(26);
    search->setMinimumWidth(130);
    search->setMaximumWidth(236);
    connect(search, &SearchField::opened, this, &MainWindow::openCommandPalette);
    for (const auto modifier : {Qt::CTRL, Qt::META}) {
        // Ctrl is Command on a Mac; the key marked Control works too.
        auto* shortcut = new QShortcut(QKeySequence(modifier | Qt::Key_K), this);
        connect(shortcut, &QShortcut::activated, this, &MainWindow::openCommandPalette);
    }
    m_palette = new CommandPalette(this);
    // Search and Export travel together: when the first row has no room for them they go to the second.
    m_toolRight = new QWidget(headerWidget);
    auto* right = new QHBoxLayout(m_toolRight);
    right->setContentsMargins(0, 0, 0, 0);
    right->setSpacing(0);
    m_toolSearch = search;
    search->setParent(m_toolRight);
    right->addWidget(search, 1000);
    right->addSpacing(12);

    auto* exportBtn = barButton(T("Export Audio"), 120, "primary", m_toolRight);
    connect(exportBtn, &QPushButton::clicked, this, &MainWindow::onExportWav);
    right->addWidget(exportBtn);
    row1->addWidget(m_toolRight);
}

void MainWindow::buildToolBarRow2(QWidget* headerWidget, QHBoxLayout* row2) {
    // Lyric batch and project flags have no place in the toolbar now; the menus open them.
    m_batchLyricEdit = new QLineEdit(headerWidget);
    m_batchLyricEdit->setMaxLength(1 << 20); // a whole song can be selected
    m_batchLyricEdit->setToolTip(T("Lyrics of the selected notes, in order. Edit and press Enter. A lyric with spaces goes between quotes: \"a k\""));
    m_batchLyricEdit->hide();
    connect(m_batchLyricEdit, &QLineEdit::returnPressed, this, &MainWindow::applyBatchLyrics);

    m_globalFlagsEdit = new QLineEdit(headerWidget);
    m_globalFlagsEdit->hide();
    connect(m_globalFlagsEdit, &QLineEdit::textChanged, [this](const QString& text) {
        m_project.globalFlags = text.toStdString();
        setDirty(true);
    });
    connect(m_globalFlagsEdit, &QLineEdit::editingFinished, this, [this]() {
        pushUndoSnapshot();
    });

    const int notesFrom = row2->count(); // the Notes and Transitions tools start here
    const auto addEnvelopeButton = [&](const QString& text, int width, const QString& tip, EnvelopeTool tool) {
        auto* btn = barButton(text, width, "tool", headerWidget);
        btn->setToolTip(tip);
        connect(btn, &QPushButton::clicked, this, [this, tool]() { applyEnvelopeTool(tool); });
        row2->addWidget(btn);
    };
    addEnvelopeButton("ACPT", 54, T("Writes into each note the preutterance, overlap and STP being used,\n"
                        "so they can be edited. The sound does not change; RESET undoes it."), EnvelopeTool::Acpt);
    addEnvelopeButton("P2P3", 54, T("Crossfade between notes with envelope points P2 and P3"), EnvelopeTool::P2P3);
    addEnvelopeButton("P1P4", 54, T("Crossfade between notes with envelope points P1 and P4\n"
                        "(same sound as P2P3, the points are placed differently)"), EnvelopeTool::P1P4);
    addEnvelopeButton("OPT", 48, T("Optimizes the crossfades: gives each one a length in proportion to its two notes,\n"
                        "within what the voicebank allows, and shapes the envelopes"), EnvelopeTool::Opt);
    addEnvelopeButton(T("RESET"), 48, T("Resets the envelopes, crossfades, preutterance and STP to automatic"), EnvelopeTool::Reset);

    const auto addSeparator = [&]() {
        row2->addSpacing(2);
        row2->addWidget(barSeparator(headerWidget));
        row2->addSpacing(1);
    };
    addSeparator();
    auto* linkBtn = barButton(T("Link envelopes"), 0, "toggle", headerWidget);
    linkBtn->setCheckable(true);
    linkBtn->setChecked(m_settings.envelopeLink);
    linkBtn->setToolTip(T("Link envelopes: the end of a note and the start of the next move together,\n"
                        "forming one continuous crossfade (also applied when dragging a crossfade)"));
    connect(linkBtn, &QPushButton::toggled, this, [this](bool on) {
        m_settings.envelopeLink = on;
        m_settings.save();
        m_pianoRoll->setEnvelopeLink(on);
        statusBar()->showMessage(on ? T("Envelope link: on") : T("Envelope link: off"));
    });
    row2->addWidget(linkBtn);

    auto* crossfadeBtn = barButton(T("Crossfade") + QStringLiteral(" ▾"), 104, "tool", headerWidget);
    crossfadeBtn->setToolTip(T("Crossfade lengths and envelope shapes. With two or more notes selected\n"
                               "it acts on them, otherwise on the whole layer"));
    auto* crossfadeMenu = new QMenu(crossfadeBtn);
    fillCrossfadeMenu(crossfadeMenu);
    crossfadeBtn->setMenu(crossfadeMenu);
    row2->addWidget(crossfadeBtn);

    addSeparator();
    const QString junctionTip = T("Goes through the junctions to review, or through all of them when none is left");
    auto* prevBtn = barButton(T("‹ Previous junction"), 0, "tool", headerWidget);
    prevBtn->setToolTip(junctionTip);
    connect(prevBtn, &QPushButton::clicked, this, [this]() { stepJunction(-1); });
    row2->addWidget(prevBtn);
    auto* nextBtn = barButton(T("Next junction ›"), 0, "tool", headerWidget);
    nextBtn->setToolTip(junctionTip);
    connect(nextBtn, &QPushButton::clicked, this, [this]() { stepJunction(1); });
    row2->addWidget(nextBtn);

    const int notesTo = row2->count();
    row2->addSpacing(10);
    auto* wavesBtn = barButton(T("Show waves"), 112, "toggle", headerWidget);
    wavesBtn->setCheckable(true);
    wavesBtn->setChecked(m_settings.showWaves);
    wavesBtn->setToolTip(T("Waveform of each note, as it is rendered"));
    connect(wavesBtn, &QPushButton::toggled, this, [this](bool on) {
        m_settings.showWaves = on;
        m_settings.save();
        m_pianoRoll->setShowWaves(on);
    });
    row2->addWidget(wavesBtn);

    // Pitch: the Mode1 / Mode2 choice, the points, and the AutoPitch and vibrato tools. They take the
    // place of the Notes tools in that row, and only show in Pitch.
    auto* modeSeg = new QFrame(headerWidget);
    modeSeg->setObjectName("modeStrip");
    auto* seg = new QHBoxLayout(modeSeg);
    seg->setContentsMargins(0, 0, 0, 0);
    seg->setSpacing(0);
    auto* mode1 = new QPushButton(QStringLiteral("Mode1"), modeSeg);
    auto* mode2 = new QPushButton(QStringLiteral("Mode2"), modeSeg);
    for (auto* b : {mode1, mode2}) {
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setFixedSize(60, 26);
        b->setCursor(Qt::PointingHandCursor);
    }
    mode1->setObjectName("segmentLeft");
    mode2->setObjectName("segmentRight");
    mode1->setToolTip(T("Pitch of each note as a single curve: Mode1 (the pencil draws it)"));
    mode2->setToolTip(T("Pitch with points that the portamento adds to: Mode2 (M)"));
    seg->addWidget(mode1);
    seg->addWidget(mode2);
    const auto syncModes = [this, mode1, mode2]() {
        const bool m2 = m_mode2Check->isChecked();
        mode1->setChecked(!m2);
        mode2->setChecked(m2);
    };
    connect(mode1, &QPushButton::clicked, this, [this]() { m_mode2Check->setChecked(false); });
    connect(mode2, &QPushButton::clicked, this, [this]() { m_mode2Check->setChecked(true); });
    connect(m_mode2Check, &QCheckBox::toggled, this, syncModes);
    syncModes();

    auto* pointsBtn = barButton(T("+ Points"), 84, "tool", headerWidget);
    pointsBtn->setToolTip(T("Adds Mode2 points to the selected notes (G)"));
    connect(pointsBtn, &QPushButton::clicked, this, &MainWindow::applyMode2PointsToSelected);
    auto* clearBtn = barButton(T("Clear"), 64, "tool", headerWidget);
    clearBtn->setToolTip(T("Clears the pitch of the selected note (Shift+G)"));
    connect(clearBtn, &QPushButton::clicked, this, &MainWindow::clearPitchOnSelected);
    auto* autoPitchBtn = barButton(T("AutoPitch..."), 100, "tool", headerWidget);
    connect(autoPitchBtn, &QPushButton::clicked, this, &MainWindow::runAutoPitch);
    // The curve shape of the Mode2 points of the selected notes, as the four marks of the pitch screen.
    auto* curveStrip = new QFrame(headerWidget);
    curveStrip->setObjectName("modeStrip");
    auto* curveRow = new QHBoxLayout(curveStrip);
    curveRow->setContentsMargins(0, 0, 0, 0);
    curveRow->setSpacing(0);
    const struct { core::PitchCurveType type; const char* name; } shapes[] = {
        {core::PitchCurveType::S, "S"}, {core::PitchCurveType::Linear, "linear"},
        {core::PitchCurveType::R, "R"}, {core::PitchCurveType::J, "J"}};
    auto* curveGroup = new QButtonGroup(curveStrip);
    curveGroup->setExclusive(true);
    for (int i = 0; i < 4; ++i) {
        auto* b = new QPushButton(curveStrip);
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setFixedSize(34, 26);
        b->setCursor(Qt::PointingHandCursor);
        b->setObjectName(i == 0 ? "segmentLeft" : i == 3 ? "segmentRight" : "segment");
        b->setToolTip(T("Curve: %1").arg(T(shapes[i].name)));
        b->setIcon(curveIcon(shapes[i].type, palette().color(QPalette::WindowText)));
        b->setIconSize(QSize(18, 18));
        curveRow->addWidget(b);
        curveGroup->addButton(b, i);
        connect(b, &QPushButton::clicked, this, [this, t = shapes[i].type]() { m_pianoRoll->setCurveOnSelected(t); });
    }
    curveGroup->button(0)->setChecked(true);
    auto* curveLabel = new QLabel(T("Curve"), headerWidget);
    curveLabel->setObjectName("dim");

    auto* vibratoBtn = barButton(T("Auto vibrato"), 128, "tool", headerWidget);
    vibratoBtn->setToolTip(T("Auto vibrato applied to selected notes."));
    connect(vibratoBtn, &QPushButton::clicked, this, &MainWindow::applyAutoVibratoToSelected);

    // Inserted where the Notes tools are, so the row keeps its order in every mode.
    // Notes: the lyrics of the selection, the default length of new notes, the phonemizer, Auto VCV and
    // the aliases. The lyrics field was hidden until now; the menus still reach the same actions.
    auto* lyricLabel = new QLabel(T("Lyrics"), headerWidget);
    lyricLabel->setObjectName("dim");
    // It gives up width first when the toolbar is tight, down to a short phrase.
    m_batchLyricEdit->setMinimumWidth(140);
    m_batchLyricEdit->setMaximumWidth(300);
    m_batchLyricEdit->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
    m_batchLyricEdit->setPlaceholderText(T("Lyrics of the selected notes"));
    m_batchLyricEdit->show();

    m_durationBtn = barButton(QString(), 96, "tool", headerWidget);
    m_durationBtn->setToolTip(T("Length of the new notes"));
    auto* durationMenu = new QMenu(m_durationBtn);
    const struct { const char* text; int ticks; } lengths[] = {
        {"1/16", core::kTicksPerBeat / 4}, {"1/8", core::kTicksPerBeat / 2}, {"1/4", core::kTicksPerBeat},
        {"1/2", core::kTicksPerBeat * 2}, {"1", core::kTicksPerBeat * 4}};
    for (const auto& len : lengths) {
        durationMenu->addAction(QString::fromLatin1(len.text), this, [this, ticks = len.ticks]() {
            m_pianoRoll->setDefaultNoteLengthTicks(ticks);
            updateDurationLabel();
        });
    }
    m_durationBtn->setMenu(durationMenu);
    updateDurationLabel();

    m_phonemizerBtn = barButton(QString(), 160, "tool", headerWidget);
    m_phonemizerBtn->setToolTip(T("Phonemizer: turns the lyrics into the sounds of the voicebank"));
    auto* phonemizerMenuBtn = new QMenu(m_phonemizerBtn);
    connect(phonemizerMenuBtn, &QMenu::aboutToShow, this, [this, phonemizerMenuBtn]() { fillPhonemizerMenu(phonemizerMenuBtn); });
    connect(phonemizerMenuBtn, &QMenu::aboutToHide, this, [this]() { QTimer::singleShot(0, this, [this]() { updatePhonemizerLabel(); }); });
    m_phonemizerBtn->setMenu(phonemizerMenuBtn);
    updatePhonemizerLabel();

    m_autoVcvBtn = barButton(T("Auto VCV"), 150, "toggle", headerWidget);
    m_autoVcvBtn->setCheckable(true);
    m_autoVcvBtn->setChecked(m_vbCache.autoVcv());
    m_autoVcvBtn->setToolTip(T("Auto VCV (Romaji / Hiragana): the sounds of a VCV bank are used when the lyric is not in it"));
    connect(m_autoVcvBtn, &QPushButton::toggled, this, [this](bool on) { setAutoVcv(on); });

    auto* aliasesBtn = barButton(T("Show aliases"), 120, "toggle", headerWidget);
    aliasesBtn->setCheckable(true);
    aliasesBtn->setChecked(m_settings.showAliases);
    connect(aliasesBtn, &QPushButton::toggled, this, [this](bool on) {
        m_settings.showAliases = on;
        m_settings.save();
        m_pianoRoll->setShowAliases(on);
    });

    // Small and quiet, an icon only: vibrato on the selected notes, and off again when they all have it.
    auto* noteVibratoBtn = new IconKey(IconKey::Icon::Vibrato, false, headerWidget);
    noteVibratoBtn->setFixedSize(30, 26);
    noteVibratoBtn->setToolTip(T("Adds vibrato to the selected notes; click again to remove it"));
    connect(noteVibratoBtn, &QAbstractButton::clicked, this, &MainWindow::toggleVibratoOnSelection);

    const QList<QWidget*> notesItems = {lyricLabel, m_batchLyricEdit, m_durationBtn, m_phonemizerBtn, m_autoVcvBtn, aliasesBtn, noteVibratoBtn};
    const QList<QWidget*> pitchItems = {modeSeg, pointsBtn, clearBtn, curveLabel, curveStrip, autoPitchBtn, vibratoBtn};

    // The Notes, Pitch and Voice tools take the place of the Transitions tools in that row, one set per mode.
    // Voice: the resampler (a setting, as in Settings > Rendering) and the flags of the project.
    auto* resamplerLabel = new QLabel(T("Resampler"), headerWidget);
    resamplerLabel->setObjectName("dim");
    m_resamplerCombo = new QComboBox(headerWidget);
    m_resamplerCombo->setFixedWidth(160);
    m_resamplerCombo->setFocusPolicy(Qt::NoFocus);
    m_resamplerCombo->setToolTip(T("Resampler: the engine that renders the notes. Right click to remove an external one from the list."));
    m_resamplerCombo->setContextMenuPolicy(Qt::CustomContextMenu);
    refreshResamplerCombo();
    connect(m_resamplerCombo, &QComboBox::activated, this, [this](int index) {
        const int mode = m_resamplerCombo->itemData(index).toInt();
        if (mode == kAddExternalResampler) {
            const QString file = QFileDialog::getOpenFileName(this, T("Select External Resampler"));
            if (file.isEmpty()) {
                refreshResamplerCombo(); // back to the one in use
                return;
            }
            m_settings.externalResamplers.removeAll(file);
            m_settings.externalResamplers.prepend(file);
            while (m_settings.externalResamplers.size() > 12) m_settings.externalResamplers.removeLast();
            m_settings.externalResamplerPath = file;
            m_settings.resamplerMode = 2;
        } else if (mode == 2) {
            m_settings.externalResamplerPath = m_resamplerCombo->itemData(index, Qt::UserRole + 1).toString();
            m_settings.resamplerMode = 2;
        } else {
            m_settings.resamplerMode = mode;
        }
        m_settings.save();
        applySettings(); // refreshes the list too
        showLanes();     // the flag lanes depend on the resampler
        statusBar()->showMessage(T("Resampler: %1").arg(QString::fromStdString(m_synth.resamplerName())));
    });
    connect(m_resamplerCombo, &QWidget::customContextMenuRequested, this, [this](const QPoint& pos) {
        const int index = m_resamplerCombo->currentIndex();
        if (m_resamplerCombo->itemData(index).toInt() != 2) return;
        const QString path = m_resamplerCombo->itemData(index, Qt::UserRole + 1).toString();
        QMenu menu;
        QAction* remove = menu.addAction(T("Remove from the list"));
        if (menu.exec(m_resamplerCombo->mapToGlobal(pos)) != remove) return;
        m_settings.externalResamplers.removeAll(path);
        if (m_settings.externalResamplerPath == path) {
            m_settings.externalResamplerPath.clear();
            m_settings.resamplerMode = 0; // the one in use is gone: back to the default
        }
        m_settings.save();
        applySettings();
        showLanes();
    });
    auto* flagsLabel = new QLabel(T("Project flags"), headerWidget);
    flagsLabel->setObjectName("dim");
    m_globalFlagsEdit->setFixedWidth(150);
    m_globalFlagsEdit->setPlaceholderText(QStringLiteral("g-8 B12"));
    m_globalFlagsEdit->show();
    // The voice color, as in the Voice bar of the mockup; its list comes from the voicebank.
    auto* colorLabel = new QLabel(T("Voice color"), headerWidget);
    colorLabel->setObjectName("dim");
    m_voiceColorCombo = new QComboBox(headerWidget);
    m_voiceColorCombo->addItem(T("Default"), QString());
    m_voiceColorCombo->setToolTip(T("Voice color (expression subbank from character.yaml)"));
    m_voiceColorCombo->setFixedWidth(120);
    m_voiceColorCombo->setFocusPolicy(Qt::NoFocus);
    m_voiceColorCombo->setEnabled(false);
    m_abBtn = new QPushButton(T("Compare A/B"), headerWidget);
    m_abBtn->setCheckable(true);
    m_abBtn->setFixedSize(112, 26);
    m_abBtn->setFocusPolicy(Qt::NoFocus);
    m_abBtn->setToolTip(T("A: the current resampler and project flags. B: %1, %2. Plays the song again with the other one.")
                            .arg(compareResamplerName(m_settings.abResamplerMode), m_settings.abFlags));
    connect(m_abBtn, &QPushButton::toggled, this, [this](bool on) {
        m_voiceCompareB = on;
        statusBar()->showMessage(on ? T("B: %1, %2").arg(compareResamplerName(m_settings.abResamplerMode), m_settings.abFlags)
                                    : T("A: the current resampler and flags"));
        if (m_playing) {
            onStop();
            onPlayToggle();
        }
    });
    const QList<QWidget*> voiceItems = {resamplerLabel, m_resamplerCombo, colorLabel, m_voiceColorCombo,
                                        m_abBtn, flagsLabel, m_globalFlagsEdit};
    for (QWidget* w : voiceItems) m_voiceBarItems << w;

    const QList<QWidget*> front = notesItems + pitchItems + voiceItems;
    for (int i = 0; i < front.size(); ++i) row2->insertWidget(notesFrom + i, front[i]);
    for (QWidget* w : notesItems) m_noteBarItems << w;
    for (QWidget* w : pitchItems) m_pitchBarItems << w;
    // The Transitions tools are the ones between the two indexes, moved by the widgets just inserted.
    const int shift = front.size();
    for (int i = notesFrom + shift; i < notesTo + shift; ++i) {
        if (QWidget* w = row2->itemAt(i)->widget()) m_transitionBarItems << w;
    }
    row2->addStretch(1);
    // The lyrics field takes the spare width first (up to its 300 px), the rest goes to the stretch.
    row2->setStretchFactor(m_batchLyricEdit, 1000);
    updateModeBars();
}

} // namespace utau::ui
