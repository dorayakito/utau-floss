// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Helpers of the phonemizer builder, for its source files only.
#pragma once

#include "ui/app/Translator.hpp"
#include <QLabel>
#include <QLayout>
#include <QStringList>
#include <QWidget>
#include <algorithm>
#include <utility>

namespace utau::ui::builder {

inline QLabel* note(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    return label;
}

inline const char* const kCheckedStyle = "QPushButton:checked { background: palette(highlight); color: palette(highlighted-text); }";

/// A widget for a FlowLayout that is as tall as its rows at its width: the layouts around it ask a
/// widget for one height only, so it sets its own minimum when its width or its contents change.
class FlowHost : public QWidget {
public:
    using QWidget::QWidget;
    void fit() {
        if (!layout()) return;
        const int h = layout()->heightForWidth(std::max(1, width()));
        if (h != minimumHeight()) setMinimumHeight(h);
    }

protected:
    void resizeEvent(QResizeEvent* e) override {
        QWidget::resizeEvent(e);
        fit();
    }
};

inline QWidget* flowHost(QWidget* parent) { return new FlowHost(parent); }

} // namespace utau::ui::builder
