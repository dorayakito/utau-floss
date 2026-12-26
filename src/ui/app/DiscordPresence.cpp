// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/app/DiscordPresence.hpp"

#include "UtauVersion.hpp"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocalSocket>
#include <QSettings>
#include <QTimer>
#include <QUuid>

#include <cmath>
#include <QtEndian>

namespace utau::ui {

namespace {

// Discord application "UTAU FLOSS". Create one at https://discord.com/developers/applications,
// upload the pictures "utau_floss" (large) and "playing" (small) under Rich Presence > Art Assets,
// and put its Application ID here (or in the "discord/appId" setting).
constexpr const char* kDefaultAppId = "1586057303793213613";

enum Opcode { Handshake = 0, Frame = 1, Close = 2, Ping = 3, Pong = 4 };

constexpr int kMaxPayload = 1 << 20; // a frame larger than this is not Discord talking

} // namespace

QString DiscordPresence::applicationId() {
    const QString custom = QSettings("utau-rt", "utau-rt").value("discord/appId").toString().trimmed();
    return custom.isEmpty() ? QString::fromLatin1(kDefaultAppId) : custom;
}

QByteArray DiscordPresence::encodeFrame(int opcode, const QJsonObject& payload) {
    const QByteArray json = QJsonDocument(payload).toJson(QJsonDocument::Compact);
    QByteArray out(8, '\0');
    qToLittleEndian<qint32>(opcode, out.data());
    qToLittleEndian<qint32>(static_cast<qint32>(json.size()), out.data() + 4);
    out += json;
    return out;
}

bool DiscordPresence::takeFrame(QByteArray& buffer, int& opcode, QJsonObject& payload) {
    if (buffer.size() < 8) return false;
    const qint32 op = qFromLittleEndian<qint32>(buffer.constData());
    const qint32 len = qFromLittleEndian<qint32>(buffer.constData() + 4);
    if (len < 0 || len > kMaxPayload) { // not the protocol: throw the data away
        buffer.clear();
        return false;
    }
    if (buffer.size() < 8 + len) return false;
    opcode = op;
    payload = QJsonDocument::fromJson(buffer.mid(8, len)).object();
    buffer.remove(0, 8 + len);
    return true;
}

QStringList DiscordPresence::socketCandidates() {
    QStringList out;
#ifdef Q_OS_WIN
    for (int i = 0; i < 10; ++i) out << QStringLiteral("discord-ipc-%1").arg(i); // \\.\pipe\discord-ipc-N
#else
    QStringList dirs;
    for (const char* name : {"XDG_RUNTIME_DIR", "TMPDIR", "TMP", "TEMP"}) {
        const QString dir = qEnvironmentVariable(name);
        if (!dir.isEmpty() && !dirs.contains(dir)) dirs << dir;
    }
    if (!dirs.contains(QStringLiteral("/tmp"))) dirs << QStringLiteral("/tmp");
    QStringList places = dirs;
    const QString runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (!runtime.isEmpty()) { // Flatpak and Snap keep it in their own folders
        places << runtime + QStringLiteral("/app/com.discordapp.Discord")
               << runtime + QStringLiteral("/app/com.discordapp.DiscordCanary")
               << runtime + QStringLiteral("/app/dev.vencord.Vesktop") // Vesktop and Vencord (Flatpak)
               << runtime + QStringLiteral("/app/io.github.equicord.equibop")
               << runtime + QStringLiteral("/snap.discord")
               << runtime + QStringLiteral("/snap.discord-canary");
    }
    for (const QString& place : places) {
        for (int i = 0; i < 10; ++i) out << QDir(place).filePath(QStringLiteral("discord-ipc-%1").arg(i));
    }
#endif
    return out;
}

DiscordPresence::DiscordPresence(QObject* parent)
    : QObject(parent) {
    m_startSecs = QDateTime::currentSecsSinceEpoch();
    m_retry = new QTimer(this);
    m_retry->setSingleShot(true);
    m_retry->setInterval(30000);
    connect(m_retry, &QTimer::timeout, this, [this]() {
        if (m_enabled && !m_socket) {
            m_candidates = socketCandidates();
            m_candidateIndex = 0;
            connectNext();
        }
    });
    m_throttle = new QTimer(this);
    m_throttle->setSingleShot(true);
    m_throttle->setInterval(15000); // Discord accepts one update every 15 seconds
    connect(m_throttle, &QTimer::timeout, this, &DiscordPresence::flush);
}

DiscordPresence::~DiscordPresence() {
    if (m_socket) {
        m_socket->disconnect(this);
        m_socket->abort(); // Discord clears the profile when the socket closes
    }
}

void DiscordPresence::setEnabled(bool on) {
    if (on == m_enabled) return;
    m_enabled = on;
    if (!on) {
        m_retry->stop();
        m_throttle->stop();
        drop();
        return;
    }
    if (applicationId().isEmpty()) return; // nothing to connect as
    m_dirty = true;
    m_candidates = socketCandidates();
    m_candidateIndex = 0;
    connectNext();
}

void DiscordPresence::setOptions(const PresenceOptions& options) {
    if (options.showProject == m_options.showProject && options.showSinger == m_options.showSinger &&
        options.showStats == m_options.showStats && options.showResampler == m_options.showResampler &&
        options.showButton == m_options.showButton && options.timer == m_options.timer) return;
    m_options = options;
    m_dirty = true;
    if (m_ready && !m_throttle->isActive()) flush();
}

void DiscordPresence::setInfo(const PresenceInfo& info) {
    const bool same = info.activity == m_info.activity && info.project == m_info.project &&
                      info.singer == m_info.singer && info.notes == m_info.notes && info.layers == m_info.layers &&
                      info.bpm == m_info.bpm && info.resampler == m_info.resampler &&
                      info.projectSinceSecs == m_info.projectSinceSecs && info.portuguese == m_info.portuguese &&
                      info.lengthSec == m_info.lengthSec;
    if (same) {
        // The playhead moves on its own: only a jump (the user moved it) is news.
        if (info.activity != PresenceActivity::Playing) return;
        const double drift = (info.positionSec - m_info.positionSec) - double(QDateTime::currentSecsSinceEpoch() - m_lastSent);
        if (std::abs(drift) < 3.0) return;
    }
    m_info = info;
    m_dirty = true;
    if (m_ready && !m_throttle->isActive()) flush();
}

void DiscordPresence::drop() {
    m_ready = false;
    m_buffer.clear();
    if (!m_socket) return;
    QLocalSocket* socket = m_socket;
    m_socket = nullptr;
    socket->disconnect(this);
    socket->abort();
    socket->deleteLater();
}

void DiscordPresence::connectNext() {
    if (!m_enabled) return;
    if (m_candidateIndex >= m_candidates.size()) { // Discord is not open (yet): look again later
        scheduleReconnect();
        return;
    }
    drop();
    m_socket = new QLocalSocket(this);
    connect(m_socket, &QLocalSocket::connected, this, &DiscordPresence::onConnected);
    connect(m_socket, &QLocalSocket::readyRead, this, &DiscordPresence::onReadyRead);
    connect(m_socket, &QLocalSocket::disconnected, this, &DiscordPresence::onDisconnected);
    connect(m_socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError) {
        if (m_ready || !m_socket || m_socket->state() == QLocalSocket::ConnectedState) return;
        ++m_candidateIndex; // this one is not there: the next
        QTimer::singleShot(0, this, &DiscordPresence::connectNext);
    });
    m_socket->connectToServer(m_candidates.at(m_candidateIndex));
}

void DiscordPresence::onConnected() {
    send(Handshake, QJsonObject{{"v", 1}, {"client_id", applicationId()}});
}

void DiscordPresence::onReadyRead() {
    if (!m_socket) return;
    m_buffer += m_socket->readAll();
    int opcode = 0;
    QJsonObject payload;
    while (takeFrame(m_buffer, opcode, payload)) {
        if (opcode == Ping) {
            send(Pong, payload);
        } else if (opcode == Close) {
            drop();
            scheduleReconnect();
            return;
        } else if (opcode == Frame && payload.value("evt").toString() == QLatin1String("READY")) {
            m_ready = true;
            m_dirty = true;
            flush();
        }
    }
}

void DiscordPresence::onDisconnected() {
    drop();
    scheduleReconnect(); // Discord was closed: back when it is opened again
}

void DiscordPresence::scheduleReconnect() {
    if (m_enabled && !applicationId().isEmpty()) m_retry->start();
}

void DiscordPresence::send(int opcode, const QJsonObject& payload) {
    if (m_socket && m_socket->state() == QLocalSocket::ConnectedState) m_socket->write(encodeFrame(opcode, payload));
}

void DiscordPresence::flush() {
    if (!m_ready || !m_dirty) return;
    m_dirty = false;

    m_lastSent = QDateTime::currentSecsSinceEpoch();
    const QJsonObject activity = buildActivity(m_info, m_options, m_startSecs, m_lastSent);
    send(Frame, QJsonObject{
        {"cmd", "SET_ACTIVITY"},
        {"args", QJsonObject{{"pid", static_cast<qint64>(QCoreApplication::applicationPid())}, {"activity", activity}}},
        {"nonce", QUuid::createUuid().toString(QUuid::WithoutBraces)},
    });
    m_throttle->start();
}

QJsonObject DiscordPresence::buildActivity(const PresenceInfo& info, const PresenceOptions& options,
                                           qint64 programSinceSecs, qint64 nowSecs) {
    const bool pt = info.portuguese;
    const auto text = [pt](const char* en, const char* ptBr) { return QString::fromUtf8(pt ? ptBr : en); };
    const bool named = options.showProject && !info.project.isEmpty();
    const QString file = named ? info.project : text("a project", "um projeto");

    QString details;
    QString smallImage;
    QString smallText;
    switch (info.activity) {
    case PresenceActivity::Start:
        details = text("On the start page", "Na página inicial");
        break;
    case PresenceActivity::Editing:
        details = text("Editing ", "Editando ") + file;
        smallImage = "editing";
        smallText = text("Editing", "Editando");
        break;
    case PresenceActivity::Playing:
        details = text("Listening to ", "Ouvindo ") + file;
        smallImage = "playing";
        smallText = text("Playing", "Tocando");
        break;
    case PresenceActivity::Exporting:
        details = text("Exporting ", "Exportando ") + file;
        smallImage = "exporting";
        smallText = text("Exporting audio", "Exportando áudio");
        break;
    case PresenceActivity::EditingBank:
        details = text("Editing a voicebank's oto.ini", "Editando a oto.ini de um banco de voz");
        smallImage = "editing";
        smallText = text("Editing", "Editando");
        break;
    }

    QStringList parts;
    const bool inProject = info.activity != PresenceActivity::Start;
    if (options.showSinger && !info.singer.isEmpty()) parts << info.singer;
    if (options.showStats && inProject && info.activity != PresenceActivity::EditingBank) {
        if (info.notes > 0) parts << (pt ? QStringLiteral("%1 %2").arg(info.notes).arg(info.notes == 1 ? "nota" : "notas")
                                          : QStringLiteral("%1 %2").arg(info.notes).arg(info.notes == 1 ? "note" : "notes"));
        if (info.layers > 1) parts << (pt ? QStringLiteral("%1 camadas") : QStringLiteral("%1 layers")).arg(info.layers);
        if (info.bpm > 0) parts << QStringLiteral("%1 BPM").arg(info.bpm, 0, 'f', info.bpm == std::floor(info.bpm) ? 0 : 1);
    }
    if (options.showResampler && !info.resampler.isEmpty()) parts << info.resampler;
    const QString state = parts.join(QStringLiteral(" · "));

    QJsonObject activity;
    activity["details"] = details.left(128);
    if (state.size() >= 2) activity["state"] = state.left(128); // Discord refuses a one-character line

    // Playing counts down what is left of the song; otherwise the chosen timer.
    QJsonObject timestamps;
    if (info.activity == PresenceActivity::Playing && info.lengthSec > 0.0) {
        const qint64 start = nowSecs - static_cast<qint64>(info.positionSec);
        timestamps = {{"start", start}, {"end", start + static_cast<qint64>(info.lengthSec)}};
    } else if (options.timer == 1) {
        timestamps = {{"start", programSinceSecs}};
    } else if (options.timer == 2 && info.projectSinceSecs > 0 && inProject) {
        timestamps = {{"start", info.projectSinceSecs}};
    }
    if (!timestamps.isEmpty()) activity["timestamps"] = timestamps;

    QJsonObject assets{{"large_image", "utau_floss"}, {"large_text", QStringLiteral("UTAU FLOSS ") + QStringLiteral(UTAU_VERSION)}};
    if (!smallImage.isEmpty()) {
        assets["small_image"] = smallImage;
        assets["small_text"] = smallText;
    }
    activity["assets"] = assets;

    if (options.showButton) {
        // Two at most: Discord refuses more.
        activity["buttons"] = QJsonArray{
            QJsonObject{{"label", text("Website", "Site do UTAU FLOSS")},
                        {"url", "https://dorayakito.github.io/utau-floss/"}},
            QJsonObject{{"label", text("Get UTAU FLOSS", "Baixar o UTAU FLOSS")},
                        {"url", "https://github.com/dorayakito/utau-floss/releases"}}};
    }
    return activity;
}

} // namespace utau::ui
