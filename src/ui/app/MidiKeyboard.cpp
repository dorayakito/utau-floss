// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/app/MidiKeyboard.hpp"

#include <QTimer>

#include <vector>

#if UTAU_HAS_MIDI
#include <RtMidi.h>
#endif

namespace utau::ui {

#if UTAU_HAS_MIDI

struct MidiKeyboard::Port {
    RtMidiIn in;
};

namespace {

/// A port list of its own: RtMidi may throw when the system has no MIDI service running.
QStringList listPorts(RtMidiIn& in) {
    QStringList out;
    try {
        const unsigned count = in.getPortCount();
        for (unsigned i = 0; i < count; ++i) out << QString::fromStdString(in.getPortName(i));
    } catch (const RtMidiError&) {
    }
    return out;
}

} // namespace

bool MidiKeyboard::supported() { return true; }

QStringList MidiKeyboard::keyboards() {
    try {
        RtMidiIn in;
        return listPorts(in);
    } catch (const RtMidiError&) {
        return {};
    }
}

bool MidiKeyboard::isOpen() const { return m_port && m_port->in.isPortOpen(); }

void MidiKeyboard::tryOpen() {
    if (m_name.isEmpty() || isOpen()) {
        m_retry->stop();
        return;
    }
    try {
        if (!m_port) m_port = std::make_unique<Port>();
        const QStringList ports = listPorts(m_port->in);
        const int index = static_cast<int>(ports.indexOf(m_name));
        if (index < 0) {
            if (!m_retry->isActive()) m_retry->start();
            return;
        }
        m_port->in.setCallback(
            [](double, std::vector<unsigned char>* message, void* self) {
                if (message && !message->empty()) static_cast<MidiKeyboard*>(self)->receive(message->data(), message->size());
            },
            this);
        m_port->in.ignoreTypes(true, true, true); // no SysEx, clock or active sensing
        m_port->in.openPort(static_cast<unsigned>(index), "UTAU FLOSS");
        m_retry->stop();
    } catch (const RtMidiError&) {
        m_port.reset();
        if (!m_retry->isActive()) m_retry->start();
    }
}

void MidiKeyboard::receive(const unsigned char* bytes, size_t size) {
    // On RtMidi's own thread: only the key is read here, the window gets it through its event loop.
    if (size < 3) return;
    const int status = bytes[0] & 0xF0, key = bytes[1] & 0x7F, velocity = bytes[2] & 0x7F;
    if (status == 0x90 && velocity > 0) {
        QMetaObject::invokeMethod(this, [this, key, velocity]() { emit keyPressed(key, velocity); }, Qt::QueuedConnection);
    } else if (status == 0x80 || status == 0x90) {
        QMetaObject::invokeMethod(this, [this, key]() { emit keyReleased(key); }, Qt::QueuedConnection);
    }
}

#else

struct MidiKeyboard::Port {};

bool MidiKeyboard::supported() { return false; }
QStringList MidiKeyboard::keyboards() { return {}; }
bool MidiKeyboard::isOpen() const { return false; }
void MidiKeyboard::tryOpen() {}
void MidiKeyboard::receive(const unsigned char*, size_t) {}

#endif

MidiKeyboard::MidiKeyboard(QObject* parent) : QObject(parent) {
    m_retry = new QTimer(this);
    m_retry->setInterval(3000); // a keyboard plugged in later is found within a few seconds
    connect(m_retry, &QTimer::timeout, this, &MidiKeyboard::tryOpen);
}

MidiKeyboard::~MidiKeyboard() {
    m_port.reset(); // closing the port stops its callbacks before `this` goes
}

void MidiKeyboard::use(const QString& name) {
    if (name == m_name && (name.isEmpty() || isOpen())) return;
    m_name = name;
    m_port.reset();
    m_retry->stop();
    tryOpen();
}

} // namespace utau::ui
