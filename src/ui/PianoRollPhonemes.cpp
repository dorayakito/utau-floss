// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// PianoRollWidget: the Phonemes lane, where each vowel and consonant is stretched on its own.
#include "ui/PianoRollWidget.hpp"
#include "ui/Translator.hpp"

#include <QMenu>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace utau::ui {

namespace {

constexpr int kGrabPx = 6;

int& stretchOf(core::Note& note, core::PhonemeKind kind) {
    return kind == core::PhonemeKind::Consonant ? note.consonantStretch : note.vowelStretch;
}

QColor colorOf(core::PhonemeKind kind) {
    return kind == core::PhonemeKind::Consonant ? QColor(224, 124, 48) : QColor(58, 138, 200);
}

} // namespace

void PianoRollWidget::setPhonemes(std::vector<Phoneme> phonemes, std::vector<PhonemeHandle> handles) {
    m_phonemes = std::move(phonemes);
    m_phonemeHandles = std::move(handles);
    update();
}

int PianoRollWidget::hitTestPhonemeHandle(const QPoint& pos) const {
    if (m_paramMode != ParamMode::Phonemes || !paramLaneRect().contains(pos)) return -1;
    int best = -1;
    double nearest = kGrabPx + 0.5;
    for (size_t i = 0; i < m_phonemeHandles.size(); ++i) {
        const double d = std::abs(tickToXF(m_phonemeHandles[i].tick) - pos.x());
        if (d < nearest) {
            nearest = d;
            best = static_cast<int>(i);
        }
    }
    return best;
}

std::vector<core::Note*> PianoRollWidget::phonemeTargets(int noteId) {
    std::vector<core::Note*> out;
    const bool many = m_selectedIds.count(noteId) > 0;
    for (auto& n : m_notes) {
        if (n.id == noteId || (many && m_selectedIds.count(n.id))) out.push_back(&n);
    }
    return out;
}

void PianoRollWidget::dragPhoneme(const QPoint& pos) {
    // Relative to where it was grabbed, so a click alone changes nothing.
    const PhonemeHandle& h = m_dragPhoneme;
    const double side = h.tick < h.edgeTick ? -1.0 : 1.0;
    const double ticks = side * (h.tick + xToTickF(pos.x()) - xToTickF(m_dragStartPos.x()) - h.edgeTick);
    int percent = static_cast<int>(std::lround(100.0 * ticksToMs(std::max(0.0, ticks)) / std::max(1.0, h.naturalMs)));
    if (std::abs(percent - 100) <= 3) percent = 100;
    percent = std::clamp(percent, core::kMinPhonemeStretch, core::kMaxPhonemeStretch);
    if (pos.x() == m_dragStartPos.x() && !m_dragModified) return;
    bool changed = false;
    for (core::Note* n : phonemeTargets(h.noteId)) {
        int& value = stretchOf(*n, h.kind);
        changed = changed || value != percent;
        value = percent;
    }
    if (!changed) return;
    m_dragModified = true;
    emit phonemesDragged();
    update();
}

void PianoRollWidget::showPhonemeMenu(int handleIdx, const QPoint& pos) {
    const PhonemeHandle h = m_phonemeHandles[static_cast<size_t>(handleIdx)];
    QMenu menu(this);
    const auto apply = [this, h](int percent) {
        for (core::Note* n : phonemeTargets(h.noteId)) stretchOf(*n, h.kind) = percent;
        emit notesChanged();
        update();
    };
    menu.addSection(h.kind == core::PhonemeKind::Consonant ? T("Consonant length") : T("Vowel length"));
    for (int percent : {50, 75, 100, 150, 200, 300}) {
        menu.addAction(percent == 100 ? T("As recorded (100%)") : QString("%1%").arg(percent),
                       [apply, percent]() { apply(percent); });
    }
    menu.exec(mapToGlobal(pos));
}

void PianoRollWidget::drawPhonemeLane(QPainter& p, const QRect& area) {
    p.save();
    p.setClipRect(area);
    p.setRenderHint(QPainter::Antialiasing, true);
    const double top = area.top() + 18.0;
    const double bottom = area.bottom() - 8.0;
    QFont labelFont = p.font();
    labelFont.setBold(true);
    QFont valueFont = p.font();
    valueFont.setPointSizeF(valueFont.pointSizeF() * 0.85);

    if (m_phonemes.empty()) {
        p.setPen(m_palette.laneText);
        p.drawText(area, Qt::AlignCenter, T("No voicebank samples here: load a voicebank to see its vowels and consonants"));
        p.restore();
        return;
    }

    for (const Phoneme& ph : m_phonemes) {
        if (ph.kind == core::PhonemeKind::Silence) continue;
        const double x1 = tickToXF(ph.startTick), x2 = tickToXF(ph.endTick);
        if (x2 < area.left() || x1 > area.right()) continue;
        const bool selected = m_selectedIds.count(ph.noteId) > 0;
        QColor line = colorOf(ph.kind);
        QColor fill = line;
        fill.setAlpha(ph.lead ? 22 : selected ? 120 : 70);
        line.setAlpha(ph.lead ? 90 : 230);
        const QRectF box(x1, top, std::max(1.0, x2 - x1), bottom - top);
        p.setPen(QPen(line, 1.0, ph.lead ? Qt::DashLine : Qt::SolidLine));
        p.setBrush(fill);
        p.drawRect(box);
    }

    // Envelopes of the transitions, in colors that stand out from both kinds of sound.
    const QColor outgoing = m_palette.dark ? QColor(214, 150, 240) : QColor(128, 44, 160);
    const QColor incoming = m_palette.dark ? QColor(120, 214, 150) : QColor(20, 118, 66);
    for (const Crossfade& xf : m_crossfades) {
        if (tickToXF(xf.endTick) < area.left() - 60 || tickToXF(xf.startTick) > area.right() + 60) continue;
        drawTransitionEnvelope(p, xf, top, bottom, outgoing, incoming);
    }

    // Names and lengths go last, so no line crosses them.
    for (const Phoneme& ph : m_phonemes) {
        if (ph.kind == core::PhonemeKind::Silence) continue;
        const double x1 = tickToXF(ph.startTick), x2 = tickToXF(ph.endTick);
        if (x2 < area.left() || x1 > area.right()) continue;
        const QRectF box(x1, top, std::max(1.0, x2 - x1), bottom - top);
        p.setPen(m_palette.laneText);
        p.setFont(labelFont);
        if (p.fontMetrics().horizontalAdvance(ph.label) + 2 <= box.width()) {
            p.drawText(QRectF(box.left(), top + 4, box.width(), 18), Qt::AlignCenter, ph.label);
        }
        if (ph.lead) continue;
        const QString ms = T("%1 ms").arg(std::lround(ticksToMs(ph.endTick - ph.startTick)));
        p.setFont(valueFont);
        if (p.fontMetrics().horizontalAdvance(ms) + 2 <= box.width()) {
            p.drawText(QRectF(box.left(), top + 24, box.width(), 16), Qt::AlignCenter, ms);
        }
    }

    // Handles: solid once the sound is stretched, hollow at its recorded length.
    p.setFont(valueFont);
    for (const PhonemeHandle& h : m_phonemeHandles) {
        const double x = tickToXF(h.tick);
        if (x < area.left() - 40 || x > area.right() + 40) continue;
        const auto it = std::find_if(m_notes.begin(), m_notes.end(), [&](const core::Note& n) { return n.id == h.noteId; });
        if (it == m_notes.end()) continue;
        const int percent = h.kind == core::PhonemeKind::Consonant ? it->consonantStretch : it->vowelStretch;
        const bool dragged = m_dragMode == DragMode::Phoneme && m_dragPhoneme.noteId == h.noteId && m_dragPhoneme.kind == h.kind;
        const QColor color = colorOf(h.kind);
        p.setPen(QPen(color.darker(130), dragged ? 2.4 : 1.6));
        p.drawLine(QPointF(x, top), QPointF(x, bottom));
        p.setPen(QPen(color.darker(160), 1.0));
        p.setBrush(percent != 100 ? color : QColor(255, 255, 255));
        p.drawRoundedRect(QRectF(x - 3.0, (top + bottom) / 2.0 + 6.0, 6.0, 14.0), 2.0, 2.0);
        if (percent != 100 || dragged) {
            const QString text = QString("%1%").arg(percent);
            const double w = p.fontMetrics().horizontalAdvance(text);
            p.setPen(m_palette.laneText);
            p.drawText(QPointF(x - w / 2.0, top - 4.0), text);
        }
    }
    p.restore();
}

} // namespace utau::ui
