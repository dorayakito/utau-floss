// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs/PortraitMapDialog.hpp"

#include "ui/app/FileDialogs.hpp"
#include "ui/app/Portraits.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPushButton>
#include <QVBoxLayout>

#include <algorithm>
#include <filesystem>

namespace utau::ui {

namespace {

std::vector<std::string> split(const QString& text) {
    std::vector<std::string> out;
    for (const QString& part : text.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        if (!part.trimmed().isEmpty()) out.push_back(part.trimmed().toStdString());
    }
    return out;
}

QString join(const std::vector<std::string>& values) {
    QStringList out;
    for (const std::string& v : values) out << QString::fromStdString(v);
    return out.join(QStringLiteral(", "));
}

/// A picture already inside the voicebank keeps its place; another is copied into portraits/.
/// Returns the path portraits.yaml names it by, empty when it could not be copied.
std::string bringIntoBank(const QDir& bank, const std::string& picture) {
    const QString path = QString::fromStdString(picture);
    if (path.isEmpty() || QFileInfo(path).isRelative()) return picture;
    const QString inside = bank.relativeFilePath(path);
    if (!inside.startsWith(QLatin1String("..")) && QFileInfo(inside).isRelative()) return inside.toStdString();
    const QFileInfo info(path);
    if (!bank.mkpath(QStringLiteral("portraits"))) return {};
    QString name = QStringLiteral("portraits/") + info.fileName();
    const auto same = [&](const QString& other) {
        QFile a(path), b(bank.filePath(other));
        return a.open(QIODevice::ReadOnly) && b.open(QIODevice::ReadOnly) && a.readAll() == b.readAll();
    };
    for (int n = 2; bank.exists(name) && !same(name); ++n) {
        name = QStringLiteral("portraits/%1 (%2).%3").arg(info.completeBaseName()).arg(n).arg(info.suffix());
    }
    if (!bank.exists(name) && !QFile::copy(path, bank.filePath(name))) return {};
    return name.toStdString();
}

} // namespace

bool showPortraitMapDialog(QWidget* parent, core::Voicebank& voicebank, const std::vector<std::string>& voiceColors) {
    QDialog dlg(parent);
    dlg.setWindowTitle(T("Pictures by Voice Color - %1").arg(QString::fromStdString(voicebank.name)));
    dlg.resize(760, 560);
    const QDir bank(QString::fromStdString(voicebank.rootDir));
    core::PortraitMap map = voicebank.portraits;
    int current = 0; // 0 is "default", then the rules
    bool loading = false;

    auto* root = new QVBoxLayout(&dlg);
    auto* info = new QLabel(T("Saved as portraits.yaml in the voicebank. The first rule that matches a note wins; "
                              "what it leaves empty comes from the default."), &dlg);
    info->setWordWrap(true);
    root->addWidget(info);
    auto* body = new QHBoxLayout();
    root->addLayout(body, 1);

    auto* side = new QVBoxLayout();
    auto* ruleList = new QListWidget(&dlg);
    ruleList->setFixedWidth(200);
    side->addWidget(ruleList, 1);
    const auto button = [&](QHBoxLayout* row, const QString& text) {
        auto* b = new QPushButton(text, &dlg);
        b->setAutoDefault(false);
        row->addWidget(b);
        return b;
    };
    auto* row1 = new QHBoxLayout();
    auto* add = button(row1, T("Add"));
    auto* remove = button(row1, T("Remove"));
    side->addLayout(row1);
    auto* row2 = new QHBoxLayout();
    auto* up = button(row2, T("Move Up"));
    auto* down = button(row2, T("Move Down"));
    side->addLayout(row2);
    auto* row3 = new QHBoxLayout();
    auto* perColor = button(row3, T("One rule per color"));
    side->addLayout(row3);
    body->addLayout(side);

    auto* form = new QFormLayout();
    body->addLayout(form, 1);
    auto* name = new QLineEdit(&dlg);
    form->addRow(T("Name:"), name);
    auto* colors = new QListWidget(&dlg);
    colors->setMaximumHeight(120);
    for (const std::string& c : voiceColors) {
        auto* item = new QListWidgetItem(QString::fromStdString(c), colors);
        item->setFlags(item->flags() | Qt::ItemIsUserCheckable);
    }
    form->addRow(T("Voice colors:"), colors);
    auto* prefixes = new QLineEdit(&dlg);
    prefixes->setPlaceholderText(T("Separated by commas"));
    form->addRow(T("Prefixes:"), prefixes);
    auto* suffixes = new QLineEdit(&dlg);
    suffixes->setPlaceholderText(T("Separated by commas, e.g. _EN"));
    form->addRow(T("Suffixes:"), suffixes);

    // A picture's row: its file, choosing and clearing it, and how it looks.
    struct Picture {
        QLineEdit* path;
        QLabel* preview;
        std::string core::PortraitLook::* field;
    };
    const auto lookAt = [&](int index) -> core::PortraitLook& {
        return index == 0 ? map.fallback : map.rules[static_cast<size_t>(index - 1)].look;
    };
    auto* cut = new QCheckBox(T("Make the flat background transparent (BMP)"), &dlg);
    cut->setChecked(map.transparentBackground);
    std::vector<Picture> pictures;
    const auto preview = [&](const Picture& p) {
        const std::string value = lookAt(current).*p.field;
        const QString path = value.empty() ? QString() : bank.absoluteFilePath(QString::fromStdString(value));
        QImage image(path);
        if (cut->isChecked() && p.field == &core::PortraitLook::portrait) image = cutBackground(image);
        p.path->setText(QString::fromStdString(value));
        if (image.isNull()) p.preview->setText(value.empty() ? T("(default)") : T("(not found)"));
        else p.preview->setPixmap(QPixmap::fromImage(image.scaled(150, 150, Qt::KeepAspectRatio, Qt::SmoothTransformation)));
    };
    auto* previews = new QHBoxLayout();
    const auto pictureRow = [&](const QString& label, std::string core::PortraitLook::* field) {
        auto* line = new QHBoxLayout();
        auto* path = new QLineEdit(&dlg);
        path->setReadOnly(true);
        line->addWidget(path, 1);
        auto* choose = button(line, T("Choose..."));
        auto* clear = button(line, T("Clear"));
        form->addRow(label, line);
        auto* shown = new QLabel(&dlg);
        shown->setFixedSize(phoneUi() ? 140 : 160, phoneUi() ? 140 : 160);
        shown->setAlignment(Qt::AlignCenter);
        shown->setFrameShape(QFrame::StyledPanel);
        previews->addWidget(shown);
        const Picture p{path, shown, field};
        pictures.push_back(p);
        QObject::connect(choose, &QPushButton::clicked, &dlg, [&, p]() {
            const QString file = utau::ui::getOpenFileName(&dlg, T("Choose a picture"), bank.path(),
                                                           T("Images") + QStringLiteral(" (*.png *.bmp *.jpg *.jpeg)"));
            if (file.isEmpty()) return;
            lookAt(current).*p.field = file.toStdString(); // copied into the bank when saved
            preview(p);
        });
        QObject::connect(clear, &QPushButton::clicked, &dlg, [&, p]() {
            (lookAt(current).*p.field).clear();
            preview(p);
        });
    };
    pictureRow(T("Icon:"), &core::PortraitLook::icon);
    pictureRow(T("Standing picture:"), &core::PortraitLook::portrait);
    previews->addStretch(1);
    form->addRow(previews);
    form->addRow(cut);

    const auto title = [&](int index) {
        if (index == 0) return T("Default");
        const core::PortraitRule& r = map.rules[static_cast<size_t>(index - 1)];
        if (!r.name.empty()) return QString::fromStdString(r.name);
        return r.colors.empty() ? T("Rule %1").arg(index) : join(r.colors);
    };
    const auto show = [&](int index) {
        loading = true;
        current = index;
        const bool isRule = index > 0;
        const core::PortraitRule rule = isRule ? map.rules[static_cast<size_t>(index - 1)] : core::PortraitRule{};
        name->setText(QString::fromStdString(rule.name));
        prefixes->setText(join(rule.prefixes));
        suffixes->setText(join(rule.suffixes));
        for (int i = 0; i < colors->count(); ++i) {
            const bool on = std::find(rule.colors.begin(), rule.colors.end(), colors->item(i)->text().toStdString()) != rule.colors.end();
            colors->item(i)->setCheckState(on ? Qt::Checked : Qt::Unchecked);
        }
        for (QWidget* w : {static_cast<QWidget*>(name), static_cast<QWidget*>(colors), static_cast<QWidget*>(prefixes),
                           static_cast<QWidget*>(suffixes), static_cast<QWidget*>(remove)}) {
            w->setEnabled(isRule);
        }
        up->setEnabled(index > 1);
        down->setEnabled(isRule && index < static_cast<int>(map.rules.size()));
        for (const Picture& p : pictures) preview(p);
        loading = false;
    };
    const auto fill = [&](int select) {
        {
            const QSignalBlocker block(ruleList);
            ruleList->clear();
            for (int i = 0; i <= static_cast<int>(map.rules.size()); ++i) ruleList->addItem(title(i));
            ruleList->setCurrentRow(select);
        }
        show(select);
    };
    const auto edited = [&]() {
        if (loading || current == 0) return;
        core::PortraitRule& r = map.rules[static_cast<size_t>(current - 1)];
        r.name = name->text().trimmed().toStdString();
        r.prefixes = split(prefixes->text());
        r.suffixes = split(suffixes->text());
        // Colors the bank no longer lists stay, unless there is a list to choose from.
        if (colors->count() > 0) {
            r.colors.clear();
            for (int i = 0; i < colors->count(); ++i) {
                if (colors->item(i)->checkState() == Qt::Checked) r.colors.push_back(colors->item(i)->text().toStdString());
            }
        }
        ruleList->item(current)->setText(title(current));
    };
    QObject::connect(name, &QLineEdit::textEdited, &dlg, edited);
    QObject::connect(prefixes, &QLineEdit::textEdited, &dlg, edited);
    QObject::connect(suffixes, &QLineEdit::textEdited, &dlg, edited);
    QObject::connect(colors, &QListWidget::itemChanged, &dlg, edited);
    QObject::connect(cut, &QCheckBox::toggled, &dlg, [&](bool) { for (const Picture& p : pictures) preview(p); });
    QObject::connect(ruleList, &QListWidget::currentRowChanged, &dlg, [&](int row) { if (row >= 0) show(row); });
    QObject::connect(add, &QPushButton::clicked, &dlg, [&]() {
        map.rules.push_back({});
        fill(static_cast<int>(map.rules.size()));
    });
    QObject::connect(remove, &QPushButton::clicked, &dlg, [&]() {
        if (current == 0) return;
        map.rules.erase(map.rules.begin() + (current - 1));
        fill(std::min(current, static_cast<int>(map.rules.size())));
    });
    const auto move = [&](int by) {
        std::swap(map.rules[static_cast<size_t>(current - 1)], map.rules[static_cast<size_t>(current - 1 + by)]);
        fill(current + by);
    };
    QObject::connect(up, &QPushButton::clicked, &dlg, [&]() { move(-1); });
    QObject::connect(down, &QPushButton::clicked, &dlg, [&]() { move(1); });
    QObject::connect(perColor, &QPushButton::clicked, &dlg, [&]() {
        for (const std::string& c : voiceColors) {
            const bool there = std::any_of(map.rules.begin(), map.rules.end(), [&c](const core::PortraitRule& r) {
                return std::find(r.colors.begin(), r.colors.end(), c) != r.colors.end();
            });
            if (!there) map.rules.push_back({c, {c}, {}, {}, {}});
        }
        fill(current);
    });
    perColor->setEnabled(!voiceColors.empty());

    bool saved = false;
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dlg);
    root->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dlg, [&]() {
        map.transparentBackground = cut->isChecked();
        for (int i = 0; i <= static_cast<int>(map.rules.size()); ++i) {
            for (const Picture& p : pictures) {
                std::string& value = lookAt(i).*p.field;
                if (value.empty()) continue;
                const std::string kept = bringIntoBank(bank, value);
                if (kept.empty()) {
                    QMessageBox::warning(&dlg, T("Pictures by Voice Color"),
                                         T("Could not copy %1 into the voicebank.").arg(QString::fromStdString(value)));
                    return;
                }
                value = kept;
            }
        }
        const std::filesystem::path file = std::filesystem::path(voicebank.rootDir) / "portraits.yaml";
        if (!core::savePortraitMapFile(file.string(), map)) {
            QMessageBox::warning(&dlg, T("Pictures by Voice Color"), T("Could not save portraits.yaml to the voicebank folder."));
            return;
        }
        voicebank.portraits = map;
        saved = true;
        dlg.accept();
    });

    fill(0);
    dlg.exec();
    return saved;
}

} // namespace utau::ui
