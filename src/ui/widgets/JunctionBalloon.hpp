// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "audio/analysis/JunctionAnalysis.hpp"

#include <QWidget>

class QPushButton;

namespace utau::ui {

/// Balloon over a junction of the piano roll: what is wrong with it, and buttons to hear it in a
/// loop as it is (Before) and with the suggested change (After).
class JunctionBalloon : public QWidget {
    Q_OBJECT
public:
    static constexpr int kWidth = 256, kBodyHeight = 68, kTail = 8;

    explicit JunctionBalloon(QWidget* parent);

    void setContent(const QString& title, const QString& problem, audio::JunctionKind kind);
    void setLooping(bool on);
    void setAfterAvailable(bool on);
    void setAfter(bool after);
    bool after() const;
    void setTailX(int x);

signals:
    void loopToggled(bool on);
    void sideChosen(bool after);

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;

private:
    QPushButton* m_loop = nullptr;
    QPushButton* m_before = nullptr;
    QPushButton* m_after = nullptr;
    QString m_title, m_problem;
    audio::JunctionKind m_kind = audio::JunctionKind::Good;
    int m_tailX = kWidth / 2;
};

} // namespace utau::ui
