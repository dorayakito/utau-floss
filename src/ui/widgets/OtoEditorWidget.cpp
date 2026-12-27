// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/OtoEditorWidget.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/FlowLayout.hpp"

#include "audio/analysis/FrqAnalysis.hpp"

#include <QBoxLayout>
#include <QComboBox>
#include <QResizeEvent>
#include <QCoreApplication>
#include <QDoubleSpinBox>
#include <QEnterEvent>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMouseEvent>
#include <QPainter>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <utility>
#include <cmath>
#include <thread>
#include <vector>

namespace utau::ui {

class OtoWaveformWidget : public QWidget {
    Q_OBJECT

public:
    explicit OtoWaveformWidget(QWidget* parent = nullptr) : QWidget(parent) {
        setMinimumHeight(140);
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
    }

    void setData(const core::OtoEntry& entry, std::shared_ptr<const core::WavData> wav) {
        const bool sameWav = wav == m_wav;
        m_entry = entry;
        m_wav = std::move(wav);
        if (!sameWav) {
            m_zoom = 1.0;
            m_scrollRatio = 0.0;
        }
        update();
    }
    /// Only the markers moved: the view stays where it is.
    void setEntryOnly(const core::OtoEntry& entry) {
        m_entry = entry;
        update();
    }

    // --- The .frq table over the waveform ---------------------------------------------------
    void setFrq(const core::FrqData* frq) {
        m_frq = frq ? *frq : core::FrqData{};
        m_hasFrq = frq != nullptr && !frq->f0.empty();
        m_frqHistory.clear();
        m_frqRedo.clear();
        m_frqDirty = false;
        fitFrqRange();
        update();
    }
    bool hasFrq() const { return m_hasFrq; }
    const core::FrqData& frq() const { return m_frq; }
    bool frqDirty() const { return m_frqDirty; }
    void markFrqSaved() { m_frqDirty = false; }
    bool canUndoFrq() const { return !m_frqHistory.empty(); }
    bool canRedoFrq() const { return !m_frqRedo.empty(); }
    void setShowFrq(bool on) {
        m_showFrq = on;
        update();
    }
    void setEditFrq(bool on) {
        m_editFrq = on && m_hasFrq;
        setCursor(m_editFrq ? Qt::CrossCursor : Qt::ArrowCursor);
        update();
    }
    bool editingFrq() const { return m_editFrq; }
    void undoFrq() { stepFrq(m_frqHistory, m_frqRedo); }
    void redoFrq() { stepFrq(m_frqRedo, m_frqHistory); }
    /// Goes to the last table of `from`; the one shown now goes to `to`.
    void stepFrq(std::vector<std::vector<double>>& from, std::vector<std::vector<double>>& to) {
        if (from.empty() || m_drawing) return;
        to.push_back(std::exchange(m_frq.f0, std::move(from.back())));
        from.pop_back();
        m_frqDirty = true;
        update();
        emit frqChanged();
    }
    /// A table made anew (by an F0 estimator): it can be undone like a stroke while the frames line up.
    void replaceFrq(const core::FrqData& frq) {
        if (m_hasFrq && m_frq.f0.size() == frq.f0.size() && m_frq.samplesPerFrq == frq.samplesPerFrq) {
            keepFrq(m_frq.f0);
            m_frq.f0 = frq.f0;
            m_frq.amp = frq.amp;
            m_frq.averageF0 = frq.averageF0;
        } else {
            m_frqHistory.clear();
            m_frqRedo.clear();
            m_frq = frq;
        }
        m_hasFrq = !m_frq.f0.empty();
        m_frqDirty = true;
        fitFrqRange();
        update();
        emit frqChanged();
    }
    /// Octave jumps and lone spikes, the usual mistakes of a pitch tracker, put back on the line
    /// of their neighbours. Returns how many frames changed.
    int fixFrqJumps() {
        if (!m_hasFrq) return 0;
        std::vector<double>& f0 = m_frq.f0;
        const std::vector<double> before = f0;
        int changed = 0;
        for (size_t i = 0; i < f0.size(); ++i) {
            if (before[i] <= 0.0) continue;
            std::vector<double> around;
            for (size_t k = i >= 6 ? i - 6 : 0; k < std::min(f0.size(), i + 7); ++k) {
                if (k != i && before[k] > 0.0) around.push_back(std::log2(before[k]));
            }
            if (around.size() < 4) continue;
            std::nth_element(around.begin(), around.begin() + static_cast<long>(around.size() / 2), around.end());
            const double median = around[around.size() / 2];
            double v = std::log2(before[i]);
            const double diff = v - median;
            if (std::abs(diff) > 0.75) v -= std::round(diff); // a whole octave off
            if (std::abs(v - median) > 3.0 / 12.0) v = median; // a spike of more than 3 semitones
            if (std::abs(v - std::log2(before[i])) > 1e-9) {
                if (changed == 0) keepFrq(before);
                f0[i] = std::exp2(v);
                ++changed;
            }
        }
        if (changed > 0) {
            m_frqDirty = true;
            update();
            emit frqChanged();
        }
        return changed;
    }

signals:
    void entryDragged(const core::OtoEntry& updated);
    void auditionRequested();
    void frqChanged(); ///< Drawn or fixed: not saved yet

protected:
    void paintEvent(QPaintEvent* /*event*/) override {
        QPainter p(this);
        p.fillRect(rect(), QColor(24, 28, 34));

        if (!m_wav || m_wav->samples.empty()) {
            p.setPen(QColor(160, 170, 182));
            p.drawText(rect(), Qt::AlignCenter, T("Select an oto.ini entry with a valid WAV to inspect."));
            return;
        }

        const double totalMs = totalDurationMs();
        if (totalMs <= 0.0) return;

        const int offsetX = std::clamp(msToX(m_entry.offsetMs), 0, width());
        const int consonantX = std::clamp(msToX(m_entry.offsetMs + m_entry.consonantMs), offsetX, width());
        const int cutoffX = std::clamp(msToX(cutoffAbsMs(totalMs)), consonantX, width());

        p.fillRect(0, 0, offsetX, height(), QColor(80, 110, 150, 90));
        p.fillRect(offsetX, 0, consonantX - offsetX, height(), QColor(210, 90, 140, 75));
        p.fillRect(cutoffX, 0, width() - cutoffX, height(), QColor(80, 110, 150, 90));

        // Waveform rendered within visible [viewStartMs .. viewEndMs]
        const double viewStartMs = m_scrollRatio * totalMs;
        const double viewSpanMs = totalMs / m_zoom;
        const double sr = static_cast<double>(m_wav->sampleRate);
        const size_t totalSamples = m_wav->samples.size();
        const int midY = height() / 2;

        p.setPen(QColor(120, 210, 235));
        for (int x = 0; x < width(); ++x) {
            const double ms0 = viewStartMs + (static_cast<double>(x) / std::max(1, width())) * viewSpanMs;
            const double ms1 = viewStartMs + (static_cast<double>(x + 1) / std::max(1, width())) * viewSpanMs;
            const size_t s0 = std::min(totalSamples - 1, static_cast<size_t>(std::max(0.0, ms0 * sr / 1000.0)));
            const size_t s1 = std::min(totalSamples, std::max(s0 + 1, static_cast<size_t>(std::max(0.0, ms1 * sr / 1000.0))));
            float minV = 0.0f, maxV = 0.0f;
            for (size_t i = s0; i < s1; ++i) {
                minV = std::min(minV, m_wav->samples[i]);
                maxV = std::max(maxV, m_wav->samples[i]);
            }
            const int yTop = midY - static_cast<int>(maxV * (height() * 0.45));
            const int yBot = midY - static_cast<int>(minV * (height() * 0.45));
            p.drawLine(x, yTop, x, yBot);
        }

        if (m_showFrq && m_hasFrq) drawFrq(p);

        const int preX = msToX(m_entry.offsetMs + m_entry.preutteranceMs);
        const int ovlX = msToX(m_entry.offsetMs + m_entry.overlapMs);

        auto drawMarkerLine = [&](int x, const QColor& col, const char* label, int labelY) {
            if (x < -2 || x > width() + 2) return;
            p.setPen(QPen(col, 2));
            p.drawLine(x, 0, x, height());
            p.setPen(col);
            p.drawText(x + 3, labelY, label);
        };

        drawMarkerLine(offsetX, QColor(110, 165, 230), "Off(Q)", 14);
        drawMarkerLine(consonantX, QColor(220, 120, 175), "Con(W)", 28);
        drawMarkerLine(ovlX, QColor(80, 220, 120), "Ovl(E)", 42);
        drawMarkerLine(preX, QColor(235, 80, 80), "Pre(R)", 56);
        drawMarkerLine(cutoffX, QColor(110, 165, 230), "Cut(T)", 70);

        if (m_hovering) {
            p.setPen(QPen(QColor(255, 255, 255, 130), 1, Qt::DashLine));
            p.drawLine(m_hoverX, 0, m_hoverX, height());

            const double hoverMs = std::clamp(xToMs(m_hoverX), 0.0, totalMs);
            QString hud = m_editFrq ? T("%1 ms  |  %2 Hz  |  Drag: draw the pitch  Right drag: unvoiced  Ctrl+Z: undo")
                                          .arg(hoverMs, 0, 'f', 1)
                                          .arg(yToHz(m_hoverY), 0, 'f', 1)
                                    : T("%1 ms  |  Q:Offset  W:Consonant  E:Overlap  R:Preutterance  T:Cutoff  |  Space:Audition")
                                          .arg(hoverMs, 0, 'f', 1);
            p.fillRect(6, height() - 22, std::min(width() - 12, 590), 18, QColor(16, 20, 26, 200));
            p.setPen(QColor(230, 236, 244));
            p.drawText(10, height() - 9, hud);
        }
    }

    void enterEvent(QEnterEvent* /*event*/) override {
        m_hovering = true;
        setFocus(Qt::MouseFocusReason);
        update();
    }

    void leaveEvent(QEvent* /*event*/) override {
        m_hovering = false;
        update();
    }

    void mousePressEvent(QMouseEvent* event) override {
        setFocus(Qt::MouseFocusReason);
        if (!m_wav || m_wav->samples.empty()) return;
        if (m_editFrq && (event->button() == Qt::LeftButton || event->button() == Qt::RightButton)) {
            keepFrq(m_frq.f0);
            m_drawing = true;
            m_drawUnvoiced = event->button() == Qt::RightButton;
            m_lastDraw = event->position();
            drawFrqSegment(m_lastDraw, m_lastDraw);
            return;
        }
        if (event->button() != Qt::LeftButton) return;
        m_dragTarget = hitTestMarker(event->pos().x());
    }

    void mouseMoveEvent(QMouseEvent* event) override {
        m_hoverX = event->pos().x();
        m_hoverY = event->pos().y();
        m_hovering = true;
        if (!m_wav || m_wav->samples.empty()) return;
        if (m_drawing) {
            drawFrqSegment(m_lastDraw, event->position());
            m_lastDraw = event->position();
            return;
        }
        if (m_editFrq) {
            update();
            return;
        }

        if (m_heldKey != 0) {
            applyMarkerAtMs(markerOfKey(m_heldKey), xToMs(m_hoverX));
            return;
        }
        if (m_dragTarget == Marker::None) {
            setCursor(hitTestMarker(m_hoverX) != Marker::None ? Qt::SizeHorCursor : Qt::CrossCursor);
            update();
            return;
        }

        applyMarkerAtMs(m_dragTarget, xToMs(m_hoverX));
    }

    void mouseReleaseEvent(QMouseEvent* /*event*/) override {
        if (m_drawing) {
            m_drawing = false;
            emit frqChanged();
            return;
        }
        m_dragTarget = Marker::None;
        setCursor(Qt::CrossCursor);
    }

    void wheelEvent(QWheelEvent* event) override {
        if (!m_wav || m_wav->samples.empty()) return;
        const int delta = event->angleDelta().y();
        if (delta == 0) return;

        if (event->modifiers() & Qt::ControlModifier) {
            const double anchorMs = xToMs(static_cast<int>(event->position().x()));
            const double factor = (delta > 0) ? 1.25 : (1.0 / 1.25);
            m_zoom = std::clamp(m_zoom * factor, 1.0, 24.0);
            const double totalMs = totalDurationMs();
            const double newSpan = totalMs / m_zoom;
            const double frac = event->position().x() / std::max(1.0, static_cast<double>(width()));
            const double newStart = std::clamp(anchorMs - frac * newSpan, 0.0, std::max(0.0, totalMs - newSpan));
            m_scrollRatio = (totalMs > 0.0) ? (newStart / totalMs) : 0.0;
        } else if (m_zoom > 1.0) {
            const double step = (delta > 0 ? -0.08 : 0.08) / m_zoom;
            const double maxScroll = 1.0 - (1.0 / m_zoom);
            m_scrollRatio = std::clamp(m_scrollRatio + step, 0.0, maxScroll);
        }
        update();
    }

    void keyPressEvent(QKeyEvent* event) override {
        if (!m_hovering || !m_wav || m_wav->samples.empty()) {
            QWidget::keyPressEvent(event);
            return;
        }

        if (event->key() == Qt::Key_Space) {
            emit auditionRequested();
            return;
        }
        if (event->matches(QKeySequence::Undo) && m_editFrq) {
            undoFrq();
            return;
        }
        if (event->matches(QKeySequence::Redo) && m_editFrq) {
            redoFrq();
            return;
        }
        const Marker marker = markerOfKey(event->key());
        if (marker == Marker::None || event->modifiers() != Qt::NoModifier) {
            QWidget::keyPressEvent(event);
            return;
        }
        if (event->isAutoRepeat()) return;
        // The marker comes to the mouse, and goes with it while the key is held.
        m_heldKey = event->key();
        applyMarkerAtMs(marker, xToMs(m_hoverX));
    }

    void keyReleaseEvent(QKeyEvent* event) override {
        if (event->key() == m_heldKey && !event->isAutoRepeat()) m_heldKey = 0;
        QWidget::keyReleaseEvent(event);
    }

    void focusOutEvent(QFocusEvent* event) override {
        m_heldKey = 0; // the release would go to another widget
        QWidget::focusOutEvent(event);
    }

private:
    enum class Marker { None, Offset, Overlap, Preutterance, Consonant, Cutoff };

    double frameMs(size_t frame) const {
        return (static_cast<double>(frame) + 0.5) * m_frq.samplesPerFrq * 1000.0 / std::max(1, m_wav->sampleRate);
    }
    /// The pitch scale: from a little below the lowest voiced frame to a little above the highest,
    /// in octaves, so that a semitone is the same height everywhere. Kept while drawing.
    void fitFrqRange() {
        double lo = 1e9, hi = 0.0;
        for (double f : m_frq.f0) {
            if (f <= 30.0 || f > 2000.0) continue;
            lo = std::min(lo, f);
            hi = std::max(hi, f);
        }
        if (hi <= 0.0) lo = 100.0, hi = 400.0;
        const double mid = std::sqrt(lo * hi);
        const double span = std::max(1.0, std::log2(hi / lo) + 0.5); // at least an octave
        m_frqLow = mid / std::exp2(span / 2.0);
        m_frqHigh = mid * std::exp2(span / 2.0);
    }
    double hzToY(double hz) const {
        const double t = std::log2(hz / m_frqLow) / std::log2(m_frqHigh / m_frqLow);
        return height() - 26.0 - t * (height() - 40.0);
    }
    double yToHz(double y) const {
        const double t = (height() - 26.0 - y) / std::max(1.0, height() - 40.0);
        return m_frqLow * std::exp2(t * std::log2(m_frqHigh / m_frqLow));
    }
    void drawFrq(QPainter& p) {
        p.save();
        p.setRenderHint(QPainter::Antialiasing, true);
        // The average pitch the file says, as a faint line.
        if (m_frq.averageF0 > 0.0) {
            p.setPen(QPen(QColor(255, 210, 90, 90), 1, Qt::DashLine));
            const double y = hzToY(m_frq.averageF0);
            p.drawLine(QPointF(0, y), QPointF(width(), y));
        }
        const QColor line = m_editFrq ? QColor(255, 196, 70) : QColor(255, 196, 70, 200);
        QPolygonF run;
        const auto flush = [&]() {
            if (run.size() > 1) p.drawPolyline(run);
            run.clear();
        };
        p.setPen(QPen(line, m_editFrq ? 2.0 : 1.5));
        const double pxPerFrame = msToX(frameMs(1)) - msToX(frameMs(0));
        std::vector<QPointF> dots;
        for (size_t i = 0; i < m_frq.f0.size(); ++i) {
            const double x = msToX(frameMs(i));
            if (x < -4 || x > width() + 4) {
                flush();
                continue;
            }
            if (m_frq.f0[i] <= 0.0) {
                flush();
                continue;
            }
            const QPointF pt(x, hzToY(m_frq.f0[i]));
            run << pt;
            if (pxPerFrame >= 5.0) dots.push_back(pt);
        }
        flush();
        // Zoomed in, each frame is a point that can be seen and drawn over.
        p.setPen(Qt::NoPen);
        p.setBrush(line);
        for (const QPointF& d : dots) p.drawEllipse(d, 2.2, 2.2);
        p.setPen(QColor(255, 210, 120, 170));
        p.drawText(QPointF(width() - 120, 14), QStringLiteral("FRQ %1–%2 Hz").arg(m_frqLow, 0, 'f', 0).arg(m_frqHigh, 0, 'f', 0));
        p.restore();
    }
    /// Sets the frames between two mouse positions to the pitch under the line that joins them.
    void drawFrqSegment(QPointF a, QPointF b) {
        if (!m_hasFrq || m_frq.f0.empty()) return;
        if (a.x() > b.x()) std::swap(a, b);
        const double msA = xToMs(static_cast<int>(a.x())), msB = xToMs(static_cast<int>(b.x()));
        const double frameLenMs = m_frq.samplesPerFrq * 1000.0 / std::max(1, m_wav->sampleRate);
        const long first = std::max(0L, static_cast<long>(std::floor(msA / frameLenMs - 0.5)));
        const long last = std::min(static_cast<long>(m_frq.f0.size()) - 1, static_cast<long>(std::ceil(msB / frameLenMs - 0.5)));
        for (long i = first; i <= last; ++i) {
            if (m_drawUnvoiced) {
                m_frq.f0[static_cast<size_t>(i)] = 0.0;
                continue;
            }
            const double x = msToX(frameMs(static_cast<size_t>(i)));
            const double t = b.x() > a.x() ? std::clamp((x - a.x()) / (b.x() - a.x()), 0.0, 1.0) : 0.0;
            m_frq.f0[static_cast<size_t>(i)] = std::clamp(yToHz(a.y() + (b.y() - a.y()) * t), 20.0, 3000.0);
        }
        m_frqDirty = true;
        update();
    }

    static Marker markerOfKey(int key) {
        switch (key) {
        case Qt::Key_Q: return Marker::Offset;
        case Qt::Key_W: return Marker::Consonant;
        case Qt::Key_E: return Marker::Overlap;
        case Qt::Key_R: return Marker::Preutterance;
        case Qt::Key_T: return Marker::Cutoff;
        default: return Marker::None;
        }
    }

    void applyMarkerAtMs(Marker target, double rawMs) {
        const double totalMs = totalDurationMs();
        const double ms = std::clamp(rawMs, 0.0, totalMs);
        switch (target) {
        case Marker::Offset:
            m_entry.offsetMs = ms;
            break;
        case Marker::Consonant:
            m_entry.consonantMs = std::max(0.0, ms - m_entry.offsetMs);
            break;
        case Marker::Overlap:
            m_entry.overlapMs = ms - m_entry.offsetMs;
            break;
        case Marker::Preutterance:
            m_entry.preutteranceMs = std::max(0.0, ms - m_entry.offsetMs);
            break;
        case Marker::Cutoff:
            if (m_entry.cutoffMs < 0.0) {
                m_entry.cutoffMs = -std::max(1.0, ms - m_entry.offsetMs);
            } else {
                m_entry.cutoffMs = std::max(0.0, totalMs - ms);
            }
            break;
        case Marker::None:
            return;
        }
        update();
        emit entryDragged(m_entry);
    }

    double totalDurationMs() const {
        if (!m_wav || m_wav->sampleRate <= 0) return 0.0;
        return (static_cast<double>(m_wav->samples.size()) / m_wav->sampleRate) * 1000.0;
    }

    double cutoffAbsMs(double totalMs) const {
        if (m_entry.cutoffMs < 0.0) return m_entry.offsetMs - m_entry.cutoffMs;
        if (m_entry.cutoffMs > 0.0) return totalMs - m_entry.cutoffMs;
        return totalMs;
    }

    int msToX(double ms) const {
        const double totalMs = totalDurationMs();
        if (totalMs <= 0.0) return 0;
        const double viewStartMs = m_scrollRatio * totalMs;
        const double viewSpanMs = totalMs / m_zoom;
        return static_cast<int>(std::round(((ms - viewStartMs) / viewSpanMs) * width()));
    }

    double xToMs(int x) const {
        const double totalMs = totalDurationMs();
        if (width() <= 0 || totalMs <= 0.0) return 0.0;
        const double viewStartMs = m_scrollRatio * totalMs;
        const double viewSpanMs = totalMs / m_zoom;
        return viewStartMs + (static_cast<double>(x) / width()) * viewSpanMs;
    }

    Marker hitTestMarker(int x) const {
        const double totalMs = totalDurationMs();
        if (totalMs <= 0.0) return Marker::None;
        const std::pair<Marker, int> markers[] = {
            {Marker::Preutterance, msToX(m_entry.offsetMs + m_entry.preutteranceMs)},
            {Marker::Overlap, msToX(m_entry.offsetMs + m_entry.overlapMs)},
            {Marker::Consonant, msToX(m_entry.offsetMs + m_entry.consonantMs)},
            {Marker::Offset, msToX(m_entry.offsetMs)},
            {Marker::Cutoff, msToX(cutoffAbsMs(totalMs))}
        };
        for (const auto& [m, mx] : markers) {
            if (std::abs(x - mx) <= 6) return m;
        }
        return Marker::None;
    }

    core::OtoEntry m_entry;
    std::shared_ptr<const core::WavData> m_wav;
    Marker m_dragTarget = Marker::None;
    int m_heldKey = 0; ///< Q/W/E/R/T being held (0 = none)
    double m_zoom = 1.0;
    double m_scrollRatio = 0.0;
    bool m_hovering = false;
    int m_hoverX = 0;
    int m_hoverY = 0;
    core::FrqData m_frq;
    bool m_hasFrq = false, m_showFrq = true, m_editFrq = false, m_frqDirty = false;
    bool m_drawing = false, m_drawUnvoiced = false;
    QPointF m_lastDraw;
    double m_frqLow = 100.0, m_frqHigh = 400.0;
    /// `f0`, the table before a change, can be gone back to.
    void keepFrq(const std::vector<double>& f0) {
        m_frqHistory.push_back(f0);
        if (m_frqHistory.size() > 50) m_frqHistory.erase(m_frqHistory.begin());
        m_frqRedo.clear();
    }
    std::vector<std::vector<double>> m_frqHistory; ///< f0 before each stroke, for Ctrl+Z
    std::vector<std::vector<double>> m_frqRedo;    ///< What Ctrl+Z took back, for Ctrl+Y
};

OtoEditorWidget::OtoEditorWidget(QWidget* parent)
    : QWidget(parent) {
    auto* mainLayout = new QVBoxLayout(this);

    m_fileLabel = new QLabel(T("No entry selected (hover waveform and use Q/W/E/R/T or drag markers)"), this);
    // A long file name wraps instead of widening the window.
    m_fileLabel->setWordWrap(true);
    m_fileLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    mainLayout->addWidget(m_fileLabel);

    m_waveform = new OtoWaveformWidget(this);
    connect(m_waveform, &OtoWaveformWidget::entryDragged, this, [this](const core::OtoEntry& updated) {
        m_entry = updated;
        syncControls();
        emit entryChanged(m_entry);
    });
    connect(m_waveform, &OtoWaveformWidget::auditionRequested, this, [this]() { audition(); });
    connect(m_waveform, &OtoWaveformWidget::frqChanged, this, [this]() {
        syncFrqButtons();
        emit frqEdited(m_entry, m_waveform->frq(), false);
    });
    mainLayout->addWidget(m_waveform, 1);

    // The .frq table: shown over the waveform, drawn with the pencil, fixed, saved.
    m_frqShowBtn = new QPushButton(T("Show FRQ"), this);
    m_frqShowBtn->setCheckable(true);
    m_frqShowBtn->setChecked(true);
    m_frqShowBtn->setToolTip(T("The pitch of the .frq file, over the waveform"));
    connect(m_frqShowBtn, &QPushButton::toggled, this, [this](bool on) {
        m_waveform->setShowFrq(on);
        if (!on) m_frqEditBtn->setChecked(false);
    });
    m_frqEditBtn = new QPushButton(T("✎ Draw FRQ"), this);
    m_frqEditBtn->setCheckable(true);
    m_frqEditBtn->setToolTip(T("Drag over the waveform to draw the pitch; right drag marks frames as unvoiced. Ctrl+Z undoes a stroke."));
    connect(m_frqEditBtn, &QPushButton::toggled, this, [this](bool on) {
        if (on) m_frqShowBtn->setChecked(true);
        m_waveform->setEditFrq(on);
    });
    m_frqFixBtn = new QPushButton(T("Fix Jumps"), this);
    m_frqFixBtn->setToolTip(T("Puts octave jumps and lone spikes back on the line of the frames around them"));
    connect(m_frqFixBtn, &QPushButton::clicked, this, [this]() {
        const int n = m_waveform->fixFrqJumps();
        m_frqState->setText(n > 0 ? T("%1 frame(s) fixed").arg(n) : T("Nothing to fix"));
    });
    m_frqUndoBtn = new QPushButton(T("Undo"), this);
    connect(m_frqUndoBtn, &QPushButton::clicked, this, [this]() { m_waveform->undoFrq(); });
    m_frqRedoBtn = new QPushButton(T("Redo"), this);
    connect(m_frqRedoBtn, &QPushButton::clicked, this, [this]() { m_waveform->redoFrq(); });
    m_frqSaveBtn = new QPushButton(T("Save FRQ"), this);
    m_frqSaveBtn->setToolTip(T("Writes the .frq file next to the WAV"));
    connect(m_frqSaveBtn, &QPushButton::clicked, this, [this]() {
        emit frqEdited(m_entry, m_waveform->frq(), true);
        m_waveform->markFrqSaved();
        syncFrqButtons();
    });
    // A new table from one of the F0 estimators, for this recording or for the whole bank.
    m_frqMethod = new QComboBox(this);
    m_frqMethod->addItem(QStringLiteral("pYIN"), static_cast<int>(audio::FrqMethod::Pyin));
    m_frqMethod->setItemData(0, T("Probabilistic YIN: steady, few octave errors"), Qt::ToolTipRole);
    m_frqMethod->addItem(QStringLiteral("Harvest"), static_cast<int>(audio::FrqMethod::Harvest));
    m_frqMethod->setItemData(1, T("WORLD Harvest: the most robust, the slowest"), Qt::ToolTipRole);
    m_frqMethod->addItem(QStringLiteral("DIO + StoneMask"), static_cast<int>(audio::FrqMethod::Dio));
    m_frqMethod->setItemData(2, T("WORLD DIO refined by StoneMask: fast"), Qt::ToolTipRole);
    m_frqMethod->addItem(T("Autocorrelation"), static_cast<int>(audio::FrqMethod::Autocorrelation));
    m_frqMethod->setItemData(3, T("The quick built-in method, used when a render finds no .frq"), Qt::ToolTipRole);
    {
        const auto saved = audio::frqMethodFromId(QSettings("utau-rt", "utau-rt").value("oto/frqMethod", "pyin").toString().toUtf8().constData());
        m_frqMethod->setCurrentIndex(std::max(0, m_frqMethod->findData(static_cast<int>(saved))));
    }
    m_frqMethod->setToolTip(T("How the pitch of the .frq is estimated"));
    connect(m_frqMethod, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        QSettings("utau-rt", "utau-rt").setValue("oto/frqMethod", QString::fromLatin1(audio::frqMethodId(frqMethod())));
    });
    m_frqGenBtn = new QPushButton(T("Generate FRQ"), this);
    m_frqGenBtn->setToolTip(T("Estimates the pitch again with the chosen method: of this WAV (Save FRQ writes it), or, with several aliases selected, of their WAVs (written at once)"));
    connect(m_frqGenBtn, &QPushButton::clicked, this, [this]() { emit generateFrqClicked(static_cast<int>(frqMethod())); });
    m_frqAllBtn = new QPushButton(T("All WAVs..."), this);
    m_frqAllBtn->setToolTip(T("Writes a .frq file for every WAV of the voicebank with the chosen method"));
    connect(m_frqAllBtn, &QPushButton::clicked, this, [this]() { emit generateAllFrqRequested(static_cast<int>(frqMethod())); });

    m_frqState = new QLabel(this);
    m_frqState->setObjectName("dim");
    m_frqState->setWordWrap(true);
    // One bar for the table and its analysis: it wraps to more rows when the window is narrow.
    auto* frqBar = new QWidget(this);
    auto* frqFlow = new FlowLayout(frqBar, 4);
    auto* analysisLabel = new QLabel(T("Pitch analysis:"), frqBar);
    for (QWidget* w : {static_cast<QWidget*>(m_frqShowBtn), static_cast<QWidget*>(m_frqEditBtn), static_cast<QWidget*>(m_frqFixBtn),
                       static_cast<QWidget*>(m_frqUndoBtn), static_cast<QWidget*>(m_frqRedoBtn), static_cast<QWidget*>(m_frqSaveBtn), static_cast<QWidget*>(analysisLabel),
                       static_cast<QWidget*>(m_frqMethod), static_cast<QWidget*>(m_frqGenBtn), static_cast<QWidget*>(m_frqAllBtn)}) {
        frqFlow->addWidget(w);
    }
    mainLayout->addWidget(frqBar);
    mainLayout->addWidget(m_frqState);

    // The fields and the buttons side by side, or one above the other in a narrow window (resizeEvent).
    auto* bottomRow = new QBoxLayout(QBoxLayout::LeftToRight);
    m_bottomRow = bottomRow;
    auto* form = new QFormLayout();

    m_aliasEdit = new QLineEdit(this);
    m_offsetSpin = new QDoubleSpinBox(this);
    m_consonantSpin = new QDoubleSpinBox(this);
    m_cutoffSpin = new QDoubleSpinBox(this);
    m_preutterSpin = new QDoubleSpinBox(this);
    m_overlapSpin = new QDoubleSpinBox(this);

    for (auto* sp : {m_offsetSpin, m_consonantSpin, m_cutoffSpin, m_preutterSpin, m_overlapSpin}) {
        sp->setRange(-20000.0, 20000.0);
        sp->setDecimals(2);
        sp->setSingleStep(5.0);
        sp->setSuffix(" ms");
        connect(sp, QOverload<double>::of(&QDoubleSpinBox::valueChanged), this, &OtoEditorWidget::onSpinEdited);
    }
    m_preutterSpin->setMinimum(0.0);
    connect(m_aliasEdit, &QLineEdit::editingFinished, this, &OtoEditorWidget::onSpinEdited);

    form->addRow(T("Alias:"), m_aliasEdit);
    form->addRow(T("Offset (Q - blue):"), m_offsetSpin);
    form->addRow(T("Consonant (W - pink):"), m_consonantSpin);
    form->addRow(T("Overlap (E - green):"), m_overlapSpin);
    form->addRow(T("Preutterance (R - red):"), m_preutterSpin);
    form->addRow(T("Cutoff (T - blue right):"), m_cutoffSpin);

    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    form->setRowWrapPolicy(QFormLayout::WrapLongRows);
    bottomRow->addLayout(form, 1);

    auto* btnCol = new QVBoxLayout();
    // How it is heard: as recorded, or through a resampler at a pitch.
    m_playMode = new QComboBox(this);
    m_playMode->addItem(T("As recorded (no resampler)"), PlayRaw);
    m_playMode->addItem(T("Resampler of the project"), PlayCurrent);
    m_playMode->addItem(QStringLiteral("Tainah"), PlayTainah);
    m_playMode->addItem(T("Built-in (TD-PSOLA)"), PlayBuiltin);
    m_playMode->addItem(QStringLiteral("world4utau"), PlayWorld4utau);
    m_playMode->addItem(QStringLiteral("macres"), PlayMacres);
    m_playMode->setCurrentIndex(2);
    m_playMode->setToolTip(T("Play the slice as it was recorded, or rendered by a resampler"));
    m_playNote = new QComboBox(this);
    static const char* const names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    for (int n = 36; n <= 84; ++n) m_playNote->addItem(QStringLiteral("%1%2").arg(names[n % 12]).arg(n / 12 - 1), n);
    m_playNote->setCurrentIndex(60 - 36);
    m_playNote->setToolTip(T("The pitch the resampler sings at"));
    connect(m_playMode, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        m_playNote->setEnabled(m_playMode->currentData().toInt() != PlayRaw);
    });
    auto* playRow = new QHBoxLayout();
    playRow->addWidget(m_playMode, 1);
    playRow->addWidget(m_playNote);
    btnCol->addLayout(playRow);
    m_auditionBtn = new QPushButton(T("▶ Audition Slice (Space)"), this);
    m_auditionBtn->setEnabled(false);
    connect(m_auditionBtn, &QPushButton::clicked, [this]() {
        audition();
    });
    btnCol->addWidget(m_auditionBtn);

    m_saveBtn = new QPushButton(T("Save oto.ini"), this);
    m_saveBtn->setEnabled(false);
    connect(m_saveBtn, &QPushButton::clicked, [this]() {
        emit saveRequested();
    });
    btnCol->addWidget(m_saveBtn);
    btnCol->addStretch(1);

    bottomRow->addLayout(btnCol);

    mainLayout->addLayout(bottomRow);
}

void OtoEditorWidget::setEntry(const core::OtoEntry& entry, std::shared_ptr<const core::WavData> wav,
                               std::shared_ptr<const core::FrqData> frq, bool frqOnDisk) {
    const bool sameWav = wav == m_wav;
    m_entry = entry;
    m_wav = std::move(wav);
    // Another alias of the same recording keeps the table being drawn.
    if (!sameWav || !m_waveform->frqDirty()) {
        m_waveform->setFrq(frq.get());
        m_frqState->setText(!frq ? T("No FRQ") : frqOnDisk ? T("From the .frq file") : T("No .frq file: computed (Save FRQ writes it)"));
    }
    m_auditionBtn->setEnabled(m_wav != nullptr && !m_wav->samples.empty());
    m_saveBtn->setEnabled(true);
    m_fileLabel->setText(T("WAV: %1  |  Alias: %2  (hover waveform: Q=Offset, W=Consonant, E=Overlap, R=Preutterance, T=Cutoff, Ctrl+Scroll=Zoom)")
                             .arg(QString::fromStdString(m_entry.wavFile))
                             .arg(QString::fromStdString(m_entry.alias)));
    syncControls();
    m_waveform->setData(m_entry, m_wav);
    syncFrqButtons();
}

void OtoEditorWidget::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    // Below this width the fields and the play buttons no longer fit side by side.
    // Side by side the row itself asks for about 600 px, so the parent's width decides too.
    const int room = parentWidget() ? std::min(width(), parentWidget()->width()) : width();
    const auto direction = room < 600 ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight;
    if (m_bottomRow && m_bottomRow->direction() != direction) m_bottomRow->setDirection(direction);
}

void OtoEditorWidget::syncFrqButtons() {
    const bool has = m_waveform->hasFrq();
    m_frqEditBtn->setEnabled(has);
    m_frqFixBtn->setEnabled(has);
    m_frqUndoBtn->setEnabled(m_waveform->canUndoFrq());
    m_frqRedoBtn->setEnabled(m_waveform->canRedoFrq());
    m_frqSaveBtn->setEnabled(has);
    m_frqSaveBtn->setText(m_waveform->frqDirty() ? T("Save FRQ *") : T("Save FRQ"));
    m_frqGenBtn->setEnabled(m_wav != nullptr && !m_wav->samples.empty() && !m_frqBusy);
    if (!has && m_frqEditBtn->isChecked()) m_frqEditBtn->setChecked(false);
}

audio::FrqMethod OtoEditorWidget::frqMethod() const {
    return static_cast<audio::FrqMethod>(m_frqMethod->currentData().toInt());
}

void OtoEditorWidget::generateFrq() {
    if (!m_wav || m_wav->samples.empty() || m_frqBusy) return;
    m_frqBusy = true;
    m_frqGenBtn->setEnabled(false);
    m_frqState->setText(T("Estimating the pitch with %1...").arg(m_frqMethod->currentText()));
    // Off the UI thread: Harvest takes seconds on a long recording.
    const auto wav = m_wav;
    const auto method = frqMethod();
    const int spf = m_waveform->hasFrq() ? m_waveform->frq().samplesPerFrq : 256;
    const QString name = m_frqMethod->currentText();
    QPointer<OtoEditorWidget> self(this);
    m_background.run([self, wav, method, spf, name](const std::atomic<bool>&) {
        auto frq = audio::analyzeFrq(*wav, method, spf);
        QMetaObject::invokeMethod(qApp, [self, wav, frq = std::move(frq), name]() {
            if (!self) return;
            self->m_frqBusy = false;
            self->m_frqGenBtn->setEnabled(self->m_wav != nullptr);
            if (self->m_wav != wav) return; // another recording was opened meanwhile
            self->m_waveform->replaceFrq(frq);
            int voiced = 0;
            for (double f : frq.f0) voiced += f > 0.0 ? 1 : 0;
            self->m_frqState->setText(T("%1: %2 of %3 frames voiced, average %4 Hz (not saved yet)")
                                          .arg(name).arg(voiced).arg(frq.f0.size()).arg(frq.averageF0, 0, 'f', 1));
        });
    });
}

void OtoEditorWidget::syncControls() {
    m_updating = true;
    m_aliasEdit->setText(QString::fromStdString(m_entry.alias));
    m_offsetSpin->setValue(m_entry.offsetMs);
    m_consonantSpin->setValue(m_entry.consonantMs);
    m_cutoffSpin->setValue(m_entry.cutoffMs);
    m_preutterSpin->setValue(m_entry.preutteranceMs);
    m_overlapSpin->setValue(m_entry.overlapMs);
    m_updating = false;
}

void OtoEditorWidget::onSpinEdited() {
    if (m_updating) return;
    m_entry.alias = m_aliasEdit->text().toStdString();
    m_entry.offsetMs = m_offsetSpin->value();
    m_entry.consonantMs = m_consonantSpin->value();
    m_entry.cutoffMs = m_cutoffSpin->value();
    m_entry.preutteranceMs = m_preutterSpin->value();
    m_entry.overlapMs = m_overlapSpin->value();
    m_waveform->setEntryOnly(m_entry);
    emit entryChanged(m_entry);
}

void OtoEditorWidget::audition() {
    if (m_auditionBtn->isEnabled()) emit auditionRequested(m_entry, m_playMode->currentData().toInt(), m_playNote->currentData().toInt());
}

} // namespace utau::ui

#include "OtoEditorWidget.moc"
