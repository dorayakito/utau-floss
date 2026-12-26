// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs/ReportDialog.hpp"

#include "UtauVersion.hpp"
#include "core/system/AtomicFile.hpp"
#include "ui/app/FileDialogs.hpp"
#include "ui/app/Translator.hpp"

#include <QBuffer>
#include <QCheckBox>
#include <QClipboard>
#include <QDesktopServices>
#include <QDir>
#include <QDragEnterEvent>
#include <QFormLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QImageReader>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMimeData>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QStandardPaths>
#include <QSysInfo>
#include <QUrlQuery>
#include <QVBoxLayout>

namespace utau::ui {

namespace {

// Address of the service in services/bug-report. If it is empty the window has no Send button: a report
// goes through GitHub or a saved file.
constexpr const char* kService = "https://utau-floss-report.dorayakito.workers.dev";
constexpr const char* kNewIssue = "https://github.com/dorayakito/utau-floss/issues/new";

constexpr int kMaxPictures = 4;
constexpr int kMaxSide = 1920;
constexpr int kMaxPictureBytes = 400 * 1024; // the free plan of the service has little time for each report
constexpr int kMaxText = 10000;   // what the service takes
constexpr int kMaxLog = 60000;
constexpr int kMaxUrlText = 3000; // GitHub refuses longer addresses

/// The start (version, system) and the end (what happened last) of a long log.
QString shortened(const QString& log) {
    if (log.size() <= kMaxLog) return log;
    return log.left(1000) + QStringLiteral("\n[...]\n") + log.right(kMaxLog - 1100);
}

} // namespace

QByteArray reportPicture(const QImage& picture) {
    QImage image = picture;
    if (image.width() > kMaxSide || image.height() > kMaxSide) {
        image = image.scaled(kMaxSide, kMaxSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    image.setDevicePixelRatio(1.0);
    QImage opaque(image.size(), QImage::Format_RGB32); // JPEG has no transparency
    opaque.fill(Qt::white);
    QPainter(&opaque).drawImage(0, 0, image);
    QByteArray out;
    for (int quality = 85; quality >= 25; quality -= 15) {
        out.clear();
        QBuffer buffer(&out);
        buffer.open(QIODevice::WriteOnly);
        opaque.save(&buffer, "JPG", quality);
        if (out.size() <= kMaxPictureBytes) break;
    }
    return out;
}

QByteArray reportJson(const BugReport& report) {
    QJsonArray pictures;
    for (const QImage& picture : report.pictures) pictures << QString::fromLatin1(reportPicture(picture).toBase64());
    return QJsonDocument(QJsonObject{
        {"what", report.what.left(kMaxText)},
        {"contact", report.contact.trimmed()},
        {"version", report.version},
        {"system", report.system},
        {"log", shortened(report.log)},
        {"pictures", pictures},
    }).toJson(QJsonDocument::Compact);
}

QString reportHtml(const BugReport& report) {
    const auto block = [](const QString& title, const QString& text) {
        return text.isEmpty() ? QString()
                              : QStringLiteral("<h2>%1</h2>\n<pre>%2</pre>\n").arg(title.toHtmlEscaped(), text.toHtmlEscaped());
    };
    QString out = QStringLiteral("<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>UTAU FLOSS</title>\n"
                                 "<style>body{font-family:sans-serif;max-width:960px;margin:2em auto}"
                                 "pre{white-space:pre-wrap}img{max-width:100%}</style></head><body>\n");
    out += block(QStringLiteral("UTAU FLOSS ") + report.version, report.system);
    out += block(T("What happened"), report.what);
    out += block(T("Your e-mail"), report.contact);
    for (const QImage& picture : report.pictures) {
        out += QStringLiteral("<p><img src=\"data:image/jpeg;base64,") + QString::fromLatin1(reportPicture(picture).toBase64())
            + QStringLiteral("\"></p>\n");
    }
    out += block(T("Log"), report.log);
    return out + QStringLiteral("</body></html>\n");
}

QUrl reportIssueUrl(const BugReport& report) {
    // The names are the ids of the fields in .github/ISSUE_TEMPLATE/bug_report.yml.
    const auto encoded = [](const QString& text) { return QString::fromLatin1(QUrl::toPercentEncoding(text)); };
    QUrl url(QString::fromLatin1(kNewIssue));
    url.setQuery(QStringLiteral("template=bug_report.yml&what=%1&version=%2")
                     .arg(encoded(report.what.left(kMaxUrlText)), encoded(report.version + QStringLiteral(" (") + report.system + u')')),
                 QUrl::StrictMode);
    return url;
}

QUrl ReportDialog::defaultService() { return QUrl(QString::fromLatin1(kService)); }

ReportDialog::ReportDialog(const QString& log, const QUrl& service, QWidget* parent)
    : QDialog(parent), m_log(log), m_service(service), m_net(new QNetworkAccessManager(this)) {
    setObjectName(QStringLiteral("reportDialog"));
    setWindowTitle(T("Report a Bug"));
    setAcceptDrops(true);
    resize(640, 660);
    auto* root = new QVBoxLayout(this);

    root->addWidget(new QLabel(T("What happened? Say what you did, what you expected and what happened instead."), this));
    m_what = new QPlainTextEdit(this);
    m_what->setObjectName(QStringLiteral("reportWhat"));
    m_what->setTabChangesFocus(true);
    root->addWidget(m_what, 2);

    root->addWidget(new QLabel(T("Pictures (up to 4). You can also drag them here."), this));
    m_pictures = new QListWidget(this);
    m_pictures->setViewMode(QListView::IconMode);
    m_pictures->setIconSize(QSize(120, 76));
    m_pictures->setMovement(QListView::Static);
    m_pictures->setFixedHeight(108);
    root->addWidget(m_pictures);
    auto* pictureRow = new QHBoxLayout();
    const auto button = [this](QHBoxLayout* row, const QString& text, auto action) {
        auto* b = new QPushButton(text, this);
        b->setAutoDefault(false);
        connect(b, &QPushButton::clicked, this, action);
        row->addWidget(b);
        return b;
    };
    button(pictureRow, T("Add..."), [this]() {
        addPictureFiles(getOpenFileNames(this, T("Choose pictures"), QString(),
                                         T("Images") + QStringLiteral(" (*.png *.jpg *.jpeg *.bmp *.webp *.gif)")));
    });
    button(pictureRow, T("Paste"), [this]() { pastePicture(); });
    if (parent) button(pictureRow, T("Picture of the program"), [this, parent]() { addPicture(parent->grab().toImage()); });
    button(pictureRow, T("Remove"), [this]() {
        const int row = m_pictures->currentRow();
        if (row < 0) return;
        m_images.removeAt(row);
        delete m_pictures->takeItem(row);
        refresh();
    });
    pictureRow->addStretch(1);
    root->addLayout(pictureRow);

    auto* form = new QFormLayout();
    m_contact = new QLineEdit(this);
    m_contact->setPlaceholderText(T("Optional, only to answer you"));
    form->addRow(T("Your e-mail:"), m_contact);
    root->addLayout(form);

    m_includeLog = new QCheckBox(T("Include the log of the program"), this);
    m_includeLog->setChecked(!m_log.isEmpty());
    m_includeLog->setEnabled(!m_log.isEmpty());
    root->addWidget(m_includeLog);
    root->addWidget(new QLabel(T("This goes along with the report:"), this));
    m_details = new QPlainTextEdit(this);
    m_details->setReadOnly(true);
    m_details->setLineWrapMode(QPlainTextEdit::NoWrap);
    root->addWidget(m_details, 1);

    m_status = new QLabel(this);
    m_status->setWordWrap(true);
    root->addWidget(m_status);

    auto* row = new QHBoxLayout();
    m_save = button(row, T("Save to a File..."), [this]() { save(); });
    m_github = button(row, T("Open on GitHub"), [this]() {
        QDesktopServices::openUrl(reportIssueUrl(report()));
        m_status->setText(T("The form opened in the browser. It needs a GitHub account. Drag the pictures into it."));
    });
    m_github->setToolTip(T("Needs a GitHub account. The issue is public."));
    row->addStretch(1);
    button(row, T("Close"), [this]() { reject(); });
    if (m_service.isValid() && m_service.scheme() == QLatin1String("https")) {
        m_send = button(row, T("Send"), [this]() { send(); });
        m_send->setObjectName(QStringLiteral("reportSend"));
        m_send->setToolTip(T("Goes by e-mail to whoever looks after the program. No account is needed."));
    } else {
        m_status->setText(T("Without a GitHub account, save the report to a file and send it to whoever looks after the program."));
    }
    root->addLayout(row);

    connect(m_what, &QPlainTextEdit::textChanged, this, [this]() { refresh(); });
    connect(m_includeLog, &QCheckBox::toggled, this, [this]() { refresh(); });
    refresh();
    m_what->setFocus();
}

BugReport ReportDialog::report() const {
    BugReport out;
    out.what = m_what->toPlainText().trimmed();
    out.contact = m_contact->text().trimmed();
    out.version = QStringLiteral(UTAU_VERSION);
    out.system = QStringLiteral("%1, %2, Qt %3").arg(QSysInfo::prettyProductName(), QSysInfo::currentCpuArchitecture(),
                                                     QString::fromLatin1(qVersion()));
    if (m_includeLog->isChecked()) out.log = shortened(m_log);
    out.pictures = m_images;
    return out;
}

void ReportDialog::refresh() {
    const BugReport now = report();
    const QString details = QStringLiteral("UTAU FLOSS ") + now.version + u'\n' + now.system
        + (now.log.isEmpty() ? QString() : QStringLiteral("\n\n") + now.log);
    if (m_details->toPlainText() != details) m_details->setPlainText(details);
    const bool ready = !now.what.isEmpty() && !m_sending;
    m_save->setEnabled(ready);
    m_github->setEnabled(ready);
    if (m_send) m_send->setEnabled(ready);
}

void ReportDialog::addPicture(const QImage& picture) {
    if (picture.isNull()) return;
    if (m_images.size() >= kMaxPictures) {
        m_status->setText(T("A report takes up to 4 pictures."));
        return;
    }
    m_images << picture;
    m_pictures->addItem(new QListWidgetItem(
        QIcon(QPixmap::fromImage(picture.scaled(240, 152, Qt::KeepAspectRatio, Qt::SmoothTransformation))), QString()));
    refresh();
}

void ReportDialog::addPictureFiles(const QStringList& paths) {
    for (const QString& path : paths) {
        QImageReader reader(path);
        reader.setAutoTransform(true); // photos of a phone keep their turn
        const QImage image = reader.read();
        if (image.isNull()) m_status->setText(T("Could not open the picture %1.").arg(QDir::toNativeSeparators(path)));
        else addPicture(image);
    }
}

void ReportDialog::pastePicture() {
    const QMimeData* data = QGuiApplication::clipboard()->mimeData();
    if (data && data->hasImage()) addPicture(QGuiApplication::clipboard()->image());
    else m_status->setText(T("There is no picture on the clipboard."));
}

void ReportDialog::dragEnterEvent(QDragEnterEvent* event) {
    if (event->mimeData()->hasUrls() || event->mimeData()->hasImage()) event->acceptProposedAction();
}

void ReportDialog::dropEvent(QDropEvent* event) {
    QStringList paths;
    for (const QUrl& url : event->mimeData()->urls()) {
        if (url.isLocalFile()) paths << url.toLocalFile();
    }
    if (paths.isEmpty() && event->mimeData()->hasImage()) addPicture(qvariant_cast<QImage>(event->mimeData()->imageData()));
    addPictureFiles(paths);
    event->acceptProposedAction();
}

void ReportDialog::send() {
    m_sending = true;
    refresh();
    m_status->setText(T("Sending..."));
    QNetworkRequest request(m_service);
    request.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("UTAU-FLOSS-report"));
    request.setTransferTimeout(60000);
    QNetworkReply* reply = m_net->post(request, reportJson(report()));
    connect(reply, &QNetworkReply::finished, this, [this, reply]() {
        reply->deleteLater();
        m_sending = false;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() == QNetworkReply::NoError && status == 200) {
            m_what->clear(); // a second press must not send it twice
            m_images.clear();
            m_pictures->clear();
            m_status->setText(T("Report sent. Thank you!"));
        } else if (status == 429) {
            m_status->setText(T("Too many reports at once. Wait a minute and try again."));
        } else {
            m_status->setText(T("The report was not sent. Try again, or save it to a file."));
        }
        refresh();
    });
}

void ReportDialog::save() {
    const QString folder = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    const QString path = getSaveFileName(this, T("Save the report"), folder + QStringLiteral("/utau-floss-bug.html"),
                                         QStringLiteral("HTML (*.html)"));
    if (path.isEmpty()) return;
    m_status->setText(core::writeFileAtomically(path.toStdString(), reportHtml(report()).toStdString())
                          ? T("Saved to %1.").arg(QDir::toNativeSeparators(path))
                          : T("Could not write %1.").arg(QDir::toNativeSeparators(path)));
}

} // namespace utau::ui
