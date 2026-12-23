// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/PitchPointPanel.hpp"

#include "core/model/Models.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"

#include <QDoubleSpinBox>
#include <QSignalBlocker>
#include <cmath>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QSpinBox>
#include <QVBoxLayout>

namespace utau::ui {

namespace {
constexpr core::PitchCurveType kCurves[4] = {core::PitchCurveType::S, core::PitchCurveType::Linear,
                                             core::PitchCurveType::R, core::PitchCurveType::J};
} // namespace

PitchPointPanel::PitchPointPanel(QWidget* parent) : QWidget(parent) {
    auto* col = new QVBoxLayout(this);
    col->setContentsMargins(12, 12, 12, 12);
    col->setSpacing(8);

    m_heading = new QLabel(T("Selected point"), this);
    m_heading->setFont(uiFont(15, true));
    col->addWidget(m_heading);

    m_empty = new QLabel(T("No point selected. Click a point of the pitch curve in the piano roll."), this);
    m_empty->setObjectName("dim");
    m_empty->setWordWrap(true);
    col->addWidget(m_empty);

    m_fields = new QWidget(this);
    auto* fields = new QVBoxLayout(m_fields);
    fields->setContentsMargins(0, 0, 0, 0);
    fields->setSpacing(8);
    m_position = new QLabel(m_fields);
    m_position->setObjectName("dim");
    fields->addWidget(m_position);

    auto* form = new QFormLayout();
    m_time = new QDoubleSpinBox(m_fields);
    m_time->setRange(-5000.0, 20000.0);
    m_time->setDecimals(0);
    m_time->setSuffix(QStringLiteral(" ms"));
    connect(m_time, &QDoubleSpinBox::editingFinished, this, &PitchPointPanel::apply);
    form->addRow(T("Time"), m_time);

    m_height = new QSpinBox(m_fields);
    m_height->setRange(-1200, 1200);
    m_height->setSuffix(QStringLiteral(" ct"));
    connect(m_height, &QSpinBox::editingFinished, this, &PitchPointPanel::apply);
    form->addRow(T("Height"), m_height);
    fields->addLayout(form);

    auto* curveRow = new QHBoxLayout();
    curveRow->setSpacing(0);
    const QString names[4] = {QStringLiteral("S"), T("Linear"), QStringLiteral("R"), QStringLiteral("J")};
    for (int i = 0; i < 4; ++i) {
        auto* b = new QPushButton(names[i], m_fields);
        b->setCheckable(true);
        b->setFocusPolicy(Qt::NoFocus);
        b->setCursor(Qt::PointingHandCursor);
        b->setObjectName(i == 0 ? "segmentLeft" : i == 3 ? "segmentRight" : "segment");
        connect(b, &QPushButton::clicked, this, [this, i]() {
            for (int j = 0; j < 4; ++j) m_curveBtns[j]->setChecked(j == i);
            apply();
        });
        m_curveBtns[i] = b;
        curveRow->addWidget(b);
    }
    auto* curveLabel = new QLabel(T("Curve"), m_fields);
    curveLabel->setObjectName("dim");
    fields->addWidget(curveLabel);
    fields->addLayout(curveRow);
    col->addWidget(m_fields);
    col->addStretch(1);
    m_fields->hide();
}

void PitchPointPanel::showPoint(int noteId, int idx) {
    PianoRollWidget::PitchPointInfo info;
    const bool ok = m_roll && m_roll->pitchPointInfo(noteId, idx, info);
    m_noteId = ok ? noteId : -1;
    m_idx = ok ? idx : -1;
    m_empty->setVisible(!ok);
    m_fields->setVisible(ok);
    if (!ok) return;
    // Setting the values must not write them back to the piano roll.
    const QSignalBlocker a(m_time), b(m_height);
    m_position->setText(T("%1 of %2").arg(idx + 1).arg(info.count));
    m_time->setValue(info.timeMs);
    m_height->setValue(static_cast<int>(std::lround(info.cents)));
    for (int i = 0; i < 4; ++i) m_curveBtns[i]->setChecked(kCurves[i] == info.curve);
}

void PitchPointPanel::apply() {
    if (!m_roll || m_noteId < 0 || m_idx < 0) return;
    core::PitchCurveType curve = core::PitchCurveType::S;
    for (int i = 0; i < 4; ++i) {
        if (m_curveBtns[i]->isChecked()) curve = kCurves[i];
    }
    m_roll->setPitchPointValues(m_noteId, m_idx, m_time->value(), m_height->value(), curve);
}

} // namespace utau::ui
