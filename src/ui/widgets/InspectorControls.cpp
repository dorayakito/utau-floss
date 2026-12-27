// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/InspectorControls.hpp"

#include <QGridLayout>
#include <QRegularExpression>

namespace utau::ui {

QWidget* makeKnobGrid(QWidget* parent, const std::vector<QWidget*>& knobs) {
    auto* box = new QWidget(parent);
    auto* grid = new QGridLayout(box);
    grid->setContentsMargins(0, 2, 0, 2);
    grid->setHorizontalSpacing(4);
    grid->setVerticalSpacing(4);
    for (size_t i = 0; i < knobs.size(); ++i) {
        grid->addWidget(knobs[i], static_cast<int>(i / 4), static_cast<int>(i % 4));
        grid->setColumnStretch(static_cast<int>(i % 4), 1);
    }
    return box;
}

AutoSpinBox::AutoSpinBox(QWidget* parent) : QDoubleSpinBox(parent) {
    setRange(-1000.0, 2000.0);
    setSingleStep(5.0);
    setValue(minimum());
}

void AutoSpinBox::stepBy(int steps) {
    const double from = value() <= minimum() ? property("autoValue").toDouble() : value();
    const double to = from + steps * singleStep();
    setValue(to < 0.0 ? minimum() : to);
}

QAbstractSpinBox::StepEnabled AutoSpinBox::stepEnabled() const {
    return isEnabled() ? StepUpEnabled | StepDownEnabled : StepEnabled(StepNone);
}

QString NoteNameSpinBox::textFromValue(int value) const {
    static const char* const names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    return QStringLiteral("%1%2  (%3)").arg(QLatin1String(names[((value % 12) + 12) % 12])).arg(value / 12 - 1).arg(value);
}

int NoteNameSpinBox::valueFromText(const QString& text) const {
    const auto parsed = parse(text);
    return parsed ? *parsed : value();
}

QValidator::State NoteNameSpinBox::validate(QString& text, int&) const {
    if (text.trimmed().isEmpty()) return QValidator::Intermediate;
    const auto parsed = parse(text);
    return parsed && *parsed >= minimum() && *parsed <= maximum() ? QValidator::Acceptable : QValidator::Intermediate;
}

std::optional<int> NoteNameSpinBox::parse(const QString& raw) {
    const QString text = raw.section(QLatin1Char('('), 0, 0).trimmed();
    bool isNumber = false;
    const int number = text.toInt(&isNumber);
    if (isNumber) return number;
    static const QRegularExpression re(QStringLiteral("^([A-Ga-g])([#b]?)(-?\\d+)$"));
    const auto m = re.match(text);
    if (!m.hasMatch()) return std::nullopt;
    static const int steps[] = {9, 11, 0, 2, 4, 5, 7}; // A..G
    int semis = steps[m.captured(1).toUpper().at(0).unicode() - 'A'];
    if (m.captured(2) == QLatin1String("#")) ++semis;
    if (m.captured(2) == QLatin1String("b")) --semis;
    return (m.captured(3).toInt() + 1) * 12 + semis;
}

} // namespace utau::ui
