// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/ToolBarControls.hpp"

#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/JunctionMarks.hpp"

#include <QMouseEvent>
#include <QResizeEvent>
#include <QSettings>
#include <QSplitterHandle>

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

namespace {

/// The drawing of an icon, in the 35 x 26 space of a key. `curve` is the colour of the pitch line.
void drawGlyph(QPainter& p, IconKey::Icon icon, const QColor& ink, const QColor& curveInk) {
    using Icon = IconKey::Icon;
    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    switch (icon) {
    case Icon::Undo:
    case Icon::Redo: {
        const bool redo = icon == Icon::Redo;
        const auto mx = [redo](qreal x) { return redo ? 35.0 - x : x; };
        QPainterPath arc;
        arc.moveTo(mx(22), 19);
        arc.cubicTo(QPointF(mx(22), 9), QPointF(mx(13), 6), QPointF(mx(10), 12));
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ink, 2.2, Qt::SolidLine, Qt::RoundCap));
        p.drawPath(arc);
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawPolygon(QPolygonF({{mx(6), 12}, {mx(14), 12}, {mx(10), 18}}));
        break;
    }
    case Icon::Loop: {
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ink, 1.8, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(QRectF(10, 7, 12, 12), 90 * 16, 180 * 16);
        p.drawArc(QRectF(13, 7, 12, 12), -90 * 16, 180 * 16);
        p.drawLine(QPointF(16, 7), QPointF(18, 7));
        p.drawLine(QPointF(17, 19), QPointF(19, 19));
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawPolygon(QPolygonF({{17.5, 4}, {22, 7}, {17.5, 10}}));
        p.drawPolygon(QPolygonF({{17.5, 16}, {13, 19}, {17.5, 22}}));
        break;
    }
    case Icon::Metronome:
        p.setBrush(Qt::NoBrush);
        p.setPen(QPen(ink, 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPolygon(QPolygonF({{15, 6}, {20, 6}, {24, 20}, {11, 20}}));
        p.drawLine(QPointF(17.5, 17), QPointF(24, 8));
        break;
    case Icon::Follow: // the playhead with the view going after it
        p.drawRect(QRectF(16, 6, 2.4, 14));
        p.drawPolygon(QPolygonF({{9, 9}, {14, 13}, {9, 17}}));
        p.drawPolygon(QPolygonF({{21, 9}, {26, 13}, {21, 17}}));
        break;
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
        p.setPen(QPen(curveInk, 1.8));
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

} // namespace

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
    // The art is drawn for a 35 x 26 key; a bigger key (on a phone) centres it.
    p.translate(width() > 35 ? (width() - 35) / 2.0 : 0.0, height() > 26 ? (height() - 26) / 2.0 : 0.0);
    drawGlyph(p, m_icon, ink, markColors(look().dark).missing);
}

QCursor iconCursor(IconKey::Icon icon) {
    // Where each drawing acts, in key space: the tip of the pencils and of the knife.
    QPointF hot(17.5, 13);
    if (icon == IconKey::Icon::Pencil || icon == IconKey::Icon::PitchCurve) hot = {11, 19};
    else if (icon == IconKey::Icon::Eraser) hot = {12.5, 18.5};
    else if (icon == IconKey::Icon::Knife) hot = {15.5, 23};

    constexpr int kSide = 32;
    const QPointF shift(-1.5, 2); // centres the drawings of the 35 x 26 key in the square
    const auto layer = [&](const QColor& ink) {
        QPixmap map(kSide * 2, kSide * 2);
        map.setDevicePixelRatio(2);
        map.fill(Qt::transparent);
        QPainter p(&map);
        p.setRenderHint(QPainter::Antialiasing);
        p.translate(shift);
        // The pitch line alone does not say where it draws: it goes beside a pencil.
        if (icon == IconKey::Icon::PitchCurve) {
            drawGlyph(p, IconKey::Icon::Pencil, ink, ink);
            p.translate(12, 11);
            p.scale(0.6, 0.6);
        }
        drawGlyph(p, icon, ink, ink);
        return map;
    };
    // A white rim keeps the cursor visible on dark and light grids.
    const QPixmap rim = layer(Qt::white);
    QPixmap cursor = layer(Qt::black);
    QPainter p(&cursor);
    p.setCompositionMode(QPainter::CompositionMode_DestinationOver);
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy)
            if (dx || dy) p.drawPixmap(QPointF(dx, dy), rim);
    p.end();
    const QPointF at = hot + shift;
    return QCursor(cursor, qRound(at.x()), qRound(at.y()));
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
    // A thin bar, not the full one: it is the last resort on a narrow window. Its look is in the app's style
    // sheet (AppStyle.cpp): a sheet of its own would restyle the whole toolbar for each widget put in it.
    scroll->setObjectName(QStringLiteral("thinHorizontalScroll"));
    return scroll;
}

QScrollArea* thinVerticalScroll(QWidget* content, QWidget* parent) {
    auto* scroll = new QScrollArea(parent);
    scroll->setWidget(content);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    // A thin bar: pages laid out for a fixed width would have their edge covered by a wide one. Its look is
    // in the app's style sheet (AppStyle.cpp), as for thinHorizontalScroll.
    scroll->setObjectName(QStringLiteral("thinVerticalScroll"));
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
    updateTabRows();
    // A page taller than the window scrolls: its height must not decide the window's.
    return m_pages->addWidget(thinVerticalScroll(page, m_pages));
}

void SidePanel::setCurrent(int index) {
    m_pages->setCurrentIndex(index);
    update();
}

int SidePanel::current() const { return m_pages->currentIndex(); }

void SidePanel::setBadge(int index, int count) {
    m_tabs[static_cast<size_t>(index)].badge = count;
    updateTabRows(); // a badge takes room in its tab
    update();
}

namespace {
QString badgeText(int count) { return count > 99 ? QStringLiteral("99+") : QString::number(count); }
double badgeWidth(int count) {
    return std::max(18.0, QFontMetricsF(uiFont(11, true)).horizontalAdvance(badgeText(count)) + 9.0);
}
constexpr double kBadgeGap = 4.0;
} // namespace

std::vector<QRectF> SidePanel::tabRects() const {
    const QFontMetricsF strong(uiFont(12, true));
    constexpr double kMargin = 6.0, kMinPad = 6.0;
    const double room = width() - 2 * kMargin;
    std::vector<double> widths; // what each tab holds: title and badge
    double total = 0.0;
    for (const Tab& tab : m_tabs) {
        double w = strong.horizontalAdvance(tab.title);
        if (tab.badge > 0) w += kBadgeGap + badgeWidth(tab.badge);
        widths.push_back(w);
        total += w + 2 * kMinPad;
    }
    // As many rows as the tabs need, with about the same number of tabs in each.
    const size_t count = widths.size();
    size_t rows = std::max<size_t>(1, static_cast<size_t>(std::ceil(total / std::max(1.0, room))));
    for (; rows < count; ++rows) {
        const size_t perRow = (count + rows - 1) / rows;
        bool fits = true;
        for (size_t first = 0; first < count; first += perRow) {
            double w = 0.0;
            for (size_t i = first; i < std::min(count, first + perRow); ++i) w += widths[i] + 2 * kMinPad;
            fits = fits && w <= room;
        }
        if (fits) break;
    }
    const size_t perRow = count ? (count + rows - 1) / std::max<size_t>(1, rows) : 1;
    std::vector<QRectF> out;
    for (size_t first = 0, row = 0; first < count; first += perRow, ++row) {
        const size_t last = std::min(count, first + perRow);
        double used = 0.0;
        for (size_t i = first; i < last; ++i) used += widths[i];
        const double pad = std::max(0.0, (room - used) / (2.0 * static_cast<double>(last - first)));
        double x = kMargin;
        for (size_t i = first; i < last; ++i) {
            out.emplace_back(x, static_cast<double>(row) * kTabHeight, widths[i] + 2 * pad, kTabHeight);
            x += widths[i] + 2 * pad;
        }
    }
    return out;
}

int SidePanel::barHeight() const {
    const auto rects = tabRects();
    return rects.empty() ? kTabHeight : static_cast<int>(rects.back().bottom());
}

void SidePanel::updateTabRows() {
    const int h = barHeight();
    if (layout()->contentsMargins().top() != h) layout()->setContentsMargins(1, h, 0, 0);
}

void SidePanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor page = look().window;
    const int bar = barHeight();
    p.fillRect(rect(), page);
    p.fillRect(0, 0, width(), bar, look().panel);
    const auto rects = tabRects();
    for (size_t i = 0; i < m_tabs.size(); ++i) {
        const QRectF& r = rects[i];
        const bool active = static_cast<int>(i) == current();
        if (active) {
            p.setPen(look().border);
            p.setBrush(page);
            p.drawRect(QRectF(r.left() + 0.5, r.top() + 2.5, r.width() - 1, r.height() - 3));
            p.fillRect(QRectF(r.left(), r.top() + 1, r.width(), 3), look().accent);
        }
        p.setFont(uiFont(12, active));
        p.setPen(look().ink);
        const int count = m_tabs[i].badge;
        const double bw = count > 0 ? badgeWidth(count) : 0.0;
        const double w = p.fontMetrics().horizontalAdvance(m_tabs[i].title);
        const double x = r.left() + (r.width() - w - (count > 0 ? kBadgeGap + bw : 0.0)) / 2.0;
        p.drawText(QPointF(x, r.top() + 23), m_tabs[i].title);
        if (count <= 0) continue;
        p.setFont(uiFont(11, true));
        const QRectF badge(x + w + kBadgeGap, r.top() + 11, bw, 16);
        p.setPen(Qt::NoPen);
        p.setBrush(markColors(look().dark).review);
        p.drawRoundedRect(badge, 8, 8);
        p.setPen(markColors(look().dark).sign);
        p.drawText(badge, Qt::AlignCenter, badgeText(count));
    }
    p.fillRect(QRect(0, 0, 1, height()), look().edge);
}

void SidePanel::mousePressEvent(QMouseEvent* event) {
    const auto rects = tabRects();
    for (size_t i = 0; i < rects.size(); ++i) {
        if (rects[i].contains(event->position())) setCurrent(static_cast<int>(i));
    }
}

void SidePanel::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    updateTabRows(); // wider: fewer rows may do
    update();
}

namespace {
/// Stacked, the handle shows a grip: a finger has no pointer that changes shape over it.
class SheetHandle final : public QSplitterHandle {
public:
    using QSplitterHandle::QSplitterHandle;

protected:
    void paintEvent(QPaintEvent* event) override {
        if (orientation() != Qt::Vertical) {
            QSplitterHandle::paintEvent(event);
            return;
        }
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        p.fillRect(rect(), look().panel);
        p.fillRect(0, 0, width(), 1, look().edge);
        p.setPen(Qt::NoPen);
        p.setBrush(look().border);
        p.drawRoundedRect(QRectF(width() / 2.0 - 20.0, height() / 2.0 - 2.0, 40.0, 4.0), 2.0, 2.0);
    }
};
} // namespace

SideSplitter::SideSplitter(QWidget* editor, SidePanel* side, QWidget* parent) : QSplitter(Qt::Horizontal, parent) {
    setChildrenCollapsible(false);
    setHandleWidth(5);
    setObjectName(QStringLiteral("sideSplitter")); // its transparent handle is in the app's style sheet
    addWidget(editor);
    addWidget(side);
    setStretchFactor(0, 1);
    setStretchFactor(1, 0);
    const QSettings settings("utau-rt", "utau-rt");
    m_share = std::clamp(settings.value("view/sidePanelShare", 0.26).toDouble(), 0.1, 0.6);
    m_stackedShare = std::clamp(settings.value("view/sidePanelShareStacked", 0.5).toDouble(), 0.25, 0.75);
    connect(this, &QSplitter::splitterMoved, this, [this]() {
        const int total = stacked() ? height() : width();
        if (m_applying || total <= 0) return;
        const double share = static_cast<double>(sizes().value(1)) / total;
        (stacked() ? m_stackedShare : m_share) = share;
        QSettings("utau-rt", "utau-rt").setValue(stacked() ? "view/sidePanelShareStacked" : "view/sidePanelShare", share);
    });
}

QSplitterHandle* SideSplitter::createHandle() { return new SheetHandle(orientation(), this); }

void SideSplitter::setStacked(bool on) {
    if (on == stacked()) return;
    setOrientation(on ? Qt::Vertical : Qt::Horizontal);
    setHandleWidth(on ? 22 : 5);
    applyShare();
}

void SideSplitter::resizeEvent(QResizeEvent* event) {
    QSplitter::resizeEvent(event);
    applyShare();
}

void SideSplitter::applyShare() {
    const int total = (stacked() ? height() : width()) - handleWidth();
    if (total <= 0 || count() < 2) return;
    int side = static_cast<int>(std::lround(total * (stacked() ? m_stackedShare : m_share)));
    if (!stacked()) {
        // At least the panel's minimum, and the editor keeps most of a small window.
        side = std::clamp(side, SidePanel::kMinWidth, std::max(SidePanel::kMinWidth, static_cast<int>(total * 0.6)));
    }
    m_applying = true;
    setSizes({total - side, side});
    m_applying = false;
}

} // namespace utau::ui
