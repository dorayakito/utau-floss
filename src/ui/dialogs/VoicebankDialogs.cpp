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
#include <QInputDialog>
#include <QListWidget>
#include <QPushButton>
#include <QLabel>
#include <QMessageBox>
#include <QTableWidget>
#include <QTextEdit>
#include <QVBoxLayout>

#include <algorithm>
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
                         audio::VoicebankCache& vbCache,
                         bool* openPictures) {
    QDialog dlg(parent);
    dlg.setWindowTitle(T("Voice Color Map - %1").arg(QString::fromStdString(voicebank.name)));
    dlg.resize(640, 600);

    auto* root = new QVBoxLayout(&dlg);
    // The map comes from character.yaml when the bank has subbanks there, else from prefix.map.
    const bool fromYaml = vbCache.hasCharacterYamlSubbanks();
    const bool hasPrefixMap = !voicebank.rootDir.empty() && std::filesystem::exists(std::filesystem::path(voicebank.rootDir) / "prefix.map");
    const QString source = fromYaml ? QStringLiteral("character.yaml") : hasPrefixMap ? QStringLiteral("prefix.map") : QString();
    auto* infoLbl = new QLabel(
        (source.isEmpty() ? T("This voicebank has no character.yaml subbanks and no prefix.map yet; saving creates them.")
                          : T("Read from %1 of the voicebank.").arg(source)) +
            QStringLiteral(" ") +
            T("Each voice color and the prefix and suffix it adds to the aliases at each pitch."), &dlg);
    infoLbl->setWordWrap(true);
    root->addWidget(infoLbl);

    std::vector<std::string> colors = vbCache.voiceColors();
    const std::vector<std::string> loadedColors = colors;
    std::unordered_map<std::string, core::PrefixMap> editedMaps = vbCache.allPrefixMaps();
    std::string activeColor;

    // Left: the voice colors, the default one first. Right: its prefixes and suffixes.
    auto* body = new QHBoxLayout();
    root->addLayout(body, 1);
    auto* side = new QVBoxLayout();
    side->addWidget(new QLabel(T("Voice colors"), &dlg));
    auto* colorList = new QListWidget(&dlg);
    colorList->setFixedWidth(180);
    side->addWidget(colorList, 1);
    auto* addColor = new QPushButton(T("Add..."), &dlg);
    auto* removeColor = new QPushButton(T("Remove"), &dlg);
    auto* sideButtons = new QHBoxLayout();
    sideButtons->addWidget(addColor);
    sideButtons->addWidget(removeColor);
    side->addLayout(sideButtons);
    body->addLayout(side);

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

    const auto fillList = [&](const std::string& select) {
        const QSignalBlocker block(colorList);
        colorList->clear();
        auto* def = new QListWidgetItem(source.isEmpty() ? T("Default") : T("Default (%1)").arg(source), colorList);
        def->setData(Qt::UserRole, QString());
        for (const auto& c : colors) {
            auto* item = new QListWidgetItem(QString::fromStdString(c), colorList);
            item->setData(Qt::UserRole, QString::fromStdString(c));
        }
        for (int i = 0; i < colorList->count(); ++i) {
            if (colorList->item(i)->data(Qt::UserRole).toString().toStdString() == select) colorList->setCurrentRow(i);
        }
        removeColor->setEnabled(!select.empty());
    };
    fillList(activeColor);
    loadTable(activeColor);

    QObject::connect(colorList, &QListWidget::currentRowChanged, &dlg, [&](int row) {
        if (row < 0) return;
        flushTable(activeColor);
        activeColor = colorList->item(row)->data(Qt::UserRole).toString().toStdString();
        loadTable(activeColor);
        removeColor->setEnabled(!activeColor.empty());
    });
    QObject::connect(addColor, &QPushButton::clicked, &dlg, [&]() {
        bool ok = false;
        const QString name = QInputDialog::getText(&dlg, T("Add Voice Color"), T("Name of the voice color (e.g. Soft, Power, Whisper):"),
                                                   QLineEdit::Normal, QString(), &ok).trimmed();
        if (!ok || name.isEmpty()) return;
        const std::string color = name.toStdString();
        if (std::find(colors.begin(), colors.end(), color) != colors.end()) {
            QMessageBox::information(&dlg, T("Add Voice Color"), T("There is already a voice color called %1.").arg(name));
            return;
        }
        flushTable(activeColor);
        colors.push_back(color);
        editedMaps[color] = core::PrefixMap();
        activeColor = color;
        fillList(activeColor);
        loadTable(activeColor);
    });
    QObject::connect(removeColor, &QPushButton::clicked, &dlg, [&]() {
        if (activeColor.empty()) return;
        if (QMessageBox::question(&dlg, T("Remove Voice Color"),
                                  T("Remove the voice color %1? Notes that use it sing with the default one.")
                                      .arg(QString::fromStdString(activeColor))) != QMessageBox::Yes) return;
        colors.erase(std::remove(colors.begin(), colors.end(), activeColor), colors.end());
        editedMaps.erase(activeColor);
        activeColor.clear();
        fillList(activeColor);
        loadTable(activeColor);
    });

    body->addWidget(table, 1);

    bool saved = false;
    auto* btns = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, &dlg);
    QObject::connect(btns, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    QObject::connect(btns, &QDialogButtonBox::accepted, &dlg, [&]() {
        flushTable(activeColor);
        vbCache.setPrefixMap(editedMaps[""], "");
        for (const auto& c : colors) {
            vbCache.setPrefixMap(editedMaps[c], c);
        }
        for (const auto& c : loadedColors) {
            if (std::find(colors.begin(), colors.end(), c) == colors.end()) vbCache.removeVoiceColor(c);
        }
        if (!voicebank.rootDir.empty()) {
            const std::filesystem::path rootDir(voicebank.rootDir);
            const auto yamlPath = rootDir / "character.yaml";
            const auto pmPath = rootDir / "prefix.map";
            if (vbCache.hasCharacterYamlSubbanks() || !colors.empty() || !loadedColors.empty()) {
                if (!core::saveCharacterYamlSubbanks(yamlPath.string(), colors, editedMaps)) {
                    QMessageBox::warning(&dlg, T("Voice Color Map Error"), T("Could not save character.yaml to voicebank folder."));
                    return;
                }
                if (std::filesystem::exists(pmPath)) {
                    editedMaps[""].saveToFile(pmPath.string());
                }
            } else {
                if (!editedMaps[""].saveToFile(pmPath.string())) {
                    QMessageBox::warning(&dlg, T("Voice Color Map Error"), T("Could not save prefix.map to voicebank folder."));
                    return;
                }
            }
        }
        saved = true;
        dlg.accept();
    });
    if (openPictures) {
        // Saving first, so the pictures window offers the colors just made.
        auto* pictures = btns->addButton(T("Save and set pictures..."), QDialogButtonBox::ActionRole);
        QObject::connect(pictures, &QPushButton::clicked, &dlg, [&dlg, btns, openPictures]() {
            *openPictures = true;
            emit btns->accepted();
            if (dlg.result() != QDialog::Accepted) *openPictures = false; // it could not be saved
        });
    }
    root->addWidget(btns);
    dlg.exec();
    return saved;
}

} // namespace utau::ui
