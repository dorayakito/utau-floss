// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Files dropped on the window: audio files become instrumentals, a project (UST, USTX, SVP, MIDI...)
// opens, and an archive or folder that holds a UTAU voicebank goes to a small install page.
#include "ui/mainwindow/MainWindow.hpp"
#include "ui/app/Translator.hpp"

#include "audio/playback/BackingAudio.hpp"
#include "audio/engine/VoicebankCache.hpp"
#include "core/formats/Archive.hpp"
#include "core/formats/Encoding.hpp"
#include "core/system/Process.hpp"
#include "core/formats/ProjectImport.hpp"
#include "core/system/TempFiles.hpp"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include "ui/app/FileDialogs.hpp"
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QMimeData>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPointer>
#include <QProgressDialog>
#include <QPushButton>
#include <QStandardPaths>
#include <QStatusBar>
#include <QThread>
#include <QTimer>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <functional>
#include <fstream>
#include <memory>

namespace utau::ui {

namespace {

namespace fs = std::filesystem;

enum class DropKind { None, Audio, Project, Archive, Folder };

bool hasSuffix(const QString& path, std::initializer_list<const char*> suffixes) {
    for (const char* s : suffixes) {
        if (path.endsWith(QLatin1String(s), Qt::CaseInsensitive)) return true;
    }
    return false;
}

DropKind kindOf(const QString& path) {
    const QFileInfo info(path);
    if (info.isDir()) return DropKind::Folder;
    if (!info.isFile()) return DropKind::None;
    const std::string p = path.toStdString();
    if (audio::isBackingFile(p)) return DropKind::Audio;
    if (core::isImportableFile(p)) return DropKind::Project;
    if (hasSuffix(path, {".zip", ".rar", ".7z", ".lzh", ".lha", ".tar", ".tar.gz", ".tgz", ".tar.xz", ".tar.bz2"})) return DropKind::Archive;
    return DropKind::None;
}

/// Reads a text file of a voicebank (Shift-JIS or UTF-8), at most `limit` bytes.
QString readBankText(const fs::path& file, size_t limit = 16384) {
    std::ifstream in(file, std::ios::binary);
    if (!in) return {};
    std::string raw(limit, '\0');
    in.read(raw.data(), static_cast<std::streamsize>(limit));
    raw.resize(static_cast<size_t>(in.gcount()));
    return QString::fromStdString(core::toUtf8(raw));
}

/// The file `name` in `dir`, whatever the case of its letters; empty when there is none.
fs::path findFile(const fs::path& dir, const std::string& name) {
    std::error_code ec;
    for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
        std::string n = it->path().filename().string();
        std::transform(n.begin(), n.end(), n.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (n == name) return it->path();
    }
    return {};
}

/// What character.txt says about the singer.
struct BankInfo {
    QString name, author, image, readme;
};

BankInfo readBankInfo(const fs::path& dir) {
    BankInfo info;
    for (const QString& line : readBankText(findFile(dir, "character.txt")).split(QLatin1Char('\n'))) {
        const int eq = line.indexOf(QLatin1Char('='));
        if (eq < 0) continue;
        const QString key = line.left(eq).trimmed().toLower(), value = line.mid(eq + 1).trimmed();
        if (key == QLatin1String("name")) info.name = value;
        else if (key == QLatin1String("author")) info.author = value;
        else if (key == QLatin1String("image")) info.image = value;
    }
    info.readme = readBankText(findFile(dir, "readme.txt"), 8192).trimmed();
    if (info.name.isEmpty()) info.name = QString::fromStdString(dir.filename().string());
    return info;
}

/// A folder name that is safe on every system.
QString safeFolderName(QString name) {
    static const QString bad = QStringLiteral("<>:\"/\\|?*");
    for (QChar& c : name) {
        if (bad.contains(c) || c.unicode() < 32) c = QLatin1Char('_');
    }
    name = name.trimmed();
    while (name.endsWith(QLatin1Char('.'))) name.chop(1);
    return name.isEmpty() || name == QLatin1String("..") ? QStringLiteral("voicebank") : name;
}

/// Copies `from` into the new folder `to` (moved when both are on the same disk and `move` is set).
bool copyBank(const fs::path& from, const fs::path& to, bool move, std::string& error) {
    std::error_code ec;
    if (move) {
        fs::rename(from, to, ec);
        if (!ec) return true;
        ec.clear(); // another disk: copy instead
    }
    fs::create_directories(to.parent_path(), ec);
    fs::copy(from, to, fs::copy_options::recursive, ec);
    if (ec) {
        error = ec.message();
        fs::remove_all(to, ec);
        return false;
    }
    return true;
}

/// The install page: what the voicebank is, its readme (with its terms of use), where it goes.
class VoicebankInstallDialog : public QDialog {
public:
    enum Choice { Cancel, Install, OpenInPlace };

    VoicebankInstallDialog(const fs::path& bankDir, const QString& singersDir, bool canOpenInPlace, QWidget* parent)
        : QDialog(parent) {
        setWindowTitle(T("Install voicebank"));
        const BankInfo info = readBankInfo(bankDir);
        auto* col = new QVBoxLayout(this);
        auto* card = new QHBoxLayout();
        auto* picture = new QLabel(this);
        picture->setFixedSize(100, 100);
        picture->setAlignment(Qt::AlignCenter);
        picture->setStyleSheet(QStringLiteral("border:1px solid palette(mid); border-radius:6px;"));
        const fs::path image = info.image.isEmpty() ? fs::path() : bankDir / info.image.toStdString();
        QPixmap pix;
        if (!image.empty() && image.lexically_normal().string().rfind(bankDir.lexically_normal().string(), 0) == 0 &&
            pix.load(QString::fromStdString(image.string()))) {
            picture->setPixmap(pix.scaled(98, 98, Qt::KeepAspectRatio, Qt::SmoothTransformation));
        } else {
            picture->setText(QStringLiteral("\u266A"));
        }
        card->addWidget(picture);
        auto* about = new QVBoxLayout();
        auto* name = new QLabel(QStringLiteral("<b style='font-size:15px'>%1</b>").arg(info.name.toHtmlEscaped()), this);
        about->addWidget(name);
        if (!info.author.isEmpty()) about->addWidget(new QLabel(T("By %1").arg(info.author), this));
        auto* hint = new QLabel(T("A UTAU voicebank was found in what you dropped."), this);
        hint->setWordWrap(true);
        about->addWidget(hint);
        about->addStretch();
        card->addLayout(about, 1);
        col->addLayout(card);

        if (!info.readme.isEmpty()) {
            col->addWidget(new QLabel(T("Read me (with the terms of use of this voicebank):"), this));
            auto* readme = new QPlainTextEdit(info.readme, this);
            readme->setReadOnly(true);
            readme->setMinimumHeight(140);
            col->addWidget(readme, 1);
        }

        auto* form = new QFormLayout();
        auto* destRow = new QHBoxLayout();
        m_dest = new QLineEdit(singersDir, this);
        auto* choose = new QPushButton(T("Change..."), this);
        connect(choose, &QPushButton::clicked, this, [this]() {
            const QString dir = utau::ui::getExistingDirectory(this, T("Voicebank folder"), m_dest->text());
            if (!dir.isEmpty()) m_dest->setText(dir);
        });
        destRow->addWidget(m_dest, 1);
        destRow->addWidget(choose);
        form->addRow(T("Install in"), destRow);
        m_folder = new QLineEdit(safeFolderName(info.name), this);
        form->addRow(T("Folder name"), m_folder);
        col->addLayout(form);
        m_openAfter = new QCheckBox(T("Open the voicebank after installing"), this);
        m_openAfter->setChecked(true);
        col->addWidget(m_openAfter);

        auto* buttons = new QDialogButtonBox(this);
        auto* install = buttons->addButton(T("Install"), QDialogButtonBox::AcceptRole);
        install->setDefault(true);
        if (canOpenInPlace) {
            auto* open = buttons->addButton(T("Open without installing"), QDialogButtonBox::ActionRole);
            connect(open, &QPushButton::clicked, this, [this]() { m_choice = OpenInPlace; accept(); });
        }
        buttons->addButton(QDialogButtonBox::Cancel);
        connect(install, &QPushButton::clicked, this, [this]() { m_choice = Install; accept(); });
        connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
        col->addWidget(buttons);
        resize(520, info.readme.isEmpty() ? 300 : 520);
    }

    Choice choice() const { return result() == Accepted ? m_choice : Cancel; }
    QString destination() const { return m_dest->text().trimmed(); }
    QString folderName() const { return safeFolderName(m_folder->text()); }
    bool openAfter() const { return m_openAfter->isChecked(); }

private:
    QLineEdit* m_dest = nullptr;
    QLineEdit* m_folder = nullptr;
    QCheckBox* m_openAfter = nullptr;
    Choice m_choice = Cancel;
};

/// Runs `work` on a worker thread while a busy dialog with `label` is shown; returns when it ends.
void runBusy(QWidget* parent, const QString& label, const std::function<void()>& work) {
    QProgressDialog progress(label, QString(), 0, 0, parent);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(200);
    QThread* worker = QThread::create(work);
    QObject::connect(worker, &QThread::finished, &progress, &QProgressDialog::close);
    worker->start();
    progress.exec();
    worker->wait();
    delete worker;
}

} // namespace

void MainWindow::dragEnterEvent(QDragEnterEvent* event) {
    if (!event->mimeData()->hasUrls()) return;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile() && kindOf(url.toLocalFile()) != DropKind::None) {
            event->acceptProposedAction();
            return;
        }
    }
}

void MainWindow::dropEvent(QDropEvent* event) {
    QStringList paths;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile()) paths << url.toLocalFile();
    }
    if (paths.isEmpty()) return;
    event->acceptProposedAction();
    // Dialogs may follow: they must not run inside the drop, which holds the other program's drag.
    QTimer::singleShot(0, this, [this, paths]() { handleDroppedFiles(paths); });
}

void MainWindow::handleDroppedFiles(const QStringList& paths) {
    QString project;
    QStringList audioFiles, banks, unknown;
    for (const QString& p : paths) {
        switch (kindOf(p)) {
        case DropKind::Project:
            if (project.isEmpty()) project = p;
            break;
        case DropKind::Audio: audioFiles << p; break;
        case DropKind::Archive:
        case DropKind::Folder: banks << p; break;
        case DropKind::None: unknown << QFileInfo(p).fileName(); break;
        }
    }
    // A project first: the audio files dropped with it are its instrumentals.
    if (!project.isEmpty()) {
        if (!maybeSaveChanges()) return;
        openProjectPath(project);
    }
    if (!audioFiles.isEmpty()) {
        showEditor();
        addBackingFiles(audioFiles);
    }
    for (const QString& bank : banks) installVoicebankArchive(bank);
    if (!unknown.isEmpty()) {
        statusBar()->showMessage(T("Not a file UTAU FLOSS opens: %1").arg(unknown.join(QStringLiteral(", "))), 8000);
    }
}

void MainWindow::installVoicebankArchive(const QString& archive) {
    const bool isFolder = QFileInfo(archive).isDir();
    fs::path source = archive.toStdString();
    fs::path staging;
    std::string error;

    if (!isFolder) {
        staging = core::uniqueTempPath("voicebank-", "");
        std::error_code ec;
        fs::create_directories(staging, ec);
        auto ok = std::make_shared<bool>(false);
        auto why = std::make_shared<std::string>();
        const std::string file = archive.toStdString();
        const bool builtIn = hasSuffix(archive, {".zip", ".tar.gz", ".tgz"});
        runBusy(this, T("Opening %1...").arg(QFileInfo(archive).fileName()), [=]() {
            if (builtIn) {
                core::ExtractLimits limits;
                limits.maxTotalBytes = 16ull << 30; // multi-pitch voicebanks run to several gigabytes
                limits.maxEntries = 400000;
                *ok = core::extractArchive(file, staging.string(), *why, 0, limits);
            } else {
                // RAR, 7z, LZH and the other tar formats: the system's tar (libarchive on macOS and
                // Windows) reads them. The paths it writes are kept below the folder by tar itself.
                *ok = core::runProcess({"tar", "-xf", file, "-C", staging.string()}) == 0;
                if (!*ok) *why = "this computer cannot unpack this kind of archive";
            }
        });
        if (!*ok) {
            fs::remove_all(staging, ec);
            QMessageBox::warning(this, T("Install voicebank"),
                                 T("Could not open %1: %2.\n\nUnpack it yourself and drop the folder on the window.")
                                     .arg(QFileInfo(archive).fileName(), QString::fromStdString(*why)));
            return;
        }
        source = staging;
    }
    const auto cleanup = [&staging]() {
        std::error_code ec;
        if (!staging.empty()) fs::remove_all(staging, ec);
    };

    const std::vector<std::string> singers = audio::findUtauSingers(source.string());
    if (singers.empty()) {
        cleanup();
        QMessageBox::information(this, T("Install voicebank"),
                                 T("%1 does not hold a UTAU voicebank (no oto.ini was found in it).").arg(QFileInfo(archive).fileName()));
        return;
    }

    QString lastInstalled;
    bool openLast = false;
    for (const std::string& singer : singers) {
        QString singersDir = m_settings.singersDir;
        if (singersDir.isEmpty()) {
            singersDir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QStringLiteral("/UTAU FLOSS/voicebanks");
        }
        VoicebankInstallDialog dlg(singer, singersDir, isFolder, this);
        dlg.exec();
        const auto choice = dlg.choice();
        if (choice == VoicebankInstallDialog::Cancel) continue;
        if (choice == VoicebankInstallDialog::OpenInPlace) {
            lastInstalled = QString::fromStdString(singer);
            openLast = true;
            continue;
        }
        const fs::path target = fs::path(dlg.destination().toStdString()) / dlg.folderName().toStdString();
        std::error_code ec;
        if (fs::exists(target, ec)) {
            const auto answer = QMessageBox::question(this, T("Install voicebank"),
                                                      T("%1 already exists. Replace it?").arg(QString::fromStdString(target.string())),
                                                      QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel);
            if (answer != QMessageBox::Yes) continue;
            fs::remove_all(target, ec);
        }
        auto ok = std::make_shared<bool>(false);
        auto why = std::make_shared<std::string>();
        const bool move = !isFolder; // what was unpacked is ours to move; a dropped folder is copied
        runBusy(this, T("Installing %1...").arg(dlg.folderName()), [=]() { *ok = copyBank(singer, target, move, *why); });
        if (!*ok) {
            QMessageBox::warning(this, T("Install voicebank"), T("Could not install the voicebank: %1").arg(QString::fromStdString(*why)));
            continue;
        }
        if (m_settings.singersDir.isEmpty()) {
            m_settings.singersDir = dlg.destination();
            m_settings.save();
        }
        lastInstalled = QString::fromStdString(target.string());
        openLast = dlg.openAfter();
        statusBar()->showMessage(T("Voicebank installed in %1").arg(lastInstalled), 8000);
    }
    cleanup();
    refreshStartBanks();
    if (openLast && !lastInstalled.isEmpty()) {
        loadVoicebankDirectory(lastInstalled);
        showEditor();
    }
}

} // namespace utau::ui
