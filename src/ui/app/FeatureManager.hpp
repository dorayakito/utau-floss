// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QList>
#include <QObject>
#include <QSet>
#include <QString>
#include <QStringList>

#include <memory>

class QFile;
class QNetworkAccessManager;
class QNetworkReply;

namespace utau::ui {

/// One entry of the Features catalog (resources/features/catalog.json).
struct FeatureInfo {
    QString id;
    QString kind;          ///< "builtin" (ships with the program, switched on here), "package", "utau-plugin",
                           ///< "resampler", "wavtool" (these two in a window of their own)
    QString name;
    QString version;
    QString description;
    QString author;
    QString license;
    QString homepage;
    QString requirement;   ///< Extra requirement shown to the user (e.g. Wine)
    QString library;       ///< For runtime libraries and programs: path inside the install folder
    QString detect;        ///< Program looked for on this computer ("ffmpeg", "wine"), used when not installed here
    QString setup;         ///< Command to install it by hand on this system, when there is no download here
    QString page;          ///< Author's download page, for a plugin with no file that can be pinned and checked
    QStringList match;     ///< Words that name it in the plugins folder, to see that it was installed by hand
    QStringList dependencies;
    // Download for this machine; empty url = not available here.
    QString url;
    QString sha256;
    qint64 size = 0;
    int strip = 0;
    QString file;          ///< When set, the download is one file kept under this name, not an archive
    bool included = false; ///< A resampler UTAU FLOSS already has: listed, with nothing to download

    /// A resampler or wavtool, shown in the Resamplers and Wavtools window.
    bool isTool() const { return kind == "resampler" || kind == "wavtool"; }
    /// Downloaded by the user from the author's page: nothing here can tell whether it is installed.
    bool byHand() const { return url.isEmpty() && !page.isEmpty(); }
};

/// Installs optional features on demand so the base program stays small: downloads from the
/// official source named in the catalog, checks the SHA-256 the catalog pins, and unpacks into
/// the user's data folder. Built-in features are only switched on or off.
class FeatureManager : public QObject {
    Q_OBJECT
public:
    explicit FeatureManager(QObject* parent = nullptr);
    ~FeatureManager() override;

    const QList<FeatureInfo>& features() const { return m_features; }
    const FeatureInfo* find(const QString& id) const;

    bool isInstalled(const QString& id) const;  ///< Built-in: switched on. Others: unpacked.
    bool isAvailable(const QString& id) const;  ///< Has a download or a setup command for this machine (or is built in)
    bool isManaged(const QString& id) const;    ///< Installed by UTAU FLOSS (so it can remove it)
    /// Looks in the plugins folders for the plugins installed by hand (FeatureInfo::match).
    void rescanPlugins();
    /// The program to run: the installed copy, else one this computer already has; empty when none.
    QString executablePath(const QString& id) const;
    QString installDir(const QString& id) const;
    /// Bytes the copy installed here takes on disk (0 when not installed by UTAU FLOSS).
    qint64 diskUsage(const QString& id) const;
    /// Not installed dependencies of `id` followed by `id` itself, in install order.
    QStringList installPlan(const QString& id) const;

    void setEnabled(const QString& id, bool on); ///< Built-in features
    void install(const QString& id);             ///< Asynchronous; see signals
    bool uninstall(const QString& id, QString& error);
    void cancel();
    bool isBusy() const { return !m_queue.isEmpty() || m_reply; }
    QString busyId() const { return m_target; }

signals:
    void progress(const QString& id, qint64 received, qint64 total);
    void stateChanged(const QString& id, const QString& status);
    void finished(const QString& id, bool ok, const QString& message);
    void changed(); ///< Something was installed, removed, switched on or off

private:
    void loadCatalog();
    void loadCatalog(const QString& file);
    void startNext();
    void onDownloadFinished();
    void unpack(const FeatureInfo& f, const QString& archive);
    void fail(const QString& message);

    QList<FeatureInfo> m_features;
    QNetworkAccessManager* m_net = nullptr;
    QNetworkReply* m_reply = nullptr;
    std::unique_ptr<QFile> m_file;
    qint64 m_received = 0;
    QStringList m_queue;
    QString m_current;
    QString m_target;
    QSet<QString> m_foundPlugins; ///< Plugins installed by hand, by id (rescanPlugins)
};

} // namespace utau::ui
