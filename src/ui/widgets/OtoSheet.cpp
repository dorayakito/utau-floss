// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/OtoSheet.hpp"

#include <QKeyEvent>

#include <algorithm>
#include <cmath>

namespace utau::ui {

void BankTableModel::setEditable(std::vector<core::OtoEntry>* entries, std::function<void(int entry)> edited) {
    m_editable = entries;
    m_edited = std::move(edited);
}

Qt::ItemFlags BankTableModel::flags(const QModelIndex& index) const {
    Qt::ItemFlags f = QAbstractTableModel::flags(index);
    if (m_editable && index.isValid() && index.column() != 1) f |= Qt::ItemIsEditable;
    return f;
}

bool BankTableModel::setData(const QModelIndex& index, const QVariant& value, int role) {
    if (!m_editable || role != Qt::EditRole || !index.isValid()) return false;
    const int entry = entryAt(index.row());
    if (entry < 0) return false;
    core::OtoEntry& e = (*m_editable)[static_cast<size_t>(entry)];
    if (index.column() == 0) {
        const std::string alias = value.toString().trimmed().toStdString();
        if (alias == e.alias) return false;
        e.alias = alias;
    } else {
        // Either decimal mark is fine, whatever the language of the system.
        QString text = value.toString().trimmed();
        text.replace(QLocale().decimalPoint(), QStringLiteral("."));
        text.replace(QLatin1Char(','), QLatin1Char('.'));
        bool ok = false;
        const double v = text.toDouble(&ok);
        if (!ok || !std::isfinite(v)) return false;
        double* field[] = {nullptr, nullptr, &e.offsetMs, &e.consonantMs, &e.cutoffMs, &e.preutteranceMs, &e.overlapMs};
        if (index.column() >= 7 || *field[index.column()] == v) return false;
        *field[index.column()] = index.column() == 5 ? std::max(0.0, v) : v;
    }
    emit dataChanged(index, index);
    if (m_edited) m_edited(entry);
    return true;
}

void BankTableModel::setEntries(const std::vector<core::OtoEntry>* entries) {
    beginResetModel();
    m_entries = entries;
    m_rows.clear();
    endResetModel();
}

void BankTableModel::setRows(std::vector<int> rows) {
    beginResetModel();
    m_rows = std::move(rows);
    endResetModel();
}

int BankTableModel::rowOf(int entry) const {
    const auto it = std::find(m_rows.begin(), m_rows.end(), entry);
    return it == m_rows.end() ? -1 : static_cast<int>(it - m_rows.begin());
}

void BankTableModel::touch() {
    if (!m_rows.empty()) emit dataChanged(index(0, 0), index(rowCount() - 1, columnCount() - 1));
}

int BankTableModel::entryAt(int row) const {
    return row >= 0 && row < static_cast<int>(m_rows.size()) ? m_rows[static_cast<size_t>(row)] : -1;
}

int BankTableModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(m_rows.size());
}

QVariant BankTableModel::data(const QModelIndex& index, int role) const {
    if (!index.isValid() || (role != Qt::DisplayRole && role != Qt::EditRole)) return {};
    const int entry = entryAt(index.row());
    if (entry < 0 || !m_entries) return {};
    const core::OtoEntry& e = (*m_entries)[static_cast<size_t>(entry)];
    const QLocale& locale = m_locale;
    if (role == Qt::EditRole) {
        // What is typed over: the alias as it is, the numbers with their decimals.
        switch (index.column()) {
        case 0: return QString::fromStdString(e.alias);
        case 2: return locale.toString(e.offsetMs, 'g', 10);
        case 3: return locale.toString(e.consonantMs, 'g', 10);
        case 4: return locale.toString(e.cutoffMs, 'g', 10);
        case 5: return locale.toString(e.preutteranceMs, 'g', 10);
        case 6: return locale.toString(e.overlapMs, 'g', 10);
        default: return {};
        }
    }
    switch (index.column()) {
    case 0: return QString::fromStdString(e.alias.empty() ? e.wavFile : e.alias);
    case 1: return QString::fromStdString(e.wavFile);
    case 2: return locale.toString(e.offsetMs, 'f', 0);
    case 3: return locale.toString(e.consonantMs, 'f', 0);
    case 4: return locale.toString(e.cutoffMs, 'f', 0);
    case 5: return locale.toString(e.preutteranceMs, 'f', 0);
    case 6: return locale.toString(e.overlapMs, 'f', 0);
    default: return {};
    }
}

QVariant BankTableModel::headerData(int section, Qt::Orientation orientation, int role) const {
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole) return {};
    static const char* const names[] = {"Alias", "File", "Offset", "Cons.", "Cutoff", "Pre", "Over"};
    return section >= 0 && section < 7 ? QVariant(QString::fromLatin1(names[section])) : QVariant();
}

void OtoSheetView::step(int dRow, int dCol) {
    const QModelIndex cur = currentIndex();
    if (!cur.isValid()) return;
    int row = std::clamp(cur.row() + dRow, 0, model()->rowCount() - 1);
    int col = cur.column();
    if (dCol != 0) {
        do {
            col += dCol;
        } while (col >= 0 && col < model()->columnCount() && !(model()->flags(model()->index(row, col)) & Qt::ItemIsEditable));
        if (col < 0 || col >= model()->columnCount()) col = cur.column();
    }
    const QModelIndex next = model()->index(row, col);
    setCurrentIndex(next);
    scrollTo(next);
}

bool OtoSheetView::edit(const QModelIndex& index, EditTrigger trigger, QEvent* event) {
    if (trigger == AnyKeyPressed) m_typedIn = true;
    else if (trigger == DoubleClicked || trigger == EditKeyPressed) m_typedIn = false;
    return QTableView::edit(index, trigger, event);
}

bool OtoSheetDelegate::eventFilter(QObject* object, QEvent* event) {
    auto* editor = qobject_cast<QWidget*>(object);
    if (editor && event->type() == QEvent::KeyPress) {
        const auto* key = static_cast<QKeyEvent*>(event);
        int dRow = 0, dCol = 0;
        switch (key->key()) {
        case Qt::Key_Up: dRow = -1; break;
        case Qt::Key_Down: dRow = 1; break;
        case Qt::Key_Return:
        case Qt::Key_Enter: dRow = (key->modifiers() & Qt::ShiftModifier) ? -1 : 1; break;
        case Qt::Key_Left:
            if (m_view->typedIn()) dCol = -1;
            break;
        case Qt::Key_Right:
            if (m_view->typedIn()) dCol = 1;
            break;
        default: break;
        }
        if (dRow != 0 || dCol != 0) {
            emit commitData(editor);
            emit closeEditor(editor, QAbstractItemDelegate::NoHint);
            m_view->step(dRow, dCol);
            return true;
        }
    }
    return QStyledItemDelegate::eventFilter(object, event);
}

} // namespace utau::ui
