// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QFrame>
#include <QIcon>

class QToolButton;

namespace utau::ui {

/// The three sliders that stand for the note properties, drawn: no font of the phone is asked for them.
QIcon slidersIcon(const QColor& ink);

/// What is done most to a note, beside it and in keys the size of a finger (phones only).
class NoteActionBar : public QFrame {
    Q_OBJECT
public:
    explicit NoteActionBar(QWidget* parent);

    /// `several`: more than one note is selected, and the lyric is of one alone.
    /// `properties`: whether the key that opens them is shown.
    void setKeys(bool several, bool properties);

    /// Where a bar of `size` goes for a note at `note`, inside `grid`: above it, below if there is no
    /// room, and over the edge of the grid if neither fits.
    static QPoint placeFor(const QRect& note, const QRect& grid, const QSize& size);

signals:
    void lyricClicked();
    void duplicateClicked();
    void deleteClicked();
    void propertiesClicked();

protected:
    void mousePressEvent(QMouseEvent* event) override;

private:
    QToolButton* m_lyric = nullptr;
    QToolButton* m_properties = nullptr;
};

} // namespace utau::ui
