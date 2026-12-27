// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/fx/EffectsWindow.hpp"

#include "audio/fx/Vst3Host.hpp"
#include "ui/app/AppStyle.hpp"
#include "ui/app/PhoneSupport.hpp"
#include "ui/app/Translator.hpp"
#include "ui/widgets/PhoneMenu.hpp"
#include "ui/fx/EffectEditor.hpp"
#include "ui/fx/EffectWidgets.hpp"
#include "ui/fx/Vst3Catalog.hpp"

#include <QApplication>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QListWidget>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <map>

namespace utau::ui::fx {

namespace {

constexpr int kRowHeight = 58;
constexpr int kIndexRole = Qt::UserRole + 1;
constexpr int kKindRole = Qt::UserRole + 2;
constexpr int kBypassRole = Qt::UserRole + 3;
constexpr int kSubtitleRole = Qt::UserRole + 4;
constexpr int kMissingRole = Qt::UserRole + 5;

QRectF powerRect(const QRect& r) { return QRectF(r.left() + 16, r.center().y() - 11, 22, 22); }
QRectF removeRect(const QRect& r) { return QRectF(r.right() - 30, r.center().y() - 10, 20, 20); }

/// One effect of the chain as a card: a stripe in its colour, a power button, name and kind.
class SlotDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    std::function<void(int)> onPower, onRemove;
    int hoverRow = -1;

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return {200, kRowHeight}; }

    void paint(QPainter* p, const QStyleOptionViewItem& opt, const QModelIndex& index) const override {
        const Look& l = look();
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const QRectF card = QRectF(opt.rect).adjusted(6, 3, -6, -3);
        const bool selected = opt.state & QStyle::State_Selected;
        const bool hover = opt.state & QStyle::State_MouseOver;
        const bool bypass = index.data(kBypassRole).toBool();
        const bool missing = index.data(kMissingRole).toBool();
        const QColor accent = effectColor(index.data(kKindRole).toString().toStdString());

        QColor fill = l.ink;
        fill.setAlpha(selected ? (l.dark ? 30 : 22) : (hover ? (l.dark ? 18 : 14) : (l.dark ? 9 : 7)));
        QColor edge = selected ? accent : l.ink;
        edge.setAlpha(selected ? 200 : (l.dark ? 26 : 22));
        p->setPen(QPen(edge, selected ? 1.4 : 1.0));
        p->setBrush(fill);
        p->drawRoundedRect(card, 10, 10);

        // The stripe: the effect's colour, faded when it is off.
        QPainterPath stripe;
        stripe.addRoundedRect(QRectF(card.left() + 1, card.top() + 1, 5, card.height() - 2), 2.5, 2.5);
        QColor sc = accent;
        if (bypass || missing) sc.setAlpha(70);
        p->fillPath(stripe, sc);

        // Power.
        const QRectF pw = powerRect(opt.rect);
        const QColor on = bypass ? QColor(l.dim) : accent;
        p->setPen(QPen(on, 1.8, Qt::SolidLine, Qt::RoundCap));
        p->setBrush(Qt::NoBrush);
        const QRectF ring = pw.adjusted(5, 5, -5, -5);
        p->drawArc(ring, (90 + 40) * 16, (360 - 80) * 16);
        p->drawLine(QPointF(ring.center().x(), ring.top() - 1.5), QPointF(ring.center().x(), ring.center().y()));
        if (!bypass) {
            QColor glow = accent;
            glow.setAlpha(46);
            p->setPen(Qt::NoPen);
            p->setBrush(glow);
            p->drawEllipse(pw);
        }

        // Name and kind, one above the other.
        const double textLeft = pw.right() + 10;
        const double textWidth = card.right() - textLeft - 34;
        p->setFont(uiFont(12.5, true));
        p->setPen(bypass ? l.dim : l.ink);
        p->drawText(QRectF(textLeft, card.top() + 9, textWidth, 18), Qt::AlignLeft | Qt::AlignVCenter,
                    QFontMetrics(p->font()).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight, static_cast<int>(textWidth)));
        p->setFont(uiFont(10.5));
        p->setPen(missing ? QColor(0xE0, 0x6A, 0x5A) : l.dim);
        const QString sub = missing ? T("Not found") : (bypass ? T("Off") + " · " : QString()) + index.data(kSubtitleRole).toString();
        p->drawText(QRectF(textLeft, card.top() + 28, textWidth, 15), Qt::AlignLeft | Qt::AlignVCenter,
                    QFontMetrics(p->font()).elidedText(sub, Qt::ElideRight, static_cast<int>(textWidth)));

        // Remove, on hover.
        if (hover || selected || phoneUi()) {
            const QRectF x = removeRect(opt.rect);
            p->setPen(QPen(l.dim, 1.5, Qt::SolidLine, Qt::RoundCap));
            p->drawLine(x.center() + QPointF(-4, -4), x.center() + QPointF(4, 4));
            p->drawLine(x.center() + QPointF(-4, 4), x.center() + QPointF(4, -4));
        }
        p->restore();
    }

    bool editorEvent(QEvent* e, QAbstractItemModel*, const QStyleOptionViewItem& opt, const QModelIndex& index) override {
        if (e->type() != QEvent::MouseButtonRelease) return false;
        const auto* me = static_cast<QMouseEvent*>(e);
        if (me->button() != Qt::LeftButton) return false;
        const int reach = phoneUi() ? 11 : 3;
        if (powerRect(opt.rect).adjusted(-reach - 1, -reach - 1, reach + 1, reach + 1).contains(me->position()) && onPower) {
            onPower(index.row());
            return true;
        }
        if (removeRect(opt.rect).adjusted(-reach, -reach, reach, reach).contains(me->position()) && onRemove) {
            onRemove(index.row());
            return true;
        }
        return false;
    }
};

QLabel* dimLabel(const QString& text, QWidget* parent, double px = 11.0) {
    auto* label = new QLabel(text, parent);
    label->setFont(uiFont(px));
    QPalette pal = label->palette();
    pal.setColor(QPalette::WindowText, look().dim);
    label->setPalette(pal);
    return label;
}

} // namespace

EffectsWindow::EffectsWindow(QWidget* parent) : QWidget(parent, Qt::Window) {
    setWindowTitle(T("Effects"));
    resize(1140, 600);
    if (!phoneUi()) setMinimumSize(760, 420);
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 12);
    root->setSpacing(12);
    if (phoneUi()) root->setSizeConstraint(QLayout::SetNoConstraint); // the screen decides the size

    // Header: the layer, and the way to add an effect.
    auto* header = new QHBoxLayout();
    m_title = new QLabel(this);
    m_title->setFont(uiFont(17, true));
    header->addWidget(m_title);
    header->addStretch(1);
    m_add = new QPushButton(T("Add Effect"), this);
    m_add->setObjectName("primary");
    m_add->setCursor(Qt::PointingHandCursor);
    m_add->setFixedHeight(30);
    m_add->setMinimumWidth(m_add->fontMetrics().horizontalAdvance(m_add->text()) + 36);
    header->addWidget(m_add);
    if (phoneUi()) { // a long name is cut, and does not push the button out
        m_title->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        header->setStretch(0, 1);
        header->setStretch(1, 0);
        m_add->setFixedHeight(40);
    }
    root->addLayout(header);
    connect(m_add, &QPushButton::clicked, this, &EffectsWindow::buildAddMenu);

    auto* body = new QHBoxLayout();
    m_body = body;
    body->setSpacing(14);
    // The chain.
    auto* left = new QVBoxLayout();
    left->setSpacing(6);
    m_chainLabel = dimLabel(T("Signal chain, top to bottom"), this, 10.5);
    left->addWidget(m_chainLabel);
    m_list = new QListWidget(this);
    m_list->setFixedWidth(260);
    m_list->setFrameShape(QFrame::NoFrame);
    m_list->setDragDropMode(QAbstractItemView::InternalMove);
    m_list->setDefaultDropAction(Qt::MoveAction);
    m_list->setSelectionMode(QAbstractItemView::SingleSelection);
    m_list->setMouseTracking(true);
    m_list->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    m_list->viewport()->setAttribute(Qt::WA_Hover);
    m_list->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    m_list->setStyleSheet(
        "QListWidget { background: transparent; } QListWidget::item { border: none; }"
        "QScrollBar:vertical { background: transparent; width: 8px; margin: 2px; }"
        "QScrollBar::handle:vertical { background: rgba(128,128,128,90); border-radius: 3px; min-height: 30px; }"
        "QScrollBar::handle:vertical:hover { background: rgba(128,128,128,150); }"
        "QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }"
        "QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }");
    auto* delegate = new SlotDelegate(m_list);
    delegate->onPower = [this](int row) { toggleBypass(row); };
    delegate->onRemove = [this](int row) { removeSlot(row); };
    m_list->setItemDelegate(delegate);
    left->addWidget(m_list, 1);
    body->addLayout(left);
    connect(m_list, &QListWidget::currentRowChanged, this, [this](int row) {
        if (row != m_selected) selectSlot(row);
    });
    connect(m_list->model(), &QAbstractItemModel::rowsMoved, this, [this]() {
        // The cards were dragged: read the new order from them.
        std::vector<core::EffectSlot> order;
        int newSelected = -1;
        for (int i = 0; i < m_list->count(); ++i) {
            const int was = m_list->item(i)->data(kIndexRole).toInt();
            if (was < 0 || was >= static_cast<int>(m_slots.size())) return;
            order.push_back(m_slots[static_cast<size_t>(was)]);
            if (was == m_selected) newSelected = i;
        }
        if (order == m_slots) return;
        m_slots = order;
        m_selected = newSelected;
        emit slotsChanged(m_track, m_slots, true);
    });

    // The selected effect.
    auto* right = new QVBoxLayout();
    right->setSpacing(4);
    m_editorTitle = new QLabel(this);
    m_editorTitle->setFont(uiFont(15, true));
    m_editorSubtitle = dimLabel({}, this);
    m_editorSubtitle->setWordWrap(true);
    right->addWidget(m_editorTitle);
    right->addWidget(m_editorSubtitle);
    right->addSpacing(6);
    m_editors = new QStackedWidget(this);
    m_empty = new QWidget(m_editors);
    {
        auto* box = new QVBoxLayout(m_empty);
        box->addStretch(1);
        auto* big = new QLabel(T("No effects on this layer yet"), m_empty);
        big->setFont(uiFont(15, true));
        big->setAlignment(Qt::AlignCenter);
        big->setWordWrap(phoneUi());
        box->addWidget(big);
        auto* small = dimLabel(phoneUi() ? T("Add a reverb, an EQ or a compressor. Effects run in order, on this layer's voice only.")
                                         : T("Add a reverb, an EQ or a compressor, or a VST3 plugin from your folders. Effects run in order, on this layer's voice only."), m_empty);
        small->setAlignment(Qt::AlignCenter);
        small->setWordWrap(true);
        box->addWidget(small);
        box->addStretch(2);
    }
    m_editors->addWidget(m_empty);
    right->addWidget(m_editors, 1);
    body->addLayout(right, 1);
    root->addLayout(body, 1);

    // Footer: the plugin scan.
    auto* footer = new QHBoxLayout();
    m_scan = dimLabel({}, this, 10.5);
    footer->addWidget(m_scan, 1);
    auto* folders = new QPushButton(T("VST3 Folders..."), this);
    folders->setFlat(true);
    folders->setCursor(Qt::PointingHandCursor);
    footer->addWidget(folders);
    root->addLayout(footer);
    connect(folders, &QPushButton::clicked, this, &EffectsWindow::foldersRequested);
    if (phoneUi()) { // no VST3 plugins there
        m_scan->hide();
        folders->hide();
    }

    auto& catalog = Vst3Catalog::instance();
    connect(&catalog, &Vst3Catalog::progress, this, [this](int, int, const QString&) { updateScanStatus(); });
    connect(&catalog, &Vst3Catalog::changed, this, [this]() {
        updateScanStatus();
        rebuildList(); // a plugin that was missing may be there now
    });
    updateScanStatus();
}

EffectsWindow::~EffectsWindow() { closePluginWindows(); }

void EffectsWindow::closePluginWindows() {
    for (auto& w : m_pluginWindows) {
        if (w) w->close();
    }
    m_pluginWindows.clear();
}

void EffectsWindow::showTrack(int trackIndex, const core::Track& track, std::shared_ptr<audio::fx::EffectChain> chain,
                              const std::vector<QString>& errors) {
    const bool sameTrack = trackIndex == m_track;
    if (!sameTrack || chain != m_chain) closePluginWindows();
    m_track = trackIndex;
    m_trackName = QString::fromStdString(track.name);
    m_trackColor = QColor(QString::fromStdString(track.color));
    m_slots = track.effects;
    m_errors = errors;
    m_chain = std::move(chain);
    m_title->setText(T("Effects") + "  ·  " + m_trackName);
    setWindowTitle(T("Effects") + " — " + m_trackName);
    const int keep = sameTrack ? std::min(m_selected, static_cast<int>(m_slots.size()) - 1) : (m_slots.empty() ? -1 : 0);
    m_selected = -2; // forces the editor to be made again
    rebuildList();
    selectSlot(keep);
}

QString EffectsWindow::slotTitle(const core::EffectSlot& slot) const {
    if (!slot.name.empty()) return QString::fromStdString(slot.name);
    if (const auto* b = audio::fx::findBuiltin(slot.kind)) return T(b->name.c_str());
    return QString::fromStdString(slot.kind);
}

QString EffectsWindow::slotSubtitle(const core::EffectSlot& slot) const {
    if (const auto* b = audio::fx::findBuiltin(slot.kind)) {
        return slot.name.empty() || slot.name == b->name ? T("Built-in") : T(b->name.c_str());
    }
    if (const auto* p = Vst3Catalog::instance().find(slot.kind)) return "VST3 · " + QString::fromStdString(p->vendor);
    return QStringLiteral("VST3");
}

void EffectsWindow::rebuildList() {
    const QSignalBlocker block(m_list);
    m_list->clear();
    for (size_t i = 0; i < m_slots.size(); ++i) {
        const auto& s = m_slots[i];
        auto* item = new QListWidgetItem(slotTitle(s), m_list);
        item->setData(kIndexRole, static_cast<int>(i));
        item->setData(kKindRole, QString::fromStdString(s.kind));
        item->setData(kBypassRole, s.bypass);
        item->setData(kSubtitleRole, slotSubtitle(s));
        const bool missing = m_chain && i < m_chain->size() && !m_chain->effect(i);
        item->setData(kMissingRole, missing);
        item->setToolTip(missing && i < m_errors.size() ? m_errors[i] : QString());
        item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled);
    }
    if (m_selected >= 0 && m_selected < m_list->count()) m_list->setCurrentRow(m_selected);
    fitPhone();
}

void EffectsWindow::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    fitPhone();
}

void EffectsWindow::fitPhone() {
    if (!phoneUi()) return;
    const bool tall = width() < 640;
    const int count = m_list->count();
    m_body->setDirection(tall ? QBoxLayout::TopToBottom : QBoxLayout::LeftToRight);
    m_list->setVisible(count > 0);
    m_chainLabel->setVisible(count > 0);
    if (tall) {
        m_list->setMinimumWidth(0);
        m_list->setMaximumWidth(QWIDGETSIZE_MAX);
        m_list->setFixedHeight(std::min(count, 3) * kRowHeight + (count > 3 ? kRowHeight / 2 : 2)); // half a card: there are more
    } else {
        m_list->setFixedWidth(260);
        m_list->setMinimumHeight(0);
        m_list->setMaximumHeight(QWIDGETSIZE_MAX);
    }
}

void EffectsWindow::selectSlot(int index) {
    if (index == m_selected && m_editor) return;
    m_selected = index;
    if (m_editor) {
        m_editor->hide(); // its meters stop reading the effect, which may already be gone
        m_editors->removeWidget(m_editor);
        m_editor->deleteLater();
        m_editor = nullptr;
    }
    {
        const QSignalBlocker block(m_list);
        m_list->setCurrentRow(index);
    }
    if (index < 0 || index >= static_cast<int>(m_slots.size())) {
        m_editorTitle->setText(m_slots.empty() ? QString() : T("Choose an effect"));
        m_editorSubtitle->clear();
        m_editors->setCurrentWidget(m_empty);
        return;
    }
    const auto& slot = m_slots[static_cast<size_t>(index)];
    audio::fx::Effect* live = m_chain && static_cast<size_t>(index) < m_chain->size() ? m_chain->effect(static_cast<size_t>(index)) : nullptr;
    m_editorTitle->setText(slotTitle(slot));
    auto* scroll = new QScrollArea(m_editors);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setStyleSheet("QScrollArea { background: transparent; } QScrollArea > QWidget > QWidget { background: transparent; }");
    const int slotIndex = index;
    if (const auto* b = audio::fx::findBuiltin(slot.kind)) {
        m_editorSubtitle->setText(T(b->description.c_str()));
        auto* editor = new BuiltinEditor(slot, live, scroll);
        connect(editor, &BuiltinEditor::paramChanged, this, [this, slotIndex](const QString& id, double v) {
            if (slotIndex < static_cast<int>(m_slots.size())) m_slots[static_cast<size_t>(slotIndex)].setParam(id.toStdString(), v);
            emit paramChanged(m_track, slotIndex, id, v);
        });
        connect(editor, &BuiltinEditor::editFinished, this, [this]() { emit editFinished(m_track); });
        scroll->setWidget(editor);
    } else {
        const auto* info = Vst3Catalog::instance().find(slot.kind);
        m_editorSubtitle->setText(info ? QString::fromStdString(info->vendor + (info->version.empty() ? "" : " · " + info->version) +
                                                                (info->subCategories.empty() ? "" : " · " + info->subCategories))
                                       : QString("VST3"));
        auto* plugin = dynamic_cast<audio::vst3::Plugin*>(live);
        const QString error = static_cast<size_t>(index) < m_errors.size() ? m_errors[static_cast<size_t>(index)] : QString();
        auto* panel = new Vst3Panel(slot, plugin, error.isEmpty() ? T("The plugin is not installed, or failed to start.") : error, scroll);
        connect(panel, &Vst3Panel::openWindowRequested, this, [this, slotIndex]() { openPluginWindow(slotIndex); });
        connect(panel, &Vst3Panel::edited, this, [this, slotIndex]() { emit pluginEdited(m_track, slotIndex); });
        if (plugin) {
            // Its own window changes values too: the generic list follows, and the project keeps them.
            QPointer<Vst3Panel> guard(panel);
            plugin->onEdited = [this, guard, slotIndex]() {
                if (guard) guard->refresh();
                emit pluginEdited(m_track, slotIndex);
            };
        }
        scroll->setWidget(panel);
    }
    m_editor = scroll;
    m_editors->addWidget(scroll);
    m_editors->setCurrentWidget(scroll);
}

void EffectsWindow::buildAddMenu() {
    QMenu menu(this);
    auto* builtins = menu.addSection(T("Built-in"));
    (void)builtins;
    for (const auto& b : audio::fx::builtinEffects()) {
        QAction* a = menu.addAction(T(b.name.c_str()));
        a->setToolTip(T(b.description.c_str()));
        // A dot in the effect's colour.
        QPixmap dot(12, 12);
        dot.fill(Qt::transparent);
        {
            QPainter p(&dot);
            p.setRenderHint(QPainter::Antialiasing);
            p.setPen(Qt::NoPen);
            p.setBrush(effectColor(b.kind));
            p.drawEllipse(QRectF(1, 1, 10, 10));
        }
        a->setIcon(QIcon(dot));
        const std::string kind = b.kind;
        connect(a, &QAction::triggered, this, [this, kind]() {
            core::EffectSlot s;
            s.kind = kind;
            addEffect(s);
        });
    }
    const auto open = [&]() { execMenu(menu, m_add->mapToGlobal(QPoint(0, m_add->height() + 2)), this, T("Add Effect")); };
    if (phoneUi()) return void(open()); // there are no VST3 plugins for a phone
    menu.addSection(T("VST3"));
    auto& catalog = Vst3Catalog::instance();
    const auto plugins = catalog.plugins();
    if (plugins.isEmpty()) {
        QAction* none = menu.addAction(catalog.scanning() ? T("Looking for plugins...") : T("No VST3 effects found"));
        none->setEnabled(false);
    } else {
        // By vendor; a vendor with a single plugin stays at the top level.
        std::map<QString, std::vector<audio::vst3::PluginInfo>> byVendor;
        for (const auto& p : plugins) byVendor[QString::fromStdString(p.vendor.empty() ? "Other" : p.vendor)].push_back(p);
        for (const auto& [vendor, list] : byVendor) {
            QMenu* target = &menu;
            if (list.size() > 1) target = menu.addMenu(QString(vendor).replace('&', "&&"));
            for (const auto& p : list) {
                QAction* a = target->addAction(QString::fromStdString(list.size() > 1 ? p.name : p.name + "  (" + p.vendor + ")").replace('&', "&&"));
                a->setToolTip(QString::fromStdString(p.subCategories + "\n" + p.path));
                connect(a, &QAction::triggered, this, [this, p]() {
                    core::EffectSlot s;
                    s.kind = audio::vst3::kindOf(p);
                    s.name = p.name;
                    addEffect(s);
                });
            }
        }
    }
    menu.addSeparator();
    menu.addAction(T("Look for New Plugins"), this, []() { Vst3Catalog::instance().refresh(false); })->setEnabled(!catalog.scanning());
    menu.addAction(T("Scan All Plugins Again"), this, []() { Vst3Catalog::instance().refresh(true); })->setEnabled(!catalog.scanning());
    menu.addAction(T("VST3 Folders..."), this, &EffectsWindow::foldersRequested);
    const auto failures = catalog.failures();
    if (!failures.isEmpty()) {
        QMenu* failed = menu.addMenu(T("Could Not Open (%1)").arg(failures.size()));
        for (auto it = failures.begin(); it != failures.end(); ++it) {
            QAction* a = failed->addAction(QFileInfo(it.key()).completeBaseName().replace('&', "&&") + " — " + it.value());
            a->setEnabled(false);
        }
    }
    open();
}

void EffectsWindow::addEffect(const core::EffectSlot& slot) {
    if (m_track < 0) return;
    // After the selected one, or at the end.
    const int at = m_selected >= 0 ? m_selected + 1 : static_cast<int>(m_slots.size());
    m_slots.insert(m_slots.begin() + at, slot);
    m_selected = at;
    emit slotsChanged(m_track, m_slots, true);
}

void EffectsWindow::removeSlot(int index) {
    if (index < 0 || index >= static_cast<int>(m_slots.size())) return;
    m_slots.erase(m_slots.begin() + index);
    m_selected = std::min(index, static_cast<int>(m_slots.size()) - 1);
    emit slotsChanged(m_track, m_slots, true);
}

void EffectsWindow::toggleBypass(int index) {
    if (index < 0 || index >= static_cast<int>(m_slots.size())) return;
    m_slots[static_cast<size_t>(index)].bypass = !m_slots[static_cast<size_t>(index)].bypass;
    if (auto* item = m_list->item(index)) item->setData(kBypassRole, m_slots[static_cast<size_t>(index)].bypass);
    emit slotsChanged(m_track, m_slots, false);
}

void EffectsWindow::openPluginWindow(int index) {
    if (!m_chain || index < 0 || static_cast<size_t>(index) >= m_chain->size()) return;
    auto* plugin = dynamic_cast<audio::vst3::Plugin*>(m_chain->effect(static_cast<size_t>(index)));
    if (!plugin) return;
    for (auto& w : m_pluginWindows) {
        if (w && w->plugin() == plugin) {
            w->raise();
            w->activateWindow();
            return;
        }
    }
    auto* w = Vst3Window::open(plugin, slotTitle(m_slots[static_cast<size_t>(index)]) + " — " + m_trackName, this);
    if (w) m_pluginWindows.emplace_back(w);
    else m_editorSubtitle->setText(T("This plugin has no window of its own here; use the values below."));
}

void EffectsWindow::updateScanStatus() {
    auto& catalog = Vst3Catalog::instance();
    const int count = static_cast<int>(catalog.plugins().size());
    if (catalog.scanning()) m_scan->setText(T("Looking for VST3 plugins..."));
    else m_scan->setText(count == 0 ? T("No VST3 effects in the registered folders.") : T("%1 VST3 effects available.").arg(count));
    m_scan->setToolTip(catalog.folders().join('\n'));
}

} // namespace utau::ui::fx
