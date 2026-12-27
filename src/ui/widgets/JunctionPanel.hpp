// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "audio/analysis/JunctionAnalysis.hpp"

#include <QWidget>

#include <optional>
#include <vector>

class QPushButton;

namespace utau::ui {

/// Right panel of the junctions: the measures of the selected one, the suggested change, and the
/// list of those to review.
class JunctionPanel : public QWidget {
    Q_OBJECT
public:
    struct Item {
        int noteId = -1;
        audio::JunctionKind kind = audio::JunctionKind::Good;
        QString title, reason, time;
    };
    struct Change { QString name, from, to; };
    struct Details {
        QString title, place, leftName, rightName;
        audio::JunctionReport report;
    };

    explicit JunctionPanel(QWidget* parent);

    void setItems(std::vector<Item> items);
    void setDetails(std::optional<Details> details);
    /// With no changes, `note` says why.
    void setSuggestion(std::vector<Change> changes, const QString& note);
    void setSelected(int noteId);
    void setListening(bool on);
    void setMessage(const QString& text); ///< Shown in place of an empty list

signals:
    void itemClicked(int noteId);
    void applyClicked();
    void ignoreClicked();
    void listenClicked();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    QRect listRect() const;
    void scrollTo(int offset);
    void drawMetric(QPainter& p, int y, const QString& name, const audio::JunctionMetric& metric);
    void drawSpectrum(QPainter& p);

    std::vector<Item> m_items;
    std::optional<Details> m_details;
    std::vector<Change> m_changes;
    QString m_note, m_message;
    int m_selected = -1;
    int m_scroll = 0;
    QPushButton* m_apply = nullptr;
    QPushButton* m_ignore = nullptr;
    QPushButton* m_listen = nullptr;
};

} // namespace utau::ui
