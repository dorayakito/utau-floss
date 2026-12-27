// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/fx/EffectEditor.hpp"

#include "audio/fx/Vst3Host.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"
#include "ui/fx/EffectWidgets.hpp"

#include "pluginterfaces/base/funknownimpl.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/gui/iplugviewcontentscalesupport.h"

#include <QCloseEvent>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QTimer>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdlib>

namespace utau::ui::fx {

namespace {

QLabel* sectionLabel(const QString& text, QColor accent, QWidget* parent) {
    auto* label = new QLabel(text.toUpper(), parent);
    label->setFont(uiFont(10.5, true));
    QPalette pal = label->palette();
    pal.setColor(QPalette::WindowText, accent);
    label->setPalette(pal);
    return label;
}

/// A rounded panel around a group of controls.
class Card : public QFrame {
public:
    explicit Card(QWidget* parent) : QFrame(parent) {}

protected:
    void paintEvent(QPaintEvent*) override {
        const Look& l = look();
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        QColor fill = l.ink;
        fill.setAlpha(l.dark ? 10 : 8);
        QColor edge = l.ink;
        edge.setAlpha(l.dark ? 26 : 22);
        p.setPen(QPen(edge, 1.0));
        p.setBrush(fill);
        p.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), 10, 10);
    }
};

} // namespace

// ---- Built-in -------------------------------------------------------------------------------------

BuiltinEditor::BuiltinEditor(const core::EffectSlot& slot, audio::fx::Effect* live, QWidget* parent)
    : QWidget(parent), m_kind(slot.kind), m_accent(effectColor(slot.kind)), m_live(live) {
    const auto* info = audio::fx::findBuiltin(slot.kind);
    auto* root = new QHBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(12);
    auto* main = new QVBoxLayout();
    main->setSpacing(10);
    root->addLayout(main, 1);
    if (!info) return;

    const auto paramsWhere = [&](const std::function<bool(const audio::fx::ParamInfo&)>& f) {
        std::vector<const audio::fx::ParamInfo*> out;
        for (const auto& p : info->params) {
            if (f(p)) out.push_back(&p);
        }
        return out;
    };

    const int across = phoneUi() ? 3 : 5; // knobs in a row
    if (m_kind == "eq31") {
        auto* card = new Card(this);
        auto* box = new QVBoxLayout(card);
        box->setContentsMargins(12, 12, 12, 8);
        m_eq = new EqGraph(m_accent, card);
        box->addWidget(m_eq, 1);
        auto* hint = new QLabel(phoneUi() ? T("Drag across the bands to draw the curve. Tap a band twice to reset it; hold for starting points.")
                                              : T("Drag across the bands to draw the curve. Double-click a band to reset it; right-click for starting points."), card);
        hint->setWordWrap(true);
        hint->setFont(uiFont(10.5));
        QPalette pal = hint->palette();
        pal.setColor(QPalette::WindowText, look().dim);
        hint->setPalette(pal);
        box->addWidget(hint);
        main->addWidget(card, 1);
        connect(m_eq, &EqGraph::gainChanged, this, [this](int band, double db) { emit paramChanged(QStringLiteral("g%1").arg(band), db); });
        connect(m_eq, &EqGraph::editFinished, this, &BuiltinEditor::editFinished);
        auto* out = new QHBoxLayout();
        out->addStretch(1);
        auto* grid = new QGridLayout();
        addControl(*paramsWhere([](const auto& p) { return p.id == "output"; })[0], this, grid, 0, 0);
        out->addLayout(grid);
        main->addLayout(out);
    } else if (m_kind == "mbcomp") {
        // Three columns, one per band, then what they share.
        auto* bands = new QBoxLayout(phoneUi() ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        bands->setSpacing(10);
        const char* const names[] = {"Low", "Mid", "High"};
        const char* const ids[] = {"low", "mid", "high"};
        for (int b = 0; b < 3; ++b) {
            auto* card = new Card(this);
            auto* box = new QVBoxLayout(card);
            box->setContentsMargins(8, 10, 8, 8);
            box->addWidget(sectionLabel(T(names[b]), m_accent, card));
            auto* grid = new QGridLayout();
            grid->setHorizontalSpacing(0);
            int col = 0;
            for (const char* suffix : {"Thr", "Ratio", "Gain"}) {
                const std::string id = std::string(ids[b]) + suffix;
                for (const auto& p : info->params) {
                    if (p.id == id) addControl(p, card, grid, 0, col++);
                }
            }
            box->addLayout(grid);
            bands->addWidget(card, 1);
        }
        main->addLayout(bands);
        auto* card = new Card(this);
        auto* box = new QVBoxLayout(card);
        box->setContentsMargins(12, 10, 12, 10);
        box->addWidget(sectionLabel(T("Crossovers and timing"), m_accent, card));
        auto* grid = new QGridLayout();
        int col = 0;
        for (const auto* p : paramsWhere([](const auto& p) { return p.id == "xlow" || p.id == "xhigh" || p.id == "attack" || p.id == "release" || p.id == "mix"; })) {
            addControl(*p, card, grid, col / across, col % across);
            ++col;
        }
        grid->setColumnStretch(across, 1);
        box->addLayout(grid);
        main->addWidget(card);
        main->addStretch(1);
    } else {
        // Knobs in rows of up to five; the lists (choices) on a line of their own above them.
        auto* card = new Card(this);
        auto* box = new QVBoxLayout(card);
        box->setContentsMargins(14, 12, 14, 12);
        box->setSpacing(10);
        auto* choices = new QBoxLayout(phoneUi() ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
        choices->setSpacing(14);
        bool anyChoice = false;
        for (const auto* p : paramsWhere([](const auto& p) { return !p.choices.empty(); })) {
            auto* grid = new QGridLayout();
            addControl(*p, card, grid, 0, 0);
            choices->addLayout(grid);
            anyChoice = true;
        }
        choices->addStretch(1);
        if (anyChoice) box->addLayout(choices);
        auto* grid = new QGridLayout();
        grid->setHorizontalSpacing(6);
        int i = 0;
        for (const auto* p : paramsWhere([](const auto& p) { return p.choices.empty(); })) {
            addControl(*p, card, grid, i / across, i % across);
            ++i;
        }
        grid->setColumnStretch(across, 1);
        box->addLayout(grid);
        box->addStretch(1);
        main->addWidget(card, 1);
    }

    // Meters on the right: in, out, and what the effect is doing.
    auto* meters = new QHBoxLayout();
    meters->setSpacing(2);
    m_in = new FxMeter(FxMeter::Kind::Level, T("In"), m_accent, this);
    m_out = new FxMeter(FxMeter::Kind::Level, T("Out"), m_accent, this);
    if (m_kind == "comp" || m_kind == "mbcomp") m_reduction = new FxMeter(FxMeter::Kind::Reduction, T("GR"), m_accent, this);
    meters->addWidget(m_in);
    if (m_reduction) meters->addWidget(m_reduction);
    meters->addWidget(m_out);
    auto* side = new QVBoxLayout();
    side->addLayout(meters, 1);
    if (m_kind == "tune") {
        m_reduction = new FxMeter(FxMeter::Kind::Cents, T("Correction"), m_accent, this);
        (phoneUi() ? main : side)->addWidget(m_reduction); // it is wide, and a phone is not
    }
    root->addLayout(side);
    m_meterTimer = new QTimer(this);
    m_meterTimer->setInterval(33);
    connect(m_meterTimer, &QTimer::timeout, this, &BuiltinEditor::pollMeters);
    if (m_live) m_meterTimer->start();

    showValues(slot);
}

void BuiltinEditor::addControl(const audio::fx::ParamInfo& p, QWidget* parent, QGridLayout* grid, int row, int col) {
    const QString id = QString::fromStdString(p.id);
    if (!p.choices.empty()) {
        auto* c = new FxChoice(p, m_accent, parent);
        grid->addWidget(c, row, col);
        m_choices[p.id] = c;
        connect(c, &FxChoice::valueChanged, this, [this, id](double v) { emit paramChanged(id, v); });
        connect(c, &FxChoice::editFinished, this, &BuiltinEditor::editFinished);
        return;
    }
    auto* k = new FxKnob(p, m_accent, parent);
    grid->addWidget(k, row, col, Qt::AlignHCenter);
    m_knobs[p.id] = k;
    connect(k, &FxKnob::valueChanged, this, [this, id](double v) { emit paramChanged(id, v); });
    connect(k, &FxKnob::editFinished, this, &BuiltinEditor::editFinished);
}

void BuiltinEditor::showValues(const core::EffectSlot& slot) {
    const auto* info = audio::fx::findBuiltin(m_kind);
    if (!info) return;
    for (const auto& p : info->params) {
        const double v = slot.param(p.id, p.def);
        if (auto it = m_knobs.find(p.id); it != m_knobs.end()) it->second->setValue(v);
        if (auto it = m_choices.find(p.id); it != m_choices.end()) it->second->setValue(static_cast<int>(std::lround(v)));
        if (m_eq && p.id.size() > 1 && p.id[0] == 'g') m_eq->setGain(std::atoi(p.id.c_str() + 1), v);
    }
}

void BuiltinEditor::pollMeters() {
    if (!m_live || !isVisible()) return;
    m_in->setValue(m_live->meterIn.exchange(0.0f, std::memory_order_relaxed));
    m_out->setValue(m_live->meterOut.exchange(0.0f, std::memory_order_relaxed));
    if (m_reduction) m_reduction->setValue(m_live->meterReductionDb.load(std::memory_order_relaxed));
}

// ---- VST3: the plugin's own window ----------------------------------------------------------------

struct Vst3Window::Frame : Steinberg::U::ImplementsNonDestroyable<Steinberg::U::Directly<Steinberg::IPlugFrame>> {
    Vst3Window* window = nullptr;
    Steinberg::tresult PLUGIN_API resizeView(Steinberg::IPlugView* view, Steinberg::ViewRect* r) override {
        if (!r || !window) return Steinberg::kInvalidArgument;
        window->resizeToPlugin(r->getWidth(), r->getHeight());
        view->onSize(r);
        return Steinberg::kResultOk;
    }
};

Vst3Window::Vst3Window(audio::vst3::Plugin* plugin, QWidget* parent)
    : QWidget(parent, Qt::Tool | Qt::WindowTitleHint | Qt::WindowCloseButtonHint), m_plugin(plugin), m_frame(std::make_unique<Frame>()) {
    m_frame->window = this;
    setAttribute(Qt::WA_DeleteOnClose);
    auto* box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    m_host = new QWidget(this);
    m_host->setAttribute(Qt::WA_NativeWindow);
    m_host->setAttribute(Qt::WA_DontCreateNativeAncestors);
    box->addWidget(m_host);
}

Vst3Window* Vst3Window::open(audio::vst3::Plugin* plugin, const QString& title, QWidget* parent) {
#if defined(__APPLE__) || defined(_WIN32)
    if (!plugin) return nullptr;
    Steinberg::IPlugView* view = plugin->createView();
    if (!view) return nullptr;
#if defined(__APPLE__)
    const Steinberg::FIDString type = Steinberg::kPlatformTypeNSView;
#else
    const Steinberg::FIDString type = Steinberg::kPlatformTypeHWND;
#endif
    if (view->isPlatformTypeSupported(type) != Steinberg::kResultTrue) {
        view->release();
        return nullptr;
    }
    auto* w = new Vst3Window(plugin, parent);
    w->m_view = view;
    w->setWindowTitle(title);
    view->setFrame(w->m_frame.get());
#if defined(_WIN32)
    if (auto scale = Steinberg::U::cast<Steinberg::IPlugViewContentScaleSupport>(view)) scale->setContentScaleFactor(static_cast<float>(w->devicePixelRatioF()));
#endif
    Steinberg::ViewRect r{0, 0, 640, 400};
    view->getSize(&r);
    w->resizeToPlugin(r.getWidth(), r.getHeight());
    w->show();
    if (view->attached(reinterpret_cast<void*>(w->m_host->winId()), type) != Steinberg::kResultOk) {
        w->m_view = nullptr;
        view->setFrame(nullptr);
        view->release();
        w->deleteLater();
        return nullptr;
    }
    // Some plugins only know their size once attached.
    if (view->getSize(&r) == Steinberg::kResultOk) w->resizeToPlugin(r.getWidth(), r.getHeight());
    w->raise();
    w->activateWindow();
    return w;
#else
    // On Linux a plugin's window needs the host's event loop (IRunLoop); the generic editor is used.
    (void)plugin;
    (void)title;
    (void)parent;
    return nullptr;
#endif
}

void Vst3Window::resizeToPlugin(int w, int h) {
    w = std::max(w, 120);
    h = std::max(h, 60);
#if defined(_WIN32)
    const double dpr = devicePixelRatioF();
    w = static_cast<int>(w / dpr);
    h = static_cast<int>(h / dpr);
#endif
    m_host->setFixedSize(w, h);
    setFixedSize(w, h);
}

void Vst3Window::closeEvent(QCloseEvent* e) {
    if (m_view) {
        m_view->removed();
        m_view->setFrame(nullptr);
        m_view->release();
        m_view = nullptr;
    }
    QWidget::closeEvent(e);
}

Vst3Window::~Vst3Window() {
    if (m_view) {
        m_view->removed();
        m_view->setFrame(nullptr);
        m_view->release();
    }
}

// ---- VST3: generic editor -------------------------------------------------------------------------

Vst3GenericEditor::Vst3GenericEditor(audio::vst3::Plugin* plugin, QColor accent, QWidget* parent) : QWidget(parent), m_plugin(plugin) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    auto* filter = new QLineEdit(this);
    filter->setPlaceholderText(T("Find a parameter..."));
    filter->setClearButtonEnabled(true);
    root->addWidget(filter);
    auto* scroll = new QScrollArea(this);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* inner = new QWidget(scroll);
    auto* grid = new QGridLayout(inner);
    grid->setHorizontalSpacing(10);
    grid->setVerticalSpacing(4);
    int row = 0;
    for (const auto& p : plugin->params()) {
        if (p.hidden || p.readOnly) continue;
        auto* name = new QLabel(QString::fromStdString(p.title), inner);
        auto* slider = new QSlider(Qt::Horizontal, inner);
        const int steps = p.steps > 0 ? p.steps : 1000;
        slider->setRange(0, steps);
        QPalette pal = slider->palette();
        pal.setColor(QPalette::Highlight, accent);
        slider->setPalette(pal);
        auto* value = new QLabel(inner);
        value->setMinimumWidth(90);
        value->setFont(uiFont(11, true));
        grid->addWidget(name, row, 0);
        grid->addWidget(slider, row, 1);
        grid->addWidget(value, row, 2);
        const std::uint32_t id = p.id;
        connect(slider, &QSlider::valueChanged, this, [this, id, value, steps](int v) {
            const double n = static_cast<double>(v) / steps;
            value->setText(QString::fromStdString(m_plugin->paramText(id, n)));
            if (m_refreshing) return;
            m_plugin->editParam(id, n);
        });
        connect(slider, &QSlider::sliderReleased, this, &Vst3GenericEditor::edited);
        connect(slider, &QSlider::actionTriggered, this, [this](int action) {
            if (action != QAbstractSlider::SliderMove) QTimer::singleShot(0, this, &Vst3GenericEditor::edited); // keys, wheel, clicks
        });
        m_rows.push_back({id, slider, value});
        ++row;
    }
    grid->setRowStretch(row, 1);
    grid->setColumnStretch(1, 1);
    scroll->setWidget(inner);
    root->addWidget(scroll, 1);
    connect(filter, &QLineEdit::textChanged, this, [grid, inner](const QString& text) {
        for (int r = 0; r < grid->rowCount(); ++r) {
            auto* name = grid->itemAtPosition(r, 0) ? qobject_cast<QLabel*>(grid->itemAtPosition(r, 0)->widget()) : nullptr;
            if (!name) continue;
            const bool show = text.isEmpty() || name->text().contains(text, Qt::CaseInsensitive);
            for (int c = 0; c < 3; ++c) {
                if (auto* item = grid->itemAtPosition(r, c)) item->widget()->setVisible(show);
            }
        }
        (void)inner;
    });
    refresh();
}

void Vst3GenericEditor::refresh() {
    m_refreshing = true;
    for (auto& r : m_rows) {
        const double n = m_plugin->paramValue(r.id);
        r.slider->setValue(static_cast<int>(std::lround(n * r.slider->maximum())));
        r.value->setText(QString::fromStdString(m_plugin->paramText(r.id, n)));
    }
    m_refreshing = false;
}

Vst3Panel::Vst3Panel(const core::EffectSlot& slot, audio::vst3::Plugin* plugin, const QString& error, QWidget* parent) : QWidget(parent) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(10);
    const QColor accent = effectColor(slot.kind);
    if (!plugin) {
        auto* card = new Card(this);
        auto* box = new QVBoxLayout(card);
        box->setContentsMargins(16, 14, 16, 14);
        auto* title = new QLabel(T("This plugin could not be loaded."), card);
        title->setFont(uiFont(13, true));
        box->addWidget(title);
        std::string path, cid;
        audio::vst3::parseKind(slot.kind, path, cid);
        auto* detail = new QLabel(error + "\n" + QString::fromStdString(path), card);
        detail->setWordWrap(true);
        detail->setTextInteractionFlags(Qt::TextSelectableByMouse);
        box->addWidget(detail);
        auto* note = new QLabel(T("The layer plays without it; its settings stay in the project for when the plugin is back."), card);
        note->setWordWrap(true);
        QPalette pal = note->palette();
        pal.setColor(QPalette::WindowText, look().dim);
        note->setPalette(pal);
        box->addWidget(note);
        root->addWidget(card);
        root->addStretch(1);
        return;
    }
    auto* top = new QHBoxLayout();
    auto* open = new QPushButton(T("Open Plugin Window"), this);
    open->setObjectName("primary");
    open->setCursor(Qt::PointingHandCursor);
    open->setFixedHeight(30);
    open->setMinimumWidth(open->fontMetrics().horizontalAdvance(open->text()) + 36);
#if !defined(__APPLE__) && !defined(_WIN32)
    open->setEnabled(false);
    open->setToolTip(T("Plugin windows are not available on this system yet; use the values below."));
#endif
    top->addWidget(open);
    top->addStretch(1);
    root->addLayout(top);
    connect(open, &QPushButton::clicked, this, &Vst3Panel::openWindowRequested);
    m_generic = new Vst3GenericEditor(plugin, accent, this);
    root->addWidget(m_generic, 1);
    connect(m_generic, &Vst3GenericEditor::edited, this, &Vst3Panel::edited);
}

void Vst3Panel::refresh() {
    if (m_generic) m_generic->refresh();
}

} // namespace utau::ui::fx
