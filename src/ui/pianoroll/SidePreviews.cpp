// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/pianoroll/SidePreviews.hpp"

#include "core/model/Vibrato.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/app/Translator.hpp"

#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <limits>

namespace utau::ui {

namespace {

/// The frame the three drawings share: a rounded box in the base color.
QRectF drawFrame(QPainter& p, const QWidget* w) {
    p.setRenderHint(QPainter::Antialiasing, true);
    const QRectF box = QRectF(w->rect()).adjusted(0.5, 0.5, -0.5, -0.5);
    p.setPen(w->palette().color(QPalette::Mid));
    p.setBrush(w->palette().color(QPalette::Base));
    p.drawRoundedRect(box, 6, 6);
    return box.adjusted(6, 6, -6, -6);
}

void drawEmpty(QPainter& p, const QRectF& area, const QWidget* w, const QString& text) {
    p.setPen(w->palette().color(QPalette::Disabled, QPalette::Text));
    p.setFont(uiFont(12));
    p.drawText(area, Qt::AlignCenter | Qt::TextWordWrap, text);
}

QColor withAlpha(QColor c, double a) {
    c.setAlphaF(static_cast<float>(a));
    return c;
}

} // namespace

// ---- Vibrato ---------------------------------------------------------------------------------

VibratoPreview::VibratoPreview(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(84);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void VibratoPreview::setNote(const std::optional<core::Note>& note, double durSec) {
    m_note = note;
    m_durSec = std::max(0.05, durSec);
    update();
}

void VibratoPreview::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const QRectF area = drawFrame(p, this);
    if (!m_note) {
        drawEmpty(p, area, this, T("Select a note to see its vibrato"));
        return;
    }
    const core::Note& n = *m_note;
    const QColor text = palette().color(QPalette::Text);
    const QColor accent = palette().color(QPalette::Highlight);
    const double mid = area.center().y();

    // Where the vibrato starts, and its fades, as shaded bands.
    const double length = std::clamp(n.vibratoLengthPct, 0.0, 100.0) / 100.0;
    const double x0 = area.left() + area.width() * (1.0 - length);
    if (length > 0.0) {
        p.setPen(Qt::NoPen);
        p.setBrush(withAlpha(accent, 0.08));
        p.drawRect(QRectF(x0, area.top(), area.right() - x0, area.height()));
        const double fadeIn = area.width() * length * std::clamp(n.vbrFadeInPct, 0.0, 100.0) / 100.0;
        const double fadeOut = area.width() * length * std::clamp(n.vbrFadeOutPct, 0.0, 100.0) / 100.0;
        p.setBrush(withAlpha(accent, 0.10));
        p.drawRect(QRectF(x0, area.top(), fadeIn, area.height()));
        p.drawRect(QRectF(area.right() - fadeOut, area.top(), fadeOut, area.height()));
    }
    p.setPen(QPen(withAlpha(text, 0.25), 1.0, Qt::DashLine));
    p.drawLine(QPointF(area.left(), mid), QPointF(area.right(), mid));

    // The scale fits the deepest swing, at least ±50 cents, so a shallow vibrato looks shallow.
    const double reach = std::max(50.0, std::abs(n.vibratoDepthCents) * (1.0 + std::abs(n.vbrPitchOffsetPct) / 100.0));
    const double scale = (area.height() / 2.0 - 4.0) / reach;
    QPainterPath pitch, volume;
    const int columns = std::max(2, static_cast<int>(area.width()));
    for (int i = 0; i <= columns; ++i) {
        const double t = m_durSec * i / columns;
        const core::VibratoSample s = core::evaluateVibrato(n, t, m_durSec);
        const QPointF pt(area.left() + area.width() * i / columns, mid - s.pitchCents * scale);
        const QPointF vt(pt.x(), area.bottom() - (area.height() - 8.0) * std::clamp(s.gain, 0.0, 1.5) / 1.5 - 4.0);
        if (i == 0) {
            pitch.moveTo(pt);
            volume.moveTo(vt);
        } else {
            pitch.lineTo(pt);
            volume.lineTo(vt);
        }
    }
    if (n.vibratoVolLinkPct != 0.0) {
        p.setPen(QPen(withAlpha(text, 0.35), 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawPath(volume);
    }
    p.setPen(QPen(accent, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(pitch);

    p.setFont(uiFont(10.5));
    p.setPen(withAlpha(text, 0.6));
    const QString info = length > 0.0
        ? T("±%1 ct · %2 Hz · %3 ms note").arg(std::lround(n.vibratoDepthCents))
              .arg(QString::number(1000.0 / std::max(1.0, n.vibratoPeriodMs), 'f', 1))
              .arg(std::lround(m_durSec * 1000.0))
        : T("No vibrato on this note");
    p.drawText(area.adjusted(2, 0, -2, 0), Qt::AlignTop | Qt::AlignLeft, info);
}

// ---- Oto entry -------------------------------------------------------------------------------

OtoPreview::OtoPreview(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(80);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void OtoPreview::setEntry(const std::optional<core::OtoEntry>& entry, std::shared_ptr<const core::WavData> wav) {
    m_entry = entry;
    m_wav = std::move(wav);
    m_peaks.clear();
    m_peakWidth = 0;
    update();
}

void OtoPreview::buildPeaks() {
    m_peaks.clear();
    const int width = std::max(1, static_cast<int>(rect().width()) - 12);
    m_peakWidth = width;
    if (!m_entry || !m_wav || m_wav->samples.empty() || m_wav->sampleRate <= 0) return;
    const core::OtoEntry& e = *m_entry;
    const double fileMs = 1000.0 * static_cast<double>(m_wav->samples.size()) / m_wav->sampleRate;
    const double endMs = e.cutoffMs < 0.0 ? e.offsetMs - e.cutoffMs : fileMs - e.cutoffMs;
    // A little of what is cut away on each side, so the blanks can be seen.
    const double used = std::max(50.0, endMs - e.offsetMs);
    m_fromMs = std::max(0.0, std::min(e.offsetMs - used * 0.15, e.offsetMs - e.overlapMs));
    m_toMs = std::min(fileMs, endMs + used * 0.15);
    if (m_toMs <= m_fromMs) m_toMs = std::min(fileMs, m_fromMs + 100.0);
    m_peaks.assign(static_cast<size_t>(width), 0.0f);
    const auto& s = m_wav->samples;
    for (int x = 0; x < width; ++x) {
        const double a = m_fromMs + (m_toMs - m_fromMs) * x / width;
        const double b = m_fromMs + (m_toMs - m_fromMs) * (x + 1) / width;
        const size_t i0 = std::min(s.size(), static_cast<size_t>(std::max(0.0, a * m_wav->sampleRate / 1000.0)));
        const size_t i1 = std::min(s.size(), std::max(i0 + 1, static_cast<size_t>(b * m_wav->sampleRate / 1000.0)));
        float peak = 0.0f;
        for (size_t i = i0; i < i1; ++i) peak = std::max(peak, std::abs(s[i]));
        m_peaks[static_cast<size_t>(x)] = peak;
    }
}

void OtoPreview::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const QRectF area = drawFrame(p, this);
    if (!m_entry) {
        drawEmpty(p, area, this, T("Pick an alias to see it over its sample"));
        return;
    }
    if (!m_wav || m_wav->samples.empty()) {
        drawEmpty(p, area, this, T("The sample of this alias was not found"));
        return;
    }
    if (m_peakWidth != std::max(1, static_cast<int>(rect().width()) - 12)) buildPeaks();
    const core::OtoEntry& e = *m_entry;
    const double fileMs = 1000.0 * static_cast<double>(m_wav->samples.size()) / m_wav->sampleRate;
    const double endMs = e.cutoffMs < 0.0 ? e.offsetMs - e.cutoffMs : fileMs - e.cutoffMs;
    const auto xAt = [&](double ms) {
        return area.left() + area.width() * (ms - m_fromMs) / std::max(1.0, m_toMs - m_fromMs);
    };
    const QColor text = palette().color(QPalette::Text);

    // Cut away (grey), fixed consonant (warm), the rest is the stretched vowel.
    p.setPen(Qt::NoPen);
    p.setBrush(withAlpha(text, 0.10));
    p.drawRect(QRectF(area.left(), area.top(), std::max(0.0, xAt(e.offsetMs) - area.left()), area.height()));
    p.drawRect(QRectF(xAt(endMs), area.top(), std::max(0.0, area.right() - xAt(endMs)), area.height()));
    p.setBrush(QColor(242, 194, 122, 110));
    p.drawRect(QRectF(xAt(e.offsetMs), area.top(), std::max(0.0, xAt(e.offsetMs + e.consonantMs) - xAt(e.offsetMs)), area.height()));
    p.setBrush(QColor(169, 216, 234, 90));
    p.drawRect(QRectF(xAt(e.offsetMs + e.consonantMs), area.top(),
                      std::max(0.0, xAt(endMs) - xAt(e.offsetMs + e.consonantMs)), area.height()));

    // The waveform.
    const double mid = area.center().y();
    p.setPen(QPen(withAlpha(text, 0.7), 1.0));
    for (size_t x = 0; x < m_peaks.size(); ++x) {
        const double h = m_peaks[x] * (area.height() / 2.0 - 2.0);
        const double px = area.left() + static_cast<double>(x) * area.width() / std::max<size_t>(1, m_peaks.size());
        p.drawLine(QPointF(px, mid - h), QPointF(px, mid + h));
    }

    // Preutterance (red) and overlap (green): where the note starts, and the crossfade.
    p.setPen(QPen(QColor(220, 60, 60), 1.6));
    p.drawLine(QPointF(xAt(e.offsetMs + e.preutteranceMs), area.top()), QPointF(xAt(e.offsetMs + e.preutteranceMs), area.bottom()));
    p.setPen(QPen(QColor(40, 160, 80), 1.6));
    p.drawLine(QPointF(xAt(e.offsetMs + e.overlapMs), area.top()), QPointF(xAt(e.offsetMs + e.overlapMs), area.bottom()));

    p.setFont(uiFont(10.5, true));
    p.setPen(text);
    p.drawText(area.adjusted(3, 1, -3, 0), Qt::AlignTop | Qt::AlignLeft, QString::fromStdString(e.alias.empty() ? e.wavFile : e.alias));
}

// ---- Reference recording ---------------------------------------------------------------------

ReferencePreview::ReferencePreview(QWidget* parent) : QWidget(parent) {
    setMinimumHeight(120);
    setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
}

void ReferencePreview::setPitch(const core::FrqData& frq, int sampleRate) {
    m_f0Midi.clear();
    m_frameSec = sampleRate > 0 ? static_cast<double>(frq.samplesPerFrq) / sampleRate : 0.0;
    m_f0Midi.reserve(frq.f0.size());
    for (double hz : frq.f0) {
        m_f0Midi.push_back(hz > 20.0 ? 69.0 + 12.0 * std::log2(hz / 440.0) : std::numeric_limits<double>::quiet_NaN());
    }
    m_notes.clear();
    update();
}

void ReferencePreview::setNotes(const std::vector<core::Note>& notes, double bpm) {
    m_notes = notes;
    m_bpm = bpm > 0.0 ? bpm : 120.0;
    update();
}

void ReferencePreview::paintEvent(QPaintEvent*) {
    QPainter p(this);
    const QRectF area = drawFrame(p, this);
    if (m_f0Midi.empty() || m_frameSec <= 0.0) {
        drawEmpty(p, area, this, T("Choose a sung recording: its melody is drawn here"));
        return;
    }
    // The range of what was sung, with a margin.
    double lo = 200.0, hi = -200.0;
    for (double m : m_f0Midi) {
        if (std::isnan(m)) continue;
        lo = std::min(lo, m);
        hi = std::max(hi, m);
    }
    for (const auto& n : m_notes) {
        lo = std::min(lo, static_cast<double>(n.noteNum));
        hi = std::max(hi, static_cast<double>(n.noteNum) + 1.0);
    }
    if (hi < lo) {
        drawEmpty(p, area, this, T("No voice found in this recording"));
        return;
    }
    lo = std::floor(lo) - 1.0;
    hi = std::ceil(hi) + 1.0;
    const double totalSec = m_f0Midi.size() * m_frameSec;
    const auto xAt = [&](double sec) { return area.left() + area.width() * sec / std::max(0.01, totalSec); };
    const auto yAt = [&](double midi) { return area.bottom() - area.height() * (midi - lo) / std::max(1.0, hi - lo); };
    const QColor text = palette().color(QPalette::Text);
    const QColor accent = palette().color(QPalette::Highlight);

    // Octave lines (C), as on the piano roll.
    p.setFont(uiFont(9.5));
    for (int c = static_cast<int>(std::ceil(lo / 12.0)) * 12; c <= hi; c += 12) {
        p.setPen(QPen(withAlpha(text, 0.15), 1.0));
        p.drawLine(QPointF(area.left(), yAt(c)), QPointF(area.right(), yAt(c)));
        p.setPen(withAlpha(text, 0.45));
        p.drawText(QPointF(area.left() + 2, yAt(c) - 2), QStringLiteral("C%1").arg(c / 12 - 1));
    }
    // The notes it gives.
    const double secPerTick = 60.0 / (m_bpm * core::kTicksPerBeat);
    p.setPen(Qt::NoPen);
    p.setBrush(withAlpha(accent, 0.45));
    const double rowH = std::max(2.0, area.height() / std::max(1.0, hi - lo));
    for (const auto& n : m_notes) {
        const double x1 = xAt(n.startTick * secPerTick), x2 = xAt((n.startTick + n.lengthTicks) * secPerTick);
        p.drawRoundedRect(QRectF(x1, yAt(n.noteNum + 0.5) - rowH / 2.0, std::max(1.5, x2 - x1 - 1.0), rowH), 2, 2);
    }
    // The pitch line over them.
    p.setPen(QPen(withAlpha(text, 0.75), 1.2));
    QPainterPath line;
    bool drawing = false;
    for (size_t i = 0; i < m_f0Midi.size(); ++i) {
        const double m = m_f0Midi[i];
        if (std::isnan(m)) {
            drawing = false;
            continue;
        }
        const QPointF pt(xAt(i * m_frameSec), yAt(m + 0.5));
        if (drawing) line.lineTo(pt); else line.moveTo(pt);
        drawing = true;
    }
    p.setBrush(Qt::NoBrush);
    p.drawPath(line);
}

} // namespace utau::ui
