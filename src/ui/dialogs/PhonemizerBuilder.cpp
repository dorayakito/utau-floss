// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs/PhonemizerBuilder.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/FlowLayout.hpp"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QComboBox>
#include <QFormLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QTabWidget>
#include <QTableWidget>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>
#include "ui/dialogs/PhonemizerBuilderText.hpp"

namespace utau::ui {

using namespace utau::ui::builder;

namespace {

const char* const kMethods[] = {"CV", "VCV", "CVVC", "CVC", "VCCV", "VCV+CVVC"};

QString methodTitle(const QString& id) { return id == "VCV+CVVC" ? QStringLiteral("VCV + CVVC") : id; }

QString methodText(const QString& id) {
    if (id == "CV") return T("One sample per syllable: ka, sa. The simplest; the notes are not joined.");
    if (id == "VCV") return T("Each sample starts on the vowel before: a ka. Smooth; the most common in Japanese.");
    if (id == "CVVC") return T("The syllable, plus a sample from the vowel into the next consonant: ka, a s, sa.");
    if (id == "CVC") return T("Syllables, and a sample for the consonant at the end: ka + at.");
    if (id == "VCCV") return T("A sample for each pair of sounds, for languages with consonant clusters (BRAPA, English VCCV).");
    return T("VCV where the voicebank has it, CVVC where it does not.");
}

QString methodExample(const QString& id) {
    if (id == "CV") return QStringLiteral("ka sa → - ka, sa");
    if (id == "VCV") return QStringLiteral("ka sa → - ka, a sa, a -");
    if (id == "CVVC") return QStringLiteral("ka sa → - ka, a s + sa, a -");
    if (id == "CVC") return QStringLiteral("kat → ka + at");
    if (id == "VCCV") return QStringLiteral("a tra → - a, a t + t r + _ra, a -");
    return QStringLiteral("ka sa → - ka, a sa | a s + sa, a -");
}

struct LanguageChoice {
    const char* code;
    const char* name;
};
const LanguageChoice kLanguages[] = {
    {"pt-BR", "Portuguese (Brazil)"}, {"pt", "Portuguese"}, {"en", "English"}, {"ja", "Japanese"}, {"es", "Spanish"},
    {"fr", "French"}, {"it", "Italian"}, {"de", "German"}, {"ru", "Russian"}, {"zh", "Chinese"},
    {"yue", "Cantonese"}, {"ko", "Korean"}, {"ar", "Arabic"}};

void fitFlow(QWidget* host) {
    if (auto* f = dynamic_cast<FlowHost*>(host)) f->fit();
}

void clearLayout(QLayout* layout) {
    while (QLayoutItem* item = layout->takeAt(0)) {
        delete item->widget();
        delete item;
    }
}

} // namespace

PhonemizerBuilder::PhonemizerBuilder(const QString& text, Context context, QWidget* parent)
    : QDialog(parent), m_ctx(std::move(context)) {
    setWindowTitle(T("Phonemizer Builder"));
    resize(940, 760);
    auto* root = new QVBoxLayout(this);
    m_tabs = new QTabWidget(this);
    m_tabs->setObjectName("tabs");
    // A tab taller than the window scrolls instead of squeezing its buttons.
    const auto scrolled = [this](QWidget* page) {
        auto* area = new QScrollArea(this);
        area->setWidgetResizable(true);
        area->setFrameShape(QFrame::NoFrame);
        area->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        area->setWidget(page);
        return area;
    };
    m_tabs->addTab(scrolled(buildBasicsTab()), T("1. Basics"));
    m_tabs->addTab(scrolled(buildSoundsTab()), T("2. Sounds"));
    m_tabs->addTab(scrolled(buildMethodTab()), T("3. Method"));
    m_tabs->addTab(scrolled(buildRulesTab()), T("4. Rules"));
    m_tabs->addTab(buildTestTab(), T("5. Test"));
    m_tabs->addTab(buildTextTab(), T("Text"));
    root->addWidget(m_tabs, 1);

    auto* bottom = new QHBoxLayout();
    m_status = new QLabel(this);
    m_status->setObjectName("status");
    m_status->setWordWrap(true);
    m_status->setTextFormat(Qt::PlainText);
    bottom->addWidget(m_status, 1);
    m_okBtn = new QPushButton(T("OK"), this);
    m_okBtn->setObjectName("ok");
    auto* cancel = new QPushButton(T("Cancel"), this);
    m_applyBtn = new QPushButton(T("Apply"), this);
    m_applyBtn->setObjectName("apply");
    m_okBtn->setDefault(true);
    bottom->addWidget(m_okBtn);
    bottom->addWidget(cancel);
    bottom->addWidget(m_applyBtn);
    root->addLayout(bottom);
    connect(m_okBtn, &QPushButton::clicked, this, [this]() {
        if (saveNow()) accept();
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
    connect(m_applyBtn, &QPushButton::clicked, this, [this]() { saveNow(); });

    m_checkTimer = new QTimer(this);
    m_checkTimer->setSingleShot(true);
    m_checkTimer->setInterval(150);
    connect(m_checkTimer, &QTimer::timeout, this, &PhonemizerBuilder::check);

    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int index) {
        const int textTab = m_tabs->count() - 1;
        if (m_prevTab == textTab && m_textEdited) {
            // What was written by hand goes back into the other tabs.
            m_textEdited = false;
            loadDraft(core::readPhonemizerDraft(m_text->toPlainText().toStdString()));
        }
        if (index == textTab) {
            m_loading = true;
            m_text->setPlainText(QString::fromStdString(core::writePhonemizerDraft(m_draft)));
            m_loading = false;
            m_textEdited = false;
        }
        if (index == textTab - 1) runTest();
        m_prevTab = index;
    });

    loadDraft(core::readPhonemizerDraft(text.toStdString()));
}

// ---- Basics -------------------------------------------------------------------------------

QWidget* PhonemizerBuilder::buildBasicsTab() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(note(T("A phonemizer decides which samples of the voicebank sing each note: you write \"ka\" and it "
                             "picks \"- ka\", \"a ka\" or \"a k\" + \"ka\". Go through the tabs in order; the bar at the "
                             "bottom says at once if something is missing."), page));
    auto* form = new QFormLayout();
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_name = new QLineEdit(page);
    m_name->setObjectName("name");
    m_name->setPlaceholderText(T("For example: PT-BR CVVC of my voicebank"));
    m_name->setReadOnly(m_ctx.fixedName);
    form->addRow(T("Name:"), m_name);
    m_language = new QComboBox(page);
    m_language->addItem(T("None (taken from the name)"), QString());
    for (const auto& l : kLanguages) m_language->addItem(QString("%1 (%2)").arg(T(l.name), l.code), QString(l.code));
    form->addRow(T("Language:"), m_language);
    m_author = new QLineEdit(page);
    form->addRow(T("Author:"), m_author);
    layout->addLayout(form);
    layout->addWidget(note(T("The menu groups the phonemizers by language."), page));

    auto* steps = new QGroupBox(T("The steps"), page);
    auto* stepsLayout = new QVBoxLayout(steps);
    stepsLayout->addWidget(note(T("2. Sounds: the vowels and consonants of your voicebank. A button reads them from its aliases."), steps));
    stepsLayout->addWidget(note(T("3. Method: how the voicebank was recorded (CV, VCV, CVVC...). It fills in the rules."), steps));
    stepsLayout->addWidget(note(T("4. Rules: the formulas, one by one, with what each one does in words. Optional."), steps));
    stepsLayout->addWidget(note(T("5. Test: write some lyrics and see the aliases each note gets."), steps));
    stepsLayout->addWidget(note(T("Text: the file this window writes, for those who prefer to edit it by hand."), steps));
    layout->addWidget(steps);
    if (m_ctx.showGuide) {
        auto* guide = new QPushButton(T("Open the Full Guide"), page);
        connect(guide, &QPushButton::clicked, this, [this]() { m_ctx.showGuide(); });
        auto* row = new QHBoxLayout();
        row->addWidget(guide);
        row->addStretch(1);
        layout->addLayout(row);
    }
    layout->addStretch(1);

    connect(m_name, &QLineEdit::textChanged, this, [this](const QString& s) {
        if (m_loading) return;
        m_draft.name = s.trimmed().toStdString();
        changed();
    });
    connect(m_language, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) {
        if (m_loading) return;
        m_draft.language = m_language->currentData().toString().toStdString();
        changed();
    });
    connect(m_author, &QLineEdit::textChanged, this, [this](const QString& s) {
        if (m_loading) return;
        m_draft.author = s.trimmed().toStdString();
        changed();
    });
    return page;
}

// ---- Sounds -------------------------------------------------------------------------------

QWidget* PhonemizerBuilder::buildSoundsTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet("QPushButton#chip { border: 1px solid palette(mid); border-radius: 11px; padding: 3px 11px; min-width: 18px; }"
                        "QPushButton#chip:checked { background: palette(highlight); color: palette(highlighted-text); }");
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(note(T("Vowels and consonants are the sounds the formulas put together. Write them as the aliases of "
                             "your oto.ini do: if the voicebank has \"a ka\", the vowel is a and the consonant is k."), page));
    auto* readRow = new QHBoxLayout();
    auto* readBtn = new QPushButton(T("Read from the Voicebank"), page);
    readBtn->setObjectName("readVoicebank");
    readBtn->setEnabled(!m_ctx.aliases.empty());
    readBtn->setToolTip(m_ctx.aliases.empty() ? T("Load a voicebank first") : T("Suggests the sounds its aliases use"));
    readRow->addWidget(readBtn);
    m_soundsNote = note(QString(), page);
    readRow->addWidget(m_soundsNote, 1);
    layout->addLayout(readRow);

    const auto chipBox = [&](const QString& title, QWidget*& host) {
        auto* box = new QGroupBox(title, page);
        auto* boxLayout = new QVBoxLayout(box);
        host = flowHost(box);
        new FlowLayout(host, 6);
        boxLayout->addWidget(host);
        layout->addWidget(box);
    };
    chipBox(T("Vowels"), m_vowelChips);
    chipBox(T("Consonants"), m_consonantChips);

    auto* addRow = new QHBoxLayout();
    m_newSounds = new QLineEdit(page);
    m_newSounds->setPlaceholderText(T("New sounds, separated by spaces"));
    auto* addVowels = new QPushButton(T("Add as Vowels"), page);
    auto* addConsonants = new QPushButton(T("Add as Consonants"), page);
    addRow->addWidget(m_newSounds, 1);
    addRow->addWidget(addVowels);
    addRow->addWidget(addConsonants);
    layout->addLayout(addRow);

    auto* selRow = new QHBoxLayout();
    selRow->addWidget(new QLabel(T("Marked:"), page));
    auto* toVowel = new QPushButton(T("Make Vowel"), page);
    auto* toConsonant = new QPushButton(T("Make Consonant"), page);
    auto* remove = new QPushButton(T("Remove"), page);
    selRow->addWidget(toVowel);
    selRow->addWidget(toConsonant);
    selRow->addWidget(remove);
    selRow->addStretch(1);
    layout->addLayout(selRow);
    layout->addWidget(note(T("Click the sounds to mark them, then choose what they are. A * among the consonants takes "
                             "any other sound separated by spaces as a consonant."), page));

    auto* letters = new QGroupBox(T("Spellings (optional)"), page);
    auto* lettersLayout = new QVBoxLayout(letters);
    lettersLayout->addWidget(note(T("When the lyrics are written in the usual way and not with the sounds' names: "
                                    "\"ç = s\", \"qu = k\". Several spellings may share one line: \"á à â = a\"."), letters));
    m_letters = new QTableWidget(0, 2, letters);
    m_letters->setHorizontalHeaderLabels({T("Written"), T("Sounds")});
    m_letters->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_letters->verticalHeader()->hide();
    m_letters->setMinimumHeight(110);
    lettersLayout->addWidget(m_letters, 1);
    auto* lettersRow = new QHBoxLayout();
    auto* addLetter = new QPushButton(T("Add"), letters);
    auto* removeLetter = new QPushButton(T("Remove"), letters);
    lettersRow->addWidget(addLetter);
    lettersRow->addWidget(removeLetter);
    lettersRow->addStretch(1);
    lettersLayout->addLayout(lettersRow);
    layout->addWidget(letters, 1);

    connect(readBtn, &QPushButton::clicked, this, &PhonemizerBuilder::readFromVoicebank);
    connect(addVowels, &QPushButton::clicked, this, [this]() { addSounds(List::Vowels); });
    connect(addConsonants, &QPushButton::clicked, this, [this]() { addSounds(List::Consonants); });
    connect(m_newSounds, &QLineEdit::returnPressed, this, [this]() { addSounds(List::Consonants); });
    connect(toVowel, &QPushButton::clicked, this, [this]() { moveSelected(List::Vowels); });
    connect(toConsonant, &QPushButton::clicked, this, [this]() { moveSelected(List::Consonants); });
    connect(remove, &QPushButton::clicked, this, &PhonemizerBuilder::removeSelected);
    connect(addLetter, &QPushButton::clicked, this, [this]() {
        m_draft.letters.push_back({});
        refreshLetters();
        m_letters->setCurrentCell(m_letters->rowCount() - 1, 0);
        m_letters->editItem(m_letters->item(m_letters->rowCount() - 1, 0));
    });
    connect(removeLetter, &QPushButton::clicked, this, [this]() {
        const int row = m_letters->currentRow();
        if (row < 0 || row >= static_cast<int>(m_draft.letters.size())) return;
        m_draft.letters.erase(m_draft.letters.begin() + row);
        refreshLetters();
        changed();
    });
    connect(m_letters, &QTableWidget::itemChanged, this, [this](QTableWidgetItem*) {
        if (!m_loading) takeLetters();
    });
    return page;
}

void PhonemizerBuilder::refreshChips() {
    const auto fill = [this](QWidget* host, const std::vector<std::string>& sounds, const char* kind) {
        clearLayout(host->layout());
        for (const auto& s : sounds) {
            const std::string key = std::string(kind) + ':' + s;
            auto* chip = new QPushButton(QString::fromStdString(s), host);
            chip->setObjectName("chip");
            chip->setCheckable(true);
            chip->setChecked(m_selected.count(key) > 0);
            if (s == "*") chip->setToolTip(T("Any other sound separated by spaces"));
            connect(chip, &QPushButton::toggled, this, [this, key](bool on) {
                if (on) m_selected.insert(key);
                else m_selected.erase(key);
            });
            host->layout()->addWidget(chip);
        }
        if (sounds.empty()) {
            auto* empty = new QLabel(T("(none yet)"), host);
            empty->setEnabled(false);
            host->layout()->addWidget(empty);
        }
    };
    fill(m_vowelChips, m_draft.vowels, "v");
    fill(m_consonantChips, m_draft.consonants, "c");
    fitFlow(m_vowelChips);
    fitFlow(m_consonantChips);
}

void PhonemizerBuilder::addSounds(List list) {
    auto& to = list == List::Vowels ? m_draft.vowels : m_draft.consonants;
    auto& other = list == List::Vowels ? m_draft.consonants : m_draft.vowels;
    for (const QString& s : m_newSounds->text().split(' ', Qt::SkipEmptyParts)) {
        const std::string sound = s.toStdString();
        std::erase(other, sound);
        if (std::find(to.begin(), to.end(), sound) == to.end()) to.push_back(sound);
    }
    m_newSounds->clear();
    refreshChips();
    changed();
}

void PhonemizerBuilder::moveSelected(List list) {
    auto& to = list == List::Vowels ? m_draft.vowels : m_draft.consonants;
    auto& from = list == List::Vowels ? m_draft.consonants : m_draft.vowels;
    const char fromKind = list == List::Vowels ? 'c' : 'v';
    for (const auto& key : m_selected) {
        if (key[0] != fromKind) continue;
        const std::string sound = key.substr(2);
        std::erase(from, sound);
        if (std::find(to.begin(), to.end(), sound) == to.end()) to.push_back(sound);
    }
    m_selected.clear();
    refreshChips();
    changed();
}

void PhonemizerBuilder::removeSelected() {
    for (const auto& key : m_selected) std::erase(key[0] == 'v' ? m_draft.vowels : m_draft.consonants, key.substr(2));
    m_selected.clear();
    refreshChips();
    changed();
}

void PhonemizerBuilder::readFromVoicebank() {
    const core::SoundGuess guess = core::guessSounds(m_ctx.aliases);
    int added = 0;
    const auto has = [this](const std::string& s) {
        return std::find(m_draft.vowels.begin(), m_draft.vowels.end(), s) != m_draft.vowels.end() ||
               std::find(m_draft.consonants.begin(), m_draft.consonants.end(), s) != m_draft.consonants.end();
    };
    for (const auto& v : guess.vowels) {
        if (!has(v)) { m_draft.vowels.push_back(v); ++added; }
    }
    for (const auto& c : guess.consonants) {
        if (!has(c)) { m_draft.consonants.push_back(c); ++added; }
    }
    if (guess.vowels.empty() && guess.consonants.empty()) {
        m_soundsNote->setText(T("No sounds were found in the aliases (only Latin letters are read)."));
        return;
    }
    m_soundsNote->setText(T("%1 vowels and %2 consonants in the aliases, %3 of them new. Check them: it is a guess.")
                              .arg(guess.vowels.size()).arg(guess.consonants.size()).arg(added));
    refreshChips();
    changed();
}

void PhonemizerBuilder::refreshLetters() {
    m_loading = true;
    m_letters->setRowCount(static_cast<int>(m_draft.letters.size()));
    for (int i = 0; i < static_cast<int>(m_draft.letters.size()); ++i) {
        const auto& l = m_draft.letters[i];
        auto* from = new QTableWidgetItem(QString::fromStdString(l.from));
        if (!l.comment.empty()) from->setToolTip(QString::fromStdString(l.comment));
        m_letters->setItem(i, 0, from);
        m_letters->setItem(i, 1, new QTableWidgetItem(QString::fromStdString(l.to)));
    }
    m_loading = false;
}

void PhonemizerBuilder::takeLetters() {
    for (int i = 0; i < m_letters->rowCount() && i < static_cast<int>(m_draft.letters.size()); ++i) {
        const auto text = [this, i](int col) {
            const QTableWidgetItem* item = m_letters->item(i, col);
            return item ? item->text().trimmed().toStdString() : std::string();
        };
        m_draft.letters[i].from = text(0);
        m_draft.letters[i].to = text(1);
    }
    changed();
}

// ---- Method -------------------------------------------------------------------------------

QWidget* PhonemizerBuilder::buildMethodTab() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(note(T("The method is how the voicebank was recorded. Choose yours and press the button below: its "
                             "formulas go to the Rules tab, where they can still be changed. A formula whose aliases are "
                             "not in the voicebank is skipped, so a method also works with a voicebank that has fewer."), page));
    auto* grid = new QGridLayout();
    m_methods = new QButtonGroup(this);
    m_methods->setExclusive(true);
    int i = 0;
    for (const char* id : kMethods) {
        const QString key = id;
        auto* card = new QPushButton(page);
        card->setCheckable(true);
        card->setProperty("method", key);
        card->setText(QString("%1\n%2\n%3").arg(methodTitle(key), methodText(key), methodExample(key)));
        card->setStyleSheet(QString("QPushButton { text-align: left; padding: 10px; } ") + kCheckedStyle);
        card->setMinimumHeight(86);
        card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        m_methods->addButton(card);
        grid->addWidget(card, i / 2, i % 2);
        ++i;
    }
    layout->addLayout(grid);
    auto* row = new QHBoxLayout();
    m_useMethod = new QPushButton(T("Use This Method"), page);
    m_useMethod->setObjectName("useMethod");
    m_useMethod->setEnabled(false);
    row->addWidget(m_useMethod);
    row->addStretch(1);
    layout->addLayout(row);
    layout->addStretch(1);
    connect(m_methods, &QButtonGroup::buttonClicked, this, [this](QAbstractButton*) { m_useMethod->setEnabled(true); });
    connect(m_useMethod, &QPushButton::clicked, this, [this]() {
        if (QAbstractButton* b = m_methods->checkedButton()) useMethod(b->property("method").toString());
    });
    return page;
}

void PhonemizerBuilder::useMethod(const QString& id) {
    const core::PhonemizerMethod method = core::phonemizerMethod(id.toStdString());
    if (!m_draft.note.empty() || !m_draft.end.empty()) {
        const auto answer = QMessageBox::question(this, T("Phonemizer Builder"),
                                                  T("Replace the formulas of the Rules tab with the ones of %1?").arg(methodTitle(id)));
        if (answer != QMessageBox::Yes) return;
    }
    m_draft.note.clear();
    m_draft.end.clear();
    for (const auto& f : method.note) m_draft.note.push_back({f, {}});
    for (const auto& f : method.end) m_draft.end.push_back({f, {}});
    refreshRules(0);
    changed();
    m_tabs->setCurrentIndex(3); // the rules it gave
}

void PhonemizerBuilder::markMethod() {
    for (QAbstractButton* b : m_methods->buttons()) {
        const core::PhonemizerMethod m = core::phonemizerMethod(b->property("method").toString().toStdString());
        const auto same = [](const std::vector<std::string>& a, const std::vector<core::PhonemizerDraft::Rule>& b) {
            if (a.size() != b.size()) return false;
            for (size_t i = 0; i < a.size(); ++i) {
                if (a[i] != b[i].line) return false;
            }
            return true;
        };
        if (same(m.note, m_draft.note) && same(m.end, m_draft.end)) {
            b->setChecked(true);
            return;
        }
    }
    // None matches: no card stays marked.
    m_methods->setExclusive(false);
    for (QAbstractButton* b : m_methods->buttons()) b->setChecked(false);
    m_methods->setExclusive(true);
}

// ---- Rules --------------------------------------------------------------------------------

// ---- Test ---------------------------------------------------------------------------------

QWidget* PhonemizerBuilder::buildTestTab() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(note(T("Write some lyrics, separated by spaces, to see the aliases each note gets with the loaded "
                             "voicebank. R is a pause."), page));
    auto* row = new QHBoxLayout();
    m_testLyrics = new QLineEdit("ka sa ta R a i u", page);
    m_testLyrics->setObjectName("testLyrics");
    auto* run = new QPushButton(T("Test"), page);
    row->addWidget(m_testLyrics, 1);
    row->addWidget(run);
    layout->addLayout(row);
    m_testNote = note(QString(), page);
    layout->addWidget(m_testNote);
    m_testTable = new QTableWidget(0, 5, page);
    m_testTable->setObjectName("testTable");
    m_testTable->setHorizontalHeaderLabels({T("Lyric"), T("Sounds"), T("Before the beat"), T("On the beat"), T("After the vowel")});
    m_testTable->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_testTable->verticalHeader()->hide();
    m_testTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    layout->addWidget(m_testTable, 1);
    connect(run, &QPushButton::clicked, this, &PhonemizerBuilder::runTest);
    connect(m_testLyrics, &QLineEdit::returnPressed, this, &PhonemizerBuilder::runTest);
    return page;
}

void PhonemizerBuilder::runTest() {
    m_testTable->setRowCount(0);
    std::vector<core::PhonemizerError> errors;
    const auto p = core::Phonemizer::parse(currentText().toStdString(), errors, m_ctx.dictionaries);
    if (!p) {
        m_testNote->setText(T("Fix the file first: %1").arg(errors.empty() || !m_ctx.describe ? QString() : m_ctx.describe(errors.front())));
        return;
    }
    const bool bank = !m_ctx.aliases.empty() && m_ctx.exists;
    m_testNote->setText(bank ? T("Red: no formula fits, or the alias is not in the voicebank.")
                             : T("No voicebank is loaded: every alias counts as existing."));
    const auto exists = [&](const std::string& a) { return !bank || m_ctx.exists(a); };

    struct Part { core::Phonemizer::Syllable syllable; QString lyric; };
    std::vector<std::optional<Part>> parts;
    for (const QString& word : m_testLyrics->text().split(' ', Qt::SkipEmptyParts)) {
        if (word == "R" || word == "-") {
            parts.emplace_back();
            continue;
        }
        bool firstPart = true;
        for (auto& s : p->read(word.toStdString())) {
            parts.push_back(Part{std::move(s), firstPart ? word : QStringLiteral("+")});
            firstPart = false;
        }
    }
    const QColor bad(220, 60, 60);
    int fitted = 0;
    const auto at = [&](size_t i) { return i < parts.size() && parts[i] ? &parts[i]->syllable : nullptr; };
    for (size_t i = 0; i < parts.size(); ++i) {
        if (!parts[i]) continue;
        const auto& s = parts[i]->syllable;
        const auto r = p->sing(i > 0 ? at(i - 1) : nullptr, s, at(i + 1), exists);
        const int row = m_testTable->rowCount();
        m_testTable->insertRow(row);
        QStringList sounds;
        for (const auto& c : s.start) sounds << QString::fromStdString(c);
        if (!s.vowel.empty()) sounds << QString::fromStdString(s.vowel);
        for (const auto& f : s.finals) sounds << QString::fromStdString(f);
        const auto cell = [&](int col, const QString& text, bool wrong) {
            auto* item = new QTableWidgetItem(text);
            if (wrong) item->setForeground(bad);
            m_testTable->setItem(row, col, item);
        };
        cell(0, parts[i]->lyric, false);
        cell(1, s.empty() ? T("(not understood)") : sounds.join(' '), s.empty());
        if (r.hold) {
            cell(3, T("+ (holds the note before)"), false);
            continue;
        }
        if (r.note.empty()) {
            cell(3, T("no formula fits"), true);
            continue;
        }
        const auto list = [&](auto begin, auto end) {
            QStringList out;
            bool wrong = false;
            for (auto it = begin; it != end; ++it) {
                out << QString::fromStdString(it->alias);
                wrong = wrong || !exists(it->alias);
            }
            return std::make_pair(out.join("  >  "), wrong);
        };
        ++fitted;
        const auto before = list(r.note.begin(), r.note.end() - 1);
        const auto beat = list(r.note.end() - 1, r.note.end());
        const auto after = list(r.end.begin(), r.end.end());
        cell(2, before.first, before.second);
        cell(3, beat.first, beat.second);
        cell(4, after.first, after.second);
    }
    if (bank && fitted == 0 && m_testTable->rowCount() > 0) {
        // Nothing found its aliases: show how this voicebank writes them.
        QStringList samples;
        for (size_t i = 0; i < m_ctx.aliases.size() && samples.size() < 8; i += std::max<size_t>(1, m_ctx.aliases.size() / 8)) {
            samples << "\"" + QString::fromStdString(m_ctx.aliases[i]) + "\"";
        }
        m_testNote->setText(T("No note found its aliases. This voicebank writes them like this: %1. Make the sounds and "
                              "the formulas write them the same way.").arg(samples.join(", ")));
    }
}

// ---- Text ---------------------------------------------------------------------------------

QWidget* PhonemizerBuilder::buildTextTab() {
    auto* page = new QWidget(this);
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(note(T("The file the other tabs write. It may be edited here too: the other tabs take the changes "
                             "when you go back to them."), page));
    m_text = new QPlainTextEdit(page);
    m_text->setObjectName("text");
    m_text->setLineWrapMode(QPlainTextEdit::NoWrap);
    QFont mono = m_text->font();
    mono.setFamily("Menlo");
    mono.setStyleHint(QFont::Monospace);
    m_text->setFont(mono);
    layout->addWidget(m_text, 1);
    connect(m_text, &QPlainTextEdit::textChanged, this, [this]() {
        if (m_loading) return;
        m_textEdited = true;
        changed();
    });
    return page;
}

// ---- The whole --------------------------------------------------------------------------

void PhonemizerBuilder::loadDraft(const core::PhonemizerDraft& draft) {
    m_draft = draft;
    m_loading = true;
    m_name->setText(QString::fromStdString(m_draft.name));
    const QString lang = QString::fromStdString(m_draft.language);
    int idx = m_language->findData(lang);
    if (idx < 0) {
        m_language->addItem(lang, lang);
        idx = m_language->count() - 1;
    }
    m_language->setCurrentIndex(idx);
    m_author->setText(QString::fromStdString(m_draft.author));
    m_loading = false;
    m_selected.clear();
    refreshChips();
    refreshLetters();
    refreshRules(0);
    changed();
}

void PhonemizerBuilder::changed() {
    if (m_checkTimer) m_checkTimer->start();
}

QString PhonemizerBuilder::currentText() const {
    if (m_textEdited) return m_text->toPlainText();
    return QString::fromStdString(core::writePhonemizerDraft(m_draft));
}

void PhonemizerBuilder::check() {
    std::vector<core::PhonemizerError> errors;
    const auto p = core::Phonemizer::parse(currentText().toStdString(), errors, m_ctx.dictionaries);
    const bool named = !QString::fromStdString(m_draft.name).trimmed().isEmpty() || m_textEdited;
    QString text;
    bool ok = false;
    if (!p) {
        text = "⚠ " + (errors.empty() || !m_ctx.describe ? T("The file has errors.") : m_ctx.describe(errors.front()));
        if (errors.size() > 1) text += QString(" (+%1)").arg(errors.size() - 1);
    } else if (!named) {
        text = "⚠ " + T("Give it a name in the Basics tab.");
    } else {
        ok = true;
        text = "✓ " + T("Ready: %1 vowels, %2 consonants, %3 formulas in Note and %4 in End.")
                          .arg(m_draft.vowels.size())
                          .arg(m_draft.consonants.size())
                          .arg(m_draft.note.size())
                          .arg(m_draft.end.size());
    }
    m_status->setText(text);
    QPalette pal = m_status->palette();
    pal.setColor(QPalette::WindowText, ok ? palette().color(QPalette::WindowText) : QColor(220, 60, 60));
    m_status->setPalette(pal);
    m_okBtn->setEnabled(ok);
    m_applyBtn->setEnabled(ok);
    if (m_tabs->currentIndex() == m_tabs->count() - 2) runTest();
}

bool PhonemizerBuilder::saveNow() {
    if (m_checkTimer->isActive()) {
        m_checkTimer->stop();
        check();
    }
    if (!m_okBtn->isEnabled()) return false;
    const QString text = currentText();
    const QString name = m_textEdited ? QString::fromStdString(core::readPhonemizerDraft(text.toStdString()).name).trimmed()
                                      : QString::fromStdString(m_draft.name).trimmed();
    const QString error = m_ctx.save ? m_ctx.save(name.isEmpty() ? m_name->text().trimmed() : name, text) : QString();
    if (!error.isEmpty()) {
        QMessageBox::warning(this, T("Phonemizer Builder"), error);
        return false;
    }
    m_status->setText("✓ " + T("Saved. The notes sing with it now."));
    return true;
}

} // namespace utau::ui
