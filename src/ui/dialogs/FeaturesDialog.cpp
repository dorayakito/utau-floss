// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs/FeaturesDialog.hpp"
#include "ui/app/FeatureManager.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/dialogs/ResamplersDialog.hpp"
#include "ui/app/Translator.hpp"

#include <algorithm>

#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QDialogButtonBox>
#include <QFrame>
#include <QGuiApplication>
#include <QProcess>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardPaths>
#include <QTabWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace utau::ui {
namespace {

QString sizeText(qint64 bytes) {
    return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat);
}

QString kindText(const QString& kind) {
    if (kind == "builtin") return T("Built in");
    if (kind == "utau-plugin") return T("UTAU plugin");
    if (kind == "toolkit") return T("Toolkit (installed with uv)");
    if (kind == "system") return T("Program you install yourself");
    return T("Download");
}

/// For a program this computer must install itself (no download here): shows the command, which can be
/// copied, or run in Terminal on macOS. UTAU FLOSS does not run it, because it may ask for a password.
void showSetup(QWidget* parent, const FeatureInfo& f) {
    const QString command = f.setup.toHtmlEscaped().replace('\n', QStringLiteral("<br>"));
    QMessageBox box(QMessageBox::Information, T("Install %1").arg(f.name),
                    T("UTAU FLOSS cannot download %1 for this computer. Install it yourself, then reopen this window:")
                            .arg(f.name.toHtmlEscaped()) +
                        QStringLiteral("<br><br><code>%1</code>").arg(command),
                    QMessageBox::NoButton, parent);
    box.setTextFormat(Qt::RichText);
    QPushButton* copy = box.addButton(T("Copy command"), QMessageBox::ActionRole);
    QPushButton* terminal = nullptr;
#if defined(Q_OS_MACOS)
    terminal = box.addButton(T("Open in Terminal"), QMessageBox::ActionRole);
#endif
    box.addButton(QMessageBox::Close);
    box.exec();
    if (box.clickedButton() == copy) {
        QGuiApplication::clipboard()->setText(f.setup);
    } else if (terminal && box.clickedButton() == terminal) {
        const QString line = f.setup.section('\n', 0, 0);
        QProcess::startDetached(QStringLiteral("osascript"),
                                {QStringLiteral("-e"), QStringLiteral("tell application \"Terminal\" to do script \"%1\"").arg(line)});
    }
}

/// For a plugin whose author offers no file that can be pinned (a blog, a shared folder): opens the page and
/// the plugins folder, so the user downloads and unzips it there. Nothing is fetched or run from here.
void showByHand(QWidget* parent, const FeatureInfo& f) {
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/plugins";
    QDir().mkpath(folder);
    QMessageBox box(QMessageBox::Information, T("Install %1").arg(f.name),
                    T("%1 is shared on its author's page, not as a file UTAU FLOSS can check. Download it there, "
                      "unzip it into the plugins folder, then choose Tools > Plugins > Reload Plugins.")
                        .arg(f.name.toHtmlEscaped()) +
                        QStringLiteral("<br><br>") +
                        T("A plugin is a program that runs on your computer with your permissions when you "
                          "use it. Install only plugins you trust."),
                    QMessageBox::NoButton, parent);
    box.setTextFormat(Qt::RichText);
    QPushButton* page = box.addButton(T("Open download page"), QMessageBox::ActionRole);
    QPushButton* open = box.addButton(T("Open plugins folder"), QMessageBox::ActionRole);
    box.addButton(QMessageBox::Close);
    box.exec();
    if (box.clickedButton() == page) QDesktopServices::openUrl(QUrl(f.page));
    else if (box.clickedButton() == open) QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}

} // namespace

FeaturesDialog::FeaturesDialog(FeatureManager* manager, QWidget* parent) : QDialog(parent), m_manager(manager) {
    setWindowTitle(T("Features"));
    resize(680, 680);
    auto* root = new QVBoxLayout(this);
    auto* intro = new QLabel(T("Optional extras. Downloads come from each author's official page and are checked "
                               "before installing."), this);
    intro->setWordWrap(true);
    root->addWidget(intro);
    m_summary = new QLabel(this);
    m_summary->setObjectName("dim");
    root->addWidget(m_summary);

    m_tabs = new QTabWidget(this);
    m_tabs->setDocumentMode(true);
    if (phoneUi()) { // the plugins and the resamplers are programs for a computer
        m_tabs->hide();
        root->addWidget(makePage(false), 1);
    } else {
        m_tabs->addTab(makePage(false), T("Features"));
        m_tabs->addTab(makePage(true), T("UTAU plugins"));
        // The resamplers window, as a page of this one: it keeps its own search and summary.
        auto* resamplers = new ResamplersDialog(manager, m_tabs);
        resamplers->setWindowFlags(Qt::Widget);
        resamplers->hideButtons();
        connect(resamplers, &ResamplersDialog::useRequested, this, &FeaturesDialog::useRequested);
        m_tabs->addTab(resamplers, T("Resamplers and Wavtools"));
        root->addWidget(m_tabs, 1);
    }

    auto* box = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(box);

    connect(manager, &FeatureManager::changed, this, &FeaturesDialog::refresh);
    connect(manager, &FeatureManager::progress, this, [this](const QString& id, qint64 got, qint64 total) {
        auto it = m_rows.find(id);
        if (it == m_rows.end()) return;
        it->bar->show();
        it->bar->setRange(0, total > 0 ? 1000 : 0);
        if (total > 0) it->bar->setValue(static_cast<int>(got * 1000 / total));
    });
    connect(manager, &FeatureManager::stateChanged, this, [this](const QString& id, const QString& status) {
        auto it = m_rows.find(id);
        if (it != m_rows.end()) it->status->setText(status);
    });
    connect(manager, &FeatureManager::finished, this, [this](const QString& id, bool ok, const QString& message) {
        refresh();
        if (!ok) QMessageBox::warning(this, T("Features"), message);
        Q_UNUSED(id);
    });
    refresh();
}

void FeaturesDialog::showTab(Tab tab) {
    m_tabs->setCurrentIndex(static_cast<int>(tab));
}

QWidget* FeaturesDialog::makePage(bool plugins) {
    auto* page = new QWidget(m_tabs);
    auto* lay = new QVBoxLayout(page);
    lay->setContentsMargins(0, 8, 0, 0);
    if (plugins) {
        auto* note = new QLabel(T("Classic UTAU plugins, from the OpenUtau list of legacy plugins. They show up "
                                  "in the Plugins menu."), page);
        note->setObjectName("dim");
        note->setWordWrap(true);
        lay->addWidget(note);
    }
    auto* search = new QLineEdit(page);
    search->setPlaceholderText(T("Search by name, author or description"));
    search->setClearButtonEnabled(true);
    connect(search, &QLineEdit::textChanged, this, [this, plugins](const QString& text) { filter(plugins, text); });
    lay->addWidget(search);

    auto* scroll = new QScrollArea(page);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* host = new QWidget(scroll);
    auto* list = new QVBoxLayout(host);
    list->setSpacing(8);
    for (const FeatureInfo& f : m_manager->features()) {
        if (f.isTool()) continue; // in the resamplers tab
        if ((f.kind == "utau-plugin") == plugins) addCard(f, host, list);
    }
    list->addStretch();
    scroll->setWidget(host);
    lay->addWidget(scroll, 1);
    return page;
}

void FeaturesDialog::addCard(const FeatureInfo& f, QWidget* host, QVBoxLayout* list) {
    auto* card = new QFrame(host);
    card->setFrameShape(QFrame::StyledPanel);
    auto* lay = new QVBoxLayout(card);
    lay->setSpacing(4);

    auto* head = new QHBoxLayout();
    auto* title = new QLabel(QString("<b>%1</b> %2").arg(f.name.toHtmlEscaped(), f.version.toHtmlEscaped()), card);
    head->addWidget(title, 1);
    Row row;
    row.card = card;
    row.text = (f.name + ' ' + f.author + ' ' + f.description + ' ' + T(f.description.toUtf8().constData())).toLower();
    row.status = new QLabel(card);
    head->addWidget(row.status);
    lay->addLayout(head);

    auto* desc = new QLabel(T(f.description.toUtf8().constData()), card);
    desc->setWordWrap(true);
    lay->addWidget(desc);

    QStringList meta;
    meta << kindText(f.kind) << f.author.toHtmlEscaped() << T("License: %1").arg(T(f.license.toUtf8().constData()).toHtmlEscaped());
    if (f.size > 0) meta << sizeText(f.size);
    if (!f.homepage.isEmpty()) {
        meta << QString("<a href=\"%1\">%2</a>").arg(f.homepage.toHtmlEscaped(), QUrl(f.homepage).host());
    }
    auto* info = new QLabel(meta.join(" · "), card);
    info->setOpenExternalLinks(true);
    info->setWordWrap(true);
    QFont small = info->font();
    if (small.pointSizeF() > 0) small.setPointSizeF(small.pointSizeF() * 0.9);
    else if (small.pixelSize() > 0) small.setPixelSize(std::max(9, qRound(small.pixelSize() * 0.9))); // set in pixels by the style
    info->setFont(small);
    lay->addWidget(info);
    if (!f.requirement.isEmpty()) {
        auto* req = new QLabel(T(f.requirement.toUtf8().constData()), card);
        req->setFont(small);
        req->setWordWrap(true);
        lay->addWidget(req);
    }

    auto* buttons = new QHBoxLayout();
    row.bar = new QProgressBar(card);
    row.bar->setTextVisible(false);
    row.bar->setMaximumHeight(8);
    row.bar->hide();
    buttons->addWidget(row.bar, 1);
    buttons->addStretch();
    row.remove = new QPushButton(card);
    row.action = new QPushButton(card);
    buttons->addWidget(row.remove);
    buttons->addWidget(row.action);
    lay->addLayout(buttons);

    const QString id = f.id;
    connect(row.action, &QPushButton::clicked, this, [this, id]() { onAction(id); });
    connect(row.remove, &QPushButton::clicked, this, [this, id]() { onRemove(id); });
    m_rows.insert(id, row);
    list->addWidget(card);
}

void FeaturesDialog::filter(bool plugins, const QString& text) {
    const QString needle = text.trimmed().toLower();
    for (auto it = m_rows.cbegin(); it != m_rows.cend(); ++it) {
        const FeatureInfo* f = m_manager->find(it.key());
        if (!f || (f->kind == "utau-plugin") != plugins) continue;
        it->card->setVisible(needle.isEmpty() || it->text.contains(needle));
    }
}

void FeaturesDialog::refresh() {
    m_manager->rescanPlugins(); // a plugin may have been unzipped by hand since
    const bool busy = m_manager->isBusy();
    int installedCount = 0, downloadable = 0, switchedOn = 0;
    qint64 onDisk = 0;
    for (auto it = m_rows.begin(); it != m_rows.end(); ++it) {
        const FeatureInfo* f = m_manager->find(it.key());
        if (!f) continue;
        Row& row = it.value();
        const bool builtin = f->kind == "builtin";
        const bool installed = m_manager->isInstalled(f->id);
        const bool available = m_manager->isAvailable(f->id);
        const bool working = busy && m_manager->busyId() == f->id;
        const bool managed = m_manager->isManaged(f->id);
        const bool setupOnly = f->url.isEmpty(); // this computer installs it itself, or the user from a page
        if (!working) row.bar->hide();
        if (working) {
            // status text comes from stateChanged
        } else if (installed) {
            const qint64 used = managed ? m_manager->diskUsage(f->id) : 0;
            row.status->setText(builtin ? T("On") : managed ? T("Installed · %1").arg(sizeText(used)) : T("Found on this computer"));
        } else if (!available) {
            row.status->setText(T("Not available for this computer"));
        } else {
            row.status->setText(builtin ? T("Off") : QString());
        }
        const QString installText = f->byHand() ? T("Get it...") : setupOnly ? T("How to install") : T("Install");
        row.action->setText(working ? T("Cancel") : builtin ? (installed ? T("Turn off") : T("Turn on")) : installText);
        row.action->setVisible(working || builtin || (!installed && available));
        row.action->setEnabled(working || !busy);
        row.remove->setText(T("Remove"));
        row.remove->setVisible(!builtin && managed && !working);
        row.remove->setEnabled(!busy);
        if (builtin) {
            switchedOn += installed ? 1 : 0;
        } else {
            ++downloadable;
            installedCount += installed ? 1 : 0;
            onDisk += managed ? m_manager->diskUsage(f->id) : 0;
        }
    }
    QString summary = T("%1 of %2 installed · %3 on disk").arg(installedCount).arg(downloadable).arg(sizeText(onDisk));
    if (switchedOn > 0) summary += QStringLiteral(" · ") + T("%1 built-in switched on").arg(switchedOn);
    m_summary->setText(summary);
}

void FeaturesDialog::onAction(const QString& id) {
    const FeatureInfo* f = m_manager->find(id);
    if (!f) return;
    if (m_manager->isBusy()) {
        if (m_manager->busyId() == id) m_manager->cancel();
        refresh();
        return;
    }
    if (f->kind == "builtin") {
        m_manager->setEnabled(id, !m_manager->isInstalled(id));
        return;
    }
    if (f->byHand()) {
        showByHand(this, *f);
        return;
    }
    if (f->url.isEmpty()) { // nothing to download here: show how to install it
        showSetup(this, *f);
        refresh();
        return;
    }
    // Everything that will be downloaded, with its source, so nothing is fetched unseen.
    QStringList lines;
    qint64 total = 0;
    for (const QString& step : m_manager->installPlan(id)) {
        const FeatureInfo* s = m_manager->find(step);
        if (!s) continue;
        total += s->size;
        lines << QString("• <b>%1 %2</b> — %3, %4<br>&nbsp;&nbsp;%5")
                     .arg(s->name.toHtmlEscaped(), s->version.toHtmlEscaped(), s->author.toHtmlEscaped(),
                          T("License: %1").arg(s->license.toHtmlEscaped()), s->url.toHtmlEscaped());
    }
    QString text = T("UTAU FLOSS will download and install:") + "<br><br>" + lines.join("<br>") + "<br><br>" +
                   T("Total: %1").arg(sizeText(total));
    if (f->kind == "utau-plugin") {
        text += "<br><br>" + T("A plugin is a program that runs on your computer with your permissions when you "
                               "use it. Install only plugins you trust.");
    }
    QMessageBox box(QMessageBox::Question, T("Install %1").arg(f->name), text, QMessageBox::Yes | QMessageBox::No, this);
    box.setTextFormat(Qt::RichText);
    if (box.exec() != QMessageBox::Yes) return;
    m_manager->install(id);
    refresh();
}

void FeaturesDialog::onRemove(const QString& id) {
    const FeatureInfo* f = m_manager->find(id);
    if (!f) return;
    if (QMessageBox::question(this, T("Remove %1").arg(f->name), T("Remove %1 from this computer?").arg(f->name)) !=
        QMessageBox::Yes) {
        return;
    }
    QString error;
    if (!m_manager->uninstall(id, error)) QMessageBox::warning(this, T("Features"), error);
    refresh();
}

} // namespace utau::ui
