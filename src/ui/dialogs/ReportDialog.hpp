// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Help > Report a Bug: what happened, pictures, and what is needed to understand it. Nothing leaves
// the computer until the person presses a button, and the window shows all that would go.

#include <QByteArray>
#include <QDialog>
#include <QImage>
#include <QList>
#include <QString>
#include <QUrl>

class QCheckBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QNetworkAccessManager;
class QPlainTextEdit;
class QPushButton;

namespace utau::ui {

struct BugReport {
    QString what;    ///< What happened, in the person's words
    QString contact; ///< E-mail for an answer; may be empty
    QString version;
    QString system;
    QString log;     ///< Empty when the person left it out
    QList<QImage> pictures;
};

/// The picture as it is sent: JPEG, at most 1920 pixels on a side and about 400 KB.
QByteArray reportPicture(const QImage& picture);
/// What the report service receives (services/bug-report).
QByteArray reportJson(const BugReport& report);
/// The whole report as one page, pictures inside, to keep or to attach to an e-mail.
QString reportHtml(const BugReport& report);
/// The bug form on GitHub, filled in. Pictures and the log do not fit in an address.
QUrl reportIssueUrl(const BugReport& report);

class ReportDialog : public QDialog {
public:
    /// `log` is the text of core::problemReport. `service` is where Send goes; empty: no Send button.
    ReportDialog(const QString& log, const QUrl& service, QWidget* parent = nullptr);
    /// The service of the published program.
    static QUrl defaultService();
    /// The report as it is in the window now.
    BugReport report() const;
    void addPicture(const QImage& picture);

protected:
    void dragEnterEvent(QDragEnterEvent* event) override;
    void dropEvent(QDropEvent* event) override;

private:
    void addPictureFiles(const QStringList& paths);
    void pastePicture();
    void refresh();
    void send();
    void save();

    QString m_log;
    QUrl m_service;
    QNetworkAccessManager* m_net;
    QPlainTextEdit* m_what;
    QLineEdit* m_contact;
    QListWidget* m_pictures;
    QCheckBox* m_includeLog;
    QPlainTextEdit* m_details;
    QLabel* m_status;
    QPushButton* m_send = nullptr;
    QPushButton* m_github;
    QPushButton* m_save;
    QList<QImage> m_images;
    bool m_sending = false;
};

} // namespace utau::ui
