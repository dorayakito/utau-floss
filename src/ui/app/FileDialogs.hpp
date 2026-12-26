// SPDX-License-Identifier: GPL-3.0-or-later
// File and folder pickers for the whole UI. On Android the platform picker returns content:// URIs,
// which the core cannot open as paths; the Qt widget dialog returns real file paths instead. On the
// desktop these calls are the QFileDialog static functions unchanged.
#pragma once

#include <QFileDialog>
#include <QString>
#include <QStringList>

namespace utau::ui {

inline QFileDialog::Options pickerOptions(QFileDialog::Options options) {
#if defined(Q_OS_ANDROID)
    options |= QFileDialog::DontUseNativeDialog;
#endif
    return options;
}

inline QString getOpenFileName(QWidget* parent, const QString& caption, const QString& dir = QString(),
                               const QString& filter = QString(), QString* selectedFilter = nullptr,
                               QFileDialog::Options options = {}) {
    return QFileDialog::getOpenFileName(parent, caption, dir, filter, selectedFilter, pickerOptions(options));
}

inline QStringList getOpenFileNames(QWidget* parent, const QString& caption, const QString& dir = QString(),
                                    const QString& filter = QString(), QString* selectedFilter = nullptr,
                                    QFileDialog::Options options = {}) {
    return QFileDialog::getOpenFileNames(parent, caption, dir, filter, selectedFilter, pickerOptions(options));
}

inline QString getSaveFileName(QWidget* parent, const QString& caption, const QString& dir = QString(),
                               const QString& filter = QString(), QString* selectedFilter = nullptr,
                               QFileDialog::Options options = {}) {
    return QFileDialog::getSaveFileName(parent, caption, dir, filter, selectedFilter, pickerOptions(options));
}

inline QString getExistingDirectory(QWidget* parent, const QString& caption, const QString& dir = QString(),
                                    QFileDialog::Options options = QFileDialog::ShowDirsOnly) {
    return QFileDialog::getExistingDirectory(parent, caption, dir, pickerOptions(options));
}

} // namespace utau::ui
