// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QWidget>

class QLabel;
class QBoxLayout;
class QVBoxLayout;

namespace utau::ui {

/// The page shown before a project is open: how to start, the recent projects and the shortcuts
/// worth knowing. The window shows it at launch and whenever it has no project of its own.
class StartPage : public QWidget {
    Q_OBJECT
public:
    explicit StartPage(QWidget* parent = nullptr);

protected:
    void resizeEvent(QResizeEvent* event) override;

public:

    /// The recent projects, most recent first. Each shows its name, folder and date.
    void setRecent(const QStringList& paths);

    /// A voicebank under the singers folder. `validated` is false until it is checked; then
    /// `problems` counts the errors and warnings of the check.
    struct BankCard {
        QString dir;
        QString name;
        QString imagePath; ///< Its picture (character.txt / character.yaml); empty: its first letter
        int aliases = 0;
        bool validated = false;
        int problems = 0;
    };
    /// The banks found in `root`, shown as cards; an empty root says where to choose the folder.
    void setBanks(const QList<BankCard>& banks, const QString& root);

signals:
    void newProject();
    void openFile();
    void importOpenUtau();
    void openRecent(const QString& path);
    void openBank(const QString& dir);
    void validateBank(const QString& dir);
    void chooseBankFolder();

private:
    QVBoxLayout* m_recentLayout = nullptr;
    QVBoxLayout* m_bankLayout = nullptr;
    QLabel* m_bankRoot = nullptr;
    QBoxLayout* m_body = nullptr;   ///< The two columns: side by side, or one above the other
    QVBoxLayout* m_header = nullptr;
};

} // namespace utau::ui
