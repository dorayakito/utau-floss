// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/widgets/StartPage.hpp"

#include "ui/app/AppStyle.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"

#include <QDir>
#include <QFileInfo>
#include <QFrame>
#include <QKeySequence>
#include <QBoxLayout>
#include <QHBoxLayout>
#include <QResizeEvent>
#include <QLabel>
#include <QLocale>
#include <QPushButton>
#include <QScrollArea>
#include <QVBoxLayout>

namespace utau::ui {

namespace {

QLabel* heading(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setFont(uiFont(15, true));
    return label;
}

QLabel* dim(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setObjectName("dim");
    return label;
}

/// A key cap, as in the shortcuts of the start page.
QLabel* keyCap(const QString& text, QWidget* parent) {
    auto* cap = new QLabel(text, parent);
    cap->setObjectName("dim");
    cap->setFrameShape(QFrame::Box);
    cap->setMargin(3);
    cap->setMinimumWidth(56);
    cap->setAlignment(Qt::AlignCenter);
    return cap;
}

} // namespace

StartPage::StartPage(QWidget* parent) : QWidget(parent) {
    auto* page = new QVBoxLayout(this);
    page->setContentsMargins(0, 0, 0, 0);
    page->setSpacing(0);
    // The app's name and what is open, as the band at the top of the editor.
    auto* header = new QVBoxLayout();
    m_header = header;
    header->setContentsMargins(48, 22, 48, 18);
    header->setSpacing(2);
    auto* title = new QLabel(QStringLiteral("UTAU FLOSS"), this);
    title->setFont(uiFont(22, true));
    title->setMinimumHeight(30);
    header->addWidget(title);
    auto* subtitle = dim(T("No project open"), this);
    subtitle->setMinimumHeight(22);
    header->addWidget(subtitle);
    page->addLayout(header);

    // Side by side on a wide screen; one above the other on a tall one (resizeEvent).
    auto* body = new QBoxLayout(QBoxLayout::LeftToRight);
    m_body = body;
    page->addLayout(body, 1);
    auto* root = body;
    root->setContentsMargins(48, 24, 48, 36);
    root->setSpacing(40);

    // Left: how to start, and the recent projects.
    auto* left = new QVBoxLayout();
    left->setSpacing(10);
    left->addWidget(heading(T("Start"), this));

    auto* newBtn = new QPushButton(T("New project"), this);
    newBtn->setObjectName("primary");
    newBtn->setToolTip(QStringLiteral("Ctrl+N"));
    connect(newBtn, &QPushButton::clicked, this, &StartPage::newProject);
    left->addWidget(newBtn);

    auto* openBtn = new QPushButton(T("Open project..."), this);
    openBtn->setToolTip(QStringLiteral("Ctrl+O"));
    connect(openBtn, &QPushButton::clicked, this, &StartPage::openFile);
    left->addWidget(openBtn);

    auto* importBtn = new QPushButton(T("Import project from another format..."), this);
    connect(importBtn, &QPushButton::clicked, this, &StartPage::importOpenUtau);
    left->addWidget(importBtn);

    left->addSpacing(18);
    left->addWidget(heading(T("Recent"), this));

    auto* list = new QWidget(this);
    m_recentLayout = new QVBoxLayout(list);
    m_recentLayout->setContentsMargins(0, 0, 0, 0);
    m_recentLayout->setSpacing(4);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidget(list);
    left->addWidget(scroll, 1);

    if (!phoneUi()) { // no keyboard there
        // Tip at the bottom of the left column.
        auto* tip = new QFrame(this);
        tip->setFrameShape(QFrame::StyledPanel);
        auto* tipLayout = new QVBoxLayout(tip);
        tipLayout->addWidget(heading(T("Tip"), tip));
        auto* tipText = dim(T("Any command, note or junction can be found with the search."), tip);
        tipText->setWordWrap(true);
        tipLayout->addWidget(tipText);
        auto* tipKey = new QHBoxLayout();
        tipKey->addWidget(keyCap(QStringLiteral("Ctrl+K"), tip));
        tipKey->addWidget(dim(T("opens the search from any screen"), tip));
        tipKey->addStretch(1);
        tipLayout->addLayout(tipKey);
        left->addWidget(tip);
    }
    root->addLayout(left, 1);

    // Right: the shortcuts worth knowing.
    auto* right = new QVBoxLayout();
    right->setSpacing(10);
    // The voicebanks under the singers folder, one card each.
    right->addWidget(heading(T("Voice banks"), this));
    m_bankRoot = dim(QString(), this);
    m_bankRoot->setWordWrap(true);
    right->addWidget(m_bankRoot);
    auto* bankList = new QWidget(this);
    m_bankLayout = new QVBoxLayout(bankList);
    m_bankLayout->setContentsMargins(0, 0, 0, 0);
    m_bankLayout->setSpacing(6);
    right->addWidget(bankList);
    auto* chooseBtn = new QPushButton(T("Change folder..."), this);
    connect(chooseBtn, &QPushButton::clicked, this, &StartPage::chooseBankFolder);
    right->addWidget(chooseBtn, 0, Qt::AlignLeft);
    if (!phoneUi()) {
        right->addSpacing(14);

        right->addWidget(heading(T("Shortcuts worth knowing"), this));
        const struct { const char* key; const char* text; } shortcuts[] = {
            {"Enter", "write the lyric of the note"},
            {"Tab", "go to the next note"},
            {"V", "see the aliases of the note"},
            {"Space", "play and stop"},
            {"Ctrl+K", "search for a command"}};
        for (const auto& s : shortcuts) {
            auto* row = new QHBoxLayout();
            row->addWidget(keyCap(QString::fromLatin1(s.key), this));
            row->addWidget(new QLabel(T(s.text), this), 1);
            right->addLayout(row);
        }
    }
    right->addStretch(1);
    root->addLayout(right, 1);
}

void StartPage::setBanks(const QList<BankCard>& banks, const QString& root) {
    while (QLayoutItem* item = m_bankLayout->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    if (root.isEmpty()) {
        m_bankRoot->setText(T("Choose the folder where your voicebanks are."));
        return;
    }
    m_bankRoot->setText(T("%1, %2 banks").arg(QDir::toNativeSeparators(root)).arg(banks.size()));
    if (banks.isEmpty()) m_bankLayout->addWidget(dim(T("No voicebank in this folder."), this));
    for (const BankCard& bank : banks) {
        auto* card = new QFrame(this);
        card->setFrameShape(QFrame::StyledPanel);
        auto* row = new QHBoxLayout(card);
        row->setContentsMargins(10, 8, 10, 8);
        // The bank's picture, square and rounded; its first letter when it has none.
        auto* face = new QLabel(card);
        face->setFixedSize(48, 48);
        face->setAlignment(Qt::AlignCenter);
        const QPixmap picture = bankPicture(bank.imagePath, 48, devicePixelRatioF());
        if (picture.isNull()) {
            face->setText(bank.name.left(1).toUpper());
            face->setFont(uiFont(18, true));
        } else {
            face->setPixmap(picture);
        }
        row->addWidget(face);

        auto* text = new QVBoxLayout();
        text->setSpacing(1);
        // Word wrap lets the text shrink: a long name must not push the column wider than the window.
        auto* nameLabel = new QLabel(bank.name, card);
        nameLabel->setWordWrap(true);
        text->addWidget(nameLabel);
        const QString count = T("%1 aliases").arg(bank.aliases);
        QString status;
        if (!bank.validated) {
            status = T("Not validated yet");
        } else if (bank.problems == 0) {
            status = T("Validated");
        } else {
            status = T("%1 problems").arg(bank.problems);
        }
        // The folder too when the bank calls itself otherwise: two banks may share a name.
        const QString folder = QFileInfo(bank.dir).fileName();
        const QString where = folder.compare(bank.name, Qt::CaseInsensitive) == 0 ? QString() : folder + QStringLiteral("  ·  ");
        auto* detail = dim(where + count + QStringLiteral("  ·  ") + status, card);
        detail->setWordWrap(true);
        text->addWidget(detail);
        row->addLayout(text, 1);

        auto* openBtn = new QPushButton(T("Open"), card);
        auto* checkBtn = new QPushButton(T("Validate"), card);
        connect(openBtn, &QPushButton::clicked, this, [this, dir = bank.dir]() { emit openBank(dir); });
        connect(checkBtn, &QPushButton::clicked, this, [this, dir = bank.dir]() { emit validateBank(dir); });
        row->addWidget(openBtn);
        row->addWidget(checkBtn);
        m_bankLayout->addWidget(card);
    }
    m_bankLayout->addStretch(1);
}

void StartPage::setRecent(const QStringList& paths) {
    while (QLayoutItem* item = m_recentLayout->takeAt(0)) {
        delete item->widget();
        delete item;
    }
    if (paths.isEmpty()) {
        m_recentLayout->addWidget(dim(T("No recent projects"), this));
    }
    int shown = 0;
    for (const QString& path : paths) {
        if (shown++ >= 8) break;
        const QFileInfo info(path);
        auto* btn = new QPushButton(this);
        btn->setCursor(Qt::PointingHandCursor);
        btn->setFocusPolicy(Qt::NoFocus);
        btn->setStyleSheet(QStringLiteral("text-align: left; padding: 6px 10px;"));
        const QString date = info.lastModified().isValid()
            ? QLocale().toString(info.lastModified(), QLocale::ShortFormat) : QString();
        btn->setText(QStringLiteral("%1\n%2   %3").arg(info.fileName(), info.dir().dirName(), date));
        connect(btn, &QPushButton::clicked, this, [this, path]() { emit openRecent(path); });
        m_recentLayout->addWidget(btn);
    }
    m_recentLayout->addStretch(1);
}

void StartPage::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    const bool tall = height() > width();
    m_body->setDirection(tall ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    const int side = tall ? 20 : 48;
    m_body->setContentsMargins(side, 24, side, 36);
    m_body->setSpacing(tall ? 28 : 40);
    m_header->setContentsMargins(side, 22, side, 18);
}

} // namespace utau::ui
