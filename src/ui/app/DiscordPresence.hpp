// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
// Discord Rich Presence: shows on the user's Discord profile what they are doing in UTAU FLOSS.
// It talks to the Discord desktop app over its local socket (no network, no extra library).
#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>

class QLocalSocket;
class QTimer;

namespace utau::ui {

/// What the program is doing.
enum class PresenceActivity { Start, Editing, Playing, Exporting, EditingBank };

/// The facts the profile can show. The user chooses which of them leave the computer (PresenceOptions).
struct PresenceInfo {
    PresenceActivity activity = PresenceActivity::Start;
    QString project;        ///< File name of the open project, empty = not saved yet
    QString singer;         ///< Name of the voicebank of the active layer
    int notes = 0;          ///< Notes of the whole project
    int layers = 1;
    double bpm = 0.0;       ///< Tempo at the start; 0 = unknown
    QString resampler;
    double positionSec = 0.0; ///< Playing: where the playhead is
    double lengthSec = 0.0;   ///< Playing: the length of the song; 0 = unknown
    qint64 projectSinceSecs = 0; ///< When this project was opened (seconds since 1970)
    bool portuguese = false;     ///< The texts are written in Portuguese
};

/// What may be shown (Settings > Advanced > Discord).
struct PresenceOptions {
    bool showProject = true;    ///< The project's file name
    bool showSinger = true;
    bool showStats = true;      ///< Notes, layers and tempo
    bool showResampler = false;
    bool showButton = true;     ///< Two buttons: the website and the download
    int timer = 1;              ///< 0 none, 1 since the program started, 2 since this project was opened
};

class DiscordPresence : public QObject {
    Q_OBJECT

public:
    explicit DiscordPresence(QObject* parent = nullptr);
    ~DiscordPresence() override;

    /// The Discord application the presence belongs to (its name and pictures come from there).
    /// The QSettings key "discord/appId" overrides it.
    static QString applicationId();

    /// Turns the presence on or off. Off disconnects, and the profile goes back to normal.
    void setEnabled(bool on);
    bool isEnabled() const { return m_enabled; }
    /// Connected to Discord and accepted.
    bool isReady() const { return m_ready; }

    void setOptions(const PresenceOptions& options);
    /// What to show. Sent at most once every few seconds (Discord limits it), the newest wins.
    void setInfo(const PresenceInfo& info);

    /// The activity Discord is told about: pure, so the tests can read it. `nowSecs` is the clock.
    static QJsonObject buildActivity(const PresenceInfo& info, const PresenceOptions& options,
                                     qint64 programSinceSecs, qint64 nowSecs);

    // Exposed for the tests: the wire format.
    static QByteArray encodeFrame(int opcode, const QJsonObject& payload);
    /// Takes one whole frame from the front of `buffer`; false while it is incomplete.
    static bool takeFrame(QByteArray& buffer, int& opcode, QJsonObject& payload);
    /// The places where Discord may have put its socket, in the order to try.
    static QStringList socketCandidates();

private:
    void connectNext();
    void onConnected();
    void onReadyRead();
    void onDisconnected();
    void send(int opcode, const QJsonObject& payload);
    void flush();
    void scheduleReconnect();
    void drop();

    QLocalSocket* m_socket = nullptr;
    QTimer* m_retry = nullptr;
    QTimer* m_throttle = nullptr;
    QStringList m_candidates;
    int m_candidateIndex = 0;
    QByteArray m_buffer;
    bool m_enabled = false;
    bool m_ready = false;
    bool m_dirty = false;       ///< m_info was not sent yet
    PresenceInfo m_info;
    PresenceOptions m_options;
    qint64 m_lastSent = 0;      ///< Clock of the last update, to know a playhead that drifted
    qint64 m_startSecs = 0;     ///< When the program started: the "elapsed" counter
};

} // namespace utau::ui
