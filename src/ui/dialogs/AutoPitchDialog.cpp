// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs/AutoPitchDialog.hpp"
#include "ui/app/Translator.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QSlider>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <iterator>

namespace utau::ui {
namespace {

constexpr int kNoLimit = 405; ///< Last step of the limit slider: off
constexpr int kCustomPreset = -1;
constexpr int kMaxVersion = 9999;
constexpr int kFirstVariation = 50; ///< Percent "Another version" starts from when there was no variation

struct Preset {
    const char* name;
    core::autopitch::Shape shape;
};

const Preset kPresets[] = {
    {"Subtle", {1.0, 0.25, 0.40, 0.40, 0.40, 25.0, 60.0}},
    {"Natural", {1.0, 0.45, 0.65, 0.70, 0.60, 12.0, 120.0}},
    {"Expressive", {1.0, 0.80, 1.20, 1.50, 1.00, 0.0, 250.0}},
    {"Model original", {1.0, 1.0, 1.0, 1.0, 1.0, 0.0, 0.0}},
};
constexpr int kDefaultPreset = 1;

int pct(double v) { return static_cast<int>(std::lround(v * 100.0)); }

} // namespace

AutoPitchDialog::AutoPitchDialog(int selectedCount, QWidget* parent) : QDialog(parent) {
    setWindowTitle(T("AutoPitch"));
    auto* root = new QVBoxLayout(this);
    auto* intro = new QLabel(T("Adjust the curve before applying it. The piano roll shows the result as you go."), this);
    intro->setWordWrap(true);
    root->addWidget(intro);

    auto* form = new QFormLayout();
    m_scope = new QComboBox(this);
    m_scope->addItem(T("Whole layer"), false);
    if (selectedCount > 0) m_scope->addItem(T("Selected notes (%1)").arg(selectedCount), true);
    // The piano roll always keeps one note selected, so a single one is not taken as a choice.
    m_scope->setCurrentIndex(selectedCount > 1 ? 1 : 0);
    form->addRow(T("Apply to:"), m_scope);
    m_preset = new QComboBox(this);
    for (int i = 0; i < static_cast<int>(std::size(kPresets)); ++i) m_preset->addItem(T(kPresets[i].name), i);
    m_preset->addItem(T("Custom"), kCustomPreset);
    form->addRow(T("Style:"), m_preset);
    root->addLayout(form);

    auto* grid = new QGridLayout();
    grid->setColumnStretch(1, 1);
    const auto percent = [](int v) { return QString("%1%").arg(v); };
    m_amount = addSlider(grid, T("Overall amount:"), T("Scales the whole curve."), 0, 150, percent);
    m_phraseStart = addSlider(grid, T("Phrase start:"), T("The rise into the first note after a silence."), 0, 150, percent);
    m_transitions = addSlider(grid, T("Transitions:"), T("Dips and overshoots where one note changes to the next."), 0, 150, percent);
    m_sustain = addSlider(grid, T("Sustain:"), T("Movement in the middle of held notes."), 0, 150, percent);
    m_phraseEnd = addSlider(grid, T("Phrase end:"), T("The fall of the last note before a silence."), 0, 150, percent);
    m_smooth = addSlider(grid, T("Smoothing:"), T("Rounds off fast changes."), 0, 80,
                         [](int v) { return v == 0 ? T("Off") : QString("%1 ms").arg(v); });
    m_limit = addSlider(grid, T("Maximum deviation:"), T("Compresses whatever strays further than this from the note."), 20,
                        kNoLimit, [](int v) { return v >= kNoLimit ? T("Off") : QString("±%1 ct").arg(v); });

    // These change what the model draws; the ones above only rework it.
    m_variation = addSlider(grid, T("Variation:"), T("How far each version strays from the model's plain curve."), 0, 100,
                            [](int v) { return v == 0 ? T("Off") : QString("%1%").arg(v); }, true);
    auto* versions = new QHBoxLayout();
    m_versionLabel = new QLabel(this);
    m_previousVersion = new QPushButton(T("Previous version"), this);
    m_previousVersion->setAutoDefault(false);
    auto* another = new QPushButton(T("Another version"), this);
    another->setAutoDefault(false);
    another->setToolTip(T("Draws a different curve for the same notes. Each number always gives the same version, so you can go back to it."));
    versions->addWidget(m_versionLabel, 1);
    versions->addWidget(m_previousVersion);
    versions->addWidget(another);
    grid->addLayout(versions, grid->rowCount(), 0, 1, 3);
    m_speed = addSlider(grid, T("Transition speed:"), T("How fast the pitch moves from one note to the next."),
                        pct(core::autopitch::kMinSpeed), pct(core::autopitch::kMaxSpeed), percent, true);
    m_steadyTempo = new QCheckBox(T("Same speed at any tempo"), this);
    m_steadyTempo->setToolTip(T("Transitions last as long as they would at 120 BPM. When off, slow songs get slow transitions and fast songs get fast ones."));
    grid->addWidget(m_steadyTempo, grid->rowCount(), 0, 1, 3);
    root->addLayout(grid);

    auto* box = new QDialogButtonBox(this);
    m_listen = box->addButton(T("Listen"), QDialogButtonBox::ActionRole);
    m_listen->setAutoDefault(false);
    m_apply = box->addButton(T("Apply"), QDialogButtonBox::AcceptRole);
    m_apply->setDefault(true);
    box->addButton(T("Cancel"), QDialogButtonBox::RejectRole);
    root->addWidget(box);
    setMinimumWidth(440);

    QSettings qs("utau-rt", "utau-rt");
    core::autopitch::Shape s = kPresets[kDefaultPreset].shape;
    const auto read = [&](const char* key, double& v, double lo, double hi) {
        const double x = qs.value(QString("autopitch/") + key, v).toDouble();
        if (std::isfinite(x)) v = std::clamp(x, lo, hi);
    };
    read("amount", s.amount, 0.0, 1.5);
    read("phraseStart", s.phraseStart, 0.0, 1.5);
    read("transitions", s.transitions, 0.0, 1.5);
    read("sustain", s.sustain, 0.0, 1.5);
    read("phraseEnd", s.phraseEnd, 0.0, 1.5);
    read("smoothMs", s.smoothMs, 0.0, 80.0);
    read("limitCents", s.limitCents, 0.0, 400.0);
    setShape(s);
    setTake(savedTake());

    connect(m_steadyTempo, &QCheckBox::toggled, this, &AutoPitchDialog::onTakeEdited);
    connect(m_previousVersion, &QPushButton::clicked, this, [this]() { showVersion(m_version - 1); });
    connect(another, &QPushButton::clicked, this, [this]() {
        if (m_variation->value() > 0) return showVersion(m_version + 1);
        m_variation->setValue(kFirstVariation); // with no variation every version is the same
    });
    connect(m_scope, &QComboBox::currentIndexChanged, this, &AutoPitchDialog::shapeChanged);
    connect(m_preset, &QComboBox::currentIndexChanged, this, [this]() {
        const int i = m_preset->currentData().toInt();
        if (i == kCustomPreset) return;
        setShape(kPresets[i].shape);
        emit shapeChanged();
    });
    connect(m_listen, &QPushButton::clicked, this, &AutoPitchDialog::listenClicked);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
}

QSlider* AutoPitchDialog::addSlider(QGridLayout* grid, const QString& label, const QString& tip, int min, int max,
                                    const std::function<QString(int)>& format, bool ofTake) {
    const int row = grid->rowCount();
    auto* name = new QLabel(label, this);
    auto* slider = new QSlider(Qt::Horizontal, this);
    auto* value = new QLabel(this);
    name->setToolTip(tip);
    slider->setToolTip(tip);
    slider->setAccessibleName(label);
    slider->setRange(min, max);
    slider->setPageStep(10);
    value->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    value->setMinimumWidth(value->fontMetrics().horizontalAdvance("±400 ct") + 4);
    value->setText(format(slider->value()));
    grid->addWidget(name, row, 0);
    grid->addWidget(slider, row, 1);
    grid->addWidget(value, row, 2);
    connect(slider, &QSlider::valueChanged, this, [this, value, format, ofTake](int v) {
        value->setText(format(v));
        if (ofTake) onTakeEdited();
        else onEdited();
    });
    return slider;
}

core::autopitch::Shape AutoPitchDialog::shape() const {
    core::autopitch::Shape s;
    s.amount = m_amount->value() / 100.0;
    s.phraseStart = m_phraseStart->value() / 100.0;
    s.transitions = m_transitions->value() / 100.0;
    s.sustain = m_sustain->value() / 100.0;
    s.phraseEnd = m_phraseEnd->value() / 100.0;
    s.smoothMs = m_smooth->value();
    s.limitCents = m_limit->value() >= kNoLimit ? 0.0 : m_limit->value();
    return s;
}

core::autopitch::Take AutoPitchDialog::take() const {
    core::autopitch::Take t;
    t.variation = m_variation->value() / 100.0;
    t.version = m_version;
    t.speed = m_speed->value() / 100.0;
    t.steadyTempo = m_steadyTempo->isChecked();
    return t;
}

core::autopitch::Take AutoPitchDialog::savedTake() {
    core::autopitch::Take t;
    QSettings qs("utau-rt", "utau-rt");
    const double variation = qs.value("autopitch/variation", t.variation).toDouble();
    const double speed = qs.value("autopitch/speed", t.speed).toDouble();
    // Rounded to the steps of the sliders, so the window shows exactly what was asked for.
    if (std::isfinite(variation)) t.variation = pct(std::clamp(variation, 0.0, 1.0)) / 100.0;
    if (std::isfinite(speed)) t.speed = pct(std::clamp(speed, core::autopitch::kMinSpeed, core::autopitch::kMaxSpeed)) / 100.0;
    t.version = std::clamp(qs.value("autopitch/version", t.version).toInt(), 1, kMaxVersion);
    t.steadyTempo = qs.value("autopitch/steadyTempo", t.steadyTempo).toBool();
    return t;
}

void AutoPitchDialog::setTake(const core::autopitch::Take& t) {
    m_updating = true;
    m_version = std::clamp(t.version, 1, kMaxVersion);
    m_variation->setValue(pct(t.variation));
    m_speed->setValue(pct(t.speed));
    m_steadyTempo->setChecked(t.steadyTempo);
    m_updating = false;
    syncVersion();
}

void AutoPitchDialog::setDrawing(bool drawing) {
    m_drawing = drawing;
    m_apply->setEnabled(!drawing);
    syncVersion();
}

void AutoPitchDialog::showVersion(int version) {
    m_version = std::clamp(version, 1, kMaxVersion);
    onTakeEdited();
}

void AutoPitchDialog::onTakeEdited() {
    if (m_updating) return;
    syncVersion();
    emit takeChanged();
}

void AutoPitchDialog::syncVersion() {
    const bool varied = m_variation->value() > 0;
    const QString version = varied ? T("Version %1").arg(m_version) : T("Model's plain curve");
    m_versionLabel->setText(m_drawing ? T("Drawing...") : version); // a long layer takes a few seconds
    m_previousVersion->setEnabled(varied && m_version > 1);
}

bool AutoPitchDialog::onlySelected() const { return m_scope->currentData().toBool(); }

void AutoPitchDialog::setPlaying(bool playing) { m_listen->setText(playing ? T("Stop") : T("Listen")); }

void AutoPitchDialog::saveShape() const {
    const core::autopitch::Shape s = shape();
    QSettings qs("utau-rt", "utau-rt");
    qs.setValue("autopitch/amount", s.amount);
    qs.setValue("autopitch/phraseStart", s.phraseStart);
    qs.setValue("autopitch/transitions", s.transitions);
    qs.setValue("autopitch/sustain", s.sustain);
    qs.setValue("autopitch/phraseEnd", s.phraseEnd);
    qs.setValue("autopitch/smoothMs", s.smoothMs);
    qs.setValue("autopitch/limitCents", s.limitCents);
    const core::autopitch::Take t = take();
    qs.setValue("autopitch/variation", t.variation);
    qs.setValue("autopitch/version", t.version);
    qs.setValue("autopitch/speed", t.speed);
    qs.setValue("autopitch/steadyTempo", t.steadyTempo);
}

void AutoPitchDialog::setShape(const core::autopitch::Shape& s) {
    m_updating = true;
    m_amount->setValue(pct(s.amount));
    m_phraseStart->setValue(pct(s.phraseStart));
    m_transitions->setValue(pct(s.transitions));
    m_sustain->setValue(pct(s.sustain));
    m_phraseEnd->setValue(pct(s.phraseEnd));
    m_smooth->setValue(static_cast<int>(std::lround(s.smoothMs)));
    m_limit->setValue(s.limitCents <= 0.0 ? kNoLimit : static_cast<int>(std::lround(s.limitCents)));
    m_updating = false;
    syncPreset();
}

void AutoPitchDialog::onEdited() {
    if (m_updating) return;
    syncPreset();
    emit shapeChanged();
}

void AutoPitchDialog::syncPreset() {
    const core::autopitch::Shape now = shape();
    int match = kCustomPreset;
    for (int i = 0; i < static_cast<int>(std::size(kPresets)); ++i) {
        const auto& p = kPresets[i].shape;
        const auto same = [](double a, double b) { return std::abs(a - b) < 1e-6; };
        if (same(p.amount, now.amount) && same(p.phraseStart, now.phraseStart) && same(p.transitions, now.transitions) &&
            same(p.sustain, now.sustain) && same(p.phraseEnd, now.phraseEnd) && same(p.smoothMs, now.smoothMs) &&
            same(p.limitCents, now.limitCents)) {
            match = i;
        }
    }
    const QSignalBlocker block(m_preset);
    m_preset->setCurrentIndex(m_preset->findData(match));
}

} // namespace utau::ui
