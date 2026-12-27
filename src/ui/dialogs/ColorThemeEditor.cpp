// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs/ColorThemeEditor.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"
#include "core/formats/Encoding.hpp"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QStandardItemModel>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include "ui/app/FileDialogs.hpp"
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QTimer>
#include <QVBoxLayout>
#include <QAbstractItemView>
#include <QEvent>

#include <algorithm>

namespace utau::ui {

namespace {

constexpr qint64 kMaxIniBytes = 4 * 1024 * 1024; // theme lists and setting.ini are a few KB

QString userThemesPath() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/utaucolours.ini";
}

bool readSmallFile(const QString& path, std::string& out) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > kMaxIniBytes) return false;
    const QByteArray bytes = f.readAll();
    out.assign(bytes.constData(), static_cast<size_t>(bytes.size()));
    return true;
}

bool writeFileAtomically(const QString& path, const std::string& data) {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly)) return false;
    f.write(data.data(), static_cast<qint64>(data.size()));
    return f.commit();
}

QColor toQColor(uint32_t rgb) {
    return QColor((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF);
}

uint32_t toRgb(const QColor& c) {
    return (static_cast<uint32_t>(c.red()) << 16) | (static_cast<uint32_t>(c.green()) << 8) |
           static_cast<uint32_t>(c.blue());
}

} // namespace

std::vector<core::ColorTheme> loadUserColorThemes() {
    std::string raw;
    if (!readSmallFile(userThemesPath(), raw)) return {};
    auto themes = core::parseColorThemeList(core::toUtf8(raw));
    // A theme of the user's may have the name of a built-in one that came later.
    for (auto& t : themes) {
        const std::string base = t.name;
        const auto taken = [&](const std::string& name) {
            return core::isBuiltinColorTheme(name) ||
                   std::any_of(themes.begin(), themes.end(), [&](const core::ColorTheme& o) { return &o != &t && o.name == name; });
        };
        for (int i = 2; core::isBuiltinColorTheme(t.name) || (t.name != base && taken(t.name)); ++i) t.name = base + " " + std::to_string(i);
    }
    return themes;
}

void saveUserColorThemes(const std::vector<core::ColorTheme>& themes) {
    QDir().mkpath(QFileInfo(userThemesPath()).absolutePath());
    writeFileAtomically(userThemesPath(), core::writeColorThemeList(themes));
}

std::vector<core::ColorTheme> allColorThemes() {
    auto themes = core::builtinColorThemes();
    for (auto& t : loadUserColorThemes()) themes.push_back(std::move(t));
    return themes;
}

QString resolvedColorThemeName(const QString& name) {
    if (!name.isEmpty()) return name;
    return systemIsDark() ? QStringLiteral("Dark") : QStringLiteral("UTAU-RT");
}

QString colorThemeTitle(const core::ColorTheme& theme) {
    const QString name = QString::fromStdString(theme.name);
    // The default theme keeps its old name in settings and theme files.
    if (name == QLatin1String("UTAU-RT")) return QStringLiteral("UTAU FLOSS");
    return core::isBuiltinColorTheme(theme.name) ? T(theme.name.c_str()) : name;
}

core::ColorTheme findColorTheme(const QString& requested) {
    const QString name = resolvedColorThemeName(requested);
    auto themes = allColorThemes();
    for (const auto& t : themes) {
        if (QString::fromStdString(t.name) == name) return t;
    }
    return themes.front();
}

ColorThemeEditor::ColorThemeEditor(const QString& activeTheme, QWidget* parent)
    : QWidget(parent), m_themes(allColorThemes()) {
    auto* root = new QVBoxLayout(this);

    auto* top = new QHBoxLayout();
    top->addWidget(new QLabel(T("Theme:"), this));
    m_combo = new QComboBox(this);
    top->addWidget(m_combo, 1);
    auto* dupBtn = new QPushButton(T("Duplicate"), this);
    m_renameBtn = new QPushButton(T("Rename..."), this);
    m_deleteBtn = new QPushButton(T("Delete"), this);
    top->addWidget(dupBtn);
    top->addWidget(m_renameBtn);
    top->addWidget(m_deleteBtn);
    root->addLayout(top);

    // One row per color: label + swatch button showing the UTAU value (&HBBGGRR).
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    auto* gridHost = new QWidget(scroll);
    auto* grid = new QGridLayout(gridHost);
    grid->setColumnStretch(0, 1);
    int row = 0;
    auto addKeys = [&](const std::vector<core::ColorKeyInfo>& keys, const QString& title) {
        auto* header = new QLabel(QString("<b>%1</b>").arg(title), gridHost);
        grid->addWidget(header, row++, 0, 1, 2);
        for (const auto& k : keys) {
            auto* label = new QLabel(T(k.label), gridHost);
            label->setToolTip(QString::fromUtf8(k.key));
            auto* btn = new QPushButton(gridHost);
            btn->setMinimumWidth(130);
            btn->setToolTip(QString::fromUtf8(k.key));
            const std::string key = k.key;
            connect(btn, &QPushButton::clicked, this, [this, key]() { editColor(key); });
            m_swatches[key] = btn;
            grid->addWidget(label, row, 0);
            grid->addWidget(btn, row, 1);
            ++row;
        }
    };
    addKeys(core::utauColorKeys(), T("Piano roll"));
    addKeys(core::interfaceColorKeys(), T("Window"));
    addKeys(core::extensionColorKeys(), T("Lanes"));
    scroll->setWidget(gridHost);
    if (phoneUi()) { // dozens of colors: out of the way until asked for
        auto* edit = new QPushButton(T("Edit the colors"), this);
        edit->setObjectName(QStringLiteral("toggle"));
        edit->setCheckable(true);
        edit->setAutoDefault(false);
        gridHost->hide();
        connect(edit, &QPushButton::toggled, gridHost, &QWidget::setVisible);
        root->addWidget(edit);
    }
    root->addWidget(scroll, 1);

    auto* io = new QGridLayout();
    auto* importListBtn = new QPushButton(T("Import themes..."), this);
    auto* exportListBtn = new QPushButton(T("Export themes..."), this);
    auto* importIniBtn = new QPushButton(T("Import setting.ini..."), this);
    auto* applyIniBtn = new QPushButton(T("Apply to setting.ini..."), this);
    importListBtn->setToolTip(T("UTAU Colours / utaucolors theme list"));
    applyIniBtn->setToolTip(T("Writes the colors to a UTAU setting.ini (keeps a .bak)"));
    if (phoneUi()) { // the original UTAU, whose file this is, does not run there
        importIniBtn->hide();
        applyIniBtn->hide();
    }
    io->addWidget(importListBtn, 0, 0);
    io->addWidget(exportListBtn, 0, 1);
    io->addWidget(importIniBtn, 1, 0);
    io->addWidget(applyIniBtn, 1, 1);
    root->addLayout(io);

    connect(m_combo, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int) { refreshSwatches(); });
    // Preview: the theme under the mouse while the list is open; the chosen one again when it closes.
    m_previewTimer = new QTimer(this);
    m_previewTimer->setSingleShot(true);
    m_previewTimer->setInterval(40);
    connect(m_previewTimer, &QTimer::timeout, this, [this]() {
        if (const core::ColorTheme* t = themeAt(m_previewIndex)) emit previewRequested(*t, m_previewIndex == 0);
    });
    connect(m_combo, QOverload<int>::of(&QComboBox::highlighted), this, &ColorThemeEditor::schedulePreview);
    if (QWidget* popup = m_combo->view()->parentWidget()) popup->installEventFilter(this);
    connect(dupBtn, &QPushButton::clicked, this, &ColorThemeEditor::onDuplicate);
    connect(m_renameBtn, &QPushButton::clicked, this, &ColorThemeEditor::onRename);
    connect(m_deleteBtn, &QPushButton::clicked, this, &ColorThemeEditor::onDelete);
    connect(importListBtn, &QPushButton::clicked, this, &ColorThemeEditor::onImportList);
    connect(exportListBtn, &QPushButton::clicked, this, &ColorThemeEditor::onExportList);
    connect(importIniBtn, &QPushButton::clicked, this, &ColorThemeEditor::onImportSettingIni);
    connect(applyIniBtn, &QPushButton::clicked, this, &ColorThemeEditor::onApplyToSettingIni);

    rebuildCombo(activeTheme);
    m_previewTimer->stop(); // the saved theme is already shown
}

void ColorThemeEditor::schedulePreview(int index) {
    if (index < 0 || !themeAt(index)) return; // a heading keeps what is shown
    m_previewIndex = index;
    m_previewTimer->start();
}

bool ColorThemeEditor::eventFilter(QObject* watched, QEvent* event) {
    if (event->type() == QEvent::Hide && m_combo->view() && watched == m_combo->view()->parentWidget()) {
        schedulePreview(m_combo->currentIndex()); // closed without a choice: back to the chosen theme
    }
    return QWidget::eventFilter(watched, event);
}

QString ColorThemeEditor::activeThemeName() const {
    return m_combo->currentData().toString();
}

void ColorThemeEditor::commit() const {
    std::vector<core::ColorTheme> user;
    for (const auto& t : m_themes) {
        if (!core::isBuiltinColorTheme(t.name)) user.push_back(t);
    }
    saveUserColorThemes(user);
}

core::ColorTheme* ColorThemeEditor::current() { return themeAt(m_combo->currentIndex()); }

core::ColorTheme* ColorThemeEditor::themeAt(int idx) {
    if (idx == 0) { // Automatic: show (and copy on edit) the theme it currently resolves to
        const std::string name = resolvedColorThemeName(QString()).toStdString();
        for (auto& t : m_themes) {
            if (t.name == name) return &t;
        }
        return m_themes.empty() ? nullptr : &m_themes.front();
    }
    const QVariant data = m_combo->itemData(idx);
    if (!data.isValid()) return nullptr; // a heading
    for (auto& t : m_themes) {
        if (QString::fromStdString(t.name) == data.toString()) return &t;
    }
    return nullptr;
}

void ColorThemeEditor::rebuildCombo(const QString& select) {
    {
        const QSignalBlocker block(m_combo);
        m_combo->clear();
        m_combo->addItem(T("Automatic (light/dark from system)"), QString());
        // Light themes, then dark ones, each under a heading that cannot be chosen.
        auto* model = qobject_cast<QStandardItemModel*>(m_combo->model());
        for (const bool dark : {false, true}) {
            m_combo->addItem(dark ? T("Dark themes") : T("Light themes"));
            if (model) {
                QStandardItem* heading = model->item(m_combo->count() - 1);
                heading->setFlags(heading->flags() & ~(Qt::ItemIsEnabled | Qt::ItemIsSelectable));
                QFont bold = heading->font();
                bold.setBold(true);
                heading->setFont(bold);
            }
            for (const auto& t : m_themes) {
                if (t.isDark() != dark) continue;
                m_combo->addItem(colorThemeTitle(t), QString::fromStdString(t.name));
            }
        }
        int idx = 0;
        for (int i = 0; i < m_combo->count(); ++i) {
            const QVariant data = m_combo->itemData(i);
            if (data.isValid() && data.toString() == select) idx = i;
        }
        m_combo->setCurrentIndex(idx);
    }
    refreshSwatches();
}

void ColorThemeEditor::refreshSwatches() {
    const core::ColorTheme* t = current();
    if (!t) return;
    if (m_previewTimer) schedulePreview(m_combo->currentIndex()); // a new choice or an edited color is shown at once
    const bool builtin = core::isBuiltinColorTheme(t->name) || m_combo->currentIndex() == 0;
    m_renameBtn->setEnabled(!builtin);
    m_deleteBtn->setEnabled(!builtin);
    for (auto& [key, btn] : m_swatches) {
        const QColor c = toQColor(t->color(key));
        const QColor textColor = c.lightnessF() < 0.5 ? Qt::white : Qt::black;
        btn->setText(QString::fromStdString(core::formatVbColor(t->color(key))).replace('&', "&&")); // "&H..." is no shortcut
        btn->setStyleSheet(QString("QPushButton { background: %1; color: %2; border: 1px solid #777; padding: 3px; }")
                               .arg(c.name(), textColor.name()));
    }
}

QString ColorThemeEditor::uniqueName(const QString& base) const {
    auto taken = [&](const QString& n) {
        return std::any_of(m_themes.begin(), m_themes.end(), [&](const core::ColorTheme& t) {
            return QString::fromStdString(t.name) == n;
        });
    };
    if (!taken(base)) return base;
    for (int i = 2;; ++i) {
        const QString n = QString("%1 %2").arg(base).arg(i);
        if (!taken(n)) return n;
    }
}

core::ColorTheme* ColorThemeEditor::editableCurrent() {
    core::ColorTheme* t = current();
    if (!t) return nullptr;
    if (!core::isBuiltinColorTheme(t->name)) return t;
    // Built-in themes stay as shipped: changing one makes a copy and edits that.
    core::ColorTheme copy = *t;
    copy.name = uniqueName(QString::fromStdString(t->name) + " (custom)").toStdString();
    m_themes.push_back(copy);
    rebuildCombo(QString::fromStdString(copy.name));
    return current();
}

void ColorThemeEditor::editColor(const std::string& key) {
    core::ColorTheme* t = current();
    if (!t) return;
    const QColor chosen = QColorDialog::getColor(toQColor(t->color(key)), this, QString::fromStdString(key));
    if (!chosen.isValid()) return;
    if (core::ColorTheme* e = editableCurrent()) {
        e->colors[key] = toRgb(chosen);
        refreshSwatches();
    }
}

void ColorThemeEditor::onDuplicate() {
    const core::ColorTheme* t = current();
    if (!t) return;
    core::ColorTheme copy = *t;
    copy.name = uniqueName(QString::fromStdString(t->name) + " (copy)").toStdString();
    m_themes.push_back(copy);
    rebuildCombo(QString::fromStdString(copy.name));
}

void ColorThemeEditor::onRename() {
    core::ColorTheme* t = current();
    if (!t || core::isBuiltinColorTheme(t->name)) return;
    bool ok = false;
    const QString name = QInputDialog::getText(this, T("Rename Theme"), T("New theme name:"), QLineEdit::Normal,
                                               QString::fromStdString(t->name), &ok).trimmed();
    if (!ok || name.isEmpty() || name == QString::fromStdString(t->name)) return;
    if (name.contains('[') || name.contains(']')) {
        QMessageBox::warning(this, T("Rename Theme"), T("Theme names cannot contain [ or ]."));
        return;
    }
    t->name = uniqueName(name).toStdString();
    rebuildCombo(QString::fromStdString(t->name));
}

void ColorThemeEditor::onDelete() {
    const core::ColorTheme* t = current();
    if (!t || core::isBuiltinColorTheme(t->name)) return;
    if (QMessageBox::question(this, T("Delete Theme"),
                              T("Delete the theme \"%1\"?").arg(QString::fromStdString(t->name))) != QMessageBox::Yes) {
        return;
    }
    m_themes.erase(m_themes.begin() + (t - m_themes.data())); // not the combo index: "Automatic" comes first there
    rebuildCombo(QString::fromStdString(m_themes.front().name));
}

void ColorThemeEditor::onImportList() {
    const QString path = utau::ui::getOpenFileName(this, T("Import Theme List"), QString(), T("Theme list (*.ini);;All files (*)"));
    if (path.isEmpty()) return;
    std::string raw;
    if (!readSmallFile(path, raw)) {
        QMessageBox::warning(this, T("Import Theme List"), T("Could not read the file (missing or too large)."));
        return;
    }
    const auto themes = core::parseColorThemeList(core::toUtf8(raw));
    if (themes.empty()) {
        QMessageBox::warning(this, T("Import Theme List"), T("No themes found in this file."));
        return;
    }
    QString last;
    for (core::ColorTheme t : themes) {
        t.name = uniqueName(QString::fromStdString(t.name)).toStdString();
        last = QString::fromStdString(t.name);
        m_themes.push_back(std::move(t));
    }
    rebuildCombo(last);
    QMessageBox::information(this, T("Import Theme List"), T("Imported %1 theme(s).").arg(themes.size()));
}

void ColorThemeEditor::onExportList() {
    const QString path = utau::ui::getSaveFileName(this, T("Export Theme List"), "utaucolours.ini", T("Theme list (*.ini)"));
    if (path.isEmpty()) return;
    if (!writeFileAtomically(path, core::writeColorThemeList(m_themes))) {
        QMessageBox::warning(this, T("Export Theme List"), T("Could not write the file."));
    }
}

void ColorThemeEditor::onImportSettingIni() {
    const QString path = utau::ui::getOpenFileName(this, T("Import from UTAU setting.ini"), QString(), T("setting.ini (*.ini);;All files (*)"));
    if (path.isEmpty()) return;
    std::string raw;
    if (!readSmallFile(path, raw)) {
        QMessageBox::warning(this, T("Import from setting.ini"), T("Could not read the file (missing or too large)."));
        return;
    }
    core::ColorTheme t = core::colorThemeFromSettingIni(core::toUtf8(raw), uniqueName("UTAU setting.ini").toStdString());
    if (t.colors.empty()) {
        QMessageBox::warning(this, T("Import from setting.ini"), T("This setting.ini has no COLOR_ entries."));
        return;
    }
    m_themes.push_back(t);
    rebuildCombo(QString::fromStdString(t.name));
}

void ColorThemeEditor::onApplyToSettingIni() {
    const core::ColorTheme* t = current();
    if (!t) return;
    const QString path = utau::ui::getOpenFileName(this, T("Apply Theme to UTAU setting.ini"), QString(), T("setting.ini (*.ini)"));
    if (path.isEmpty()) return;
    std::string raw;
    if (!readSmallFile(path, raw)) {
        QMessageBox::warning(this, T("Apply to setting.ini"), T("Could not read the file (missing or too large)."));
        return;
    }
    // Keep the original next to it before changing anything.
    if (!writeFileAtomically(path + ".bak", raw) || !writeFileAtomically(path, core::applyColorThemeToSettingIni(raw, *t))) {
        QMessageBox::warning(this, T("Apply to setting.ini"), T("Could not write the file."));
        return;
    }
    QMessageBox::information(this, T("Apply to setting.ini"),
                             T("Theme \"%1\" written to %2.\nThe previous file was kept as %2.bak.")
                                 .arg(QString::fromStdString(t->name), path));
}

} // namespace utau::ui
