// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs/UpdatesPanel.hpp"

#include "ui/app/Translator.hpp"

#include <QCheckBox>
#include <QComboBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QTextBrowser>
#include <QVBoxLayout>

namespace utau::ui {

using update::Channel;
using update::Release;
using update::UpdateChecker;

namespace {
const char* const kChannelKey = "updates/channel";
const char* const kAutoCheckKey = "updates/autoCheck";
}

UpdatesPanel::UpdatesPanel(QWidget* parent)
    : QWidget(parent), m_checker(new UpdateChecker(this)) {
    QSettings qs("utau-rt", "utau-rt");
    auto* root = new QVBoxLayout(this);

    auto* form = new QFormLayout();
    form->addRow(T("Installed version:"), new QLabel(UpdateChecker::currentVersion(), this));

    m_channel = new QComboBox(this);
    m_channel->addItem(T("Stable: the latest release"), QStringLiteral("stable"));
    m_channel->addItem(T("Experimental: pre-releases"), QStringLiteral("experimental"));
    m_channel->setCurrentIndex(qs.value(kChannelKey, QStringLiteral("stable")).toString() == QLatin1String("experimental") ? 1 : 0);
    form->addRow(T("Version to follow:"), m_channel);

    m_autoCheck = new QCheckBox(T("Check for updates when the program starts"), this);
    m_autoCheck->setChecked(qs.value(kAutoCheckKey, true).toBool());
    form->addRow(QString(), m_autoCheck);
    root->addLayout(form);

    auto* buttons = new QHBoxLayout();
    m_checkButton = new QPushButton(T("Check now"), this);
    m_installButton = new QPushButton(T("Download and install"), this);
    m_installButton->setEnabled(false);
    buttons->addWidget(m_checkButton);
    buttons->addWidget(m_installButton);
    buttons->addStretch();
    root->addLayout(buttons);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    root->addWidget(m_status);

    m_progress = new QProgressBar(this);
    m_progress->setVisible(false);
    root->addWidget(m_progress);

    m_changes = new QTextBrowser(this);
    m_changes->setOpenExternalLinks(true);
    root->addWidget(m_changes, 1);

    connect(m_channel, &QComboBox::currentIndexChanged, this, [this]() {
        QSettings("utau-rt", "utau-rt").setValue(kChannelKey, m_channel->currentData().toString());
        checkNow();
    });
    connect(m_autoCheck, &QCheckBox::toggled, this, [](bool on) {
        QSettings("utau-rt", "utau-rt").setValue(kAutoCheckKey, on);
    });
    connect(m_checkButton, &QPushButton::clicked, this, &UpdatesPanel::checkNow);
    connect(m_installButton, &QPushButton::clicked, this, &UpdatesPanel::installLatest);

    connect(m_checker, &UpdateChecker::checked, this, &UpdatesPanel::showResult);
    connect(m_checker, &UpdateChecker::checkFailed, this, [this](const QString& message) {
        m_checkButton->setEnabled(true);
        m_status->setText(T("Could not check for updates: %1").arg(message));
    });
    connect(m_checker, &UpdateChecker::downloadProgress, this, [this](qint64 received, qint64 total) {
        m_progress->setVisible(true);
        m_progress->setRange(0, total > 0 ? static_cast<int>(total / 1024) : 0);
        m_progress->setValue(static_cast<int>(received / 1024));
    });
    connect(m_checker, &UpdateChecker::installStatus, this, [this](const QString& message) {
        m_status->setText(message);
    });
    connect(m_checker, &UpdateChecker::installFailed, this, [this](const QString& message) {
        m_installButton->setEnabled(!m_newer.isEmpty());
        m_checkButton->setEnabled(true);
        m_progress->setVisible(false);
        m_status->setText(message);
    });

    checkNow();
}

void UpdatesPanel::checkNow() {
    m_checkButton->setEnabled(false);
    m_installButton->setEnabled(false);
    m_status->setText(T("Checking for updates..."));
    const Channel channel = m_channel->currentData().toString() == QLatin1String("experimental")
        ? Channel::Experimental
        : Channel::Stable;
    m_checker->check(channel);
}

void UpdatesPanel::showResult(bool found, const Release& latest, const QVector<Release>& newer) {
    m_checkButton->setEnabled(true);
    m_latest = latest;
    m_newer = newer;
    const QString current = UpdateChecker::currentVersion();

    if (!found) {
        m_status->setText(T("No release is published in this channel yet. You have version %1.").arg(current));
        m_changes->clear();
        return;
    }
    if (newer.isEmpty()) {
        m_status->setText(T("You have the latest version: %1.").arg(current));
        m_changes->clear();
        return;
    }

    m_status->setText(T("Version %1 is available (you have %2).").arg(latest.tag, current));
    m_installButton->setEnabled(true);

    QString markdown;
    for (const Release& r : newer) {
        const QString date = r.published.isValid() ? QLocale().toString(r.published.date(), QLocale::ShortFormat) : QString();
        markdown += QStringLiteral("## %1%2\n\n").arg(r.tag, date.isEmpty() ? QString() : QStringLiteral(" (%1)").arg(date));
        if (r.prerelease) markdown += QStringLiteral("*%1*\n\n").arg(T("Pre-release"));
        markdown += r.notes.isEmpty() ? QStringLiteral("%1\n\n").arg(T("No notes were written for this release.")) : r.notes + QStringLiteral("\n\n");
    }
    m_changes->setMarkdown(markdown);
}

void UpdatesPanel::installLatest() {
    if (m_newer.isEmpty()) return;
    m_installButton->setEnabled(false);
    m_progress->setVisible(false);
    m_checker->install(m_latest);
}

} // namespace utau::ui
