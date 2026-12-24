// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/ToolBarControls.hpp"

#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/JunctionMarks.hpp"

#include <QMouseEvent>
#include <QResizeEvent>
#include <QSettings>

#include <cmath>
#include <QPolygonF>
#include <QScrollArea>
#include <QScrollBar>
#include <QWheelEvent>
#include <QPainter>
#include <QPainterPath>
#include <QStackedWidget>
#include <QVBoxLayout>

#include <algorithm>

namespace utau::ui {

IconKey::IconKey(Icon icon, bool joined, QWidget* parent) : QAbstractButton(parent), m_icon(icon), m_joined(joined) {
    setFixedSize(joined ? 35 : 34, 26); // joined keys share a border
    setFocusPolicy(Qt::NoFocus);
}

void IconKey::setIconKind(Icon icon) {
    m_icon = icon;
    update();
}

void IconKey::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF box = QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(isChecked() ? look().accent : look().border);
    p.setBrush(isChecked() || isDown() ? look().tint : underMouse() ? look().hover : look().control);
    if (m_joined) p.drawRect(box);
    else p.drawRoundedRect(box, 4, 4);

    const QColor ink = isChecked() ? look().onTint : look().ink;
    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    switch (m_icon) {
    case Icon::Play:
        p.drawPolygon(QPolygonF({{12, 7}, {24, 13}, {12, 19}}));
        break;
    case Icon::Pause:
        p.drawRect(QRectF(12, 8, 3.5, 10));
        p.drawRect(QRectF(18.5, 8, 3.5, 10));
        break;
    case Icon::Stop:
        p.drawRect(QRectF(12, 8, 10, 10));
        break;
    case Icon::Arrow:
        p.drawPolygon(QPolygonF({{12, 5}, {12, 19}, {16, 15}, {19, 21}, {21.4, 19.8}, {18.4, 14.2}, {24, 14.2}}));
        break;
    case Icon::Pencil:
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ink, 1.4));
        p.drawPolygon(QPolygonF({{11, 19}, {12, 15}, {21, 6}, {24, 9}, {15, 18}}));
        break;
    case Icon::PitchCurve: {
        QPainterPath curve(QPointF(7, 17));
        curve.cubicTo(12, 5, 15, 21, 25, 9);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(markColors(look().dark).missing, 1.8));
        p.drawPath(curve);
        break;
    }
    case Icon::Eraser:
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ink, 1.4));
        p.drawPolygon(QPolygonF({{8, 15}, {15, 8}, {24, 15}, {17, 22}}));
        p.drawLine(QPointF(12.5, 18.5), QPointF(20.5, 10.5));
        break;
    case Icon::Vibrato: {
        QPainterPath wave(QPointF(6, 13));
        wave.cubicTo(9, 6, 13, 6, 15.5, 13);
        wave.cubicTo(18, 20, 22, 20, 25, 13);
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ink, 1.6));
        p.drawPath(wave);
        break;
    }
    case Icon::Knife: {
        // A blade on a handle, across a note cut in two.
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ink, 1.4));
        p.drawRect(QRectF(5.5, 16.5, 7, 5));
        p.drawRect(QRectF(18.5, 16.5, 7, 5));
        QPainterPath blade(QPointF(15.5, 23));
        blade.lineTo(15.5, 9);
        blade.quadTo(19, 9, 19, 13);
        blade.lineTo(15.5, 13);
        p.drawPath(blade);
        p.drawLine(QPointF(15.5, 9), QPointF(15.5, 5));
        break;
    }
    }
}

void ShortCombo::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(hasFocus() ? look().accent : look().border);
    p.setBrush(look().field);
    p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
    p.setPen(look().ink);
    p.setFont(uiFont(12));
    p.drawText(rect().adjusted(8, 0, -20, 0), Qt::AlignVCenter | Qt::AlignLeft, currentText().section(' ', 0, 0));
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(look().dim, 1.4));
    const QPointF tip(width() - 12.0, 15);
    p.drawPolyline(QPolygonF({tip + QPointF(-4, -4), tip, tip + QPointF(4, -4)}));
}

SearchField::SearchField(QWidget* parent) : QLineEdit(parent) {
    setObjectName("search");
    setReadOnly(true);
    setFocusPolicy(Qt::NoFocus);
}

void SearchField::setCompact(bool compact) {
    if (compact == m_compact) return;
    if (compact) m_placeholder = placeholderText();
    m_compact = compact;
    setPlaceholderText(compact ? QString() : m_placeholder);
    setMinimumWidth(compact ? 34 : 130);
    setMaximumWidth(compact ? 34 : 236);
    setToolTip(compact ? m_placeholder + QStringLiteral(" (Ctrl+K)") : QString());
    updateGeometry();
    update();
}

void SearchField::mousePressEvent(QMouseEvent* event) {
    emit opened();
    event->accept();
}

void SearchField::paintEvent(QPaintEvent* event) {
    QLineEdit::paintEvent(event);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(look().dim, 1.5));
    p.drawEllipse(QPointF(14, 12), 4.5, 4.5);
    p.drawLine(QPointF(17.5, 15.5), QPointF(21, 19));
    if (m_compact || !text().isEmpty()) return;
    p.setFont(uiFont(11));
    p.drawText(rect().adjusted(0, 0, -10, 0), Qt::AlignVCenter | Qt::AlignRight, QStringLiteral("Ctrl+K"));
}

QScrollArea* thinHorizontalScroll(QWidget* content, QWidget* parent) {
    auto* scroll = new QScrollArea(parent);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFixedHeight(content->height());
    // A thin bar, not the full one: it is the last resort on a narrow window.
    scroll->setStyleSheet("QScrollArea { background: transparent; }"
                          "QScrollBar:horizontal { height: 6px; background: transparent; margin: 0; }"
                          "QScrollBar::handle:horizontal { background: rgba(128,128,128,110); border-radius: 3px; min-width: 40px; }"
                          "QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal { width: 0; height: 0; }"
                          "QScrollBar::add-page:horizontal, QScrollBar::sub-page:horizontal { background: transparent; }");
    return scroll;
}

QScrollArea* thinVerticalScroll(QWidget* content, QWidget* parent) {
    auto* scroll = new QScrollArea(parent);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    // A thin bar: pages laid out for a fixed width would have their edge covered by a wide one.
    scroll->setStyleSheet("QScrollArea { background: transparent; }"
                          "QScrollBar:vertical { width: 6px; background: transparent; margin: 0; }"
                          "QScrollBar::handle:vertical { background: rgba(128,128,128,110); border-radius: 3px; min-height: 40px; }"
                          "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { width: 0; height: 0; }"
                          "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }");
    scroll->viewport()->setAutoFillBackground(false);
    return scroll;
}

SidePanel::SidePanel(QWidget* parent) : QWidget(parent) {
    setMinimumWidth(kMinWidth);
    auto* layout = new QVBoxLayout(this);
    layout->setContentsMargins(1, kTabHeight, 0, 0);
    m_pages = new QStackedWidget(this);
    layout->addWidget(m_pages);
}

int SidePanel::addPage(QWidget* page, const QString& title) {
    m_tabs.push_back({title});
    // A page taller than the window scrolls: its height must not decide the window's.
    return m_pages->addWidget(thinVerticalScroll(page, m_pages));
}

void SidePanel::setCurrent(int index) {
    m_pages->setCurrentIndex(index);
    // Bring the tab of the page into view when the bar is scrolled past it.
    if (index >= 0 && index < static_cast<int>(m_tabs.size())) {
        const QRectF r = layoutTabs()[static_cast<size_t>(index)];
        const double viewW = width() - 2 * kArrowWidth;
        if (r.left() - m_scroll < kArrowWidth) m_scroll = r.left() - kArrowWidth;
        else if (r.right() - m_scroll > kArrowWidth + viewW) m_scroll = r.right() - kArrowWidth - viewW;
        m_scroll = std::clamp(m_scroll, 0.0, maxScroll());
    }
    update();
}

int SidePanel::current() const { return m_pages->currentIndex(); }

void SidePanel::setBadge(int index, int count) {
    m_tabs[static_cast<size_t>(index)].badge = count;
    update();
}

std::vector<QRectF> SidePanel::tabRects() const {
    std::vector<QRectF> out = layoutTabs();
    for (QRectF& r : out) r.translate(-m_scroll, 0);
    return out;
}

double SidePanel::maxScroll() const {
    const auto rects = layoutTabs();
    if (rects.empty()) return 0.0;
    const double end = rects.back().right() + 8.0;
    return std::max(0.0, end - (width() - 2 * kArrowWidth));
}

void SidePanel::scrollTabs(double by) {
    m_scroll = std::clamp(m_scroll + by, 0.0, maxScroll());
    update();
}

void SidePanel::wheelEvent(QWheelEvent* event) {
    const QPoint d = event->angleDelta();
    scrollTabs(-(d.y() != 0 ? d.y() : d.x()) / 2.0);
    event->accept();
}

std::vector<QRectF> SidePanel::layoutTabs() const {
    const QFontMetricsF regular(uiFont(12)), strong(uiFont(12, true));
    constexpr double kBadge = 24.0;
    double texts = kBadge;
    std::vector<double> widths;
    for (const Tab& tab : m_tabs) {
        widths.push_back(strong.horizontalAdvance(tab.title));
        texts += widths.back();
    }
    const double pad = std::max(4.0, (width() - 12.0 - texts) / (2.0 * static_cast<double>(m_tabs.size())));
    std::vector<QRectF> out;
    double x = 8.0;
    for (size_t i = 0; i < widths.size(); ++i) {
        const double w = widths[i] + 2 * pad + (i + 1 == widths.size() ? kBadge : 0.0);
        out.emplace_back(x, 0, w, kTabHeight);
        x += w;
    }
    return out;
}

void SidePanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor page = look().window;
    p.fillRect(rect(), page);
    p.fillRect(0, 0, width(), kTabHeight, look().panel);
    const auto rects = tabRects();
    // Tabs show between the arrows; an arrow appears where there is more to scroll to.
    p.save();
    const double clipLeft = m_scroll > 0.5 ? kArrowWidth : 0.0;
    const double clipRight = m_scroll < maxScroll() - 0.5 ? width() - kArrowWidth : width();
    p.setClipRect(QRectF(clipLeft, 0, clipRight - clipLeft, kTabHeight));
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        const QRectF& r = rects[i];
        const bool active = static_cast<int>(i) == current();
        if (active) {
            p.setPen(look().border);
            p.setBrush(page);
            p.drawRect(QRectF(r.left() + 0.5, 2.5, r.width() - 1, kTabHeight + 4));
            p.fillRect(QRectF(r.left(), 1, r.width(), 3), look().accent);
        }
        p.setFont(uiFont(12, active));
        p.setPen(look().ink);
        const double badgeRoom = i + 1 == m_tabs.size() ? 24.0 : 0.0;
        const double w = p.fontMetrics().horizontalAdvance(m_tabs[i].title);
        const double x = r.left() + (r.width() - badgeRoom - w) / 2.0;
        p.drawText(QPointF(x, 23), m_tabs[i].title);
        if (m_tabs[i].badge <= 0) continue;
        p.setFont(uiFont(11, true));
        const QString count = m_tabs[i].badge > 99 ? QStringLiteral("99+") : QString::number(m_tabs[i].badge);
        const double bw = std::max(18.0, p.fontMetrics().horizontalAdvance(count) + 9.0);
        const QRectF badge(std::min(x + w + 6, r.right() - bw - 3), 11, bw, 16);
        p.setPen(Qt::NoPen);
        p.setBrush(markColors(look().dark).review);
        p.drawRoundedRect(badge, 8, 8);
        p.setPen(markColors(look().dark).sign);
        p.drawText(badge, Qt::AlignCenter, count);
    }
    p.restore();
    p.setPen(QPen(look().ink, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    const double midY = kTabHeight / 2.0;
    if (m_scroll > 0.5) {
        p.fillRect(QRectF(0, 0, kArrowWidth, kTabHeight), look().panel);
        p.drawPolyline(QPolygonF({QPointF(10, midY - 4), QPointF(6, midY), QPointF(10, midY + 4)}));
    }
    if (m_scroll < maxScroll() - 0.5) {
        const double x = width() - kArrowWidth;
        p.fillRect(QRectF(x, 0, kArrowWidth, kTabHeight), look().panel);
        p.drawPolyline(QPolygonF({QPointF(x + 6, midY - 4), QPointF(x + 10, midY), QPointF(x + 6, midY + 4)}));
    }
    p.fillRect(QRect(0, 0, 1, height()), look().edge);
    p.fillRect(QRect(1, kTabHeight, width(), height()), page); // the open side of the current tab
}

void SidePanel::mousePressEvent(QMouseEvent* event) {
    if (event->position().y() >= kTabHeight) return;
    if (event->position().x() < kArrowWidth) { scrollTabs(-80.0); return; }
    if (event->position().x() > width() - kArrowWidth) { scrollTabs(80.0); return; }
    const auto rects = tabRects();
    for (size_t i = 0; i < rects.size(); ++i) {
        if (rects[i].contains(event->position())) setCurrent(static_cast<int>(i));
    }
}

void SidePanel::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    m_scroll = std::clamp(m_scroll, 0.0, maxScroll()); // wider: the tabs may all fit now
    update();
}

SideSplitter::SideSplitter(QWidget* editor, SidePanel* side, QWidget* parent) : QSplitter(Qt::Horizontal, parent) {
    setChildrenCollapsible(false);
    setHandleWidth(5);
    setStyleSheet(QStringLiteral("QSplitter::handle { background: transparent; }"));
    addWidget(editor);
    addWidget(side);
    setStretchFactor(0, 1);
    setStretchFactor(1, 0);
    m_share = std::clamp(QSettings("utau-rt", "utau-rt").value("view/sidePanelShare", 0.26).toDouble(), 0.1, 0.6);
    connect(this, &QSplitter::splitterMoved, this, [this]() {
        if (m_applying || width() <= 0) return;
        m_share = static_cast<double>(sizes().value(1)) / width();
        QSettings("utau-rt", "utau-rt").setValue("view/sidePanelShare", m_share);
    });
}

void SideSplitter::resizeEvent(QResizeEvent* event) {
    QSplitter::resizeEvent(event);
    applyShare();
}

void SideSplitter::applyShare() {
    const int total = width() - handleWidth();
    if (total <= 0 || count() < 2) return;
    // At least the panel's minimum, and the editor keeps most of a small window.
    const int maxSide = std::max(SidePanel::kMinWidth, static_cast<int>(total * 0.6));
    const int side = std::clamp(static_cast<int>(std::lround(total * m_share)), SidePanel::kMinWidth, maxSide);
    m_applying = true;
    setSizes({total - side, side});
    m_applying = false;
}

} // namespace utau::ui
