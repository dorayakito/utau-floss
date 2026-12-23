// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// The aliases of a voicebank as a sheet: the table model, the view and its keys.
#pragma once

#include "core/model/Models.hpp"

#include <QAbstractTableModel>
#include <QLocale>
#include <QStyledItemDelegate>
#include <QTableView>

#include <functional>
#include <vector>

namespace utau::ui {

/// The alias table of the voice bank: one row per entry that passes the filter, so a bank of
/// thousands of entries costs only the rows on screen.
class BankTableModel : public QAbstractTableModel {
public:
    explicit BankTableModel(QObject* parent) : QAbstractTableModel(parent) {}

    /// Cells that can be typed into (the alias and the five numbers); `edited` hears of each change.
    void setEditable(std::vector<core::OtoEntry>* entries, std::function<void(int entry)> edited);
    void setEntries(const std::vector<core::OtoEntry>* entries);
    void setRows(std::vector<int> rows);
    /// Row of an entry, or -1 when the filter hides it.
    int rowOf(int entry) const;
    /// Index into the entries of a row, or -1.
    int entryAt(int row) const;
    /// The entries changed in place: the rows on screen are drawn again.
    void touch();

    Qt::ItemFlags flags(const QModelIndex& index) const override;
    bool setData(const QModelIndex& index, const QVariant& value, int role) override;
    int rowCount(const QModelIndex& parent = {}) const override;
    int columnCount(const QModelIndex& parent = {}) const override { return parent.isValid() ? 0 : 7; }
    QVariant data(const QModelIndex& index, int role) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role) const override;

private:
    const std::vector<core::OtoEntry>* m_entries = nullptr;
    std::vector<core::OtoEntry>* m_editable = nullptr;
    std::function<void(int)> m_edited;
    std::vector<int> m_rows;
    const QLocale m_locale; ///< Asked for every cell drawn: made once
};

/// The aliases as a sheet, as in a spreadsheet: typing over a cell edits it, Tab and Enter go on to
/// the next cell, and the arrows move between cells (between aliases going up and down). A cell opened
/// with a double click or F2 keeps Left and Right for the text cursor.
class OtoSheetView : public QTableView {
public:
    using QTableView::QTableView;
    bool typedIn() const { return m_typedIn; }
    /// Goes to the cell `dRow` and `dCol` away (columns that cannot be edited are skipped).
    void step(int dRow, int dCol);

protected:
    bool edit(const QModelIndex& index, EditTrigger trigger, QEvent* event) override;

private:
    bool m_typedIn = false;
};

/// The keys of a cell being edited in an OtoSheetView: the arrows and Enter close it and move on.
class OtoSheetDelegate : public QStyledItemDelegate {
public:
    explicit OtoSheetDelegate(OtoSheetView* view) : QStyledItemDelegate(view), m_view(view) {}

protected:
    bool eventFilter(QObject* object, QEvent* event) override;

private:
    OtoSheetView* m_view;
};

} // namespace utau::ui
