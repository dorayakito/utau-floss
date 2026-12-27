// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// PianoRollWidget: the Phonemes lane, where each vowel and consonant is stretched on its own.
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "core/tools/ColorTheme.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/pianoroll/JunctionMarks.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/PhoneMenu.hpp"

#include <QMenu>
#include <QPainter>

#include <algorithm>
#include <cmath>

namespace utau::ui {

namespace {

/// The same hue, stronger and deeper.
QColor outlineOf(const QColor& fill) {
    float h = 0, s = 0, v = 0;
    fill.getHsvF(&h, &s, &v);
    if (v < 0.6f) return fill.lighter(150); // a dark theme
    return QColor::fromHsvF(std::max(0.0f, h), std::min(1.0f, s + 0.47f), v * 0.68f);
}

QColor textOn(const QColor& fill) {
    const QColor dark(0x23, 0x28, 0x32);
    return core::contrastRatio(fill.rgb() & 0xFFFFFF, dark.rgb() & 0xFFFFFF) >= 4.5 ? dark : QColor(Qt::white);
}

} // namespace

namespace {

constexpr int kGrabPx = 6;

/// The length of one kind of sound in one of the note's samples: each sample has its own, so moving
/// one sound never changes another sample's.
int& stretchOf(core::Note& note, core::PhonemeKind kind, int part) {
    if (part == 0) return kind == core::PhonemeKind::Consonant ? note.consonantStretch : note.vowelStretch;
    core::PartStretch& p = note.partStretch[part];
    return kind == core::PhonemeKind::Consonant ? p.consonant : p.vowel;
}

/// Drops the samples left at their own length, so that an untouched note stays equal to a new one.
void tidy(core::Note& note) {
    for (auto it = note.partStretch.begin(); it != note.partStretch.end();) {
        it = it->second == core::PartStretch{} ? note.partStretch.erase(it) : std::next(it);
    }
}

} // namespace

void PianoRollWidget::setPhonemes(std::vector<Phoneme> phonemes, std::vector<PhonemeHandle> handles) {
    m_phonemes = std::move(phonemes);
    m_phonemeHandles = std::move(handles);
    update();
}

int PianoRollWidget::hitTestPhonemeHandle(const QPoint& pos) const {
    const bool vcLane = m_paramMode == ParamMode::PhonemesVc;
    if ((m_paramMode != ParamMode::Phonemes && !vcLane) || !paramLaneRect().contains(pos)) return -1;
    int best = -1;
    double nearest = kGrabPx + 0.5;
    for (size_t i = 0; i < m_phonemeHandles.size(); ++i) {
        if (m_phonemeHandles[i].vc != vcLane) continue; // each lane moves only its own sounds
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
    int percent = static_cast<int>(std::lround(100.0 * spanMs(h.edgeTick, h.edgeTick + std::max(0.0, ticks)) / std::max(1.0, h.naturalMs)));
    if (std::abs(percent - 100) <= 3) percent = 100;
    percent = std::clamp(percent, core::kMinPhonemeStretch, core::kMaxPhonemeStretch);
    if (pos.x() == m_dragStartPos.x() && !m_dragModified) return;
    bool changed = false;
    for (core::Note* n : phonemeTargets(h.noteId)) {
        int& value = stretchOf(*n, h.kind, h.part);
        changed = changed || value != percent;
        value = percent;
        tidy(*n);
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
        for (core::Note* n : phonemeTargets(h.noteId)) {
            stretchOf(*n, h.kind, h.part) = percent;
            tidy(*n);
        }
        emit notesChanged();
        update();
    };
    menu.addSection(h.kind == core::PhonemeKind::Consonant ? T("Consonant length") : T("Vowel length"));
    for (int percent : {50, 75, 100, 150, 200, 300}) {
        menu.addAction(percent == 100 ? T("As recorded (100%)") : QString("%1%").arg(percent),
                       [apply, percent]() { apply(percent); });
    }
    execMenu(menu, mapToGlobal(pos), this);
}

std::vector<PianoRollWidget::PhonemeBlock> PianoRollWidget::phonemeBlocks() const {
    // In the order they sound, each one up to where the next begins. The tail of the previous vowel
    // that some samples bring ("a" of "a い") continues that vowel: it fills up to the next sound.
    // The VC transitions in their own lane, the rest in Phonemes: neither covers the other.
    const bool vcLane = m_paramMode == ParamMode::PhonemesVc;
    std::vector<const Phoneme*> order;
    for (const Phoneme& ph : m_phonemes) {
        if (ph.kind != core::PhonemeKind::Silence && ph.vc == vcLane) order.push_back(&ph);
    }
    std::stable_sort(order.begin(), order.end(), [](const Phoneme* a, const Phoneme* b) { return a->startTick < b->startTick; });
    std::vector<PhonemeBlock> blocks;
    const double gap = core::kTicksPerBeat / 16.0;
    double sounding = -1.0; // up to where some sound that already began is still heard
    for (size_t i = 0; i < order.size(); ++i) {
        const Phoneme& ph = *order[i];
        // Two samples can share a sound (the "g" of "i g" and of ご): it is heard, and drawn, once,
        // up to where the longer of them ends.
        double end = ph.endTick;
        while (i + 1 < order.size() && order[i + 1]->label == ph.label && order[i + 1]->kind == ph.kind &&
               order[i + 1]->startTick <= end + gap) {
            end = std::max(end, order[++i]->endTick);
        }
        sounding = std::max({sounding, end, order[i]->endTick});
        // A short sound inside a longer one ("ny" of "i ny" in the "n" of に) ends before it: what is
        // still heard after it belongs to this block, so the lane only breaks where nothing sounds.
        end = std::max(end, sounding);
        if (i + 1 < order.size()) end = std::min(end, order[i + 1]->startTick);
        if (end > ph.startTick) blocks.push_back({ph.kind, ph.label, ph.startTick, end});
    }
    return blocks;
}

void PianoRollWidget::drawPhonemeLane(QPainter& p, const QRect& area) {
    const double top = area.top() + 20.0;
    const double height = std::max(16.0, area.height() - 44.0);
    const double baseline = top + height / 2.0 + 4.0;
    p.setFont(uiFont(12));
    const bool vcLane = m_paramMode == ParamMode::PhonemesVc;
    if (m_phonemes.empty() && m_noteAliases.empty()) {
        p.setPen(m_palette.laneText);
        m_centeredText = true;
        p.drawText(area, Qt::AlignCenter, T("No voicebank samples here: load a voicebank to see its vowels and consonants"));
        return;
    }
    const std::vector<PhonemeBlock> blocks = phonemeBlocks();
    if (vcLane && blocks.empty()) {
        p.setPen(m_palette.laneText);
        m_centeredText = true;
        p.drawText(area, Qt::AlignCenter, T("No VC transitions here: CV-VC banks sing one (such as \"a k\") before a consonant"));
        return;
    }

    for (const PhonemeBlock& b : blocks) {
        const double x1 = tickToXF(b.startTick);
        const double x2 = tickToXF(b.endTick);
        if (x2 - x1 < 0.5 || x2 < area.left() || x1 > area.right()) continue;
        const bool consonant = b.kind == core::PhonemeKind::Consonant;
        p.setPen(QPen(outlineOf(consonant ? m_palette.consonant : m_palette.vowel), 1.0));
        p.setBrush(consonant ? m_palette.consonant : m_palette.vowel);
        p.drawRect(QRectF(x1, top, x2 - x1, height));
        const double w = p.fontMetrics().horizontalAdvance(b.label);
        if (w + 2 > x2 - x1) continue;
        p.setPen(textOn(consonant ? m_palette.consonant : m_palette.vowel));
        p.drawText(QPointF((x1 + x2 - w) / 2.0, baseline), b.label);
    }

    for (const auto& n : m_notes) {
        if (vcLane) break; // a note missing from the bank is marked in Phonemes
        const NoteAlias* alias = noteAlias(n.id);
        if (!alias || !alias->missing) continue;
        const double x1 = tickToXF(n.startTick), x2 = tickToXF(n.startTick + n.lengthTicks);
        if (x2 < area.left() || x1 > area.right()) continue;
        QPen dashed(markColors(m_palette.dark).missing, 1.2);
        dashed.setDashPattern({4 / 1.2, 3 / 1.2});
        p.setPen(dashed);
        p.setBrush(Qt::NoBrush);
        p.drawRect(QRectF(x1 + 1, top, x2 - x1 - 2, height));
        p.drawText(QPointF((x1 + x2 - p.fontMetrics().horizontalAdvance(QStringLiteral("—"))) / 2.0, baseline), QStringLiteral("—"));
    }

    // Handles appear with the mouse over the lane, and stay on the sounds that are stretched.
    p.setFont(uiFont(11));
    const bool hover = m_hoverLane == m_laneIdx;
    for (const PhonemeHandle& h : m_phonemeHandles) {
        if (h.vc != vcLane) continue;
        const double x = tickToXF(h.tick);
        if (x < area.left() - 40 || x > area.right() + 40) continue;
        const core::Note* note = noteById(h.noteId);
        if (!note) continue;
        const int percent = h.kind == core::PhonemeKind::Consonant ? note->consonantStretchOf(h.part) : note->vowelStretchOf(h.part);
        const bool dragged = m_dragMode == DragMode::Phoneme && m_dragPhoneme.noteId == h.noteId && m_dragPhoneme.kind == h.kind &&
                             m_dragPhoneme.part == h.part;
        if (!hover && !dragged && percent == 100) continue;
        const QColor color = outlineOf(h.kind == core::PhonemeKind::Consonant ? m_palette.consonant : m_palette.vowel);
        p.setPen(QPen(color, 1.4));
        p.setBrush(percent != 100 ? color : QColor(Qt::white));
        p.drawRect(QRectF(x - 3, top + height - 3, 6, 6));
        if (percent == 100 && !dragged) continue;
        const QString text = QStringLiteral("%1%").arg(percent);
        p.setPen(m_palette.laneText);
        p.drawText(QPointF(x - p.fontMetrics().horizontalAdvance(text) / 2.0, top + height + 15.0), text);
    }
}

} // namespace utau::ui
