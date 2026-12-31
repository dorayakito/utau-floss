// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// MainWindow: phonemizer files (Tools > Phonemizer), reloaded whenever they are saved.
#include "ui/mainwindow/MainWindow.hpp"
#include "core/lyrics/PhonemizerDraft.hpp"
#include "ui/dialogs/PhonemizerBuilder.hpp"
#include "ui/pianoroll/PianoRollWidget.hpp"
#include "ui/app/Translator.hpp"
#include "core/system/AtomicFile.hpp"

#include <algorithm>
#include <set>

#include <QActionGroup>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QInputDialog>
#include <QLabel>
#include <QLocale>
#include <QMap>
#include <QMenu>
#include <QMessageBox>
#include <QRegularExpression>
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

/// The language a name starts with, as people write it: "PT-BR VCCV", "JA CVVC", "EN Arpasing".
QString languageFromName(const QString& name) {
    static const QMap<QString, QString> prefixes{
        {"PT-BR", "pt-BR"}, {"BR", "pt-BR"}, {"PT", "pt"}, {"JA", "ja"}, {"JP", "ja"}, {"EN", "en"}, {"FR", "fr"},
        {"RU", "ru"}, {"ZH", "zh"}, {"CN", "zh"}, {"YUE", "yue"}, {"AR", "ar"}, {"ES", "es"}, {"KO", "ko"},
        {"KR", "ko"}, {"DE", "de"}, {"IT", "it"}, {"ID", "id"}, {"VI", "vi"}, {"TH", "th"}, {"PL", "pl"},
        {"TR", "tr"}, {"UK", "uk"}, {"FIL", "fil"}};
    // The code may be any word of the name ("PT-BR VCCV", "VCCX PT-BR"). After the first word it must be
    // written in capitals, so that "de" or "it" in a name is not taken for German or Italian.
    const QStringList parts = name.split(QRegularExpression(QStringLiteral("[ _()\\[\\]]+")), Qt::SkipEmptyParts);
    for (qsizetype i = 0; i < parts.size(); ++i) {
        if (i > 0 && parts[i] != parts[i].toUpper()) continue;
        if (const QString code = prefixes.value(parts[i].toUpper()); !code.isEmpty()) return code;
    }
    return {};
}

/// The language's name in the menu, e.g. "Portuguese (Brazil)"; "Other languages" when unknown.
QString languageName(const QString& code) {
    static const QMap<QString, const char*> known{
        {"pt-br", "Portuguese (Brazil)"}, {"pt", "Portuguese"}, {"ja", "Japanese"}, {"en", "English"},
        {"fr", "French"}, {"ru", "Russian"}, {"zh", "Chinese"}, {"yue", "Cantonese"}, {"ar", "Arabic"},
        {"es", "Spanish"}, {"ko", "Korean"}, {"de", "German"}, {"it", "Italian"}};
    if (code.isEmpty()) return T("Other languages");
    if (const auto it = known.find(code.toLower()); it != known.end()) return T(it.value());
    const QLocale locale(QString(code).replace('-', '_'));
    if (locale.language() == QLocale::C) return code;
    QString name = locale.nativeLanguageName();
    if (!name.isEmpty()) name[0] = name[0].toUpper();
    return name.isEmpty() ? code : name;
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
    m_phonemizerLabel->setContentsMargins(0, 0, 10, 0); // clear of the window's rounded corner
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
        else if (stamp == m_phonemizerSeen && syncLayerVoices()) phonemizerChanged();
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
    updatePhonemizerLabel(); // another project, or an undo, may bring another one
    const QString path = name.isEmpty() ? QString() : phonemizerPath(name);
    const QString stamp = phonemizerStamp(); // before reading: a later save is seen as a change
    const bool layersChanged = syncLayerVoices();
    if (name.isEmpty() && m_namedPhonemizers.empty()) m_phonemizerTimer->stop();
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
    if (sameFile && sameDictionary && text == m_phonemizerText && name == m_phonemizerName) return layersChanged;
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
    for (auto& [dir, voice] : m_layerVoices) voice->cache.setPhonemizer(m_vbCache.phonemizer());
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

QString MainWindow::phonemizerLanguage(const QString& name) const {
    QFile file(phonemizerPath(name));
    if (file.open(QIODevice::ReadOnly)) {
        const std::string language = core::Phonemizer::languageOf(file.read(16 * 1024).toStdString());
        if (!language.empty()) return QString::fromStdString(language);
    }
    return languageFromName(name);
}

void MainWindow::addPhonemizersByLanguage(QMenu* menu, const QStringList& names, const QString& current,
                                          const std::function<void(QMenu*, const QString&)>& add) {
    QMap<QString, QStringList> groups; // by the language's name
    for (const QString& name : names) groups[languageName(phonemizerLanguage(name))] << name;
    QStringList order = groups.keys();
    const QString other = languageName({});
    std::sort(order.begin(), order.end(), [&](const QString& a, const QString& b) {
        if ((a == other) != (b == other)) return b == other; // the unknown ones last
        return QString::localeAwareCompare(a, b) < 0;
    });
    for (const QString& language : order) {
        QMenu* sub = menu->addMenu(QString(language).replace('&', "&&"));
        for (const QString& name : groups[language]) add(sub, name);
        if (groups[language].contains(current)) {
            QFont bold = sub->menuAction()->font();
            bold.setBold(true);
            sub->menuAction()->setFont(bold);
        }
    }
}

QStringList MainWindow::phonemizerNames() const {
    QStringList names;
    for (const QString& folder : {QStringLiteral(":/phonemizers"), userFolder()}) {
        for (const auto& info : QDir(folder).entryInfoList({"*.txt"}, QDir::Files)) {
            if (safeName(info.completeBaseName()) && !names.contains(info.completeBaseName())) names << info.completeBaseName();
        }
    }
    names.sort(Qt::CaseInsensitive);
    return names;
}

std::shared_ptr<const core::Phonemizer> MainWindow::parseNamedPhonemizer(const QString& name, const QString& bankRoot) {
    const QString path = name == kBankPhonemizer ? bankRoot + "/phonemizer.txt" : phonemizerPath(name);
    QFile file(path);
    if (path.isEmpty() || !file.open(QIODevice::ReadOnly)) return nullptr;
    std::vector<core::PhonemizerError> errors;
    // Dictionaries are read here without touching the project phonemizer's (m_dictionary).
    return core::Phonemizer::parse(file.read(5 * 1024 * 1024).toStdString(), errors, [&](const std::string& dictionary) {
        const QString dictName = QString::fromStdString(dictionary);
        if (!safeName(dictName)) return std::shared_ptr<const core::PhonemizerDictionary>();
        QStringList folders{userFolder() + "/dictionaries", QStringLiteral(":/phonemizers/dictionaries")};
        if (name == kBankPhonemizer) folders.prepend(bankRoot);
        for (const QString& folder : folders) {
            QFile dict(folder + '/' + dictName + ".txt");
            if (dict.open(QIODevice::ReadOnly)) {
                return std::make_shared<const core::PhonemizerDictionary>(dict.read(64 * 1024 * 1024).toStdString());
            }
        }
        return std::shared_ptr<const core::PhonemizerDictionary>();
    });
}

audio::VoicebankCache& MainWindow::cacheForTrack(const core::Track& track) {
    if (track.voiceDir.empty()) return m_vbCache;
    const auto it = m_layerVoices.find(track.voiceDir);
    return it == m_layerVoices.end() ? m_vbCache : it->second->cache;
}

std::vector<core::Note> MainWindow::activeNotesForEngine() const {
    return core::withLayerPhonemizer(m_pianoRoll->notes(), m_project.activeTrack());
}

bool MainWindow::syncLayerVoices() {
    namespace fs = std::filesystem;
    // Singers: one cache per folder a layer names, other than the project's own.
    std::set<std::string> dirs;
    for (const auto& track : m_project.tracks) {
        if (!track.voiceDir.empty() && track.voiceDir != m_vbCache.rootDir()) dirs.insert(track.voiceDir);
    }
    bool changed = false;
    for (auto it = m_layerVoices.begin(); it != m_layerVoices.end();) {
        if (dirs.count(it->first)) ++it;
        else {
            stopAudioWork();
            it = m_layerVoices.erase(it);
            changed = true;
        }
    }
    for (const auto& dir : dirs) {
        if (m_layerVoices.count(dir) || !audio::isUtauVoicebank(dir)) continue;
        stopAudioWork();
        auto voice = std::make_unique<LayerVoice>();
        if (!voice->cache.loadDirectory(dir, voice->voicebank)) continue;
        m_layerVoices.emplace(dir, std::move(voice));
        changed = true;
    }

    // Phonemizers the layers and notes name, read again when their file changes.
    std::set<std::string> names;
    for (const auto& track : m_project.tracks) {
        if (!track.phonemizer.empty() && track.phonemizer != core::kAutomaticPhonemizer) names.insert(track.phonemizer);
        for (const auto& note : track.notes) {
            if (!note.phonemizer.empty() && note.phonemizer != core::kAutomaticPhonemizer) names.insert(note.phonemizer);
        }
    }
    if (m_pianoRoll) {
        for (const auto& note : m_pianoRoll->notes()) {
            if (!note.phonemizer.empty() && note.phonemizer != core::kAutomaticPhonemizer) names.insert(note.phonemizer);
        }
    }
    std::vector<audio::VoicebankCache*> caches{&m_vbCache};
    for (auto& [dir, voice] : m_layerVoices) caches.push_back(&voice->cache);
    std::map<QString, NamedPhonemizer> next;
    for (auto* cache : caches) {
        const QString root = QString::fromStdString(cache->rootDir());
        audio::VoicebankCache::NamedPhonemizers named;
        for (const auto& n : names) {
            const QString name = QString::fromStdString(n);
            const bool bank = name == kBankPhonemizer;
            const QString key = bank ? name + '|' + root : name;
            const QString path = bank ? root + "/phonemizer.txt" : phonemizerPath(name);
            const QString stamp = stampOf(path);
            auto found = next.find(key);
            if (found == next.end()) {
                const auto old = m_namedPhonemizers.find(key);
                NamedPhonemizer entry;
                if (old != m_namedPhonemizers.end() && old->second.stamp == stamp) entry = old->second;
                else entry = {stamp, parseNamedPhonemizer(name, root)};
                found = next.emplace(key, std::move(entry)).first;
            }
            named[n] = found->second.phonemizer;
        }
        cache->setNamedPhonemizers(std::move(named));
    }
    // Same names and the same files: nothing to sing again.
    QString stamp;
    for (const auto& [key, entry] : next) stamp += key + '=' + entry.stamp + ';';
    for (const auto& [dir, voice] : m_layerVoices) stamp += QString::fromStdString(dir) + ';';
    m_namedPhonemizers = std::move(next);
    for (auto& [dir, voice] : m_layerVoices) {
        voice->cache.setPhonemizer(m_vbCache.phonemizer());
        voice->cache.setAutoVcv(m_vbCache.autoVcv());
        voice->cache.setAutoEndings(m_vbCache.autoReleases(), m_vbCache.autoBreaths());
        voice->cache.setAutoStarts(m_vbCache.autoStarts());
    }
    if (stamp != m_layerVoicesStamp) changed = true;
    m_layerVoicesStamp = stamp;
    if (changed) m_synth.clearCache();
    return changed;
}

void MainWindow::fillPhonemizerMenu(QMenu* menu) {
    menu->clear();
    const QString current = QString::fromStdString(m_project.phonemizer);
    auto* group = new QActionGroup(menu);
    const auto add = [&](QMenu* target, const QString& text, const QString& name) {
        // "&" in a file name is not a shortcut.
        auto* act = target->addAction(QString(text).replace('&', "&&"), this, [this, name]() { choosePhonemizer(name); });
        act->setCheckable(true);
        act->setChecked(name == current);
        group->addAction(act);
    };
    add(menu, T("Automatic (built-in)"), {});
    if (!phonemizerPath(kBankPhonemizer).isEmpty()) add(menu, T("From the voicebank (phonemizer.txt)"), kBankPhonemizer);
    menu->addSeparator();
    addPhonemizersByLanguage(menu, phonemizerNames(), current, [&](QMenu* sub, const QString& name) { add(sub, name, name); });
    if (!current.isEmpty() && phonemizerPath(current).isEmpty()) add(menu, T("%1 (not found)").arg(current), current);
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
    // The lead-in from silence ("- k", "-k"): the built-in choice for CV-VC banks adds it too.
    auto* starts = menu->addAction(T("Automatic \"- C\" at the Start of Phrases"));
    starts->setCheckable(true);
    starts->setChecked(m_vbCache.autoStarts());
    connect(starts, &QAction::toggled, this, [this](bool on) { setAutoStarts(on); });
    menu->addSeparator();
    menu->addAction(T("Edit This Phonemizer"), this, &MainWindow::editPhonemizer)->setEnabled(!phonemizerPath(current).isEmpty());
    menu->addAction(T("Edit This Phonemizer as Text"), this, &MainWindow::editPhonemizerText)->setEnabled(!phonemizerPath(current).isEmpty());
    menu->addAction(T("New Phonemizer..."), this, &MainWindow::newPhonemizer);
    menu->addAction(T("Open Phonemizers Folder"), this, []() { QDesktopServices::openUrl(QUrl::fromLocalFile(userFolder())); });
    menu->addSeparator();
    menu->addAction(T("Phonemizer Guide"), this, &MainWindow::showPhonemizerGuide);
}

void MainWindow::editPhonemizer() {
    const QString name = QString::fromStdString(m_project.phonemizer);
    const QString path = phonemizerPath(name);
    if (path.isEmpty()) return;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, T("Phonemizer"), T("Could not read %1.").arg(path));
        return;
    }
    // A built-in one is saved as a copy in the user's folder, which takes its place.
    openPhonemizerBuilder(QString::fromUtf8(file.read(5 * 1024 * 1024)), name, name == kBankPhonemizer ? path : QString());
}

void MainWindow::editPhonemizerText() {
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
    QFile file(":/phonemizer-help/" + T("template.txt"));
    if (!file.open(QIODevice::ReadOnly)) return;
    core::PhonemizerDraft draft = core::readPhonemizerDraft(file.readAll().toStdString());
    draft.name.clear(); // the builder asks for one
    // With a voicebank loaded, its own sounds instead of the template's.
    std::vector<std::string> aliases;
    for (const auto& e : m_voicebank.entries) aliases.push_back(e.alias);
    const core::SoundGuess guess = core::guessSounds(aliases);
    if (!guess.vowels.empty() && !guess.consonants.empty()) {
        draft.vowels = guess.vowels;
        draft.consonants = guess.consonants;
    }
    openPhonemizerBuilder(QString::fromStdString(core::writePhonemizerDraft(draft)), {}, {});
}

void MainWindow::openPhonemizerBuilder(const QString& text, const QString& name, const QString& fixedPath) {
    PhonemizerBuilder::Context ctx;
    for (const auto& e : m_voicebank.entries) ctx.aliases.push_back(e.alias);
    ctx.exists = [this](const std::string& alias) { return m_vbCache.findAlias(alias) != nullptr; };
    // Its own dictionaries, so the project's phonemizer keeps watching the one it uses.
    auto read = std::make_shared<std::map<QString, std::shared_ptr<const core::PhonemizerDictionary>>>();
    ctx.dictionaries = [this, read](const std::string& dictionary) -> std::shared_ptr<const core::PhonemizerDictionary> {
        const QString key = QString::fromStdString(dictionary);
        auto& found = (*read)[key];
        if (!found) {
            QFile f(dictionaryPath(key));
            if (!f.fileName().isEmpty() && f.open(QIODevice::ReadOnly))
                found = std::make_shared<const core::PhonemizerDictionary>(f.read(64 * 1024 * 1024).toStdString());
        }
        return found;
    };
    ctx.describe = [](const core::PhonemizerError& e) { return describe(e); };
    ctx.showGuide = [this]() { showPhonemizerGuide(); };
    ctx.fixedName = !fixedPath.isEmpty();
    auto saved = std::make_shared<QString>(name); // the name its file has now
    ctx.save = [this, saved, fixedPath](const QString& chosenName, const QString& content) -> QString {
        QString path = fixedPath;
        if (path.isEmpty()) {
            if (!safeName(chosenName) || chosenName == kBankPhonemizer) return T("The name cannot contain / \\ : or start with a dot.");
            if (chosenName != *saved && !phonemizerPath(chosenName).isEmpty())
                return T("There is already a phonemizer called \"%1\".").arg(chosenName);
            path = userFolder() + '/' + chosenName + ".txt";
        }
        if (!core::writeFileAtomically(path.toStdString(), content.toStdString())) return T("Could not write %1.").arg(path);
        const QString chosen = fixedPath.isEmpty() ? chosenName : kBankPhonemizer;
        *saved = chosen;
        if (QString::fromStdString(m_project.phonemizer) != chosen) choosePhonemizer(chosen);
        else if (loadPhonemizer()) phonemizerChanged();
        return {};
    };
    auto* builder = new PhonemizerBuilder(text, std::move(ctx), this);
    builder->setAttribute(Qt::WA_DeleteOnClose);
    builder->show(); // the song can still be played while it is open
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
