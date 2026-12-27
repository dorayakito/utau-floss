// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/app/AppStyle.hpp"

#include <QFontDatabase>
#include "core/tools/ColorTheme.hpp"
#include "ui/app/PhoneSupport.hpp"

#include <QAbstractSpinBox>
#include <QApplication>
#include <QPalette>
#include <QProxyStyle>
#include <QStyleHints>
#include <QStyleOption>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <utility>

#include <QPainter>
#include <QPainterPath>
#include <QPixmapCache>

namespace utau::ui {

QPixmap bankPicture(const QString& path, int size, double devicePixelRatio) {
    if (path.isEmpty()) return {};
    const int px = static_cast<int>(size * devicePixelRatio);
    const QString key = QStringLiteral("bank:%1:%2").arg(path).arg(px);
    QPixmap out;
    if (QPixmapCache::find(key, &out)) return out;
    QPixmap source;
    if (!source.load(path)) return {};
    const QPixmap scaled = source.scaled(px, px, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    out = QPixmap(px, px);
    out.fill(Qt::transparent);
    {
        QPainter p(&out);
        p.setRenderHint(QPainter::Antialiasing, true);
        QPainterPath clip;
        clip.addRoundedRect(QRectF(0, 0, px, px), px * 0.16, px * 0.16);
        p.setClipPath(clip);
        p.drawPixmap(-(scaled.width() - px) / 2, -(scaled.height() - px) / 2, scaled);
    }
    out.setDevicePixelRatio(devicePixelRatio);
    QPixmapCache::insert(key, out);
    return out;
}


namespace {

constexpr const char* kStyleSheet = R"(
QMenuBar { background: @window; color: @ink; padding: 0 4px; spacing: 0; border: none; }
QMenuBar::item { background: transparent; padding: 0 10px; }
QMenuBar::item:selected { background: @tint; }
QPushButton { background: @control; color: @ink; border: 1px solid @border; border-radius: 8px; padding: 4px 9px; }
QPushButton:hover { background: @hover; }
QPushButton:pressed { background: @tint; }
QPushButton:disabled { color: @offInk; border-color: @offBorder; }
QPushButton:default { border-color: @accent; }
QPushButton::menu-indicator { image: none; width: 0; }
QPushButton#tool { padding: 0; }
QScrollArea#thinHorizontalScroll, QScrollArea#thinVerticalScroll { background: transparent; }
QScrollArea#thinHorizontalScroll QScrollBar:horizontal { height: 6px; background: transparent; margin: 0; }
QScrollArea#thinHorizontalScroll QScrollBar::handle:horizontal { background: rgba(128,128,128,110); border-radius: 3px; min-width: 40px; }
QScrollArea#thinHorizontalScroll QScrollBar::add-line:horizontal, QScrollArea#thinHorizontalScroll QScrollBar::sub-line:horizontal { width: 0; height: 0; }
QScrollArea#thinHorizontalScroll QScrollBar::add-page:horizontal, QScrollArea#thinHorizontalScroll QScrollBar::sub-page:horizontal { background: transparent; }
QScrollArea#thinVerticalScroll QScrollBar:vertical { width: 6px; background: transparent; margin: 0; }
QScrollArea#thinVerticalScroll QScrollBar::handle:vertical { background: rgba(128,128,128,110); border-radius: 3px; min-height: 40px; }
QScrollArea#thinVerticalScroll QScrollBar::add-line:vertical, QScrollArea#thinVerticalScroll QScrollBar::sub-line:vertical { width: 0; height: 0; }
QScrollArea#thinVerticalScroll QScrollBar::add-page:vertical, QScrollArea#thinVerticalScroll QScrollBar::sub-page:vertical { background: transparent; }
QSplitter#sideSplitter::handle { background: transparent; }
QPushButton#toggle { padding: 0; }
QPushButton#toggle:checked { background: @tint; color: @onTint; border-color: @accent; font-weight: 600; }
QPushButton#primary { background: @accent; color: @onAccent; border-color: @accent; font-weight: 600; padding: 0; }
QPushButton#primary:hover { background: @accentHover; }
QPushButton#primary:disabled { background: @accentOff; border-color: @accentOff; }
QPushButton#segmentLeft, QPushButton#segmentRight { background: @segment; padding: 0; }
QPushButton#segmentLeft { border-top-right-radius: 0; border-bottom-right-radius: 0; }
QPushButton#segmentRight { border-top-left-radius: 0; border-bottom-left-radius: 0; }
QPushButton#segmentLeft:checked, QPushButton#segmentRight:checked { background: @tint; color: @onTint; border-color: @accent; font-weight: 600; }
QFrame#modeStrip { background: @control; border: 1px solid @border; border-radius: 8px; }
QPushButton#segment { background: transparent; border: none; border-radius: 8px; padding: 0; }
QPushButton#segment:checked { background: @accent; color: @onAccent; font-weight: 600; }
QLineEdit#search { background: @field; border: 1px solid @border; border-radius: 8px; padding: 0 52px 0 26px; }
QDoubleSpinBox#tempo { background: @field; border: 1px solid @border; border-radius: 6px; padding-left: 6px; }
QStatusBar { background: @status; color: @ink; border-top: 1px solid @edge; }
QStatusBar::item { border: none; }
QSplitter::handle { background: @edge; }
QLabel#dim { color: @dim; }
QLabel#toolbarText { color: @toolbarInk; }
QWidget#separator { background: @edge; }
QMenu { background: @field; color: @ink; border: 1px solid @border; padding: 4px 0; }
QMenu::item { padding: 5px 26px 5px 24px; }
QMenu::item:selected { background: @accent; color: @onAccent; }
QMenu::item:disabled { color: @offInk; background: transparent; }
QMenu::separator { height: 1px; background: @line; margin: 4px 8px; }
QToolTip { background: @field; color: @ink; border: 1px solid @edge; }
)";

QColor toQColor(std::uint32_t rgb) { return QColor((rgb >> 16) & 0xFF, (rgb >> 8) & 0xFF, rgb & 0xFF); }
std::uint32_t toRgb(const QColor& c) { return c.rgb() & 0xFFFFFF; }
QColor mix(const QColor& a, const QColor& b, double t) { return toQColor(core::blend(toRgb(a), toRgb(b), t)); }
QColor readable(const QColor& c, const QColor& back, double ratio) { return toQColor(core::readableOn(toRgb(c), toRgb(back), ratio)); }

Look lookOf(const core::ColorTheme& theme) {
    const auto c = [&](const char* key) { return toQColor(theme.color(key)); };
    Look l;
    l.window = c("UTAURT_WINDOW");
    l.toolbar = c("UTAURT_TOOLBAR");
    l.panel = c("UTAURT_PANEL");
    l.control = c("UTAURT_CONTROL");
    l.field = c("UTAURT_FIELD");
    l.ink = c("UTAURT_TEXT");
    l.dim = c("UTAURT_DIM_TEXT");
    l.accent = c("UTAURT_ACCENT");
    l.dark = core::contrastRatio(toRgb(l.window), 0xFFFFFF) > core::contrastRatio(toRgb(l.window), 0x000000);
    l.toolbarInk = readable(l.dim, l.toolbar, 4.5);
    l.onAccent = core::contrastRatio(toRgb(l.accent), 0xFFFFFF) >= 4.0 ? QColor(Qt::white) : readable(QColor(0x16, 0x1A, 0x20), l.accent, 4.5);
    l.tint = mix(l.control, l.accent, l.dark ? 0.28 : 0.14);
    l.onTint = readable(l.accent, l.tint, 4.5);
    l.hover = mix(l.control, l.tint, 0.4);
    l.border = mix(l.dim, l.window, 0.42);
    l.edge = mix(l.dim, l.window, 0.35);
    // The dark look of the mockups: a 1 px control border and a quieter panel edge.
    if (l.dark) {
        l.border = QColor(0x5B, 0x62, 0x6E);
        l.edge = QColor(0x3A, 0x3F, 0x48);
    }
    l.line = mix(l.dim, l.window, 0.75);
    l.left = readable(c("UTAURT_WAVE_SEL"), l.field, 3.0);
    l.right = readable(c("UTAURT_LANE_VALUE"), l.field, 3.0);
    // The surface of what is on or selected in the light theme, from the component guide. The border
    // keeps its soft tone: the guide's darker line made the controls look harsh.
    if (!l.dark) {
        l.tint = QColor(0xDC, 0xE6, 0xFB);
        l.onTint = l.ink;
    }
    return l;
}

Look g_look;
bool g_systemDark = false;
bool g_ownScheme = false; ///< The theme set light or dark, so the application no longer tells the system's

void followSystem() {
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    if (g_ownScheme) QGuiApplication::styleHints()->unsetColorScheme();
#endif
    g_ownScheme = false;
}

/// Fusion, without lines under the shortcut letters of the menus (they still work with Alt).
class PlainStyle : public QProxyStyle {
public:
    PlainStyle() : QProxyStyle(QStringLiteral("Fusion")) {}
    int styleHint(StyleHint hint, const QStyleOption* option, const QWidget* widget, QStyleHintReturn* data) const override {
        return hint == SH_UnderlineShortcut ? 0 : QProxyStyle::styleHint(hint, option, widget, data);
    }
    int pixelMetric(PixelMetric metric, const QStyleOption* option, const QWidget* widget) const override {
        const bool mark = metric == PM_IndicatorWidth || metric == PM_IndicatorHeight || metric == PM_ExclusiveIndicatorWidth ||
                          metric == PM_ExclusiveIndicatorHeight;
        return mark && phoneUi() ? 20 : QProxyStyle::pixelMetric(metric, option, widget);
    }
    /// On a phone the two keys of a number are side by side, each as wide as a finger.
    QRect subControlRect(ComplexControl control, const QStyleOptionComplex* option, SubControl part, const QWidget* widget) const override {
        if (!hasWideKeys(control, option)) return QProxyStyle::subControlRect(control, option, part, widget);
        const QRect all = option->rect;
        QRect r;
        if (part == SC_SpinBoxUp) r = QRect(all.right() - kKey, all.top() + 1, kKey, all.height() - 2);
        else if (part == SC_SpinBoxDown) r = QRect(all.right() - 2 * kKey, all.top() + 1, kKey, all.height() - 2);
        else if (part == SC_SpinBoxEditField) r = all.adjusted(3, 3, -2 * kKey - 4, -3);
        else return QProxyStyle::subControlRect(control, option, part, widget);
        return visualRect(option->direction, all, r);
    }
    void drawComplexControl(ComplexControl control, const QStyleOptionComplex* option, QPainter* p, const QWidget* widget) const override {
        if (!hasWideKeys(control, option)) return QProxyStyle::drawComplexControl(control, option, p, widget);
        const auto* box = static_cast<const QStyleOptionSpinBox*>(option);
        QStyleOptionSpinBox plain = *box;
        plain.buttonSymbols = QAbstractSpinBox::NoButtons;
        plain.subControls = SC_SpinBoxFrame | SC_SpinBoxEditField;
        QProxyStyle::drawComplexControl(control, &plain, p, widget);
        for (SubControl key : {SC_SpinBoxDown, SC_SpinBoxUp}) {
            const QRect r = subControlRect(control, option, key, widget);
            const bool up = key == SC_SpinBoxUp;
            const bool works = (option->state & State_Enabled) &&
                               (box->stepEnabled & (up ? QAbstractSpinBox::StepUpEnabled : QAbstractSpinBox::StepDownEnabled));
            if (works && (option->state & State_Sunken) && option->activeSubControls == key) p->fillRect(r, look().tint);
            p->fillRect(QRect(r.left(), r.top() + 6, 1, r.height() - 12), look().line);
            const QColor ink = works ? look().ink : look().border;
            const QPoint c = r.center();
            p->fillRect(QRect(c.x() - 6, c.y(), 13, 2), ink);
            if (up) p->fillRect(QRect(c.x() - 1, c.y() - 5, 2, 12), ink);
        }
    }

private:
    static constexpr int kKey = 44;
    /// Only where the number keeps its room.
    static bool hasWideKeys(ComplexControl control, const QStyleOptionComplex* option) {
        const auto* box = control == CC_SpinBox ? qstyleoption_cast<const QStyleOptionSpinBox*>(option) : nullptr;
        return box && phoneUi() && box->buttonSymbols != QAbstractSpinBox::NoButtons && box->rect.height() >= 36 &&
               box->rect.width() >= 2 * kKey + 60;
    }
};

} // namespace

QFont uiFont(double pixels, bool strong) {
    QFont f = QApplication::font();
    f.setPixelSize(std::max(1, static_cast<int>(std::lround(pixels))));
    f.setWeight(strong ? QFont::DemiBold : QFont::Normal);
    return f;
}

const Look& look() { return g_look; }

bool systemIsDark() {
    if (!g_ownScheme) {
#if QT_VERSION >= QT_VERSION_CHECK(6, 5, 0)
        g_systemDark = QGuiApplication::styleHints()->colorScheme() == Qt::ColorScheme::Dark;
#endif
    }
    return g_systemDark;
}

void applyLook(QApplication& app, const core::ColorTheme& theme, bool automatic) {
    systemIsDark(); // remembered before it is hidden
    g_look = lookOf(theme);
    const Look& l = g_look;
    if (automatic) followSystem();
#if QT_VERSION >= QT_VERSION_CHECK(6, 8, 0)
    else {
        g_ownScheme = true;
        app.styleHints()->setColorScheme(l.dark ? Qt::ColorScheme::Dark : Qt::ColorScheme::Light);
    }
#endif

    const QColor offInk = mix(l.dim, l.window, 0.5);
    QPalette pal(l.control, l.window);
    pal.setColor(QPalette::Base, l.field);
    pal.setColor(QPalette::AlternateBase, mix(l.field, l.panel, 0.5));
    pal.setColor(QPalette::ToolTipBase, l.field);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText, QPalette::ToolTipText}) pal.setColor(role, l.ink);
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText}) pal.setColor(QPalette::Disabled, role, offInk);
    pal.setColor(QPalette::PlaceholderText, l.dim);
    pal.setColor(QPalette::Highlight, l.accent);
    pal.setColor(QPalette::HighlightedText, l.onAccent);
    pal.setColor(QPalette::Link, l.onTint);
    app.setPalette(pal);

    // Longest names first: "@accent" is also the start of "@accentHover".
    const std::pair<const char*, QColor> colors[] = {
        {"@accentHover", l.accent.lighter(112)}, {"@accentOff", mix(l.accent, l.window, 0.62)}, {"@accent", l.accent},
        {"@onAccent", l.onAccent}, {"@onTint", l.onTint}, {"@tint", l.tint}, {"@toolbarInk", l.toolbarInk},
        {"@offInk", offInk}, {"@offBorder", mix(l.dim, l.window, 0.72)}, {"@segment", mix(l.control, l.panel, 0.5)},
        {"@status", mix(l.panel, l.ink, 0.055)}, {"@window", l.window}, {"@control", l.control}, {"@field", l.field},
        {"@border", l.border}, {"@hover", l.hover}, {"@edge", l.edge}, {"@line", l.line}, {"@ink", l.ink}, {"@dim", l.dim}};
    QString sheet = QString::fromLatin1(kStyleSheet);
    for (const auto& [name, color] : colors) sheet.replace(QLatin1String(name), color.name());
    if (app.styleSheet() != sheet) app.setStyleSheet(sheet);
}

void applyAppStyle(QApplication& app) {
    app.setStyle(new PlainStyle);

    QFont font;
    // Only the families this system has: asking for a missing one makes Qt read every font alias
    // first, some 60 ms at startup. The first one present is used, as before.
    QStringList families;
    for (const QString& family : {QStringLiteral("Inter"), QStringLiteral("Noto Sans JP"), QStringLiteral("Noto Sans CJK JP"),
                                  QStringLiteral("Hiragino Sans"), QStringLiteral("Segoe UI")}) {
        if (QFontDatabase::hasFamily(family)) families << family;
    }
    families << font.family();
    font.setFamilies(families);
    font.setPixelSize(12);
    app.setFont(font);
    for (const char* widget : {"QMenu", "QMenuBar", "QTabBar", "QStatusBar", "QLabel", "QPushButton", "QAbstractItemView", "QComboBox", "QLineEdit"}) {
        app.setFont(font, widget); // macOS gives some widgets a font of their own
    }
}

} // namespace utau::ui
