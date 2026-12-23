// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// PianoRollWidget: pitch control points of a note (values, curve shape, menu, adding).
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"
#include <QMenu>

#include <algorithm>

namespace utau::ui {

namespace {

/// Time of point `idx` from the note start: the start point plus the widths up to it.
double pointTimeMs(const core::Note& note, int idx) {
    double t = note.pbsTimeMs;
    for (int i = 0; i <= idx; ++i) t += note.pitchPoints[static_cast<size_t>(i)].widthMs;
    return t;
}

} // namespace

bool PianoRollWidget::pitchPointInfo(int noteId, int idx, PitchPointInfo& out) const {
    for (const auto& n : m_notes) {
        if (n.id != noteId) continue;
        if (idx < 0 || idx >= static_cast<int>(n.pitchPoints.size())) return false;
        const auto& pt = n.pitchPoints[static_cast<size_t>(idx)];
        out.count = static_cast<int>(n.pitchPoints.size());
        out.timeMs = pointTimeMs(n, idx);
        out.cents = pt.pitchOffsetSemis * 100.0;
        out.curve = pt.curveType;
        return true;
    }
    return false;
}

bool PianoRollWidget::setPitchPointValues(int noteId, int idx, double timeMs, double cents, core::PitchCurveType curve) {
    for (auto& n : m_notes) {
        if (n.id != noteId) continue;
        if (idx < 0 || idx >= static_cast<int>(n.pitchPoints.size())) return false;
        auto& pts = n.pitchPoints;
        // The width of a point is the time from the one before it: move this width, and take the
        // difference from the next one so that the later points stay where they are.
        const double before = pointTimeMs(n, idx) - pts[static_cast<size_t>(idx)].widthMs;
        const double oldWidth = pts[static_cast<size_t>(idx)].widthMs;
        const double newWidth = std::max(1.0, timeMs - before);
        pts[static_cast<size_t>(idx)].widthMs = newWidth;
        if (static_cast<size_t>(idx) + 1 < pts.size()) {
            auto& next = pts[static_cast<size_t>(idx) + 1];
            next.widthMs = std::max(1.0, next.widthMs + oldWidth - newWidth);
        }
        pts[static_cast<size_t>(idx)].pitchOffsetSemis = cents / 100.0;
        pts[static_cast<size_t>(idx)].curveType = curve;
        emit notesChanged();
        update();
        return true;
    }
    return false;
}

void PianoRollWidget::setCurveOnSelected(core::PitchCurveType curve) {
    bool changed = false;
    for (auto& n : m_notes) {
        if (!(m_selectedIds.count(n.id) > 0 || n.id == m_selectedNoteId)) continue;
        for (auto& pt : n.pitchPoints) {
            pt.curveType = curve;
            changed = true;
        }
    }
    if (changed) {
        emit notesChanged();
        update();
    }
}

void PianoRollWidget::showPitchPointMenu(core::Note& note, int ptIdx, const QPoint& pos) {
    core::Note* n = &note;
    QMenu menu(this);
    auto setCurve = [this, n, ptIdx](core::PitchCurveType ct) {
        n->pitchPoints[static_cast<size_t>(ptIdx)].curveType = ct;
        emit notesChanged();
        update();
    };
    menu.addAction(T("Curve: S-Curve"), [setCurve]() { setCurve(core::PitchCurveType::S); });
    menu.addAction(T("Curve: Linear"), [setCurve]() { setCurve(core::PitchCurveType::Linear); });
    menu.addAction(T("Curve: R-Curve (Ease-Out)"), [setCurve]() { setCurve(core::PitchCurveType::R); });
    menu.addAction(T("Curve: J-Curve (Ease-In)"), [setCurve]() { setCurve(core::PitchCurveType::J); });
    if (n->pitchPoints.size() > 1) {
        menu.addSeparator();
        menu.addAction(T("Delete Control Point"), [this, n, ptIdx]() {
            n->pitchPoints.erase(n->pitchPoints.begin() + ptIdx);
            emit notesChanged();
            update();
        });
    }
    menu.exec(mapToGlobal(pos));
}

void PianoRollWidget::selectNotes(const QList<int>& ids) {
    m_selectedIds.clear();
    for (int id : ids) m_selectedIds.insert(id);
    m_selectedNoteId = ids.isEmpty() ? -1 : ids.first();
    emit noteSelected(m_selectedNoteId);
    update();
}

void PianoRollWidget::addPitchControlPointAt(int noteId, const QPoint& pos) {
    core::Note* targetNote = findNoteById(noteId);
    if (!targetNote) return;
    const double clickMs = spanMs(targetNote->startTick, xToTick(pos.x()));
    const double pitchOff = std::clamp(yToPitch(pos.y()) - targetNote->noteNum, -24.0, 24.0);
    if (targetNote->pitchPoints.empty()) {
        targetNote->pbsTimeMs = std::min(0.0, clickMs - 40.0);
        targetNote->pbsPitchSemis = 0.0;
        targetNote->pitchPoints.push_back({std::max(10.0, clickMs - targetNote->pbsTimeMs), pitchOff, core::PitchCurveType::S});
    } else {
        double endMs = targetNote->pbsTimeMs;
        for (const auto& pt : targetNote->pitchPoints) endMs += pt.widthMs;
        const double width = std::max(10.0, clickMs - endMs);
        targetNote->pitchPoints.push_back({width, pitchOff, core::PitchCurveType::S});
    }
    emit notesChanged();
    update();
}

} // namespace utau::ui
