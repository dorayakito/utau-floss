// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// PhonemizerBuilder: the tab of the rules.
#include "ui/dialogs/PhonemizerBuilder.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/FlowLayout.hpp"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QFormLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPushButton>
#include <QSignalBlocker>
#include <QVBoxLayout>

#include <algorithm>
#include <optional>
#include "ui/dialogs/PhonemizerBuilderText.hpp"

namespace utau::ui {

using namespace utau::ui::builder;

namespace {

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

} // namespace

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

} // namespace utau::ui
