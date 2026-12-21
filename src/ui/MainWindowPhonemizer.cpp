// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MainWindow: phonemizer files (Tools > Phonemizer), reloaded whenever they are saved.
#include "ui/MainWindow.hpp"
#include "ui/PianoRollWidget.hpp"
#include "ui/Translator.hpp"
#include "core/AtomicFile.hpp"

#include <QActionGroup>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMessageBox>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTextBrowser>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

namespace utau::ui {

namespace {

/// Name in the project of the phonemizer.txt that comes with the voicebank.
const QString kBankPhonemizer = QStringLiteral("@voicebank");

QString userFolder() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/phonemizers";
}

/// The name comes from the project file, which may be someone else's: it must stay in the folder.
bool safeName(const QString& name) {
    return !name.isEmpty() && name.size() <= 100 && !name.startsWith('.') && !name.contains('/') && !name.contains('\\') && !name.contains(':');
}

QString describe(const core::PhonemizerError& e) {
    using Kind = core::PhonemizerError::Kind;
    QString text;
    switch (e.kind) {
    case Kind::NoVowels: text = T("the [vowels] list is empty"); break;
    case Kind::NoNoteFormulas: text = T("there are no formulas in [note]"); break;
    case Kind::UnknownSection: text = T("there is no section called %1"); break;
    case Kind::OutsideSection: text = T("\"%1\" is not inside any section"); break;
    case Kind::MissingEquals: text = T("\"%1\" needs an = sign"); break;
    case Kind::EmptySide: text = T("\"%1\" needs something on both sides of ="); break;
    case Kind::UnknownPhoneme: text = T("\"%1\" is not in [vowels] or [consonants]"); break;
    case Kind::UnknownVariable: text = T("%1 does not exist"); break;
    case Kind::UnknownCondition: text = T("the condition \"%1\" does not exist"); break;
    case Kind::UnknownMap: text = T("there is no [map %1]"); break;
    case Kind::Brackets: text = T("brackets do not match in \"%1\""); break;
    case Kind::EmptyFormula: text = T("something is missing next to > or | in \"%1\""); break;
    case Kind::LastOptional: text = T("the last alias of a [note] formula cannot be in ( ): \"%1\""); break;
    case Kind::UnknownDictionary: text = T("dictionary \"%1\" not found"); break;
    case Kind::Repeat: text = T("( )* needs a numbered piece, such as {c1}, in \"%1\""); break;
    case Kind::TooLarge: text = T("the file is too large"); break;
    }
    if (text.contains("%1")) text = text.arg(QString::fromStdString(e.text));
    return e.line > 0 ? T("line %1: %2").arg(QString::number(e.line), text) : text;
}

QString stampOf(const QString& path) {
    const QFileInfo info(path);
    return QString("%1|%2|%3").arg(path).arg(info.size()).arg(info.lastModified().toMSecsSinceEpoch());
}

} // namespace

QString MainWindow::phonemizerPath(const QString& name) const {
    if (name == kBankPhonemizer) {
        const QString path = QString::fromStdString(m_vbCache.rootDir()) + "/phonemizer.txt";
        return !m_vbCache.rootDir().empty() && QFileInfo(path).isFile() ? path : QString();
    }
    if (!safeName(name)) return {};
    for (const QString& folder : {userFolder(), QStringLiteral(":/phonemizers")}) {
        const QString path = folder + '/' + name + ".txt";
        if (QFileInfo(path).isFile()) return path;
    }
    return {};
}

void MainWindow::setupPhonemizers() {
    QDir().mkpath(userFolder() + "/dictionaries");
    m_phonemizerLabel = new QLabel(this);
    m_phonemizerLabel->setTextFormat(Qt::PlainText);
    m_phonemizerLabel->setMaximumWidth(520);
    statusBar()->addPermanentWidget(m_phonemizerLabel);
    m_phonemizerLabel->hide();

    // Looks at the file itself, which works the same on every system and for editors that write over
    // the file or replace it. A change counts once it stays the same for two looks, when the
    // editor has finished saving.
    m_phonemizerTimer = new QTimer(this);
    m_phonemizerTimer->setInterval(200);
    connect(m_phonemizerTimer, &QTimer::timeout, this, [this]() {
        const QString stamp = phonemizerStamp();
        if (stamp != m_phonemizerStamp && stamp == m_phonemizerSeen && loadPhonemizer()) phonemizerChanged();
        m_phonemizerSeen = stamp;
    });
}

QString MainWindow::phonemizerStamp() const {
    const QString name = QString::fromStdString(m_project.phonemizer);
    QString stamp = stampOf(phonemizerPath(name));
    if (!m_dictionaryName.isEmpty()) stamp += '|' + stampOf(dictionaryPath(m_dictionaryName));
    return stamp;
}

QString MainWindow::dictionaryPath(const QString& name) const {
    if (!safeName(name)) return {};
    QStringList folders{userFolder() + "/dictionaries", QStringLiteral(":/phonemizers/dictionaries")};
    if (m_project.phonemizer == kBankPhonemizer.toStdString()) folders.prepend(QString::fromStdString(m_vbCache.rootDir()));
    for (const QString& folder : folders) {
        const QString path = folder + '/' + name + ".txt";
        if (QFileInfo(path).isFile()) return path;
    }
    return {};
}

std::shared_ptr<const core::PhonemizerDictionary> MainWindow::loadDictionary(const QString& name) {
    m_dictionaryName = name; // also when it is missing: it may appear later
    const QString stamp = stampOf(dictionaryPath(name));
    if (m_dictionary && stamp == m_dictionaryStamp) return m_dictionary; // read once: they are long
    m_dictionary = nullptr;
    QFile file(dictionaryPath(name));
    if (file.fileName().isEmpty() || !file.open(QIODevice::ReadOnly)) return nullptr;
    m_dictionary = std::make_shared<const core::PhonemizerDictionary>(file.read(64 * 1024 * 1024).toStdString());
    m_dictionaryStamp = stamp;
    return m_dictionary;
}

bool MainWindow::loadPhonemizer() {
    const QString name = QString::fromStdString(m_project.phonemizer);
    const QString path = name.isEmpty() ? QString() : phonemizerPath(name);
    const QString stamp = phonemizerStamp(); // before reading: a later save is seen as a change
    if (name.isEmpty()) m_phonemizerTimer->stop();
    else if (!m_phonemizerTimer->isActive()) m_phonemizerTimer->start();

    QByteArray text;
    bool readable = false;
    if (!path.isEmpty()) {
        QFile file(path);
        readable = file.open(QIODevice::ReadOnly);
        if (readable) text = file.read(5 * 1024 * 1024);
    }
    const bool sameFile = path == m_phonemizerFile;
    const bool sameDictionary = m_dictionaryName.isEmpty() || (m_dictionary && stampOf(dictionaryPath(m_dictionaryName)) == m_dictionaryStamp);
    m_phonemizerStamp = stamp;
    if (sameFile && sameDictionary && text == m_phonemizerText && name == m_phonemizerName) return false;
    m_dictionaryName.clear();
    m_phonemizerFile = path;
    m_phonemizerText = text;
    m_phonemizerName = name;

    const QString shown = name == kBankPhonemizer ? T("from the voicebank") : name;
    QString label, details;
    if (name.isEmpty()) {
        m_vbCache.setPhonemizer(nullptr);
    } else if (!readable) {
        m_vbCache.setPhonemizer(nullptr);
        label = T("⚠ Phonemizer \"%1\" not found: using the automatic one").arg(shown);
    } else {
        std::vector<core::PhonemizerError> errors;
        if (auto phonemizer = core::Phonemizer::parse(text.toStdString(), errors, [this](const std::string& dictionary) {
                return loadDictionary(QString::fromStdString(dictionary));
            })) {
            m_vbCache.setPhonemizer(std::move(phonemizer));
            label = T("Phonemizer: %1").arg(shown);
            details = QDir::toNativeSeparators(path.startsWith(':') ? QString() : path);
        } else {
            // While a file is being edited, the last version that worked keeps singing.
            if (!sameFile) m_vbCache.setPhonemizer(nullptr);
            for (const auto& e : errors) details += (details.isEmpty() ? "" : "\n") + describe(e);
            label = "⚠ " + shown + ", " + describe(errors.front());
            if (errors.size() > 1) label += QString(" (+%1)").arg(errors.size() - 1);
        }
    }
    if (!m_dictionaryName.isEmpty()) m_phonemizerStamp = phonemizerStamp(); // it is watched too from now on
    m_phonemizerLabel->setText(label);
    m_phonemizerLabel->setToolTip(details.isEmpty() ? label : details);
    m_phonemizerLabel->setVisible(!label.isEmpty());
    return true;
}

void MainWindow::phonemizerChanged() {
    refreshCrossfades();
    if (!m_playing) return;
    onPause(); // go on from here with the new aliases
    onPlayToggle();
}

void MainWindow::choosePhonemizer(const QString& name) {
    m_project.phonemizer = name.toStdString();
    pushUndoSnapshot();
    if (loadPhonemizer()) phonemizerChanged();
}

void MainWindow::fillPhonemizerMenu(QMenu* menu) {
    menu->clear();
    const QString current = QString::fromStdString(m_project.phonemizer);
    auto* group = new QActionGroup(menu);
    const auto add = [&](const QString& text, const QString& name) {
        // "&" in a file name is not a shortcut.
        auto* act = menu->addAction(QString(text).replace('&', "&&"), this, [this, name]() { choosePhonemizer(name); });
        act->setCheckable(true);
        act->setChecked(name == current);
        group->addAction(act);
    };
    add(T("Automatic (built-in)"), {});
    if (!phonemizerPath(kBankPhonemizer).isEmpty()) add(T("From the voicebank (phonemizer.txt)"), kBankPhonemizer);
    menu->addSeparator();
    QStringList names;
    for (const QString& folder : {QStringLiteral(":/phonemizers"), userFolder()}) {
        for (const auto& info : QDir(folder).entryInfoList({"*.txt"}, QDir::Files)) {
            if (safeName(info.completeBaseName()) && !names.contains(info.completeBaseName())) names << info.completeBaseName();
        }
    }
    names.sort(Qt::CaseInsensitive);
    for (const QString& name : names) add(name, name);
    if (!current.isEmpty() && phonemizerPath(current).isEmpty()) add(T("%1 (not found)").arg(current), current);
    menu->addSeparator();
    // What the phonemizer adds where a phrase ends; the built-in choice adds neither.
    auto* releases = menu->addAction(T("Automatic R at the End of Phrases"));
    releases->setCheckable(true);
    releases->setChecked(m_vbCache.autoReleases());
    releases->setEnabled(!current.isEmpty());
    connect(releases, &QAction::toggled, this, [this](bool on) { setAutoEndings(on, m_vbCache.autoBreaths()); });
    auto* breaths = menu->addAction(T("Automatic Breath at the End of Phrases"));
    breaths->setCheckable(true);
    breaths->setChecked(m_vbCache.autoBreaths());
    breaths->setEnabled(!current.isEmpty());
    connect(breaths, &QAction::toggled, this, [this](bool on) { setAutoEndings(m_vbCache.autoReleases(), on); });
    menu->addSeparator();
    menu->addAction(T("Edit This Phonemizer"), this, &MainWindow::editPhonemizer)->setEnabled(!phonemizerPath(current).isEmpty());
    menu->addAction(T("New Phonemizer..."), this, &MainWindow::newPhonemizer);
    menu->addAction(T("Open Phonemizers Folder"), this, []() { QDesktopServices::openUrl(QUrl::fromLocalFile(userFolder())); });
    menu->addSeparator();
    menu->addAction(T("Phonemizer Guide"), this, &MainWindow::showPhonemizerGuide);
}

void MainWindow::editPhonemizer() {
    const QString name = QString::fromStdString(m_project.phonemizer);
    QString path = phonemizerPath(name);
    if (path.isEmpty()) return;
    if (path.startsWith(':')) {
        // The ones that come with the program are edited as a copy, which takes their place.
        QFile file(path);
        path = userFolder() + '/' + name + ".txt";
        if (!file.open(QIODevice::ReadOnly) || !core::writeFileAtomically(path.toStdString(), file.readAll().toStdString())) {
            QMessageBox::warning(this, T("Phonemizer"), T("Could not write %1.").arg(path));
            return;
        }
        loadPhonemizer();
    }
    QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    statusBar()->showMessage(T("Save the file to hear the changes: %1").arg(path));
}

void MainWindow::newPhonemizer() {
    bool ok = false;
    const QString name = QInputDialog::getText(this, T("New Phonemizer"), T("Name:"), QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok || name.isEmpty()) return;
    if (!safeName(name) || name == kBankPhonemizer) {
        QMessageBox::warning(this, T("New Phonemizer"), T("The name cannot contain / \\ : or start with a dot."));
        return;
    }
    if (!phonemizerPath(name).isEmpty()) {
        QMessageBox::warning(this, T("New Phonemizer"), T("There is already a phonemizer called \"%1\".").arg(name));
        return;
    }
    QFile file(":/phonemizer-help/" + T("template.txt"));
    const QString path = userFolder() + '/' + name + ".txt";
    if (!file.open(QIODevice::ReadOnly) || !core::writeFileAtomically(path.toStdString(), file.readAll().toStdString())) {
        QMessageBox::warning(this, T("New Phonemizer"), T("Could not write %1.").arg(path));
        return;
    }
    choosePhonemizer(name);
    editPhonemizer();
}

void MainWindow::showPhonemizerGuide() {
    QFile file(":/phonemizer-help/" + T("guide.md"));
    if (!file.open(QIODevice::ReadOnly)) return;
    auto* dialog = new QDialog(this); // stays open next to the text editor
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(T("Phonemizer Guide"));
    dialog->resize(780, 680);
    auto* layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(0, 0, 0, 0);
    auto* browser = new QTextBrowser(dialog);
    browser->setOpenLinks(false);
    browser->document()->setDocumentMargin(18);
    browser->setMarkdown(QString::fromUtf8(file.readAll()));
    layout->addWidget(browser);
    dialog->show();
}

} // namespace utau::ui
