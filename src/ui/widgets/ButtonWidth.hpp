// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QPushButton>
#include <QStyle>
#include <QStyleOptionButton>
#include <algorithm>

namespace utau::ui {

/// Makes a button as narrow as its text allows, but not below `least`. The room around the text
/// depends on the style: macOS takes 24 px, and cuts the text of a button that is narrower.
inline void setCompactWidth(QPushButton* button, int least = 0) {
    QStyleOptionButton option;
    option.initFrom(button);
    option.rect = QRect(0, 0, 200, button->sizeHint().height());
    const int margins = 200 - button->style()->subElementRect(QStyle::SE_PushButtonContents, &option, button).width();
    button->setFixedWidth(std::max(least, button->fontMetrics().horizontalAdvance(button->text()) + margins + 4));
}

} // namespace utau::ui
