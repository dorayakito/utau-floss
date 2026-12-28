// SPDX-License-Identifier: GPL-3.0-or-later
// What a phone needs around windows made for a desktop: dialogs that fit the screen and scroll with
// the finger, the Back key, and access to the files the user keeps in the shared storage.
#pragma once

#include <QRect>
#include <QString>
#include <functional>

class QAbstractScrollArea;
class QApplication;
class QDialog;
class QObject;
class QWidget;

namespace utau::ui {

/// Whether the program runs on a phone, with the touch layout.
bool phoneUi();

/// Applies the rest of this file to every window of `app`, now and later. `onBack`: the Back key when
/// no dialog or menu is open (one that is open closes instead).
void installPhoneSupport(QApplication& app, std::function<void()> onBack, QObject* owner = nullptr);

/// Keeps `dialog` inside `screen`. One whose contents ask for more gets them in an area that scrolls.
void fitDialogToScreen(QDialog* dialog, const QRect& screen);

/// How much of the bottom of `window` the keyboard on the screen covers.
int keyboardOverlap(const QWidget* window);

/// Scrolls the areas around the field being typed in so that it can be seen.
void showFocusedField(const QWidget* window);

/// The finger drags what `area` shows. Its buttons and fields still take taps.
void scrollWithFinger(QAbstractScrollArea* area);

/// Android shows a program only its own files until the user allows more: explains it and opens the
/// system page for it. True when the files can be read already; elsewhere, always.
bool sharedStorageReady(QWidget* parent);

/// Where a file picker starts when the caller has no folder of its own: the phone's shared storage.
QString pickerStart(const QString& dir);

/// Leaves the program open, behind the others, as the Back key does in Android's own.
void moveToBackground();

} // namespace utau::ui
