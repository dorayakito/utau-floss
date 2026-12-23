// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs/VoicebankDialogs.hpp"
#include "ui/app/Translator.hpp"
#include "core/formats/PrefixMap.hpp"

#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QTableWidget>
#include <QTextEdit>
#include <QVBoxLayout>

#include <filesystem>
#include <unordered_map>

namespace utau::ui {

void showVoicebankProfileDialog(QWidget* parent,
                                const core::Voicebank& voicebank,
                                const QPixmap& fallbackIcon) {
    QDialog dlg(parent);
    dlg.setWindowTitle(T("Voicebank Profile - %1").arg(QString::fromStdString(voicebank.name)));
    dlg.resize(500, 400);

    auto* root = new QVBoxLayout(&dlg);
    auto* topRow = new QHBoxLayout();

    auto* imgLabel = new QLabel(&dlg);
    imgLabel->setFixedSize(100, 100);
    imgLabel->setFrameShape(QFrame::Box);
    imgLabel->setAlignment(Qt::AlignCenter);
    bool loadedImg = false;
    if (!voicebank.imagePath.empty() && !voicebank.rootDir.empty()) {
        const auto imgPath = std::filesystem::path(voicebank.rootDir) / voicebank.imagePath;
        QPixmap pm(QString::fromStdString(imgPath.string()));
        if (!pm.isNull()) {
            imgLabel->setPixmap(pm.scaled(98, 98, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            loadedImg = true;
        }
    }
    if (!loadedImg && !fallbackIcon.isNull()) {
        imgLabel->setPixmap(fallbackIcon.scaled(98, 98, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    topRow->addWidget(imgLabel);

    auto* infoLayout = new QVBoxLayout();
    auto* nameLbl = new QLabel(QString("<b>%1</b>").arg(QString::fromStdString(voicebank.name).toHtmlEscaped()), &dlg);
    infoLayout->addWidget(nameLbl);
    if (!voicebank.author.empty()) {
        infoLayout->addWidget(new QLabel(T("Author: %1").arg(QString::fromStdString(voicebank.author)), &dlg));
    }
    if (!voicebank.web.empty()) {
        const QString web = QString::fromStdString(voicebank.web);
        auto* webLbl = new QLabel(QString("Web: <a href=\"%1\">%1</a>").arg(web.toHtmlEscaped()), &dlg);
        webLbl->setOpenExternalLinks(true);
        infoLayout->addWidget(webLbl);
    }
    if (!voicebank.rootDir.empty()) {
        auto* dirLbl = new QLabel(T("Folder: %1").arg(QString::fromStdString(voicebank.rootDir)), &dlg);
        dirLbl->setWordWrap(true);
        infoLayout->addWidget(dirLbl);
    }
    for (const auto& extra : voicebank.characterLines) {
        auto* extraLbl = new QLabel(QString::fromStdString(extra), &dlg);
        extraLbl->setWordWrap(true);
        infoLayout->addWidget(extraLbl);
    }
    infoLayout->addStretch();
    topRow->addLayout(infoLayout, 1);
    root->addLayout(topRow);

    auto* readmeEdit = new QTextEdit(&dlg);
    readmeEdit->setReadOnly(true);
    readmeEdit->setPlainText(voicebank.readmeText.empty()
                                 ? "(No readme.txt found in this voicebank folder.)"
                                 : QString::fromStdString(voicebank.readmeText));
    root->addWidget(readmeEdit, 1);

    auto* btns = new QDialogButtonBox(QDialogButtonBox::Close, &dlg);
    QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    root->addWidget(btns);

    dlg.exec();
}

bool showPrefixMapDialog(QWidget* parent,
                         const core::Voicebank& voicebank,
                         audio::VoicebankCache& vbCache) {
    QDialog dlg(parent);
    dlg.setWindowTitle(T("Prefix Map - %1").arg(QString::fromStdString(voicebank.name)));
    dlg.resize(460, 560);

    auto* root = new QVBoxLayout(&dlg);
    auto* infoLbl = new QLabel(
        T("Map MIDI pitches (B7 down to C1) to alias prefixes and suffixes (prefix.map / character.yaml)."), &dlg);
    infoLbl->setWordWrap(true);
    root->addWidget(infoLbl);

    const std::vector<std::string> colors = vbCache.voiceColors();
    std::unordered_map<std::string, core::PrefixMap> editedMaps = vbCache.allPrefixMaps();
    std::string activeColor;

    QComboBox* colorCombo = nullptr;
    if (!colors.empty()) {
        auto* colorRow = new QHBoxLayout();
        colorRow->addWidget(new QLabel(T("Voice Color:"), &dlg));
        colorCombo = new QComboBox(&dlg);
        colorCombo->addItem(T("Default"), QString());
        for (const auto& c : colors) {
            const QString qc = QString::fromStdString(c);
            colorCombo->addItem(qc, qc);
        }
        colorRow->addWidget(colorCombo, 1);
        root->addLayout(colorRow);
    }

    constexpr int kMinMidi = 24;  // C1
    constexpr int kMaxMidi = 107; // B7
    const int rowCount = kMaxMidi - kMinMidi + 1;

    auto* table = new QTableWidget(rowCount, 3, &dlg);
    table->setHorizontalHeaderLabels({T("Pitch"), T("Prefix"), T("Suffix")});
    table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::Stretch);
    table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    table->verticalHeader()->setVisible(false);

    for (int r = 0; r < rowCount; ++r) {
        const int midi = kMaxMidi - r;
        auto* pitchItem = new QTableWidgetItem(QString::fromStdString(core::PrefixMap::midiToNoteName(midi)));
        pitchItem->setFlags(pitchItem->flags() & ~Qt::ItemIsEditable);
        pitchItem->setData(Qt::UserRole, midi);
        table->setItem(r, 0, pitchItem);
        table->setItem(r, 1, new QTableWidgetItem());
        table->setItem(r, 2, new QTableWidgetItem());
    }

    const auto loadTable = [&](const std::string& color) {
        const auto mapIt = editedMaps.find(color);
        const auto* curMap = (mapIt != editedMaps.end()) ? &mapIt->second.entries() : nullptr;
        for (int r = 0; r < rowCount; ++r) {
            const int midi = kMaxMidi - r;
            const auto it = curMap ? curMap->find(midi) : std::unordered_map<int, core::PrefixSuffix>::const_iterator{};
            const bool found = curMap && it != curMap->end();
            table->item(r, 1)->setText(found ? QString::fromStdString(it->second.prefix) : QString());
            table->item(r, 2)->setText(found ? QString::fromStdString(it->second.suffix) : QString());
        }
    };

    const auto flushTable = [&](const std::string& color) {
        core::PrefixMap pm;
        for (int r = 0; r < rowCount; ++r) {
            const int midi = table->item(r, 0)->data(Qt::UserRole).toInt();
            const std::string pfx = table->item(r, 1)->text().toStdString();
            const std::string sfx = table->item(r, 2)->text().toStdString();
            pm.setEntry(midi, {pfx, sfx});
        }
        editedMaps[color] = std::move(pm);
    };

    loadTable(activeColor);

    if (colorCombo) {
        QObject::connect(colorCombo, QOverload<int>::of(&QComboBox::currentIndexChanged), &dlg, [&](int idx) {
            flushTable(activeColor);
            activeColor = colorCombo->itemData(idx).toString().toStdString();
            loadTable(activeColor);
        });
    }

    root->addWidget(table, 1);

    bool saved = false;
    auto* btns = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(btns, &QDialogButtonBox::accepted, &dlg, [&]() {
        flushTable(activeColor);
        vbCache.setPrefixMap(editedMaps[""], "");
        for (const auto& c : colors) {
            vbCache.setPrefixMap(editedMaps[c], c);
        }
        if (!voicebank.rootDir.empty()) {
            const std::filesystem::path rootDir(voicebank.rootDir);
            const auto yamlPath = rootDir / "character.yaml";
            const auto pmPath = rootDir / "prefix.map";
            if (vbCache.hasCharacterYamlSubbanks() || !colors.empty()) {
                if (!core::saveCharacterYamlSubbanks(yamlPath.string(), colors, editedMaps)) {
                    QMessageBox::warning(&dlg, T("Prefix Map Error"), T("Could not save character.yaml to voicebank folder."));
                    return;
                }
                if (std::filesystem::exists(pmPath)) {
                    editedMaps[""].saveToFile(pmPath.string());
                }
            } else {
                if (!editedMaps[""].saveToFile(pmPath.string())) {
                    QMessageBox::warning(&dlg, T("Prefix Map Error"), T("Could not save prefix.map to voicebank folder."));
                    return;
                }
            }
        }
        saved = true;
        dlg.accept();
    });
    root->addWidget(btns);
    dlg.exec();
    return saved;
}

} // namespace utau::ui
