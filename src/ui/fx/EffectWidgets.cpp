// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/fx/EffectWidgets.hpp"

#include "ui/app/AppStyle.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/PhoneMenu.hpp"

#include <QContextMenuEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QToolTip>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <complex>
#include <functional>
#include <numbers>

namespace utau::ui::fx {

namespace {
constexpr double kPi = std::numbers::pi;
constexpr double kStartDeg = 225.0, kSweepDeg = 270.0; // the knob's arc, from bottom-left to bottom-right

QColor withAlpha(QColor c, int a) {
    c.setAlpha(a);
    return c;
}

QColor blend(const QColor& a, const QColor& b, double t) {
    return QColor::fromRgbF(static_cast<float>(a.redF() + (b.redF() - a.redF()) * t), static_cast<float>(a.greenF() + (b.greenF() - a.greenF()) * t),
                            static_cast<float>(a.blueF() + (b.blueF() - a.blueF()) * t), static_cast<float>(a.alphaF() + (b.alphaF() - a.alphaF()) * t));
}
} // namespace

QColor effectColor(const std::string& kind) {
    if (kind == "reverb") return QColor(0x8B, 0x7C, 0xF6);
    if (kind == "delay") return QColor(0x2D, 0xC2, 0xB4);
    if (kind == "tune") return QColor(0xF2, 0x6D, 0xB0);
    if (kind == "eq31") return QColor(0xF5, 0xB0, 0x3C);
    if (kind == "comp") return QColor(0x4C, 0xC9, 0x6E);
    if (kind == "mbcomp") return QColor(0x9A, 0xD1, 0x3B);
    if (kind == "saturate") return QColor(0xF5, 0x7A, 0x3C);
    if (kind == "vinyl") return QColor(0xC9, 0x9A, 0x6B);
    if (kind == "widen") return QColor(0x3D, 0xA5, 0xF5);
    return QColor(0xE8, 0x60, 0x7A); // VST3
}

QString formatValue(double v, const audio::fx::ParamInfo& info) {
    if (!info.choices.empty()) {
        const int i = std::clamp(static_cast<int>(std::lround(v)), 0, static_cast<int>(info.choices.size()) - 1);
        return T(info.choices[static_cast<size_t>(i)].c_str());
    }
    const QString unit = QString::fromStdString(info.unit);
    if (unit == "Hz") return v >= 1000.0 ? QString::number(v / 1000.0, 'f', v >= 10000.0 ? 1 : 2) + " kHz" : QString::number(v, 'f', 0) + " Hz";
    if (unit == "ms") return v >= 1000.0 ? QString::number(v / 1000.0, 'f', 2) + " s" : QString::number(v, 'f', v < 10.0 ? 1 : 0) + " ms";
    if (unit == "s") return QString::number(v, 'f', v < 10.0 ? 2 : 1) + " s";
    if (unit == "dB") return (v > 0.05 ? "+" : "") + QString::number(v, 'f', 1) + " dB";
    if (unit == ":1") return QString::number(v, 'f', v < 10.0 ? 1 : 0) + ":1";
    if (unit == "%") return QString::number(v, 'f', 0) + "%";
    return QString::number(v, 'f', 2);
}

// ---- Knob -----------------------------------------------------------------------------------------

FxKnob::FxKnob(const audio::fx::ParamInfo& info, QColor accent, QWidget* parent)
    : QWidget(parent), m_info(info), m_accent(accent), m_value(info.def) {
    setProperty("utauOwnsDrag", true);
    setFocusPolicy(Qt::WheelFocus);
    setCursor(Qt::SizeVerCursor);
    setToolTip(T(info.name.c_str()) + "\n" + T("Drag up or down (Shift: finer); double-click: default"));
    setAccessibleName(T(info.name.c_str()));
    setAccessibleDescription(formatValue(m_value, m_info));
    setAttribute(Qt::WA_Hover);
}

double FxKnob::toPos(double v) const {
    v = std::clamp(v, m_info.min, m_info.max);
    if (m_info.logScale && m_info.min > 0.0) return std::log(v / m_info.min) / std::log(m_info.max / m_info.min);
    return (v - m_info.min) / (m_info.max - m_info.min);
}

double FxKnob::fromPos(double pos) const {
    pos = std::clamp(pos, 0.0, 1.0);
    if (m_info.logScale && m_info.min > 0.0) return m_info.min * std::pow(m_info.max / m_info.min, pos);
    return m_info.min + pos * (m_info.max - m_info.min);
}

void FxKnob::setValue(double v, bool notify) {
    v = std::clamp(v, m_info.min, m_info.max);
    if (v == m_value) return;
    m_value = v;
    setAccessibleDescription(formatValue(v, m_info));
    update();
    if (notify) emit valueChanged(v);
}

void FxKnob::setPos(double pos) {
    double v = fromPos(pos);
    // Steps that read well: whole percents and milliseconds, tenths of a dB.
    const QString unit = QString::fromStdString(m_info.unit);
    if (unit == "%") v = std::round(v);
    else if (unit == "dB") v = std::round(v * 10.0) / 10.0;
    else if (unit == "ms" && v >= 10.0) v = std::round(v);
    else if (unit == "Hz") v = v >= 1000.0 ? std::round(v / 10.0) * 10.0 : std::round(v);
    setValue(v, true);
}

void FxKnob::paintEvent(QPaintEvent*) {
    const Look& l = look();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double size = std::min(width() - 8.0, height() - 36.0);
    const QPointF c(width() / 2.0, 4.0 + size / 2.0);
    const double r = size / 2.0;
    const QRectF ring(c.x() - r + 3, c.y() - r + 3, 2 * r - 6, 2 * r - 6);

    // The track, then the value's arc: from the start, or from the middle for a value around zero.
    p.setPen(QPen(withAlpha(l.ink, l.dark ? 34 : 30), 4.0, Qt::SolidLine, Qt::RoundCap));
    p.drawArc(ring, static_cast<int>((90 - kStartDeg + 360) * 16) % (360 * 16), static_cast<int>(-kSweepDeg * 16));
    const bool bipolar = m_info.min < 0.0 && m_info.max > 0.0 && m_info.choices.empty();
    const double from = bipolar ? toPos(0.0) : 0.0;
    const double pos = toPos(m_value);
    if (std::abs(pos - from) > 1e-4) {
        p.setPen(QPen(m_hover || m_dragging ? m_accent.lighter(118) : m_accent, 4.0, Qt::SolidLine, Qt::RoundCap));
        p.drawArc(ring, static_cast<int>(std::lround((90 - kStartDeg - kSweepDeg * from) * 16)),
                  static_cast<int>(std::lround(-kSweepDeg * (pos - from) * 16)));
    }

    // The cap: a soft disc with a light from above, and the pointer.
    const double capR = r - 9.0;
    QRadialGradient cap(c.x(), c.y() - capR * 0.6, capR * 1.6);
    const QColor base = l.dark ? QColor(0x2A, 0x2F, 0x38) : QColor(0xF4, 0xF6, 0xF9);
    cap.setColorAt(0.0, base.lighter(l.dark ? 135 : 104));
    cap.setColorAt(1.0, base.darker(l.dark ? 120 : 108));
    p.setPen(QPen(withAlpha(Qt::black, l.dark ? 120 : 40), 1.0));
    p.setBrush(cap);
    p.drawEllipse(c, capR, capR);
    const double ang = (kStartDeg - kSweepDeg * pos) * kPi / 180.0;
    const QPointF dir(std::cos(ang), -std::sin(ang));
    p.setPen(QPen(m_hover || m_dragging ? m_accent.lighter(120) : l.ink, 2.4, Qt::SolidLine, Qt::RoundCap));
    p.drawLine(c + dir * (capR * 0.35), c + dir * (capR * 0.85));
    if (hasFocus()) {
        p.setPen(QPen(withAlpha(m_accent, 90), 1.0));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(c, r - 0.5, r - 0.5);
    }

    // Value (accent while it moves) and name.
    p.setFont(uiFont(11.5, true));
    p.setPen(m_dragging || m_hover ? m_accent.lighter(l.dark ? 120 : 90) : l.ink);
    const double textTop = c.y() + r + 1.0;
    p.drawText(QRectF(0, textTop, width(), 15), Qt::AlignHCenter | Qt::AlignVCenter, formatValue(m_value, m_info));
    p.setFont(uiFont(10.5));
    p.setPen(l.dim);
    p.drawText(QRectF(0, textTop + 15, width(), 15), Qt::AlignHCenter | Qt::AlignVCenter,
               fontMetrics().elidedText(T(m_info.name.c_str()), Qt::ElideRight, width()));
}

void FxKnob::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    m_dragging = true;
    m_dragPos = toPos(m_value);
    m_lastY = e->position().y();
    setFocus();
    update();
}

void FxKnob::mouseMoveEvent(QMouseEvent* e) {
    if (!m_dragging) return;
    const double dy = m_lastY - e->position().y();
    m_lastY = e->position().y();
    m_dragPos = std::clamp(m_dragPos + dy / ((e->modifiers() & Qt::ShiftModifier) ? 900.0 : 180.0), 0.0, 1.0);
    setPos(m_dragPos);
}

void FxKnob::mouseReleaseEvent(QMouseEvent*) {
    if (!m_dragging) return;
    m_dragging = false;
    update();
    emit editFinished();
}

void FxKnob::mouseDoubleClickEvent(QMouseEvent*) {
    setValue(m_info.def, true);
    emit editFinished();
}

void FxKnob::wheelEvent(QWheelEvent* e) {
    const double steps = e->angleDelta().y() / 120.0;
    setPos(toPos(m_value) + steps * ((e->modifiers() & Qt::ShiftModifier) ? 0.005 : 0.025));
    emit editFinished();
    e->accept();
}

void FxKnob::keyPressEvent(QKeyEvent* e) {
    const double step = (e->modifiers() & Qt::ShiftModifier) ? 0.005 : 0.025;
    if (e->key() == Qt::Key_Up || e->key() == Qt::Key_Right) {
        setPos(toPos(m_value) + step);
    } else if (e->key() == Qt::Key_Down || e->key() == Qt::Key_Left) {
        setPos(toPos(m_value) - step);
    } else {
        QWidget::keyPressEvent(e);
        return;
    }
    emit editFinished();
}

void FxKnob::enterEvent(QEnterEvent*) {
    m_hover = true;
    update();
}

void FxKnob::leaveEvent(QEvent*) {
    m_hover = false;
    update();
}

// ---- Choice ---------------------------------------------------------------------------------------

FxChoice::FxChoice(const audio::fx::ParamInfo& info, QColor accent, QWidget* parent)
    : QWidget(parent), m_info(info), m_accent(accent), m_index(static_cast<int>(std::lround(info.def))) {
    m_compact = info.choices.size() > 4;
    setCursor(Qt::PointingHandCursor);
    setToolTip(T(info.name.c_str()));
    setAccessibleName(T(info.name.c_str()));
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Fixed);
}

void FxChoice::setValue(int index) {
    m_index = std::clamp(index, 0, static_cast<int>(m_info.choices.size()) - 1);
    update();
}

QSize FxChoice::sizeHint() const {
    QFontMetrics fm(uiFont(11));
    int w = 0;
    if (m_compact) {
        for (const auto& c : m_info.choices) w = std::max(w, fm.horizontalAdvance(T(c.c_str())));
        w += 34;
    } else {
        for (const auto& c : m_info.choices) w += fm.horizontalAdvance(T(c.c_str())) + 20;
    }
    return {std::max(w, 60), 44};
}

QRectF FxChoice::segment(int i) const {
    const QRectF bar(0.5, 0.5, width() - 1.0, 24.0);
    if (m_compact) return bar;
    QFontMetrics fm(uiFont(11));
    double total = 0.0;
    std::vector<double> widths;
    for (const auto& c : m_info.choices) {
        widths.push_back(fm.horizontalAdvance(T(c.c_str())) + 20.0);
        total += widths.back();
    }
    double x = bar.left();
    for (int k = 0; k < i; ++k) x += widths[static_cast<size_t>(k)] / total * bar.width();
    return {x, bar.top(), widths[static_cast<size_t>(i)] / total * bar.width(), bar.height()};
}

void FxChoice::paintEvent(QPaintEvent*) {
    const Look& l = look();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF bar(0.5, 0.5, width() - 1.0, 24.0);
    p.setPen(QPen(withAlpha(l.ink, 40), 1.0));
    p.setBrush(withAlpha(l.ink, l.dark ? 14 : 10));
    p.drawRoundedRect(bar, 7, 7);
    p.setFont(uiFont(11, true));
    if (m_compact) {
        p.setPen(l.ink);
        p.drawText(bar.adjusted(10, 0, -18, 0), Qt::AlignVCenter | Qt::AlignLeft, T(m_info.choices[static_cast<size_t>(m_index)].c_str()));
        p.setPen(QPen(m_accent, 1.6, Qt::SolidLine, Qt::RoundCap));
        const QPointF a(bar.right() - 13, bar.center().y() - 2);
        p.drawLine(a, a + QPointF(4, 4));
        p.drawLine(a + QPointF(4, 4), a + QPointF(8, 0));
    } else {
        for (int i = 0; i < static_cast<int>(m_info.choices.size()); ++i) {
            const QRectF s = segment(i).adjusted(2, 2, -2, -2);
            if (i == m_index) {
                p.setPen(Qt::NoPen);
                p.setBrush(m_accent);
                p.drawRoundedRect(s, 5, 5);
                p.setPen(QColor(0x12, 0x14, 0x18));
            } else {
                p.setPen(l.dim);
            }
            p.drawText(s, Qt::AlignCenter, T(m_info.choices[static_cast<size_t>(i)].c_str()));
        }
    }
    p.setFont(uiFont(10.5));
    p.setPen(l.dim);
    p.drawText(QRectF(0, 26, width(), 16), Qt::AlignHCenter | Qt::AlignVCenter, T(m_info.name.c_str()));
}

void FxChoice::mousePressEvent(QMouseEvent* e) {
    if (m_compact) {
        QMenu menu(this);
        for (int i = 0; i < static_cast<int>(m_info.choices.size()); ++i) {
            QAction* a = menu.addAction(T(m_info.choices[static_cast<size_t>(i)].c_str()));
            a->setCheckable(true);
            a->setChecked(i == m_index);
            connect(a, &QAction::triggered, this, [this, i]() {
                setValue(i);
                emit valueChanged(i);
                emit editFinished();
            });
        }
        execMenu(menu, mapToGlobal(QPoint(0, 26)), this, T(m_info.name.c_str()));
        return;
    }
    for (int i = 0; i < static_cast<int>(m_info.choices.size()); ++i) {
        if (segment(i).contains(phoneUi() ? QPointF(e->position().x(), 12.0) : e->position()) && i != m_index) {
            setValue(i);
            emit valueChanged(i);
            emit editFinished();
        }
    }
}

void FxChoice::wheelEvent(QWheelEvent* e) {
    const int next = std::clamp(m_index + (e->angleDelta().y() < 0 ? 1 : -1), 0, static_cast<int>(m_info.choices.size()) - 1);
    if (next != m_index) {
        setValue(next);
        emit valueChanged(next);
        emit editFinished();
    }
    e->accept();
}

// ---- EQ graph -------------------------------------------------------------------------------------

EqGraph::EqGraph(QColor accent, QWidget* parent) : QWidget(parent), m_accent(accent) {
    setProperty("utauHoldMenu", true);
    setProperty("utauOwnsDrag", true);
    setAccessibleName(T("Equalizer curve"));
    setMouseTracking(true);
    setCursor(Qt::CrossCursor);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
}

void EqGraph::setGain(int band, double db) {
    if (band < 0 || band >= 31) return;
    m_gain[static_cast<size_t>(band)] = std::clamp(db, -12.0, 12.0);
    update();
}

QRectF EqGraph::plot() const { return QRectF(34, 10, width() - 44, height() - 34); }

double EqGraph::xOfFreq(double hz) const {
    const QRectF r = plot();
    return r.left() + std::log(hz / 16.0) / std::log(25000.0 / 16.0) * r.width();
}

double EqGraph::yOfDb(double db) const {
    const QRectF r = plot();
    return r.center().y() - db / 15.0 * (r.height() / 2.0);
}

int EqGraph::bandAt(double x) const {
    const auto& f = audio::fx::eq31Frequencies();
    int best = 0;
    double bestDist = 1e9;
    for (int k = 0; k < 31; ++k) {
        const double d = std::abs(xOfFreq(f[static_cast<size_t>(k)]) - x);
        if (d < bestDist) bestDist = d, best = k;
    }
    return best;
}

double EqGraph::responseDb(double hz) const {
    // |H(e^jw)| of each band's peaking biquad (RBJ, Q 4.32 at 44.1 kHz), multiplied.
    const double sr = 44100.0;
    const auto& f = audio::fx::eq31Frequencies();
    const std::complex<double> z = std::polar(1.0, -2.0 * kPi * hz / sr);
    const std::complex<double> z2 = z * z;
    double total = 0.0;
    for (int k = 0; k < 31; ++k) {
        const double g = m_gain[static_cast<size_t>(k)];
        if (std::abs(g) < 0.05 || f[static_cast<size_t>(k)] > sr * 0.45) continue;
        const double A = std::pow(10.0, g / 40.0), w = 2 * kPi * f[static_cast<size_t>(k)] / sr, alpha = std::sin(w) / (2 * 4.32), c = std::cos(w);
        const std::complex<double> num = (1 + alpha * A) + (-2 * c) * z + (1 - alpha * A) * z2;
        const std::complex<double> den = (1 + alpha / A) + (-2 * c) * z + (1 - alpha / A) * z2;
        total += 20.0 * std::log10(std::abs(num / den));
    }
    return total;
}

void EqGraph::paintEvent(QPaintEvent*) {
    const Look& l = look();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = plot();

    // Panel and grid.
    QLinearGradient bg(r.topLeft(), r.bottomLeft());
    const QColor base = l.dark ? QColor(0x16, 0x19, 0x1F) : QColor(0xFA, 0xFB, 0xFD);
    bg.setColorAt(0.0, base.lighter(l.dark ? 118 : 100));
    bg.setColorAt(1.0, base);
    p.setPen(QPen(withAlpha(l.ink, 30), 1.0));
    p.setBrush(bg);
    p.drawRoundedRect(r.adjusted(-6, -6, 6, 6), 10, 10);
    p.setFont(uiFont(9.5));
    for (int db : {-12, -6, 0, 6, 12}) {
        const double y = yOfDb(db);
        p.setPen(QPen(withAlpha(l.ink, db == 0 ? 60 : 22), 1.0, db == 0 ? Qt::SolidLine : Qt::DotLine));
        p.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
        p.setPen(l.dim);
        p.drawText(QRectF(0, y - 7, r.left() - 8, 14), Qt::AlignRight | Qt::AlignVCenter, (db > 0 ? "+" : "") + QString::number(db));
    }
    for (double hz : {100.0, 1000.0, 10000.0}) {
        const double x = xOfFreq(hz);
        p.setPen(QPen(withAlpha(l.ink, 22), 1.0));
        p.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
    }

    // One bar per band, from 0 dB to its gain.
    const auto& f = audio::fx::eq31Frequencies();
    const double barW = std::max(4.0, r.width() / 31.0 * 0.46);
    for (int k = 0; k < 31; ++k) {
        const double x = xOfFreq(f[static_cast<size_t>(k)]);
        const double g = m_gain[static_cast<size_t>(k)];
        const double y0 = yOfDb(0), y1 = yOfDb(g);
        const bool hot = k == m_hoverBand;
        QRectF bar(x - barW / 2, std::min(y0, y1), barW, std::max(1.5, std::abs(y1 - y0)));
        QLinearGradient grad(bar.topLeft(), bar.bottomLeft());
        const QColor c = hot ? m_accent.lighter(125) : m_accent;
        grad.setColorAt(g >= 0 ? 0.0 : 1.0, withAlpha(c, 230));
        grad.setColorAt(g >= 0 ? 1.0 : 0.0, withAlpha(c, 70));
        p.setPen(Qt::NoPen);
        p.setBrush(std::abs(g) < 0.05 ? QBrush(withAlpha(l.ink, hot ? 90 : 40)) : QBrush(grad));
        p.drawRoundedRect(bar, 2, 2);
        // The handle.
        p.setBrush(hot ? m_accent.lighter(130) : (std::abs(g) < 0.05 ? withAlpha(l.ink, 120) : m_accent));
        p.setPen(QPen(withAlpha(Qt::black, 80), 1.0));
        p.drawEllipse(QPointF(x, y1), hot ? 4.5 : 3.2, hot ? 4.5 : 3.2);
    }

    // The response of all the bands together: what is actually heard.
    QPainterPath curve, fill;
    const int steps = std::max(120, static_cast<int>(r.width() / 2));
    for (int i = 0; i <= steps; ++i) {
        const double hz = 16.0 * std::pow(25000.0 / 16.0, static_cast<double>(i) / steps);
        const QPointF pt(xOfFreq(hz), std::clamp(yOfDb(responseDb(hz)), r.top() - 4, r.bottom() + 4));
        if (i == 0) {
            curve.moveTo(pt);
            fill.moveTo(pt.x(), yOfDb(0));
            fill.lineTo(pt);
        } else {
            curve.lineTo(pt);
            fill.lineTo(pt);
        }
    }
    fill.lineTo(r.right(), yOfDb(0));
    fill.closeSubpath();
    p.setPen(Qt::NoPen);
    p.setBrush(withAlpha(m_accent, 34));
    p.drawPath(fill);
    p.setPen(QPen(blend(m_accent, l.ink, 0.25), 2.0));
    p.setBrush(Qt::NoBrush);
    p.drawPath(curve);

    // Frequencies below, and the band under the mouse.
    p.setFont(uiFont(9.5));
    int label = 0;
    for (int k = 0; k < 31; k += 3) {
        const double x = xOfFreq(f[static_cast<size_t>(k)]);
        const double hz = f[static_cast<size_t>(k)];
        if (r.width() < 280.0 && (++label % 2) == 0) continue; // no room for all of them
        const QString t = hz >= 1000 ? QString::number(hz / 1000.0, 'g', 3) + "k" : QString::number(hz, 'g', 3);
        p.setPen(l.dim);
        p.drawText(QRectF(x - 20, r.bottom() + 8, 40, 14), Qt::AlignCenter, t);
    }
    if (m_hoverBand >= 0) {
        const double hz = f[static_cast<size_t>(m_hoverBand)];
        const QString t = (hz >= 1000 ? QString::number(hz / 1000.0, 'g', 3) + " kHz" : QString::number(hz, 'g', 3) + " Hz") + "  " +
                          (m_gain[static_cast<size_t>(m_hoverBand)] > 0.05 ? "+" : "") + QString::number(m_gain[static_cast<size_t>(m_hoverBand)], 'f', 1) + " dB";
        p.setFont(uiFont(11, true));
        const double tw = QFontMetrics(p.font()).horizontalAdvance(t) + 16;
        const double x = std::clamp(xOfFreq(hz) - tw / 2, r.left(), r.right() - tw);
        const QRectF box(x, r.top() + 2, tw, 20);
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(l.dark ? QColor(0, 0, 0) : QColor(255, 255, 255), 200));
        p.drawRoundedRect(box, 6, 6);
        p.setPen(m_accent.darker(l.dark ? 100 : 130));
        p.drawText(box, Qt::AlignCenter, t);
    }
}

void EqGraph::paintAt(const QPointF& pos) {
    const int band = bandAt(pos.x());
    const QRectF r = plot();
    double db = (r.center().y() - pos.y()) / (r.height() / 2.0) * 15.0;
    db = std::clamp(std::round(db * 2.0) / 2.0, -12.0, 12.0);
    if (std::abs(db) < 0.5) db = 0.0; // a little pull to flat
    // Fill the bands between this point and the last one, so a fast stroke leaves no gaps.
    const int from = m_lastBand < 0 ? band : m_lastBand;
    const double fromDb = m_lastBand < 0 ? db : m_gain[static_cast<size_t>(from)];
    const int lo = std::min(from, band), hi = std::max(from, band);
    for (int k = lo; k <= hi; ++k) {
        const double t = hi == lo ? 1.0 : static_cast<double>(k - from) / (band - from);
        const double v = std::round((fromDb + (db - fromDb) * t) * 2.0) / 2.0;
        if (m_gain[static_cast<size_t>(k)] != v) {
            m_gain[static_cast<size_t>(k)] = v;
            emit gainChanged(k, v);
        }
    }
    m_lastBand = band;
    m_hoverBand = band;
    update();
}

void EqGraph::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) return;
    m_gainBefore = m_gain;
    m_drawing = true;
    m_lastBand = -1;
    paintAt(e->position());
}

void EqGraph::mouseMoveEvent(QMouseEvent* e) {
    if (m_drawing) {
        paintAt(e->position());
        return;
    }
    const int band = plot().adjusted(-8, -8, 8, 8).contains(e->position()) ? bandAt(e->position().x()) : -1;
    if (band != m_hoverBand) {
        m_hoverBand = band;
        update();
    }
}

void EqGraph::mouseReleaseEvent(QMouseEvent*) {
    if (!m_drawing) return;
    m_drawing = false;
    m_lastBand = -1;
    emit editFinished();
}

void EqGraph::mouseDoubleClickEvent(QMouseEvent* e) {
    const int band = bandAt(e->position().x());
    m_gain[static_cast<size_t>(band)] = 0.0;
    emit gainChanged(band, 0.0);
    emit editFinished();
    update();
}

void EqGraph::contextMenuEvent(QContextMenuEvent* e) {
    if (m_drawing) {
        m_drawing = false;
        m_lastBand = -1;
        for (int k = 0; k < 31; ++k) {
            const double before = m_gainBefore[static_cast<size_t>(k)];
            if (m_gain[static_cast<size_t>(k)] == before) continue;
            m_gain[static_cast<size_t>(k)] = before;
            emit gainChanged(k, before);
        }
        update();
    }
    QMenu menu(this);
    const auto setAll = [this](const std::function<double(int)>& f) {
        for (int k = 0; k < 31; ++k) {
            m_gain[static_cast<size_t>(k)] = f(k);
            emit gainChanged(k, m_gain[static_cast<size_t>(k)]);
        }
        emit editFinished();
        update();
    };
    menu.addAction(T("Flat"), this, [setAll]() { setAll([](int) { return 0.0; }); });
    menu.addSeparator();
    // Starting points for a voice.
    menu.addAction(T("Vocal Presence"), this, [setAll]() {
        setAll([](int k) {
            static const double v[31] = {-6, -5, -4, -3, -2, -1, -0.5, 0, 0, 0, -0.5, -1, -1.5, -1, 0, 0, 0, 0.5, 1, 1.5, 2.5, 3, 3, 2.5, 2, 1.5, 1.5, 2, 2, 1.5, 1};
            return v[k];
        });
    });
    menu.addAction(T("Warm"), this, [setAll]() {
        setAll([](int k) {
            static const double v[31] = {-3, -2, 0, 1, 2, 2.5, 3, 3, 2.5, 2, 1.5, 1, 0.5, 0, 0, 0, 0, -0.5, -1, -1, -1.5, -1.5, -2, -2, -2.5, -3, -3, -3.5, -4, -4, -4};
            return v[k];
        });
    });
    menu.addAction(T("Air"), this, [setAll]() {
        setAll([](int k) { return k >= 22 ? std::min(4.5, (k - 21) * 0.75) : (k < 4 ? -2.0 : 0.0); });
    });
    menu.addAction(T("Telephone"), this, [setAll]() {
        setAll([](int k) { return k < 10 ? -12.0 : (k > 24 ? -12.0 : (k >= 15 && k <= 21 ? 4.0 : 0.0)); });
    });
    execMenu(menu, e->globalPos(), this, T("Starting points"));
}

void EqGraph::leaveEvent(QEvent*) {
    if (!m_drawing) {
        m_hoverBand = -1;
        update();
    }
}

// ---- Meter ----------------------------------------------------------------------------------------

FxMeter::FxMeter(Kind kind, QString label, QColor accent, QWidget* parent)
    : QWidget(parent), m_kind(kind), m_label(std::move(label)), m_accent(accent) {
    setAccessibleName(m_label);
    setSizePolicy(kind == Kind::Cents ? QSizePolicy::Preferred : QSizePolicy::Fixed, QSizePolicy::Expanding);
    setMinimumWidth(kind == Kind::Cents ? 110 : std::max(22, QFontMetrics(uiFont(9.5)).horizontalAdvance(m_label) + 4)); // "Entrada"
    setMinimumHeight(kind == Kind::Cents ? 44 : 90);
}

void FxMeter::setValue(float v) {
    m_value = v;
    // Quick up, slow down; a peak that holds for a moment.
    if (m_kind == Kind::Cents) m_shown += (v - m_shown) * 0.35f;
    else m_shown = v > m_shown ? v : m_shown + (v - m_shown) * 0.18f;
    if (v >= m_peak) {
        m_peak = v;
        m_peakHold = 30;
    } else if (--m_peakHold <= 0) {
        m_peak += (v - m_peak) * 0.08f;
    }
    update();
}

void FxMeter::paintEvent(QPaintEvent*) {
    const Look& l = look();
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor well = withAlpha(l.ink, l.dark ? 18 : 14);
    p.setFont(uiFont(9.5));
    if (m_kind == Kind::Cents) {
        // A needle around the centre: how far the pitch is being moved.
        const QRectF bar(4, 6, width() - 8, 12);
        p.setPen(Qt::NoPen);
        p.setBrush(well);
        p.drawRoundedRect(bar, 6, 6);
        const double cx = bar.center().x();
        const double x = cx + std::clamp(static_cast<double>(m_shown) / 50.0, -1.0, 1.0) * (bar.width() / 2 - 6);
        p.setBrush(withAlpha(m_accent, 70));
        p.drawRoundedRect(QRectF(std::min(cx, x), bar.top() + 2, std::abs(x - cx), bar.height() - 4), 4, 4);
        p.setBrush(m_accent);
        p.drawEllipse(QPointF(x, bar.center().y()), 5, 5);
        p.setPen(QPen(withAlpha(l.ink, 80), 1.0));
        p.drawLine(QPointF(cx, bar.top() - 2), QPointF(cx, bar.bottom() + 2));
        p.setPen(l.dim);
        p.drawText(QRectF(0, bar.bottom() + 4, width(), 16), Qt::AlignCenter,
                   m_label + "  " + (m_shown > 0.5f ? "+" : "") + QString::number(m_shown, 'f', 0) + " ct");
        return;
    }
    const QRectF bar(5, 4, width() - 10, height() - 24);
    p.setPen(Qt::NoPen);
    p.setBrush(well);
    p.drawRoundedRect(bar, 4, 4);
    if (m_kind == Kind::Level) {
        const auto toPos = [](float lin) { return std::clamp((20.0f * std::log10(std::max(lin, 1e-5f)) + 48.0f) / 54.0f, 0.0f, 1.0f); };
        const double pos = toPos(m_shown);
        QLinearGradient g(bar.bottomLeft(), bar.topLeft());
        g.setColorAt(0.0, QColor(0x3F, 0xC6, 0x7A));
        g.setColorAt(0.72, QColor(0xE8, 0xD2, 0x4A));
        g.setColorAt(0.9, QColor(0xF0, 0x6A, 0x4A));
        p.setBrush(g);
        const QRectF lit(bar.left(), bar.bottom() - bar.height() * pos, bar.width(), bar.height() * pos);
        p.drawRoundedRect(lit, 4, 4);
        const double peakY = bar.bottom() - bar.height() * toPos(m_peak);
        p.setBrush(m_peak > 0.98f ? QColor(0xF0, 0x4A, 0x4A) : withAlpha(l.ink, 160));
        p.drawRect(QRectF(bar.left(), peakY - 1, bar.width(), 2));
    } else {
        const double pos = std::clamp(m_shown / 24.0f, 0.0f, 1.0f); // 0..24 dB, from the top
        p.setBrush(m_accent);
        p.drawRoundedRect(QRectF(bar.left(), bar.top(), bar.width(), bar.height() * pos), 4, 4);
    }
    p.setPen(l.dim);
    p.drawText(QRectF(0, height() - 18, width(), 16), Qt::AlignCenter, m_label);
}

} // namespace utau::ui::fx
