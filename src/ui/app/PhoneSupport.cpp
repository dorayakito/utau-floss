// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/app/PhoneSupport.hpp"

#include "ui/app/AppStyle.hpp"
#include "ui/app/PhoneDialogs.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/PhoneMenu.hpp"

#include <QPointer>
#include <QMouseEvent>
#include <QContextMenuEvent>
#include <QAbstractItemView>
#include <QAbstractScrollArea>
#include <QApplication>
#include <QComboBox>
#include <QDialog>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QFrame>
#include <QHeaderView>
#include <QInputMethod>
#include <QKeyEvent>
#include <QLayout>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QScreen>
#include <QScrollArea>
#include <QScrollPrepareEvent>
#include <QScroller>
#include <QTimer>
#include <QTreeView>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <utility>

#if defined(Q_OS_ANDROID)
#include <QJniEnvironment>
#include <QJniObject>
#include <QtCore/qnativeinterface.h>
#endif

namespace utau::ui {

namespace {

constexpr const char* kFitted = "utauPhoneFitted";
constexpr const char* kFingerScroll = "utauFingerScroll";

/// Qt's own file dialog, narrowed: its lists ask for the width of their longest text, and a folder
/// opens with one tap instead of a double click.
void fitFileDialog(QFileDialog* dialog) {
    for (QComboBox* box : dialog->findChildren<QComboBox*>()) {
        box->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
        box->setMinimumContentsLength(6);
    }
    if (auto* places = dialog->findChild<QWidget*>(QStringLiteral("sidebar"))) places->hide();
    dialog->setLabelText(QFileDialog::LookIn, T("Folder:"));
    dialog->setLabelText(QFileDialog::FileName, T("Name:"));
    dialog->setLabelText(QFileDialog::FileType, T("Type:"));
    dialog->setLabelText(QFileDialog::Accept, dialog->acceptMode() == QFileDialog::AcceptSave ? T("Save")
                                                 : dialog->fileMode() == QFileDialog::Directory ? T("Choose") : T("Open"));
    if (auto* tree = dialog->findChild<QTreeView*>(QStringLiteral("treeView"))) {
        for (int column = 1; column < 4; ++column) tree->hideColumn(column);
        tree->header()->hide();
        tree->setIconSize(QSize(28, 28));
        tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
        QObject::connect(tree, &QAbstractItemView::clicked, dialog, [dialog](const QModelIndex& index) {
            const QString path = index.data(QFileSystemModel::FilePathRole).toString();
            if (path.isEmpty() || !QFileInfo(path).isDir()) return;
            dialog->setDirectory(path);
            if (dialog->acceptMode() == QFileDialog::AcceptSave) return; // the name typed stays
            // The tap also wrote the folder's name, which is not found inside it: the button would be off.
            QTimer::singleShot(0, dialog, [dialog]() {
                if (auto* name = dialog->findChild<QLineEdit*>(QStringLiteral("fileNameEdit"))) name->clear();
            });
        });
    }
}

/// Android puts no frame around a window: a dialog smaller than the screen would melt into the one behind.
void drawEdge(QDialog* dialog) {
    auto* edge = dialog->findChild<QFrame*>(QStringLiteral("phoneEdge"), Qt::FindDirectChildrenOnly);
    if (!edge) {
        edge = new QFrame(dialog);
        edge->setObjectName(QStringLiteral("phoneEdge"));
        edge->setAttribute(Qt::WA_TransparentForMouseEvents);
        edge->setStyleSheet(QStringLiteral("QFrame#phoneEdge { background: transparent; border: 1px solid %1; }")
                                .arg(look().border.name()));
    }
    edge->setGeometry(dialog->rect());
    edge->raise();
    edge->show();
}

class PhoneFilter final : public QObject {
public:
    PhoneFilter(QObject* parent, std::function<void()> onBack) : QObject(parent), m_onBack(std::move(onBack)) {
        connect(QGuiApplication::inputMethod(), &QInputMethod::keyboardRectangleChanged, this, [this]() { makeRoom(); });
        m_hold.setSingleShot(true);
        connect(&m_hold, &QTimer::timeout, this, [this]() {
            if (!m_held || PhoneMenu::current()) return;
            QContextMenuEvent menu(QContextMenuEvent::Mouse, m_held->mapFromGlobal(m_heldAt), m_heldAt);
            QApplication::sendEvent(m_held, &menu);
        });
    }

    bool eventFilter(QObject* watched, QEvent* event) override {
        switch (event->type()) {
        case QEvent::Show: // sent before the window reaches the screen
            if (auto* dialog = qobject_cast<QDialog*>(watched); dialog && dialog->isWindow()) {
                if (const QScreen* screen = dialog->screen()) {
                    fitDialogToScreen(dialog, screen->availableGeometry());
                    // Turning the phone changes the room there is.
                    if (!dialog->property("utauFollowsScreen").toBool()) {
                        dialog->setProperty("utauFollowsScreen", true);
                        connect(screen, &QScreen::availableGeometryChanged, dialog, [dialog](const QRect& now) {
                            if (dialog->isVisible()) fitDialogToScreen(dialog, now);
                        });
                    }
                }
            } else if (auto* area = qobject_cast<QAbstractScrollArea*>(watched)) {
                scrollWithFinger(area);
            }
            // "Ka" is not the alias "ka": the keyboard does not choose the capitals of lyrics and flags.
            if (qobject_cast<QLineEdit*>(watched) || qobject_cast<QPlainTextEdit*>(watched)) {
                auto* field = static_cast<QWidget*>(watched);
                field->setInputMethodHints(field->inputMethodHints() | Qt::ImhNoAutoUppercase);
            }
            return false;
        case QEvent::Resize: // a message box settles its size as it shows
            if (auto* dialog = qobject_cast<QDialog*>(watched)) {
                if (auto* edge = dialog->findChild<QFrame*>(QStringLiteral("phoneEdge"), Qt::FindDirectChildrenOnly)) {
                    edge->setGeometry(QRect(QPoint(0, 0), static_cast<QResizeEvent*>(event)->size()));
                    edge->raise();
                }
            }
            return false;
        case QEvent::MouseButtonPress: // a finger that rests is the right button, where that opens a menu
            if (watched->property("utauHoldMenu").toBool()) {
                m_held = static_cast<QWidget*>(watched);
                m_heldAt = static_cast<QMouseEvent*>(event)->globalPosition().toPoint();
                m_hold.start(550);
            }
            return false;
        case QEvent::ScrollPrepare: // a finger on a knob turns it, and does not scroll what is around
            if (const auto* view = qobject_cast<QWidget*>(watched)) {
                const QWidget* under = view->childAt(static_cast<QScrollPrepareEvent*>(event)->startPos().toPoint());
                for (; under && under != view; under = under->parentWidget()) {
                    if (!under->property("utauOwnsDrag").toBool()) continue;
                    event->ignore();
                    return true;
                }
            }
            return false;
        case QEvent::MouseMove:
            if (m_hold.isActive() && (static_cast<QMouseEvent*>(event)->globalPosition().toPoint() - m_heldAt).manhattanLength() > 10) m_hold.stop();
            return false;
        case QEvent::MouseButtonRelease:
        case QEvent::MouseButtonDblClick:
            m_hold.stop();
            return false;
        case QEvent::KeyPress:
        case QEvent::KeyRelease: {
            auto* key = static_cast<QKeyEvent*>(event);
            if (key->key() != Qt::Key_Back) return false;
            // Both halves are taken: what is left of them closes the window, and the program with it.
            key->accept();
            if (event->type() == QEvent::KeyRelease) QTimer::singleShot(0, this, [this]() { back(); });
            return true;
        }
        default:
            return false;
        }
    }

private:
    /// The dialog being typed in goes above the keyboard, and back when it leaves.
    void makeRoom() {
        auto* dialog = qobject_cast<QDialog*>(QApplication::activeWindow());
        if (!dialog || !dialog->screen()) return;
        const QRect screen = dialog->screen()->availableGeometry();
        fitDialogToScreen(dialog, screen);
        const int covered = keyboardOverlap(dialog);
        if (covered <= 0) return;
        QRect place = dialog->geometry();
        if (dialog->property("utauPhoneFull").toBool()) place.setBottom(place.bottom() - covered);
        else place.moveTop(std::max(screen.top(), place.top() - covered));
        dialog->setGeometry(place);
        QTimer::singleShot(0, dialog, [dialog]() { showFocusedField(dialog); });
    }

    void back() {
        if (QWidget* popup = QApplication::activePopupWidget()) {
            popup->close();
        } else if (PhoneMenu* menu = PhoneMenu::current()) {
            menu->back();
        } else if (auto* dialog = qobject_cast<QDialog*>(QApplication::activeModalWidget())) {
            if (!phoneDialogBack(dialog)) dialog->reject();
        } else if (auto* tool = qobject_cast<QDialog*>(QApplication::activeWindow())) {
            if (!phoneDialogBack(tool)) tool->close();
        } else if (QWidget* window = QApplication::activeWindow(); window && window->parentWidget()) {
            window->close(); // a window of its own over the main one, as the effects
        } else if (m_onBack) {
            m_onBack();
        }
    }

    std::function<void()> m_onBack;
    QTimer m_hold;            ///< Runs while a finger rests on m_held
    QPointer<QWidget> m_held;
    QPoint m_heldAt;
};

} // namespace

bool phoneUi() {
#if defined(Q_OS_ANDROID)
    return true;
#else
    return qEnvironmentVariableIsSet("UTAU_PHONE_UI"); // to look at the phone's windows on a computer
#endif
}

void installPhoneSupport(QApplication& app, std::function<void()> onBack, QObject* owner) {
    app.installEventFilter(new PhoneFilter(owner ? owner : &app, std::move(onBack)));
}

int keyboardOverlap(const QWidget* window) {
    // Android gives it in real pixels, whatever the scale of the screen.
    const QRectF keys = QGuiApplication::inputMethod()->keyboardRectangle();
    if (keys.isEmpty()) return 0;
    const double top = keys.top() / window->devicePixelRatioF();
    return std::clamp(static_cast<int>(std::ceil(window->geometry().bottom() + 1 - top)), 0, window->height());
}

void showFocusedField(const QWidget* window) {
    QWidget* field = QApplication::focusWidget();
    if (!field || !window->isAncestorOf(field)) return;
    for (QWidget* w = field->parentWidget(); w && w != window; w = w->parentWidget()) {
        if (auto* area = qobject_cast<QScrollArea*>(w)) area->ensureWidgetVisible(field, 0, 24);
    }
}

void scrollWithFinger(QAbstractScrollArea* area) {
    if (area->property(kFingerScroll).toBool()) return;
    area->setProperty(kFingerScroll, true);
    if (auto* view = qobject_cast<QAbstractItemView*>(area)) {
        view->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
        view->setHorizontalScrollMode(QAbstractItemView::ScrollPerPixel);
    }
    QScroller* scroller = QScroller::scroller(area->viewport());
    QScrollerProperties props = scroller->scrollerProperties();
    // A finger never rests quite still: under 5 mm it is a tap, or half the keys pressed would do nothing.
    props.setScrollMetric(QScrollerProperties::DragStartDistance, 0.005);
    props.setScrollMetric(QScrollerProperties::HorizontalOvershootPolicy, QScrollerProperties::OvershootAlwaysOff);
    props.setScrollMetric(QScrollerProperties::VerticalOvershootPolicy, QScrollerProperties::OvershootAlwaysOff);
    scroller->setScrollerProperties(props);
    QScroller::grabGesture(area->viewport(), QScroller::LeftMouseButtonGesture);
}

void fitDialogToScreen(QDialog* dialog, const QRect& screen) {
    if (screen.isEmpty()) return;
    auto* files = qobject_cast<QFileDialog*>(dialog);
    const bool first = !dialog->property(kFitted).toBool();
    dialog->setProperty(kFitted, true);
    if (files && first) fitFileDialog(files);

    // A message keeps its size and wraps its text; a file dialog has its own arrangement.
    QSize size = dialog->size();
    if (qobject_cast<QMessageBox*>(dialog)) {
        dialog->setMaximumSize(screen.size());
    } else {
        bool full = files != nullptr;
        if (!files) {
            if (layOutForPhone(dialog, screen.size())) {
                full = fillsPhoneScreen(dialog);
                size = dialog->size();
                size.setWidth(std::min(screen.width() - 24, 480));
            } else { // it places its parts itself
                full = dialog->minimumSize().width() > screen.width() || dialog->size().height() > screen.height();
            }
        }
        dialog->setMinimumSize(dialog->minimumSize().boundedTo(screen.size()));
        if (full) {
            dialog->setProperty("utauPhoneFull", true);
            dialog->setGeometry(screen);
            if (auto* edge = dialog->findChild<QFrame*>(QStringLiteral("phoneEdge"), Qt::FindDirectChildrenOnly)) edge->hide();
            return;
        }
    }
    QRect place(dialog->pos(), size.boundedTo(screen.size()));
    place.moveCenter(screen.center());
    dialog->setGeometry(place);
    drawEdge(dialog);
}

bool sharedStorageReady(QWidget* parent) {
#if defined(Q_OS_ANDROID)
    const QJniObject activity = QNativeInterface::QAndroidApplication::context();
    if (!activity.isValid()) return true;
    const bool pages = QNativeInterface::QAndroidApplication::sdkVersion() >= 30; // Android 11
    if (pages) {
        if (QJniObject::callStaticMethod<jboolean>("android/os/Environment", "isExternalStorageManager", "()Z")) return true;
    } else {
        const QJniObject name = QJniObject::fromString(QStringLiteral("android.permission.WRITE_EXTERNAL_STORAGE"));
        if (activity.callMethod<jint>("checkSelfPermission", "(Ljava/lang/String;)I", name.object<jstring>()) == 0) return true;
    }
    QMessageBox box(QMessageBox::Information, T("Access to files"),
                    T("To open voicebanks and projects kept on the phone, UTAU FLOSS needs access to its files. "
                      "Allow it on the next screen, then come back and choose again."),
                    QMessageBox::Cancel, parent);
    QPushButton* allow = box.addButton(T("Continue"), QMessageBox::AcceptRole);
    box.setDefaultButton(allow);
    box.exec();
    if (box.clickedButton() != static_cast<QAbstractButton*>(allow)) return false;
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([pages]() {
        QJniObject activity = QNativeInterface::QAndroidApplication::context();
        if (pages) {
            const QJniObject uri = QJniObject::callStaticObjectMethod(
                "android/net/Uri", "parse", "(Ljava/lang/String;)Landroid/net/Uri;",
                QJniObject::fromString(QStringLiteral("package:") +
                                       activity.callObjectMethod("getPackageName", "()Ljava/lang/String;").toString())
                    .object<jstring>());
            const QJniObject action = QJniObject::fromString(
                QStringLiteral("android.settings.MANAGE_APP_ALL_FILES_ACCESS_PERMISSION"));
            const QJniObject intent("android/content/Intent", "(Ljava/lang/String;Landroid/net/Uri;)V",
                                    action.object<jstring>(), uri.object());
            activity.callMethod<void>("startActivity", "(Landroid/content/Intent;)V", intent.object());
        } else {
            QJniEnvironment env;
            const QJniObject name = QJniObject::fromString(QStringLiteral("android.permission.WRITE_EXTERNAL_STORAGE"));
            jobjectArray names = env->NewObjectArray(1, env->FindClass("java/lang/String"), name.object());
            activity.callMethod<void>("requestPermissions", "([Ljava/lang/String;I)V", names, jint(1));
            env->DeleteLocalRef(names);
        }
        QJniEnvironment().checkAndClearExceptions();
    });
    return false;
#else
    Q_UNUSED(parent);
    return true;
#endif
}

QString pickerStart(const QString& dir) {
#if defined(Q_OS_ANDROID)
    const QString shared = QStringLiteral("/storage/emulated/0");
    if (dir.isEmpty()) return shared;
    if (QDir::isRelativePath(dir)) return shared + QLatin1Char('/') + dir; // a suggested file name alone
#endif
    return dir;
}

void moveToBackground() {
#if defined(Q_OS_ANDROID)
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([]() {
        QJniObject activity = QNativeInterface::QAndroidApplication::context();
        if (activity.isValid()) activity.callMethod<jboolean>("moveTaskToBack", "(Z)Z", jboolean(true));
    });
#endif
}

} // namespace utau::ui
