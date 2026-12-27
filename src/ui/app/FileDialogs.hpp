// SPDX-License-Identifier: GPL-3.0-or-later
// File and folder pickers for the whole UI. On Android the platform picker returns content:// URIs,
// which the core cannot open as paths; the Qt widget dialog returns real file paths instead. On the
// desktop these calls are the QFileDialog static functions unchanged. The phone's pickers ask for access
// to the shared storage first, and give nothing until it is allowed.
#pragma once

#include "ui/app/PhoneSupport.hpp"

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
    if (!sharedStorageReady(parent)) return {};
    return QFileDialog::getOpenFileName(parent, caption, pickerStart(dir), filter, selectedFilter, pickerOptions(options));
}

inline QStringList getOpenFileNames(QWidget* parent, const QString& caption, const QString& dir = QString(),
                                    const QString& filter = QString(), QString* selectedFilter = nullptr,
                                    QFileDialog::Options options = {}) {
    if (!sharedStorageReady(parent)) return {};
    return QFileDialog::getOpenFileNames(parent, caption, pickerStart(dir), filter, selectedFilter, pickerOptions(options));
}

inline QString getSaveFileName(QWidget* parent, const QString& caption, const QString& dir = QString(),
                               const QString& filter = QString(), QString* selectedFilter = nullptr,
                               QFileDialog::Options options = {}) {
    if (!sharedStorageReady(parent)) return {};
    return QFileDialog::getSaveFileName(parent, caption, pickerStart(dir), filter, selectedFilter, pickerOptions(options));
}

inline QString getExistingDirectory(QWidget* parent, const QString& caption, const QString& dir = QString(),
                                    QFileDialog::Options options = QFileDialog::ShowDirsOnly) {
    if (!sharedStorageReady(parent)) return {};
    return QFileDialog::getExistingDirectory(parent, caption, pickerStart(dir), pickerOptions(options));
}

} // namespace utau::ui
