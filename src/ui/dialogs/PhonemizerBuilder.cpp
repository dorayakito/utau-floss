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

namespace utau::ui {

namespace {

const char* const kMethods[] = {"CV", "VCV", "CVVC", "CVC", "VCCV", "VCV+CVVC"};

QLabel* note(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setWordWrap(true);
    label->setTextFormat(Qt::PlainText);
    return label;
}

QString esc(const QString& s) { return s.toHtmlEscaped(); }

/// What a piece of a formula is, in words.
QString pieceWords(const QString& piece) {
    static const std::pair<const char*, const char*> known[] = {
        {"{c}", "the consonants before the vowel"}, {"{c1}", "the first consonant"}, {"{c2}", "the second consonant"},
        {"{c3}", "the third consonant"}, {"{cl}", "the last consonant before the vowel"},
        {"{ci}", "the consonants before the last one"}, {"{ci1}", "the first of the consonants before the last one"},
        {"{ci2}", "the second of the consonants before the last one"}, {"{v}", "the vowel"},
        {"{cv}", "consonants and vowel together"}, {"{f}", "everything after the vowel"},
        {"{f1}", "the first sound after the vowel"}, {"{f2}", "the second sound after the vowel"},
        {"{fl}", "the last sound after the vowel"}, {"{pv}", "the vowel of the note before"},
        {"{pc}", "the final consonant of the note before"}, {"{p}", "the last sound of the note before"},
        {"{nc}", "the first consonant of the next note"}, {"{nv}", "the vowel of the next note"},
        {"{n}", "the first sound of the next note"}, {"{lyric}", "the lyric as written"},
        {"{hira}", "the syllable in hiragana"}};
    for (const auto& [p, w] : known) {
        if (piece == QLatin1String(p)) return T(w);
    }
    return {};
}

/// Splits at `mark` where it is not inside brackets.
QStringList splitTop(const QString& text, QChar mark) {
    QStringList out;
    int depth = 0;
    QString part;
    for (const QChar c : text) {
        if (c == '(') ++depth;
        if (c == ')') depth = std::max(0, depth - 1);
        if (c == mark && depth == 0) {
            out << part.trimmed();
            part.clear();
            continue;
        }
        part += c;
    }
    out << part.trimmed();
    return out;
}

/// "first, c1 = s z => - {cv}" as its condition and its formula.
std::pair<QString, QString> splitRule(const QString& line) {
    const int at = line.indexOf("=>");
    if (at < 0) return {QString(), line.trimmed()};
    return {line.left(at).trimmed(), line.mid(at + 2).trimmed()};
}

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

/// A widget for a FlowLayout that is as tall as its rows at its width: the layouts around it ask a
/// widget for one height only, so it sets its own minimum when its width or its contents change.
class FlowHost : public QWidget {
public:
    using QWidget::QWidget;
    void fit() {
        if (!layout()) return;
        const int h = layout()->heightForWidth(std::max(1, width()));
        if (h != minimumHeight()) setMinimumHeight(h);
    }

protected:
    void resizeEvent(QResizeEvent* e) override {
        QWidget::resizeEvent(e);
        fit();
    }
};

QWidget* flowHost(QWidget* parent) { return new FlowHost(parent); }

void fitFlow(QWidget* host) {
    if (auto* f = dynamic_cast<FlowHost*>(host)) f->fit();
}

const char* const kCheckedStyle = "QPushButton:checked { background: palette(highlight); color: palette(highlighted-text); }";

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

QWidget* PhonemizerBuilder::buildRulesTab() {
    auto* page = new QWidget(this);
    page->setStyleSheet(kCheckedStyle);
    auto* layout = new QVBoxLayout(page);
    layout->addWidget(note(T("The formulas are tried from the top: the first one whose aliases all exist in the voicebank is "
                             "sung. Note gives the samples up to the held vowel, the last one on the beat; End gives the "
                             "ones after the vowel."), page));
    auto* listRow = new QHBoxLayout();
    m_noteListBtn = new QPushButton(T("Note"), page);
    m_endListBtn = new QPushButton(T("End"), page);
    for (auto* b : {m_noteListBtn, m_endListBtn}) b->setCheckable(true);
    auto* which = new QButtonGroup(page);
    which->addButton(m_noteListBtn);
    which->addButton(m_endListBtn);
    m_noteListBtn->setChecked(true);
    listRow->addWidget(m_noteListBtn);
    listRow->addWidget(m_endListBtn);
    listRow->addStretch(1);
    layout->addLayout(listRow);

    auto* middle = new QHBoxLayout();
    m_ruleList = new QListWidget(page);
    m_ruleList->setObjectName("ruleList");
    m_ruleList->setMinimumHeight(100);
    m_ruleList->setMaximumHeight(180); // the formula under it stays in view
    middle->addWidget(m_ruleList, 1);
    auto* side = new QVBoxLayout();
    auto* add = new QPushButton(T("Add"), page);
    auto* duplicate = new QPushButton(T("Duplicate"), page);
    auto* remove = new QPushButton(T("Remove"), page);
    auto* up = new QPushButton(T("Move Up"), page);
    auto* down = new QPushButton(T("Move Down"), page);
    for (auto* b : {add, duplicate, remove, up, down}) side->addWidget(b);
    side->addStretch(1);
    middle->addLayout(side);
    layout->addLayout(middle);

    auto* editor = new QGroupBox(T("The marked formula"), page);
    m_ruleEditor = editor;
    auto* ed = new QVBoxLayout(editor);
    auto* form = new QFormLayout();
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_ruleCondition = new QLineEdit(editor);
    m_ruleCondition->setPlaceholderText(T("Always (no condition)"));
    m_ruleFormula = new QLineEdit(editor);
    m_ruleFormula->setObjectName("ruleFormula");
    m_ruleComment = new QLineEdit(editor);
    m_ruleComment->setPlaceholderText(T("A note for people, written above the formula"));
    form->addRow(T("Only when:"), m_ruleCondition);
    form->addRow(T("Sings:"), m_ruleFormula);
    form->addRow(T("Comment:"), m_ruleComment);
    ed->addLayout(form);

    const auto buttonRow = [&](const QString& title, const std::vector<std::pair<QString, QString>>& items, bool condition) {
        auto* row = new QHBoxLayout();
        auto* label = new QLabel(title, editor);
        label->setMinimumWidth(90);
        row->addWidget(label, 0, Qt::AlignTop);
        auto* host = flowHost(editor);
        auto* flow = new FlowLayout(host, 4);
        for (const auto& [text, tip] : items) {
            auto* b = new QPushButton(text, host);
            b->setToolTip(tip);
            b->setFocusPolicy(Qt::NoFocus); // the field keeps its cursor
            connect(b, &QPushButton::clicked, this, [this, text, condition]() { insertPiece(text, condition); });
            flow->addWidget(b);
        }
        row->addWidget(host, 1);
        ed->addLayout(row);
    };
    std::vector<std::pair<QString, QString>> pieces;
    for (const char* p : {"{c}", "{c1}", "{c2}", "{cl}", "{ci}", "{v}", "{cv}", "{f}", "{f1}", "{f2}", "{pv}", "{pc}", "{p}",
                          "{nc}", "{nv}", "{n}", "{lyric}"}) {
        pieces.emplace_back(p, pieceWords(p));
    }
    buttonRow(T("Pieces:"), pieces, false);
    buttonRow(T("Marks:"),
              {{" > ", T("then: one sample, then the next")},
               {" | ", T("or: the first one that exists")},
               {"( )", T("only if it exists, otherwise skipped")},
               {"( )*", T("again for each consonant, until they run out")},
               {"-", T("silence, as in \"- ka\" or \"a -\"")},
               {"R", T("the rest sample, as in \"a R\"")},
               {"+", T("hold: the note before goes on through this one")}},
              false);
    buttonRow(T("Conditions:"),
              {{"first", T("after a pause, or the first note")},
               {"last", T("before a pause, or the last note")},
               {"!first", T("not after a pause")},
               {"!last", T("not before a pause")},
               {"!c", T("no consonant before the vowel")},
               {"f1", T("there is a sound after the vowel")},
               {"v = {pv}", T("the same vowel as the note before")},
               {"c1 = ", T("the first consonant is one of these (write them after =)")}},
              true);
    m_ruleWords = new QLabel(editor);
    m_ruleWords->setObjectName("ruleWords");
    m_ruleWords->setWordWrap(true);
    m_ruleWords->setTextFormat(Qt::RichText);
    ed->addWidget(m_ruleWords);
    auto* exampleRow = new QHBoxLayout();
    exampleRow->addWidget(new QLabel(T("Example: note before"), editor));
    m_examplePrev = new QLineEdit("a", editor);
    exampleRow->addWidget(m_examplePrev);
    exampleRow->addWidget(new QLabel(T("this note"), editor));
    m_exampleCur = new QLineEdit("ka", editor);
    exampleRow->addWidget(m_exampleCur);
    exampleRow->addWidget(new QLabel(T("next note"), editor));
    m_exampleNext = new QLineEdit("sa", editor);
    exampleRow->addWidget(m_exampleNext);
    for (auto* e : {m_examplePrev, m_exampleCur, m_exampleNext}) {
        e->setMaximumWidth(90);
        e->setToolTip(T("Empty: a pause"));
        connect(e, &QLineEdit::textChanged, this, [this]() { showRule(); });
    }
    exampleRow->addStretch(1);
    ed->addLayout(exampleRow);
    layout->addWidget(editor);

    connect(which, &QButtonGroup::buttonClicked, this, [this](QAbstractButton*) { refreshRules(0); });
    connect(m_ruleList, &QListWidget::currentRowChanged, this, [this](int) { showRule(); });
    for (auto* e : {m_ruleCondition, m_ruleFormula, m_ruleComment}) {
        connect(e, &QLineEdit::textEdited, this, [this]() { takeRule(); });
    }
    connect(add, &QPushButton::clicked, this, [this]() {
        auto& list = rules();
        const int at = std::clamp(m_ruleList->currentRow() + 1, 0, static_cast<int>(list.size()));
        list.insert(list.begin() + at, {m_endListBtn->isChecked() ? "{v} {f1}" : "{cv}", {}});
        refreshRules(at);
        changed();
        m_ruleFormula->setFocus();
    });
    connect(duplicate, &QPushButton::clicked, this, [this]() {
        auto& list = rules();
        const int row = m_ruleList->currentRow();
        if (row < 0 || row >= static_cast<int>(list.size())) return;
        list.insert(list.begin() + row + 1, list[row]);
        refreshRules(row + 1);
        changed();
    });
    connect(remove, &QPushButton::clicked, this, [this]() {
        auto& list = rules();
        const int row = m_ruleList->currentRow();
        if (row < 0 || row >= static_cast<int>(list.size())) return;
        list.erase(list.begin() + row);
        refreshRules(std::min(row, static_cast<int>(list.size()) - 1));
        changed();
    });
    const auto move = [this](int by) {
        auto& list = rules();
        const int row = m_ruleList->currentRow();
        const int to = row + by;
        if (row < 0 || to < 0 || to >= static_cast<int>(list.size())) return;
        std::swap(list[row], list[to]);
        refreshRules(to);
        changed();
    };
    connect(up, &QPushButton::clicked, this, [move]() { move(-1); });
    connect(down, &QPushButton::clicked, this, [move]() { move(1); });
    return page;
}

std::vector<core::PhonemizerDraft::Rule>& PhonemizerBuilder::rules() {
    return m_endListBtn && m_endListBtn->isChecked() ? m_draft.end : m_draft.note;
}

void PhonemizerBuilder::refreshRules(int select) {
    const auto& list = rules();
    {
        const QSignalBlocker block(m_ruleList);
        m_ruleList->clear();
        for (const auto& r : list) {
            auto* item = new QListWidgetItem(m_ruleList);
            if (r.line.empty()) {
                item->setText("# " + QString::fromStdString(r.comment).replace('\n', ' '));
                item->setForeground(palette().color(QPalette::Disabled, QPalette::Text));
            } else {
                const auto [cond, formula] = splitRule(QString::fromStdString(r.line));
                item->setText(cond.isEmpty() ? formula : QString("%1   ⇒   %2").arg(cond, formula));
                if (!r.comment.empty()) item->setToolTip(QString::fromStdString(r.comment));
            }
        }
        if (list.empty()) m_ruleList->addItem(T("(no formulas: press Add, or choose a method)"));
    }
    m_ruleList->setCurrentRow(list.empty() ? -1 : std::clamp(select, 0, static_cast<int>(list.size()) - 1));
    showRule();
    markMethod();
}

void PhonemizerBuilder::showRule() {
    const auto& list = rules();
    const int row = m_ruleList->currentRow();
    const bool valid = row >= 0 && row < static_cast<int>(list.size());
    m_ruleEditor->setEnabled(valid);
    m_loading = true;
    if (!valid) {
        m_ruleCondition->clear();
        m_ruleFormula->clear();
        m_ruleComment->clear();
        m_ruleWords->clear();
        m_loading = false;
        return;
    }
    const auto& r = list[row];
    const auto [cond, formula] = splitRule(QString::fromStdString(r.line));
    // Spaces at the ends are kept while typing: "a |" is on its way to "a | b".
    if (m_ruleCondition->text().trimmed() != cond) m_ruleCondition->setText(cond);
    if (m_ruleFormula->text().trimmed() != formula) m_ruleFormula->setText(formula);
    const QString comment = QString::fromStdString(r.comment).replace('\n', ' ');
    if (m_ruleComment->text() != comment) m_ruleComment->setText(comment);
    m_loading = false;
    QString words = r.line.empty() ? T("Only a comment: write a formula to make it sing.") : explainRule(cond, formula);
    if (!r.line.empty()) words += "<br><b>" + esc(T("Example:")) + "</b> " + esc(exampleOf(r, m_endListBtn->isChecked()));
    m_ruleWords->setText(words);
}

void PhonemizerBuilder::takeRule() {
    if (m_loading) return;
    auto& list = rules();
    const int row = m_ruleList->currentRow();
    if (row < 0 || row >= static_cast<int>(list.size())) return;
    const QString cond = m_ruleCondition->text().trimmed();
    const QString formula = m_ruleFormula->text().trimmed();
    list[row].line = formula.isEmpty() ? std::string() : (cond.isEmpty() ? formula : cond + " => " + formula).toStdString();
    // A comment of several lines is shown on one; it changes only when it is edited.
    const QString shownComment = QString::fromStdString(list[row].comment).replace('\n', ' ');
    if (m_ruleComment->text() != shownComment) list[row].comment = m_ruleComment->text().trimmed().toStdString();
    if (QListWidgetItem* item = m_ruleList->item(row)) {
        item->setText(list[row].line.empty() ? "# " + m_ruleComment->text()
                      : cond.isEmpty()       ? formula
                                             : QString("%1   ⇒   %2").arg(cond, formula));
    }
    showRule();
    changed();
}

void PhonemizerBuilder::insertPiece(const QString& piece, bool condition) {
    QLineEdit* field = condition ? m_ruleCondition : m_ruleFormula;
    if (!field->isEnabled()) return;
    if (piece == "( )" || piece == "( )*") {
        const QString close = piece == "( )" ? ")" : ")*";
        if (field->hasSelectedText()) {
            field->insert("(" + field->selectedText() + close);
        } else {
            field->insert("(" + close);
            field->cursorBackward(false, close.size());
        }
    } else if (condition) {
        QString text = field->text().trimmed();
        if (!text.isEmpty() && !text.endsWith(',') && !text.endsWith('=')) text += ", ";
        else if (text.endsWith(',')) text += ' ';
        field->setText(text + piece);
    } else {
        field->insert(piece);
    }
    field->setFocus();
    takeRule();
}

QString PhonemizerBuilder::explainRule(const QString& condition, const QString& formula) const {
    QStringList when;
    for (QString part : condition.split(',', Qt::SkipEmptyParts)) {
        part = part.trimmed();
        const bool negated = part.startsWith('!');
        const QString body = negated ? part.mid(1).trimmed() : part;
        const auto named = [](QString piece) {
            if (!piece.startsWith('{')) piece = '{' + piece + '}';
            const QString w = pieceWords(piece);
            return w.isEmpty() ? piece : w;
        };
        if (body == "first" || body == "inicio" || body == "início") {
            when << (negated ? T("not after a pause") : T("after a pause (the start of a phrase)"));
        } else if (body == "last" || body == "final") {
            when << (negated ? T("not before a pause") : T("before a pause (the end of a phrase)"));
        } else if (const int ne = body.indexOf("!="); ne > 0) {
            when << T("%1 is not %2").arg(named(body.left(ne).trimmed()), body.mid(ne + 2).trimmed().split(' ', Qt::SkipEmptyParts).join(QString(" %1 ").arg(T("or"))));
        } else if (const int eq = body.indexOf('='); eq > 0) {
            const QString right = body.mid(eq + 1).trimmed();
            const QString value = right.startsWith('{') ? named(right) : right.split(' ', Qt::SkipEmptyParts).join(QString(" %1 ").arg(T("or")));
            when << T("%1 is %2").arg(named(body.left(eq).trimmed()), value);
        } else {
            when << (negated ? T("there is no %1").arg(named(body)) : T("there is %1").arg(named(body)));
        }
    }
    QString out = when.isEmpty() ? T("Tried always.") : T("Only when %1.").arg(when.join(QString(" %1 ").arg(T("and"))));
    out = esc(out) + "<br>";
    if (formula.trimmed() == "+") return out + esc(T("Holds: the note before goes on through this one, with no new sample."));
    QStringList items;
    for (QString item : splitTop(formula, '>')) {
        if (item.isEmpty()) continue;
        QString extra;
        if (item.startsWith('(') && item.endsWith(")*")) {
            item = item.mid(1, item.size() - 3).trimmed();
            extra = ", " + T("again for each consonant");
        } else if (item.startsWith('(') && item.endsWith(')')) {
            item = item.mid(1, item.size() - 2).trimmed();
            extra = " (" + T("only if it exists") + ")";
        }
        QStringList options;
        for (const QString& o : splitTop(item, '|')) options << "<code>" + esc(o) + "</code>";
        items << options.join(esc(QString(" %1 ").arg(T("or else")))) + esc(extra);
    }
    return out + esc(T("Sings:") + ' ') + items.join(esc(QString(", %1 ").arg(T("then")))) + '.';
}

QString PhonemizerBuilder::exampleOf(const core::PhonemizerDraft::Rule& rule, bool end) const {
    // Only this formula, with the sounds of the file, as if the voicebank had every alias.
    core::PhonemizerDraft d = m_draft;
    d.note.clear();
    d.end.clear();
    if (end) {
        d.note = {{"{cv}", {}}, {"{v}", {}}};
        d.end = {rule};
    } else {
        d.note = {rule};
    }
    std::vector<core::PhonemizerError> errors;
    const auto p = core::Phonemizer::parse(core::writePhonemizerDraft(d), errors, m_ctx.dictionaries);
    if (!p) return errors.empty() || !m_ctx.describe ? T("fix the formula to see one") : m_ctx.describe(errors.front());
    const auto syllable = [&p](const QString& text, bool lastOne) -> std::optional<core::Phonemizer::Syllable> {
        if (text.trimmed().isEmpty()) return std::nullopt;
        auto list = p->read(text.trimmed().toStdString());
        return lastOne ? list.back() : list.front();
    };
    const auto prev = syllable(m_examplePrev->text(), true);
    const auto cur = syllable(m_exampleCur->text(), false);
    const auto next = syllable(m_exampleNext->text(), false);
    if (!cur || cur->empty()) return T("write the lyric of this note");
    const auto r = p->sing(prev ? &*prev : nullptr, *cur, next ? &*next : nullptr, [](const std::string&) { return true; });
    if (r.hold) return T("holds the note before");
    const auto& sounds = end ? r.end : r.note;
    if (sounds.empty() || (!end && r.note.empty())) return T("this formula does not apply here");
    QStringList aliases;
    for (const auto& s : sounds) aliases << QString::fromStdString(s.alias);
    return aliases.join("  >  ");
}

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
