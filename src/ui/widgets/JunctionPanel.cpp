// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/JunctionPanel.hpp"

#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/JunctionMarks.hpp"
#include "ui/app/Translator.hpp"

#include <QMouseEvent>
#include <QPushButton>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

namespace utau::ui {

namespace {

constexpr int kLeft = 17, kRight = 321; ///< Text margins
constexpr int kListTop = 422, kRowHeight = 52;

void drawRight(QPainter& p, double right, double y, const QString& text) {
    p.drawText(QPointF(right - p.fontMetrics().horizontalAdvance(text), y), text);
}

QPen rightPen() {
    QPen pen(look().right, 2);
    pen.setDashPattern({3, 1.5});
    pen.setCapStyle(Qt::FlatCap);
    return pen;
}

} // namespace

JunctionPanel::JunctionPanel(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(kListTop + 2 * kRowHeight + 76);
    m_apply = new QPushButton(T("Apply to this junction"), this);
    m_apply->setObjectName("primary");
    m_apply->setGeometry(kLeft, 322, 149, 28);
    m_ignore = new QPushButton(T("Ignore"), this);
    m_ignore->setObjectName("tool");
    m_ignore->setGeometry(kLeft + 156, 322, 149, 28);
    m_listen = new QPushButton(this);
    m_listen->setObjectName("tool");
    for (QPushButton* b : {m_apply, m_ignore, m_listen}) b->setFocusPolicy(Qt::NoFocus);
    connect(m_apply, &QPushButton::clicked, this, &JunctionPanel::applyClicked);
    connect(m_ignore, &QPushButton::clicked, this, &JunctionPanel::ignoreClicked);
    connect(m_listen, &QPushButton::clicked, this, &JunctionPanel::listenClicked);
    setListening(false);
    setDetails({});
}

void JunctionPanel::setItems(std::vector<Item> items) {
    m_items = std::move(items);
    m_listen->setEnabled(!m_items.empty());
    scrollTo(m_scroll);
}

void JunctionPanel::setDetails(std::optional<Details> details) {
    m_details = std::move(details);
    m_changes.clear();
    m_note.clear();
    m_apply->setEnabled(false);
    m_ignore->setEnabled(m_details && m_details->report.kind != audio::JunctionKind::Good);
    update();
}

void JunctionPanel::setSuggestion(std::vector<Change> changes, const QString& note) {
    m_changes = std::move(changes);
    m_note = note;
    m_apply->setEnabled(!m_changes.empty());
    update();
}

void JunctionPanel::setSelected(int noteId) {
    m_selected = noteId;
    for (size_t i = 0; i < m_items.size(); ++i) {
        if (m_items[i].noteId != noteId) continue;
        const int top = static_cast<int>(i) * kRowHeight;
        if (top < m_scroll) scrollTo(top);
        else if (top + kRowHeight > m_scroll + listRect().height()) scrollTo(top + kRowHeight - listRect().height());
    }
    update();
}

void JunctionPanel::setListening(bool on) { m_listen->setText(on ? T("Stop") : T("Listen to all in sequence")); }

void JunctionPanel::setMessage(const QString& text) {
    m_message = text;
    update();
}

QRect JunctionPanel::listRect() const { return QRect(0, kListTop, width(), std::max(0, height() - kListTop - 72)); }

void JunctionPanel::scrollTo(int offset) {
    m_scroll = std::clamp(offset, 0, std::max(0, static_cast<int>(m_items.size()) * kRowHeight - listRect().height()));
    update();
}

void JunctionPanel::resizeEvent(QResizeEvent*) {
    m_listen->setGeometry(kLeft, height() - 64, kRight - kLeft + 1, 31);
    scrollTo(m_scroll);
}

void JunctionPanel::wheelEvent(QWheelEvent* event) {
    if (!listRect().contains(event->position().toPoint())) return event->ignore();
    scrollTo(m_scroll - (event->pixelDelta().isNull() ? event->angleDelta().y() / 2 : event->pixelDelta().y()));
    event->accept();
}

void JunctionPanel::mousePressEvent(QMouseEvent* event) {
    if (event->button() != Qt::LeftButton || !listRect().contains(event->pos())) return;
    const auto row = static_cast<size_t>((event->pos().y() - kListTop + m_scroll) / kRowHeight);
    if (row < m_items.size()) emit itemClicked(m_items[row].noteId);
}

void JunctionPanel::drawMetric(QPainter& p, int y, const QString& name, const audio::JunctionMetric& metric) {
    p.setFont(uiFont(12));
    p.setPen(look().ink);
    p.drawText(QPointF(kLeft, y), name);
    p.fillRect(QRectF(79, y - 8, 172, 8), look().line);
    const QColor color = metric.bad() ? markColors(look().dark).review : markColors(look().dark).good;
    // The mark in the middle is the limit, so the bar is full at twice that.
    p.fillRect(QRectF(79, y - 8, 172 * std::min(1.0, metric.ratio() / 2.0), 8), color);
    p.setPen(QPen(look().ink, 1.2));
    p.drawLine(QPointF(165, y - 11), QPointF(165, y + 3));
    p.setFont(uiFont(12, metric.measured));
    p.setPen(metric.measured ? color : look().dim);
    drawRight(p, kRight, y, !metric.measured ? QStringLiteral("–") : metric.bad() ? T("review") : T("good"));
}

void JunctionPanel::drawSpectrum(QPainter& p) {
    const QRectF box(kLeft + 0.5, 142.5, 303, 95);
    p.setPen(look().line);
    p.setBrush(look().field);
    p.drawRect(box);
    if (!m_details || m_details->report.kind == audio::JunctionKind::Missing) {
        p.setFont(uiFont(11));
        p.setPen(look().dim);
        p.drawText(box, Qt::AlignCenter, m_details ? T("no sample") : T("Click a mark in the piano roll"));
        return;
    }
    const auto draw = [&](const std::array<float, audio::kSpectrumPoints>& env, const QPen& pen) {
        constexpr double kRange = 55.0; // dB
        const double top = *std::max_element(env.begin(), env.end());
        QPolygonF line;
        for (size_t i = 0; i < env.size(); ++i) {
            const double level = std::clamp((env[i] - top + kRange) / kRange, 0.0, 1.0);
            line << QPointF(box.left() + box.width() * static_cast<double>(i) / static_cast<double>(env.size() - 1),
                            box.bottom() - 16 - level * (box.height() - 34));
        }
        // Through the middles of the segments, so that the line has no corners.
        QPainterPath path(line.front());
        for (qsizetype i = 1; i + 1 < line.size(); ++i) path.quadTo(line[i], (line[i] + line[i + 1]) / 2.0);
        path.lineTo(line.back());
        p.setPen(pen);
        p.setBrush(Qt::NoBrush);
        p.drawPath(path);
    };
    draw(m_details->report.spectrumLeft, QPen(look().left, 2));
    draw(m_details->report.spectrumRight, rightPen());
    QColor behind = look().field; // the legend stays readable
    behind.setAlpha(225);
    p.fillRect(QRectF(184, 147, 134, 33), behind);
    p.setFont(uiFont(11));
    const QString names[] = {T("end of %1").arg(m_details->leftName), T("start of %1").arg(m_details->rightName)};
    for (int i = 0; i < 2; ++i) {
        const double y = 156 + 16 * i;
        p.setPen(i == 0 ? QPen(look().left, 2) : rightPen());
        p.drawLine(QPointF(189, y), QPointF(207, y));
        p.setPen(look().ink);
        p.drawText(QPointF(213, y + 4), p.fontMetrics().elidedText(names[i], Qt::ElideRight, kRight - 215));
    }
}

void JunctionPanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setFont(uiFont(12));
    p.setPen(look().dim);
    const QString place = m_details ? m_details->place : QString();
    const int placeWidth = p.fontMetrics().horizontalAdvance(place);
    p.drawText(QPointF(kRight - placeWidth, 28), place);
    p.setFont(uiFont(17, true));
    p.setPen(look().ink);
    p.drawText(QPointF(kLeft, 28), p.fontMetrics().elidedText(m_details ? m_details->title : T("No junction selected"),
                                                              Qt::ElideRight, kRight - kLeft - placeWidth - 8));
    const audio::JunctionReport none;
    const audio::JunctionReport& report = m_details ? m_details->report : none;
    drawMetric(p, 58, T("Timbre"), report.timbre);
    drawMetric(p, 82, QStringLiteral("Pitch"), report.pitch);
    drawMetric(p, 106, T("Volume"), report.volume);
    p.setFont(uiFont(12));
    p.setPen(look().dim);
    p.drawText(QPointF(kLeft, 134), T("Spectrum on both sides of the junction"));
    drawSpectrum(p);

    p.setFont(uiFont(13, true));
    p.setPen(look().ink);
    p.drawText(QPointF(kLeft, 262), T("Suggested change"));
    for (size_t i = 0; i < std::min<size_t>(2, m_changes.size()); ++i) {
        const double y = 286 + 22 * static_cast<double>(i);
        p.setFont(uiFont(12));
        p.setPen(look().ink);
        p.drawText(QPointF(kLeft, y), m_changes[i].name);
        p.setPen(look().dim);
        drawRight(p, 207, y, m_changes[i].from);
        drawRight(p, 235, y, QStringLiteral("→"));
        p.setFont(uiFont(12, true));
        p.setPen(look().ink);
        drawRight(p, 297, y, m_changes[i].to);
    }
    p.setFont(uiFont(12));
    p.setPen(look().dim);
    if (m_changes.empty()) p.drawText(QRect(kLeft, 272, kRight - kLeft, 44), Qt::AlignLeft | Qt::TextWordWrap, m_note);
    p.drawText(QPointF(kLeft, 366), T("Only here. The oto.ini does not change."));
    p.fillRect(0, 384, width(), 1, look().line);

    p.setFont(uiFont(13, true));
    p.setPen(look().ink);
    p.drawText(QPointF(kLeft, 410), T("To review"));
    p.setFont(uiFont(12));
    p.setPen(look().dim);
    drawRight(p, kRight, 410, m_items.size() == 1 ? T("1 item") : T("%1 items").arg(m_items.size()));
    p.drawText(QPointF(kLeft, height() - 14), T("Green marks in the piano roll: good junctions."));

    const QRect list = listRect();
    p.setClipRect(list);
    if (m_items.empty()) p.drawText(list.adjusted(kLeft, 8, kRight - width(), 0), Qt::AlignLeft | Qt::TextWordWrap, m_message);
    for (size_t i = 0; i < m_items.size(); ++i) {
        const double top = kListTop + static_cast<double>(i) * kRowHeight - m_scroll;
        if (top + kRowHeight < list.top() || top > list.bottom()) continue;
        const Item& item = m_items[i];
        if (item.noteId == m_selected) p.fillRect(QRectF(0, top, width(), kRowHeight), look().tint);
        else p.fillRect(QRectF(kLeft, top + kRowHeight - 1, kRight - kLeft, 1), look().line);
        drawJunctionIcon(p, QPointF(26, top + 26), item.kind, look().dark);
        p.setFont(uiFont(12));
        p.setPen(look().dim);
        drawRight(p, kRight, top + 22, item.time);
        p.drawText(QPointF(47, top + 39), p.fontMetrics().elidedText(item.reason, Qt::ElideRight, kRight - 47));
        p.setFont(uiFont(13, true));
        p.setPen(look().ink);
        p.drawText(QPointF(47, top + 22), p.fontMetrics().elidedText(item.title, Qt::ElideRight, kRight - 47 - 40));
    }
}

} // namespace utau::ui
