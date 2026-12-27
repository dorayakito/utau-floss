// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// A MIDI keyboard plugged into the computer (CoreMIDI, Windows MM, ALSA through RtMidi). Its keys
// arrive as signals on the thread of the window. A build without MIDI support lists no keyboards.

#include <QObject>
#include <QString>
#include <QStringList>

#include <memory>

class QTimer;

namespace utau::ui {

class MidiKeyboard : public QObject {
    Q_OBJECT

public:
    explicit MidiKeyboard(QObject* parent = nullptr);
    ~MidiKeyboard() override;

    /// Whether this build reads MIDI at all.
    static bool supported();
    /// The keyboards plugged in now, by name.
    static QStringList keyboards();

    /// Listens to the keyboard of that name; "" listens to none. A keyboard that is not plugged in
    /// yet is opened as soon as it appears.
    void use(const QString& name);
    QString name() const { return m_name; }
    bool isOpen() const;

signals:
    void keyPressed(int key, int velocity); ///< MIDI key 0..127, velocity 1..127
    void keyReleased(int key);

private:
    void tryOpen();
    void receive(const unsigned char* bytes, size_t size);

    struct Port;
    std::unique_ptr<Port> m_port;
    QString m_name;
    QTimer* m_retry = nullptr;
};

} // namespace utau::ui
