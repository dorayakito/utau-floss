// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/dialogs/ExportDialog.hpp"
#include "ui/dialogs/ExportNames.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"

#include <QAbstractButton>
#include <QButtonGroup>
#include <QCheckBox>
#include <QComboBox>
#include <QFileDialog>
#include "ui/app/FileDialogs.hpp"
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRadioButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

namespace utau::ui {

namespace {

// The mockup is 860 x 724 and its coordinates are used as they are. Every position below is
// measured from the dialog's top left corner (the mockup's point minus 290, 70).
constexpr int kWidth = 860, kHeight = 724;
constexpr int kLeft = 28, kRight = 452;
constexpr int kCardY = 128, kCardW = 186, kCardH = 70;
constexpr int kLayerY = 250, kLayerPitch = 38;
constexpr int kSegmentH = 26;

/// A check box of the mockup: a 16 px square with a tick in the accent color.
class Check : public QAbstractButton {
public:
    explicit Check(QWidget* parent) : QAbstractButton(parent) {
        setCheckable(true);
        setFixedSize(16, 16);
        setCursor(Qt::PointingHandCursor);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const Look& l = look();
        if (isChecked()) {
            p.setPen(QPen(l.accent, 1.0));
            p.setBrush(l.accent);
            p.drawRoundedRect(QRectF(0.5, 0.5, 15, 15), 3, 3);
            p.setPen(QPen(l.onAccent, 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPolyline(QPolygonF() << QPointF(4, 8.5) << QPointF(6.5, 11) << QPointF(11.5, 5));
        } else {
            p.setPen(QPen(l.border, 1.0));
            p.setBrush(l.field);
            p.drawRoundedRect(QRectF(0.5, 0.5, 15, 15), 3, 3);
        }
    }
};

/// The switch of the mockup: 34 x 18, the knob to the right when it is on.
class Toggle : public QAbstractButton {
public:
    explicit Toggle(QWidget* parent) : QAbstractButton(parent) {
        setCheckable(true);
        setFixedSize(34, 18);
        setCursor(Qt::PointingHandCursor);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const Look& l = look();
        const QColor track = isChecked() ? l.accent : mix(l.border, l.field, 0.25);
        p.setPen(Qt::NoPen);
        p.setBrush(isEnabled() ? track : mix(track, l.window, 0.5));
        p.drawRoundedRect(QRectF(0, 0, 34, 18), 9, 9);
        p.setBrush(l.field);
        p.drawEllipse(QPointF(isChecked() ? 25.0 : 9.0, 9.0), 7, 7);
    }

private:
    static QColor mix(const QColor& a, const QColor& b, double t) {
        return QColor::fromRgbF(a.redF() * t + b.redF() * (1 - t), a.greenF() * t + b.greenF() * (1 - t),
                                a.blueF() * t + b.blueF() * (1 - t));
    }
};

/// One of the two choices of "O que exportar": a radio, a title and a line of text.
class Card : public QAbstractButton {
public:
    Card(const QString& title, const QString& detail, QWidget* parent) : QAbstractButton(parent), m_title(title), m_detail(detail) {
        setCheckable(true);
        setFixedSize(kCardW, kCardH);
        setCursor(Qt::PointingHandCursor);
    }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing, true);
        const Look& l = look();
        const bool on = isChecked();
        p.setPen(on ? QPen(l.accent, 1.6) : QPen(l.border, 1.0));
        p.setBrush(on ? l.tint : l.control);
        p.drawRoundedRect(QRectF(0.8, 0.8, width() - 1.6, height() - 1.6), 6, 6);
        p.setPen(QPen(on ? l.accent : l.border, 1.6));
        p.setBrush(l.field);
        p.drawEllipse(QPointF(20, 24), 8, 8);
        if (on) {
            p.setPen(Qt::NoPen);
            p.setBrush(l.accent);
            p.drawEllipse(QPointF(20, 24), 4, 4);
        }
        p.setFont(uiFont(12, true));
        p.setPen(l.ink);
        p.drawText(QPointF(36, 29), m_title);
        p.setFont(uiFont(12));
        p.setPen(l.dim);
        p.drawText(QPointF(36, 48), m_detail);
    }

private:
    QString m_title, m_detail;
};

/// A row of choices, as the segmented buttons of the mockup. The widths come from the mockup.
QButtonGroup* segments(QWidget* parent, const QStringList& labels, const std::vector<int>& widths, int x, int y) {
    auto* group = new QButtonGroup(parent);
    group->setExclusive(true);
    int at = x;
    for (int i = 0; i < labels.size(); ++i) {
        auto* b = new QPushButton(labels[i], parent);
        b->setCheckable(true);
        b->setCursor(Qt::PointingHandCursor);
        b->setFocusPolicy(Qt::NoFocus);
        const bool first = i == 0, last = i == labels.size() - 1;
        b->setObjectName(first ? QStringLiteral("segmentLeft") : last ? QStringLiteral("segmentRight") : QStringLiteral("segment"));
        b->setGeometry(at, y, widths[static_cast<size_t>(i)], kSegmentH);
        at += widths[static_cast<size_t>(i)];
        group->addButton(b, i);
    }
    return group;
}

QString minutes(double sec) {
    const int whole = static_cast<int>(std::floor(sec + 0.5));
    return QStringLiteral("%1:%2").arg(whole / 60).arg(whole % 60, 2, 10, QLatin1Char('0'));
}

QString megabytes(double bytes) {
    return QLocale().toString(bytes / 1048576.0, 'f', 1) + QStringLiteral(" MB");
}

} // namespace

ExportDialog::ExportDialog(const ExportInfo& info, QWidget* parent) : QDialog(parent), m_info(info) {
    setWindowTitle(T("Export"));
    setModal(true);
    if (phoneUi()) {
        buildForPhone();
        return;
    }
    setFixedSize(kWidth, kHeight);
    setStyleSheet(QStringLiteral("QDialog { background: transparent; }"));

    // What to export: one mix, or one file per layer.
    auto* mixCard = new Card(T("Mix"), T("One file with everything"), this);
    mixCard->setGeometry(kLeft, kCardY, kCardW, kCardH);
    auto* stemCard = new Card(T("One track per layer"), T("To mix in the DAW"), this);
    stemCard->setGeometry(224, kCardY, kCardW, kCardH);
    m_scope = new QButtonGroup(this);
    m_scope->addButton(mixCard, 0);
    m_scope->addButton(stemCard, 1);
    mixCard->setChecked(true);
    connect(m_scope, &QButtonGroup::idClicked, this, [this](int) { refresh(); });

    // The layers, each with its check box.
    for (size_t i = 0; i < m_info.layers.size(); ++i) {
        auto* check = new Check(this);
        check->setGeometry(kLeft, kLayerY + static_cast<int>(i) * kLayerPitch, 16, 16);
        // A muted layer is left out; the others are checked.
        check->setChecked(!m_info.layers[i].muted);
        connect(check, &QAbstractButton::toggled, this, [this](bool) { refresh(); });
        m_layerChecks.push_back(check);
    }

    // Respect the mute and solo of the layers.
    m_respect = new Toggle(this);
    m_respect->setGeometry(kLeft, 368, 34, 18);
    m_respect->setChecked(true);
    connect(m_respect, &QAbstractButton::toggled, this, [this](bool) { refresh(); });

    // The range of the song to export.
    m_range = segments(this, {T("Whole song"), T("Selection"), T("From cursor to end")}, {110, 90, 150}, kLeft, 456);
    m_range->button(0)->setChecked(true);
    m_range->button(1)->setEnabled(m_info.hasSelection);
    connect(m_range, &QButtonGroup::idClicked, this, [this](int) { refresh(); });

    // Format: WAV and MP3 are written here; FLAC, OGG and M4A need FFmpeg (a feature, or installed on the computer).
    m_format = segments(this, {QStringLiteral("WAV"), QStringLiteral("FLAC"), QStringLiteral("MP3"), QStringLiteral("OGG"),
                               QStringLiteral("M4A")},
                        {42, 42, 42, 42, 43}, kRight, kCardY);
    m_format->button(0)->setChecked(true);
    m_format->button(2)->setEnabled(m_info.mp3Available);
    m_format->button(2)->setToolTip(m_info.mp3Available ? QString() : T("This build has no MP3 encoder"));
    for (int id : {1, 3, 4}) {
        m_format->button(id)->setEnabled(m_info.ffmpegAvailable);
        m_format->button(id)->setToolTip(m_info.ffmpegAvailable ? QString() : T("Needs FFmpeg. Install it in the Features menu."));
    }
    connect(m_format, &QButtonGroup::idClicked, this, [this](int) { refresh(); });

    // Bits, sample rate (the bank's), channels.
    m_bits = segments(this, {QStringLiteral("16"), QStringLiteral("24"), T("32 float")}, {37, 40, 69}, 562, 168);
    m_bits->button(1)->setChecked(true);
    connect(m_bits, &QButtonGroup::idClicked, this, [this](int) { refresh(); });

    m_channels = segments(this, {T("Mono"), T("Stereo")}, {126, 69}, 562, 240);
    m_channels->button(1)->setChecked(true);
    connect(m_channels, &QButtonGroup::idClicked, this, [this](int) { refresh(); });

    m_normalize = new Toggle(this);
    m_normalize->setGeometry(562, 280, 34, 18);
    connect(m_normalize, &QAbstractButton::toggled, this, [this](bool on) {
        m_normalizeDb->setEnabled(on);
        refresh();
    });
    m_normalizeDb = new QComboBox(this);
    m_normalizeDb->setGeometry(608, 276, 90, kSegmentH);
    m_normalizeDb->addItems({QStringLiteral("-1,0 dBFS"), QStringLiteral("-0,1 dBFS"), QStringLiteral("-3,0 dBFS")});
    m_normalizeDb->setEnabled(false);
    connect(m_normalizeDb, &QComboBox::currentIndexChanged, this, [this](int) { refresh(); });

    m_tail = new QComboBox(this);
    m_tail->setGeometry(608, 312, 90, kSegmentH);
    m_tail->addItems({QStringLiteral("0 ms"), QStringLiteral("250 ms"), QStringLiteral("500 ms"), QStringLiteral("1000 ms"), QStringLiteral("2000 ms")});
    m_tail->setCurrentIndex(2);
    connect(m_tail, &QComboBox::currentIndexChanged, this, [this](int) { refresh(); });

    // The layers through their effects (reverb, EQ, VST3...), as when playing; off: the dry voices.
    m_effects = new Toggle(this);
    m_effects->setGeometry(562, 352, 34, 18);
    m_effects->setChecked(m_info.layersWithEffects > 0);
    m_effects->setEnabled(m_info.layersWithEffects > 0);
    m_effects->setToolTip(m_info.layersWithEffects > 0 ? T("Each layer through its effects, as you hear it when playing")
                                                        : T("No layer has effects (Layer Effects window)"));
    connect(m_effects, &QAbstractButton::toggled, this, [this](bool) { refresh(); });

    // With one track per layer: a REAPER project with the stems on their tracks, volume and pan included.
    m_reaper = new Toggle(this);
    m_reaper->setGeometry(562, 600, 34, 18);
    connect(m_reaper, &QAbstractButton::toggled, this, [this](bool) { refresh(); });

    // Where the files go, and what they are called.
    m_folder = new QLineEdit(m_info.folder, this);
    m_folder->setGeometry(562, 420, 178, kSegmentH);
    m_folder->setReadOnly(true);
    m_chooseFolder = new QPushButton(T("Choose..."), this);
    m_chooseFolder->setGeometry(746, 420, 86, kSegmentH);
    connect(m_chooseFolder, &QPushButton::clicked, this, [this]() {
        const QString dir = utau::ui::getExistingDirectory(this, T("Export"), m_folder->text());
        if (!dir.isEmpty()) m_folder->setText(dir);
    });

    m_name = new QLineEdit(QStringLiteral("{projeto} - {camada}"), this);
    m_name->setGeometry(562, 456, 270, kSegmentH);
    connect(m_name, &QLineEdit::textChanged, this, [this](const QString&) { refresh(); });

    // Footer.
    m_cancel = new QPushButton(T("Cancel"), this);
    m_cancel->setGeometry(578, 678, 98, 30);
    connect(m_cancel, &QPushButton::clicked, this, &QDialog::reject);
    m_export = new QPushButton(T("Export"), this);
    m_export->setObjectName("primary");
    m_export->setGeometry(682, 678, 150, 30);
    m_export->setDefault(true);
    connect(m_export, &QPushButton::clicked, this, &QDialog::accept);

    refresh();
}

void ExportDialog::buildForPhone() {
    // The same choices in one column, made of the usual controls: PhoneDialogs.cpp does the rest.
    auto* root = new QVBoxLayout(this);
    const auto section = [&](const QString& title) {
        auto* group = new QGroupBox(title, this);
        root->addWidget(group);
        return new QVBoxLayout(group);
    };
    const auto refreshed = [this]() { refresh(); };
    const auto choices = [&](QVBoxLayout* into, const QStringList& labels, int chosen) {
        auto* group = new QButtonGroup(this);
        for (int i = 0; i < labels.size(); ++i) {
            auto* radio = new QRadioButton(labels[i], into->parentWidget());
            group->addButton(radio, i);
            into->addWidget(radio);
        }
        group->button(chosen)->setChecked(true);
        connect(group, &QButtonGroup::idClicked, this, refreshed);
        return group;
    };
    const auto check = [&](QVBoxLayout* into, const QString& label, bool on) {
        auto* box = new QCheckBox(label, into->parentWidget());
        box->setChecked(on);
        connect(box, &QAbstractButton::toggled, this, refreshed);
        into->addWidget(box);
        return box;
    };
    const auto dim = [&](QVBoxLayout* into) {
        auto* label = new QLabel(into->parentWidget());
        label->setObjectName(QStringLiteral("dim"));
        label->setWordWrap(true);
        into->addWidget(label);
        return label;
    };

    auto* what = section(T("What to export"));
    m_scope = choices(what, {T("Mix") + QStringLiteral(": ") + T("One file with everything"), T("One track per layer")}, 0);
    auto* layers = section(T("Layers"));
    for (const ExportLayer& layer : m_info.layers) {
        QPixmap swatch(16, 16);
        swatch.fill(layer.color);
        auto* box = check(layers, layer.muted ? QStringLiteral("%1 (%2)").arg(layer.name, T("muted")) : layer.name, !layer.muted);
        box->setIcon(QIcon(swatch));
        m_layerChecks.push_back(box);
    }
    m_respect = check(layers, T("Respect mute and solo"), true);

    auto* range = section(T("Range"));
    m_range = choices(range, {T("Whole song"), T("Selection"), T("From cursor to end")}, 0);
    m_range->button(1)->setEnabled(m_info.hasSelection);
    m_rangeText = dim(range);

    auto* format = section(T("Format"));
    auto* formats = new QHBoxLayout;
    formats->setSpacing(6);
    m_format = new QButtonGroup(this);
    const char* names[] = {"WAV", "FLAC", "MP3", "OGG", "M4A"};
    for (int i = 0; i < 5; ++i) {
        auto* key = new QPushButton(QLatin1String(names[i]), format->parentWidget());
        key->setCheckable(true);
        key->setObjectName(QStringLiteral("toggle"));
        key->setAutoDefault(false);
        m_format->addButton(key, i);
        formats->addWidget(key);
        // What this phone cannot write is not offered.
        if (i == 2 ? !m_info.mp3Available : i > 0 && !m_info.ffmpegAvailable) key->hide();
    }
    m_format->button(0)->setChecked(true);
    connect(m_format, &QButtonGroup::idClicked, this, refreshed);
    format->addLayout(formats);
    auto* form = new QFormLayout;
    const auto segment = [&](const QString& name, const QStringList& labels, int chosen) {
        auto* row = new QHBoxLayout;
        row->setSpacing(6);
        auto* group = new QButtonGroup(this);
        for (int i = 0; i < labels.size(); ++i) {
            auto* key = new QPushButton(labels[i], format->parentWidget());
            key->setCheckable(true);
            key->setObjectName(QStringLiteral("toggle"));
            key->setAutoDefault(false);
            group->addButton(key, i);
            row->addWidget(key);
        }
        group->button(chosen)->setChecked(true);
        connect(group, &QButtonGroup::idClicked, this, refreshed);
        form->addRow(name, row);
        return group;
    };
    m_bits = segment(T("Bits"), {QStringLiteral("16"), QStringLiteral("24"), T("32 float")}, 1);
    m_channels = segment(T("Channels"), {T("Mono"), T("Stereo")}, 1);
    m_tail = new QComboBox(this);
    m_tail->addItems({QStringLiteral("0 ms"), QStringLiteral("250 ms"), QStringLiteral("500 ms"), QStringLiteral("1000 ms"), QStringLiteral("2000 ms")});
    m_tail->setCurrentIndex(2);
    connect(m_tail, &QComboBox::currentIndexChanged, this, refreshed);
    form->addRow(T("Tail"), m_tail);
    format->addLayout(form);
    m_normalize = check(format, T("Normalize"), false);
    m_normalizeDb = new QComboBox(this);
    m_normalizeDb->addItems({QStringLiteral("-1,0 dBFS"), QStringLiteral("-0,1 dBFS"), QStringLiteral("-3,0 dBFS")});
    m_normalizeDb->hide(); // shown with its check box
    connect(m_normalize, &QAbstractButton::toggled, m_normalizeDb, &QWidget::setVisible);
    connect(m_normalizeDb, &QComboBox::currentIndexChanged, this, refreshed);
    format->addWidget(m_normalizeDb);
    m_effects = check(format, T("Effects"), m_info.layersWithEffects > 0);
    m_effects->setVisible(m_info.layersWithEffects > 0);

    auto* destination = section(T("Destination"));
    auto* where = new QFormLayout;
    m_folder = new QLineEdit(m_info.folder, this);
    m_folder->setReadOnly(true);
    where->addRow(T("Folder"), m_folder);
    m_chooseFolder = new QPushButton(T("Choose..."), this);
    m_chooseFolder->setAutoDefault(false);
    connect(m_chooseFolder, &QPushButton::clicked, this, [this]() {
        const QString dir = utau::ui::getExistingDirectory(this, T("Export"), m_folder->text());
        if (!dir.isEmpty()) m_folder->setText(dir);
        refresh();
    });
    where->addRow(m_chooseFolder);
    m_name = new QLineEdit(QStringLiteral("{projeto} - {camada}"), this);
    connect(m_name, &QLineEdit::textChanged, this, refreshed);
    where->addRow(T("Name"), m_name);
    destination->addLayout(where);
    m_filesText = dim(destination);
    m_reaper = check(destination, QStringLiteral("REAPER"), false); // a program for computers
    m_reaper->hide();

    auto* buttons = new QHBoxLayout;
    m_cancel = new QPushButton(T("Cancel"), this);
    connect(m_cancel, &QPushButton::clicked, this, &QDialog::reject);
    m_export = new QPushButton(T("Export"), this);
    m_export->setObjectName(QStringLiteral("primary"));
    m_export->setDefault(true);
    connect(m_export, &QPushButton::clicked, this, &QDialog::accept);
    buttons->addWidget(m_cancel);
    buttons->addWidget(m_export);
    root->addLayout(buttons);
    refresh();
}

QString ExportDialog::rangeText(const ExportRequest& r) const {
    const double start = rangeStartSec(r.range), end = rangeEndSec(r.range);
    const double beatsSec = 60.0 / m_info.tempo.bpmAt(m_info.tempo.ticksAt(start)); // the tempo where the range starts
    const int bars = static_cast<int>(std::ceil((end - start) / (beatsSec * 4.0)));
    return T("%1 to %2, %3 bars, plus %4 s of tail")
        .arg(minutes(start), minutes(end), QString::number(bars))
        .arg(QLocale().toString(r.tailMs / 1000.0, 'f', 1));
}

ExportRequest ExportDialog::request() const {
    ExportRequest r;
    r.scope = m_scope->checkedId() == 1 ? ExportRequest::Scope::Stems : ExportRequest::Scope::Mix;
    for (size_t i = 0; i < m_layerChecks.size(); ++i) {
        if (m_layerChecks[i]->isChecked()) r.layers.push_back(static_cast<int>(i));
    }
    r.respectMuteSolo = m_respect->isChecked();
    r.range = static_cast<ExportRequest::Range>(std::max(0, m_range->checkedId()));
    const ExportRequest::Format formats[] = {ExportRequest::Format::Wav, ExportRequest::Format::Flac, ExportRequest::Format::Mp3,
                                             ExportRequest::Format::Ogg, ExportRequest::Format::M4a};
    r.format = formats[std::clamp(m_format->checkedId(), 0, 4)];
    r.wavFormat = m_bits->checkedId() == 0 ? core::WavFormat::Pcm16 : m_bits->checkedId() == 2 ? core::WavFormat::Float32 : core::WavFormat::Pcm24;
    r.stereo = m_channels->checkedId() == 1;
    r.normalize = m_normalize->isChecked();
    const double targets[] = {-1.0, -0.1, -3.0};
    r.normalizeDb = targets[std::clamp(m_normalizeDb->currentIndex(), 0, 2)];
    const int tails[] = {0, 250, 500, 1000, 2000};
    r.tailMs = tails[std::clamp(m_tail->currentIndex(), 0, 4)];
    r.layerEffects = m_effects->isChecked();
    r.reaperProject = r.scope == ExportRequest::Scope::Stems && r.format != ExportRequest::Format::M4a && m_reaper->isChecked();
    r.folder = m_folder->text();
    r.nameTemplate = m_name->text().trimmed();
    return r;
}

double ExportDialog::rangeStartSec(ExportRequest::Range r) const {
    if (r == ExportRequest::Range::Selection) return m_info.selectionStartSec;
    if (r == ExportRequest::Range::FromCursor) return m_info.cursorSec;
    return 0.0;
}

double ExportDialog::rangeEndSec(ExportRequest::Range r) const {
    if (r == ExportRequest::Range::Selection) return m_info.selectionEndSec;
    return std::max(m_info.wholeSec, m_info.cursorSec);
}

QStringList ExportDialog::outputNames(const ExportRequest& r) const {
    const QString ext = exportExtension(r.format);
    QStringList names;
    if (r.scope == ExportRequest::Scope::Mix) {
        names << m_info.projectName + ext;
        return names;
    }
    QStringList layers;
    for (int i : r.layers) layers << m_info.layers[static_cast<size_t>(i)].name;
    return stemFileNames(r.nameTemplate, m_info.projectName, layers, ext);
}

double ExportDialog::estimateBytes(const ExportRequest& r) const {
    const double seconds = std::max(0.0, rangeEndSec(r.range) - rangeStartSec(r.range)) + r.tailMs / 1000.0;
    const double channels = r.stereo ? 2.0 : 1.0;
    if (r.format == ExportRequest::Format::Mp3) return seconds * r.mp3Kbps * 125.0;
    if (r.format == ExportRequest::Format::Ogg) return seconds * 190 * 125.0;
    if (r.format == ExportRequest::Format::M4a) return seconds * 256 * 125.0;
    const double bytes = r.wavFormat == core::WavFormat::Pcm16 ? 2.0 : r.wavFormat == core::WavFormat::Pcm24 ? 3.0 : 4.0;
    const double wav = seconds * 44100.0 * channels * bytes;
    return r.format == ExportRequest::Format::Flac ? wav * 0.6 : wav; // FLAC keeps about 60 % of the WAV
}

void ExportDialog::refresh() {
    // The buttons say how many files they make, and the export needs a folder and a name.
    const ExportRequest r = request();
    const int files = outputNames(r).size();
    // REAPER gets the stems; it has no source type here for M4A.
    const bool stems = r.scope == ExportRequest::Scope::Stems;
    m_reaper->setEnabled(stems && r.format != ExportRequest::Format::M4a);
    m_reaper->setToolTip(!stems ? T("Choose One track per layer to lay the stems out in a REAPER project")
                         : r.format == ExportRequest::Format::M4a ? T("REAPER projects here take WAV, FLAC, MP3 or OGG")
                                                                  : T("A REAPER project with one track per layer, the layers' volume, pan, "
                                                                      "mute and solo, the tempo, and the instrumentals from where they are"));
    m_export->setText(files == 1 ? T("Export 1 file") : T("Export %1 files").arg(files));
    if (m_rangeText) { // the phone's window: the other one paints its texts
        m_rangeText->setText(rangeText(r));
        const double total = estimateBytes(r) * files;
        QStringList names = outputNames(r);
        if (names.size() > 4) names = names.mid(0, 4) << QStringLiteral("...");
        m_filesText->setText(names.join(QLatin1Char('\n')) + QLatin1Char('\n') +
                             (files == 1 ? T("1 file, about %1").arg(megabytes(total)) : T("%1 files, about %2").arg(files).arg(megabytes(total))));
        m_name->setEnabled(stems); // a mix has the project's name
    }
    m_export->setEnabled(files > 0 && !m_folder->text().isEmpty() && !r.nameTemplate.isEmpty());
    update();
}

void ExportDialog::mousePressEvent(QMouseEvent* event) {
    // The close mark at the top right.
    if (!m_rangeText && QRectF(826 - 4, 26 - 4, 16, 16).contains(event->position())) reject();
    QDialog::mousePressEvent(event);
}

void ExportDialog::paintEvent(QPaintEvent* event) {
    if (m_rangeText) {
        QDialog::paintEvent(event);
        return;
    }
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    const Look& l = look();

    // The window.
    p.setPen(QPen(l.edge, 1.0));
    p.setBrush(l.window);
    p.drawRoundedRect(QRectF(0.5, 0.5, kWidth - 1.0, kHeight - 1.0), 8, 8);

    // Header.
    p.setPen(l.ink);
    p.setFont(uiFont(19, true));
    p.drawText(QPointF(kLeft, 40), T("Export"));
    p.setFont(uiFont(12.5));
    p.setPen(l.dim);
    p.drawText(QPointF(kLeft, 62), T("%1, %2, %3 layers").arg(m_info.projectName, minutes(m_info.wholeSec), QString::number(m_info.layers.size())));
    p.setPen(QPen(l.dim, 1.6));
    p.drawLine(QPointF(826, 26), QPointF(836, 36));
    p.drawLine(QPointF(836, 26), QPointF(826, 36));
    p.setPen(QPen(l.line, 1.0));
    p.drawLine(QPointF(0, 82.5), QPointF(kWidth, 82.5));
    p.drawLine(QPointF(0, 660.5), QPointF(kWidth, 660.5));

    // Section titles.
    p.setPen(l.ink);
    p.setFont(uiFont(13.5, true));
    p.drawText(QPointF(kLeft, 116), T("What to export"));
    p.drawText(QPointF(kLeft, 232), T("Layers"));
    p.drawText(QPointF(kLeft, 444), T("Range"));
    p.drawText(QPointF(kRight, 116), T("Format"));
    p.drawText(QPointF(kRight, 408), T("Destination"));

    // Layers: swatch, name, and what it does in the mix.
    p.setFont(uiFont(12.5, true));
    for (size_t i = 0; i < m_info.layers.size(); ++i) {
        const ExportLayer& layer = m_info.layers[i];
        const int y = kLayerY + static_cast<int>(i) * kLayerPitch;
        p.setPen(Qt::NoPen);
        p.setBrush(layer.color);
        p.drawRoundedRect(QRectF(56, y, 16, 16), 3, 3);
        const bool checked = m_layerChecks[i]->isChecked();
        p.setFont(uiFont(12.5, true));
        p.setPen(checked ? l.ink : l.dim);
        p.drawText(QPointF(82, y + 13), layer.name);
        p.setFont(uiFont(12));
        p.setPen(l.dim);
        QString detail;
        if (layer.muted) detail = T("muted");
        else if (layer.solo) detail = T("solo");
        else {
            const int pan = static_cast<int>(std::lround(layer.pan * 100.0));
            const QString side = pan == 0 ? T("center") : pan < 0 ? T("left %1").arg(-pan) : T("right %1").arg(pan);
            detail = QStringLiteral("%1%, %2").arg(static_cast<int>(std::lround(layer.volume * 100.0))).arg(side);
        }
        p.drawText(QRectF(200, y, 210, 26), Qt::AlignRight | Qt::AlignVCenter, detail);
        p.setPen(QPen(l.line, 1.0));
        p.drawLine(QPointF(kLeft, y + 26.5), QPointF(410, y + 26.5));
    }

    // Respect mute and solo.
    p.setFont(uiFont(12.5));
    p.setPen(l.ink);
    p.drawText(QPointF(72, 382), T("Respect mute and solo"));
    p.setFont(uiFont(12));
    p.setPen(l.dim);
    QString mutedName;
    for (const ExportLayer& layer : m_info.layers) if (layer.muted) { mutedName = layer.name; break; }
    if (!mutedName.isEmpty() && m_respect->isChecked()) p.drawText(QPointF(kLeft, 408), T("%1 is muted and stays out.").arg(mutedName));

    // Range: its length and the tail.
    p.drawText(QPointF(kLeft, 504), rangeText(request()));

    // Format column.
    p.setPen(l.dim);
    p.setFont(uiFont(12.5));
    p.drawText(QPointF(kRight, 185), T("Bits"));
    p.drawText(QPointF(kRight, 221), T("Sample rate"));
    p.drawText(QPointF(kRight, 257), T("Channels"));
    p.drawText(QPointF(kRight, 293), T("Normalize"));
    p.drawText(QPointF(kRight, 329), T("Tail"));
    p.drawText(QPointF(kRight, 365), T("Effects"));
    p.drawText(QPointF(608, 365), m_info.layersWithEffects == 0 ? T("no layer has any")
                                  : m_effects && m_effects->isChecked() ? T("as heard (%1 with effects)").arg(m_info.layersWithEffects)
                                                                         : T("off: the dry voices"));

    // Sample rate: the bank's, as the field shows it.
    p.setPen(QPen(l.border, 1.0));
    p.setBrush(l.field);
    p.drawRoundedRect(QRectF(562.5, 204.5, 180, kSegmentH), 3, 3);
    p.setPen(l.ink);
    p.drawText(QRectF(570, 204, 170, kSegmentH), Qt::AlignVCenter, T("44.1 kHz, the bank's"));

    // Destination.
    p.setPen(l.dim);
    p.drawText(QPointF(kRight, 437), T("Folder"));
    p.drawText(QPointF(kRight, 473), T("Name"));
    p.setFont(uiFont(11.5, true));
    p.drawText(QPointF(562, 500), T("Preview"));

    // The files that will be written, with their size.
    const ExportRequest r = request();
    const QStringList names = outputNames(r);
    p.setFont(uiFont(12));
    const double bytes = estimateBytes(r);
    for (int i = 0; i < names.size() && i < 2; ++i) {
        const int y = 512 + i * 26;
        p.setPen(QPen(l.dim, 1.2));
        p.setBrush(Qt::NoBrush);
        p.drawRoundedRect(QRectF(562.5, y + 0.5, 11, 13), 1, 1);
        p.setPen(l.ink);
        p.drawText(QPointF(582, y + 12), names[i]);
        p.setPen(l.dim);
        p.drawText(QRectF(732, y, 100, 14), Qt::AlignRight | Qt::AlignVCenter, megabytes(bytes));
    }
    // REAPER.
    p.setPen(l.dim);
    p.drawText(QPointF(kRight, 613), QStringLiteral("REAPER"));
    p.drawText(QPointF(608, 613), r.reaperProject ? QStringLiteral("%1.rpp").arg(m_info.projectName)
                                  : r.scope == ExportRequest::Scope::Stems ? T("also write a project (.rpp)")
                                                                           : T("with one track per layer"));
    const double total = bytes * names.size();
    p.setPen(l.dim);
    p.drawText(QPointF(kLeft, 698), names.size() == 1 ? T("1 file, about %1").arg(megabytes(total))
                                                       : T("%1 files, about %2").arg(names.size()).arg(megabytes(total)));

}

} // namespace utau::ui
