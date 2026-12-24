// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs/ResamplersDialog.hpp"
#include "ui/app/FeatureManager.hpp"
#include "ui/app/Translator.hpp"

#include <QDesktopServices>
#include <QDialogButtonBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QScrollArea>
#include <QUrl>
#include <QVBoxLayout>

namespace utau::ui {
namespace {

QString sizeText(qint64 bytes) { return QLocale().formattedDataSize(bytes, 1, QLocale::DataSizeTraditionalFormat); }

} // namespace

ResamplersDialog::ResamplersDialog(FeatureManager* manager, QWidget* parent) : QDialog(parent), m_manager(manager) {
    setWindowTitle(T("Resamplers and Wavtools"));
    resize(660, 680);
    auto* root = new QVBoxLayout(this);
    auto* intro = new QLabel(
        T("Resamplers from the list of the OpenUtau wiki. Those with a download that can be checked install "
          "here and join the resampler list; the others open their author's page, to download by hand and add "
          "in Settings > Rendering."), this);
    intro->setWordWrap(true);
    root->addWidget(intro);
    m_summary = new QLabel(this);
    m_summary->setObjectName("dim");
    root->addWidget(m_summary);
    m_search = new QLineEdit(this);
    m_search->setPlaceholderText(T("Search by name, author or description"));
    m_search->setClearButtonEnabled(true);
    connect(m_search, &QLineEdit::textChanged, this, &ResamplersDialog::filter);
    root->addWidget(m_search);

    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* host = new QWidget(scroll);
    auto* list = new QVBoxLayout(host);
    list->setSpacing(6);

    // Installable ones first, then the pages; resamplers, then wavtools.
    for (const char* kind : {"resampler", "wavtool"}) {
        auto* heading = new QLabel(QStringLiteral("<h3>%1</h3>").arg(kind == QString("resampler") ? T("Resamplers")
                                                                                                  : T("Wavtools")), host);
        list->addWidget(heading);
        for (int pass = 0; pass < 3; ++pass) {
            for (const FeatureInfo& f : manager->features()) {
                if (f.kind != kind) continue;
                const int group = f.included ? 2 : f.url.isEmpty() ? 1 : 0;
                if (group != pass) continue;

                auto* card = new QFrame(host);
                card->setFrameShape(QFrame::StyledPanel);
                auto* lay = new QVBoxLayout(card);
                lay->setSpacing(3);
                auto* head = new QHBoxLayout();
                auto* title = new QLabel(QStringLiteral("<b>%1</b> %2 <span style=\"color:gray\">%3</span>")
                                             .arg(f.name.toHtmlEscaped(), f.version.toHtmlEscaped(),
                                                  T("by %1").arg(f.author.toHtmlEscaped())), card);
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
                meta << T("License: %1").arg(T(f.license.toUtf8().constData()).toHtmlEscaped());
                if (f.size > 0) meta << sizeText(f.size);
                if (!f.requirement.isEmpty() && !f.url.isEmpty()) {
#if !defined(Q_OS_WIN)
                    QString need = T(f.requirement.toUtf8().constData());
                    if (need.endsWith('.')) need.chop(1); // a part of the line, like the others
                    meta << need.toHtmlEscaped();
#endif
                }
                meta << QStringLiteral("<a href=\"%1\">%2</a>").arg(f.homepage.toHtmlEscaped(), QUrl(f.homepage).host());
                auto* info = new QLabel(meta.join(QStringLiteral(" · ")), card);
                info->setOpenExternalLinks(true);
                info->setWordWrap(true);
                info->setObjectName("dim");
                lay->addWidget(info);

                auto* buttons = new QHBoxLayout();
                row.bar = new QProgressBar(card);
                row.bar->setTextVisible(false);
                row.bar->setMaximumHeight(8);
                row.bar->hide();
                buttons->addWidget(row.bar, 1);
                buttons->addStretch();
                row.remove = new QPushButton(T("Remove"), card);
                row.use = new QPushButton(T("Use"), card);
                row.action = new QPushButton(card);
                buttons->addWidget(row.remove);
                buttons->addWidget(row.use);
                buttons->addWidget(row.action);
                lay->addLayout(buttons);

                const QString id = f.id;
                connect(row.action, &QPushButton::clicked, this, [this, id]() { onAction(id); });
                connect(row.remove, &QPushButton::clicked, this, [this, id]() { onRemove(id); });
                connect(row.use, &QPushButton::clicked, this, [this, id]() { emit useRequested(id); });
                m_rows.insert(id, row);
                list->addWidget(card);
            }
        }
    }
    list->addStretch();
    scroll->setWidget(host);
    root->addWidget(scroll, 1);

    auto* box = new QDialogButtonBox(QDialogButtonBox::Close, this);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    root->addWidget(box);
    m_buttons = box;

    connect(manager, &FeatureManager::changed, this, &ResamplersDialog::refresh);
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
        if (!ok && m_rows.contains(id)) QMessageBox::warning(this, T("Resamplers and Wavtools"), message);
    });
    refresh();
}

void ResamplersDialog::hideButtons() {
    m_buttons->hide();
    layout()->setContentsMargins(0, 8, 0, 0);
}

void ResamplersDialog::filter(const QString& text) {
    const QString needle = text.trimmed().toLower();
    for (const Row& row : m_rows) row.card->setVisible(needle.isEmpty() || row.text.contains(needle));
}

void ResamplersDialog::refresh() {
    const bool busy = m_manager->isBusy();
    int resamplers = 0, wavtools = 0;
    qint64 onDisk = 0;
    for (auto it = m_rows.begin(); it != m_rows.end(); ++it) {
        const FeatureInfo* f = m_manager->find(it.key());
        if (!f) continue;
        Row& row = it.value();
        const bool installed = m_manager->isManaged(f->id);
        const bool working = busy && m_manager->busyId() == f->id;
        const bool pageOnly = f->url.isEmpty();
        if (!working) row.bar->hide();
        if (working) {
            // status text comes from stateChanged
        } else if (f->included) {
            row.status->setText(T("Built into UTAU FLOSS"));
        } else if (installed) {
            const qint64 used = m_manager->diskUsage(f->id);
            onDisk += used;
            (f->kind == QStringLiteral("wavtool") ? wavtools : resamplers) += 1;
            row.status->setText(T("Installed · %1").arg(QLocale().formattedDataSize(used, 1, QLocale::DataSizeTraditionalFormat)));
        } else if (pageOnly) {
            row.status->setText(T("Download by hand"));
        } else {
            row.status->setText(QString());
        }
        row.action->setText(working ? T("Cancel") : pageOnly ? T("Open page") : T("Install"));
        row.action->setVisible(!f->included && (working || !installed));
        row.action->setEnabled(working || pageOnly || !busy);
        row.use->setVisible(installed && !working);
        row.remove->setVisible(installed && !working);
        row.remove->setEnabled(!busy);
    }
    m_summary->setText(T("Installed here: %1 resampler(s), %2 wavtool(s) · %3 on disk")
                           .arg(resamplers).arg(wavtools)
                           .arg(QLocale().formattedDataSize(onDisk, 1, QLocale::DataSizeTraditionalFormat)));
}

void ResamplersDialog::onAction(const QString& id) {
    const FeatureInfo* f = m_manager->find(id);
    if (!f) return;
    if (f->url.isEmpty()) {
        QDesktopServices::openUrl(QUrl(f->homepage));
        return;
    }
    if (m_manager->isBusy()) {
        if (m_manager->busyId() == id) m_manager->cancel();
        refresh();
        return;
    }
    QString text = T("UTAU FLOSS will download and install:") +
                   QStringLiteral("<br><br>• <b>%1 %2</b> — %3, %4<br>&nbsp;&nbsp;%5<br><br>")
                       .arg(f->name.toHtmlEscaped(), f->version.toHtmlEscaped(), f->author.toHtmlEscaped(),
                            T("License: %1").arg(T(f->license.toUtf8().constData()).toHtmlEscaped()), f->url.toHtmlEscaped()) +
                   T("Total: %1").arg(sizeText(f->size)) + QStringLiteral("<br><br>") +
                   T("A resampler is a program that runs on your computer with your permissions. This one comes from "
                     "the list of the OpenUtau wiki and is checked against the file listed there when it was added.");
    QMessageBox box(QMessageBox::Question, T("Install %1").arg(f->name), text, QMessageBox::Yes | QMessageBox::No, this);
    box.setTextFormat(Qt::RichText);
    if (box.exec() != QMessageBox::Yes) return;
    m_manager->install(id);
    refresh();
}

void ResamplersDialog::onRemove(const QString& id) {
    const FeatureInfo* f = m_manager->find(id);
    if (!f) return;
    if (QMessageBox::question(this, T("Remove %1").arg(f->name), T("Remove %1 from this computer?").arg(f->name)) !=
        QMessageBox::Yes) {
        return;
    }
    QString error;
    if (!m_manager->uninstall(id, error)) QMessageBox::warning(this, T("Resamplers and Wavtools"), error);
    refresh();
}

} // namespace utau::ui
