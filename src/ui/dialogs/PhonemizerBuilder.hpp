// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// A window that builds a phonemizer file with buttons: the sounds, a ready-made method, the
// formulas one by one with what each does in words, and a test with the loaded voicebank.
// It writes the same text file the guide explains; the Text tab shows it.

#include "core/lyrics/Phonemizer.hpp"
#include "core/lyrics/PhonemizerDraft.hpp"

#include <QDialog>

#include <functional>
#include <set>
#include <string>
#include <vector>

class QButtonGroup;
class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTabWidget;
class QTableWidget;
class QTimer;
class QWidget;

namespace utau::ui {

class PhonemizerBuilder : public QDialog {
    Q_OBJECT

public:
    struct Context {
        std::vector<std::string> aliases;                  ///< Of the loaded voicebank; empty when there is none
        std::function<bool(const std::string&)> exists;    ///< Whether the voicebank has an alias
        core::Phonemizer::Dictionaries dictionaries;
        std::function<QString(const core::PhonemizerError&)> describe;
        /// Writes the file; returns the message of what went wrong, or an empty string.
        std::function<QString(const QString& name, const QString& text)> save;
        std::function<void()> showGuide;
        bool fixedName = false; ///< The voicebank's own phonemizer.txt: its name is not its file's
    };

    PhonemizerBuilder(const QString& text, Context context, QWidget* parent = nullptr);

private:
    enum class List { Vowels, Consonants };

    QWidget* buildBasicsTab();
    QWidget* buildSoundsTab();
    QWidget* buildMethodTab();
    QWidget* buildRulesTab();
    QWidget* buildTestTab();
    QWidget* buildTextTab();

    void loadDraft(const core::PhonemizerDraft& draft); ///< Fills every tab
    void changed();                                     ///< The draft changed: check it again soon
    void check();
    QString currentText() const; ///< The file as it would be saved
    bool saveNow();

    // Sounds
    void refreshChips();
    void addSounds(List list);
    void moveSelected(List to);
    void removeSelected();
    void readFromVoicebank();
    void refreshLetters();
    void takeLetters();

    // Method
    void useMethod(const QString& id);
    void markMethod();

    // Rules
    std::vector<core::PhonemizerDraft::Rule>& rules();
    void refreshRules(int select);
    void showRule();
    void takeRule();
    void insertPiece(const QString& piece, bool condition);
    QString explainRule(const QString& condition, const QString& formula) const;
    QString exampleOf(const core::PhonemizerDraft::Rule& rule, bool end) const;

    void runTest();

    core::PhonemizerDraft m_draft;
    Context m_ctx;
    bool m_loading = false;
    QTabWidget* m_tabs = nullptr;
    QTimer* m_checkTimer = nullptr;
    QLabel* m_status = nullptr;
    QPushButton* m_okBtn = nullptr;
    QPushButton* m_applyBtn = nullptr;

    QLineEdit* m_name = nullptr;
    QComboBox* m_language = nullptr;
    QLineEdit* m_author = nullptr;

    QWidget* m_vowelChips = nullptr;
    QWidget* m_consonantChips = nullptr;
    QLineEdit* m_newSounds = nullptr;
    QLabel* m_soundsNote = nullptr;
    QTableWidget* m_letters = nullptr;

    QButtonGroup* m_methods = nullptr;
    QPushButton* m_useMethod = nullptr;

    QPushButton* m_noteListBtn = nullptr;
    QPushButton* m_endListBtn = nullptr;
    QListWidget* m_ruleList = nullptr;
    QLineEdit* m_ruleCondition = nullptr;
    QLineEdit* m_ruleFormula = nullptr;
    QLineEdit* m_ruleComment = nullptr;
    QLabel* m_ruleWords = nullptr;
    QLineEdit* m_examplePrev = nullptr;
    QLineEdit* m_exampleCur = nullptr;
    QLineEdit* m_exampleNext = nullptr;
    QWidget* m_ruleEditor = nullptr;

    QLineEdit* m_testLyrics = nullptr;
    QTableWidget* m_testTable = nullptr;
    QLabel* m_testNote = nullptr;

    QPlainTextEdit* m_text = nullptr;
    bool m_textEdited = false;
    int m_prevTab = 0;
    std::set<std::string> m_selected; ///< Chips marked in the Sounds tab: "v:a", "c:k"
};

} // namespace utau::ui
