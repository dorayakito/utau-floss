// Copyright (c) 2026 VictorSviartkliff <victortakko@proton.me>
// SPDX-License-Identifier: GPL-3.0-or-later
#include "ui/showcase/ShowcaseScene.hpp"

#include <QFontMetricsF>
#include <QLinearGradient>
#include <QPaintDevice>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>
#include <QSettings>

#include <algorithm>
#include <cmath>
#include <numbers>

namespace utau::ui {

namespace {

constexpr double kPi = std::numbers::pi;

bool blackKey(int key) {
    const int k = ((key % 12) + 12) % 12;
    return k == 1 || k == 3 || k == 6 || k == 8 || k == 10;
}

QColor withAlpha(QColor c, double alpha) {
    c.setAlphaF(static_cast<float>(std::clamp(alpha, 0.0, 1.0)));
    return c;
}

QColor mix(const QColor& a, const QColor& b, double t) {
    return QColor::fromRgbF(static_cast<float>(a.redF() + (b.redF() - a.redF()) * t),
                            static_cast<float>(a.greenF() + (b.greenF() - a.greenF()) * t),
                            static_cast<float>(a.blueF() + (b.blueF() - a.blueF()) * t),
                            static_cast<float>(a.alphaF() + (b.alphaF() - a.alphaF()) * t));
}

double clamp01(double v) { return std::clamp(v, 0.0, 1.0); }

QFont boldFont(double pixelSize) {
    QFont f;
    f.setPixelSize(std::max(1, static_cast<int>(std::lround(pixelSize))));
    f.setBold(true);
    return f;
}

/// Shadow under the text, then the text.
void shadowedText(QPainter& p, const QPointF& at, const QString& text, const QColor& color, double unit) {
    p.setPen(withAlpha(Qt::black, 0.55 * color.alphaF()));
    p.drawText(at + QPointF(0, 3 * unit), text);
    p.setPen(color);
    p.drawText(at, text);
}

} // namespace

QSize ShowcaseStyle::frameSize() const {
    const int s = std::max(240, resolution) & ~1;
    const int l = (s * 16 / 9 + 1) & ~1;
    switch (aspect) {
    case Aspect::Vertical: return {s, l};
    case Aspect::Horizontal: return {l, s};
    case Aspect::Square: break;
    }
    return {s, s};
}

void ShowcaseStyle::save() const {
    QSettings qs;
    qs.beginGroup(QStringLiteral("showcase"));
    qs.setValue("aspect", static_cast<int>(aspect));
    qs.setValue("resolution", resolution);
    qs.setValue("fps", fps);
    qs.setValue("background", backgroundPath);
    qs.setValue("blur", blur);
    qs.setValue("dim", dim);
    qs.setValue("portrait", portrait);
    qs.setValue("portraitPath", portraitPath);
    qs.setValue("portraitSize", portraitSize);
    qs.setValue("portraitSide", static_cast<int>(portraitSide));
    qs.setValue("portraitReact", portraitReact);
    qs.setValue("roll", roll);
    qs.setValue("rollSeconds", rollSeconds);
    qs.setValue("lyrics", lyrics);
    qs.setValue("lyricSize", lyricSize);
    qs.setValue("visualizer", static_cast<int>(visualizer));
    qs.setValue("bars", bars);
    qs.setValue("particles", particles);
    qs.setValue("glow", glow);
    qs.setValue("progress", progress);
    qs.endGroup();
}

ShowcaseStyle ShowcaseStyle::load() {
    ShowcaseStyle s;
    QSettings qs;
    qs.beginGroup(QStringLiteral("showcase"));
    s.aspect = static_cast<Aspect>(std::clamp(qs.value("aspect", static_cast<int>(s.aspect)).toInt(), 0, 2));
    s.resolution = std::clamp(qs.value("resolution", s.resolution).toInt(), 360, 2160);
    s.fps = qs.value("fps", s.fps).toInt() == 60 ? 60 : 30;
    s.backgroundPath = qs.value("background", s.backgroundPath).toString();
    s.blur = std::clamp(qs.value("blur", s.blur).toInt(), 0, 100);
    s.dim = std::clamp(qs.value("dim", s.dim).toInt(), 0, 100);
    s.portrait = qs.value("portrait", s.portrait).toBool();
    s.portraitPath = qs.value("portraitPath", s.portraitPath).toString();
    s.portraitSize = std::clamp(qs.value("portraitSize", s.portraitSize).toInt(), 20, 150);
    s.portraitSide = static_cast<Side>(std::clamp(qs.value("portraitSide", static_cast<int>(s.portraitSide)).toInt(), 0, 2));
    s.portraitReact = qs.value("portraitReact", s.portraitReact).toBool();
    s.roll = qs.value("roll", s.roll).toBool();
    s.rollSeconds = std::clamp(qs.value("rollSeconds", s.rollSeconds).toDouble(), 2.0, 20.0);
    s.lyrics = qs.value("lyrics", s.lyrics).toBool();
    s.lyricSize = std::clamp(qs.value("lyricSize", s.lyricSize).toInt(), 50, 200);
    s.visualizer = static_cast<Visualizer>(std::clamp(qs.value("visualizer", static_cast<int>(s.visualizer)).toInt(), 0, 3));
    s.bars = std::clamp(qs.value("bars", s.bars).toInt(), 8, 128);
    s.particles = qs.value("particles", s.particles).toBool();
    s.glow = qs.value("glow", s.glow).toBool();
    s.progress = qs.value("progress", s.progress).toBool();
    qs.endGroup();
    return s;
}

ShowcaseScene::ShowcaseScene(std::shared_ptr<const ShowcaseSource> source) : m_src(std::move(source)) {
    // The rows of the piano roll: every key that is sung, two more on each side, at least 14 keys.
    int low = 127, high = 0;
    for (const auto& n : m_src->notes) {
        low = std::min(low, n.key);
        high = std::max(high, n.key);
    }
    if (low > high) {
        low = 60;
        high = 72;
    }
    low -= 2;
    high += 2;
    while (high - low + 1 < 14) {
        --low;
        if (high - low + 1 < 14) ++high;
    }
    m_lowKey = low;
    m_highKey = high;
    setStyle(m_style);
}

void ShowcaseScene::setStyle(const ShowcaseStyle& style) {
    const bool first = m_backgroundBlur < 0 && m_background.isNull() && m_portrait.isNull();
    const bool backgroundChanged = first || style.backgroundPath != m_style.backgroundPath;
    const bool portraitChanged = first || style.portraitPath != m_style.portraitPath;
    const bool phrasesChanged = first || style.aspect != m_style.aspect || style.lyricLayer != m_style.lyricLayer;
    m_style = style;
    if (backgroundChanged) {
        m_background = style.backgroundPath.isEmpty() ? QImage() : QImage(style.backgroundPath);
        m_backgroundScaled = QImage();
    }
    if (portraitChanged) {
        m_portrait = style.portraitPath.isEmpty() ? QImage() : QImage(style.portraitPath);
        if (m_portrait.isNull() && !m_src->layers.empty()) {
            const auto main = static_cast<size_t>(std::clamp(m_src->mainLayer, 0, static_cast<int>(m_src->layers.size()) - 1));
            m_portrait = m_src->layers[main].portrait;
        }
    }
    if (phrasesChanged) rebuildPhrases();
}

int ShowcaseScene::lyricLayer() const {
    const int count = static_cast<int>(m_src->layers.size());
    if (m_style.lyricLayer >= 0 && m_style.lyricLayer < count) return m_style.lyricLayer;
    return m_src->mainLayer;
}

void ShowcaseScene::rebuildPhrases() {
    std::vector<core::ShowcaseSyllable> syllables;
    const int layer = lyricLayer();
    for (const auto& n : m_src->notes) {
        if (n.layer != layer) continue;
        if (n.lyric.isEmpty()) {
            // A held note ("+", "-") lengthens the syllable before it.
            if (!syllables.empty() && n.start - syllables.back().end < 0.05) syllables.back().end = n.end;
            continue;
        }
        syllables.push_back({n.start, n.end, n.lyric.toStdString()});
    }
    const int maxChars = m_style.aspect == ShowcaseStyle::Aspect::Horizontal ? 30
                         : m_style.aspect == ShowcaseStyle::Aspect::Square  ? 20
                                                                            : 16;
    m_phrases = core::groupShowcasePhrases(syllables, 0.6, maxChars);
}

QColor ShowcaseScene::accent() const {
    QColor c(0x00, 0xA5, 0xE1);
    const int layer = lyricLayer();
    if (layer >= 0 && layer < static_cast<int>(m_src->layers.size()) && m_src->layers[static_cast<size_t>(layer)].color.isValid()) {
        c = m_src->layers[static_cast<size_t>(layer)].color;
    }
    if (c.lightness() < 110) c = c.lighter(160);
    return c;
}

ShowcaseScene::Layout ShowcaseScene::layoutFor(const QSizeF& size) const {
    const double w = size.width(), h = size.height();
    Layout l;
    l.unit = std::min(w, h) / 1080.0;
    if (h > w * 1.2) { // vertical
        l.title = {0.06 * w, 0.045 * h, 0.88 * w, 0.09 * h};
        l.portrait = {0.0, 0.10 * h, w, 0.43 * h};
        l.roll = {0.04 * w, 0.53 * h, 0.92 * w, 0.23 * h};
        l.lyrics = {0.04 * w, 0.775 * h, 0.92 * w, 0.12 * h};
        l.viz = {0.0, 0.87 * h, w, 0.11 * h};
    } else if (w > h * 1.2) { // horizontal
        l.title = {0.04 * w, 0.05 * h, 0.6 * w, 0.12 * h};
        double left = 0.04 * w, width = 0.92 * w;
        switch (m_style.portrait ? m_style.portraitSide : ShowcaseStyle::Side::Center) {
        case ShowcaseStyle::Side::Left:
            l.portrait = {0.0, 0.05 * h, 0.38 * w, 0.95 * h};
            left = 0.38 * w;
            width = 0.58 * w;
            break;
        case ShowcaseStyle::Side::Right:
            l.portrait = {0.62 * w, 0.05 * h, 0.38 * w, 0.95 * h};
            width = 0.58 * w;
            break;
        case ShowcaseStyle::Side::Center: l.portrait = {0.25 * w, 0.05 * h, 0.5 * w, 0.95 * h}; break;
        }
        l.roll = {left, 0.2 * h, width, 0.48 * h};
        l.lyrics = {left, 0.71 * h, width, 0.15 * h};
        l.viz = {0.0, 0.86 * h, w, 0.13 * h};
    } else { // square
        l.title = {0.05 * w, 0.04 * h, 0.9 * w, 0.08 * h};
        l.portrait = {0.0, 0.08 * h, w, 0.38 * h};
        l.roll = {0.04 * w, 0.46 * h, 0.92 * w, 0.27 * h};
        l.lyrics = {0.04 * w, 0.75 * h, 0.92 * w, 0.12 * h};
        l.viz = {0.0, 0.87 * h, w, 0.12 * h};
    }
    return l;
}

void ShowcaseScene::paint(QPainter& p, const QSizeF& size, double t) {
    p.save();
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);
    const Layout l = layoutFor(size);
    const double level = core::showcaseLevel(m_src->mono, m_src->sampleRate, t);

    paintBackground(p, size, level);
    if (m_style.particles) paintAmbient(p, size, l, t, level);
    if (m_style.visualizer == ShowcaseStyle::Visualizer::Ring) paintVisualizer(p, size, l, t);
    if (m_style.portrait) paintPortrait(p, l, t);
    if (m_style.visualizer == ShowcaseStyle::Visualizer::Bars || m_style.visualizer == ShowcaseStyle::Visualizer::Wave) {
        paintVisualizer(p, size, l, t);
    }
    if (m_style.roll) paintRoll(p, l, t);
    if (m_style.lyrics) paintLyrics(p, l, t);
    paintTitle(p, l);
    if (m_style.progress) paintProgress(p, size, t);
    p.restore();
}

void ShowcaseScene::paintBackground(QPainter& p, const QSizeF& size, double level) {
    const QRectF all(QPointF(0, 0), size);
    const QColor a = accent();
    double dim = m_style.dim / 100.0;
    if (!m_background.isNull()) {
        const QSize target = size.toSize();
        if (m_backgroundScaled.isNull() || m_backgroundSize != target || m_backgroundBlur != m_style.blur) {
            QImage img = m_background.scaled(target, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
            img = img.copy((img.width() - target.width()) / 2, (img.height() - target.height()) / 2, target.width(), target.height());
            if (m_style.blur > 0) {
                // Down and up again, twice: a soft blur at any size, for little work.
                const double factor = 1.0 + m_style.blur * 0.25;
                for (int pass = 0; pass < 2; ++pass) {
                    const QSize small((std::max)(1, static_cast<int>(target.width() / factor)),
                                      (std::max)(1, static_cast<int>(target.height() / factor)));
                    img = img.scaled(small, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                              .scaled(target, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
                }
            }
            m_backgroundScaled = img;
            m_backgroundSize = target;
            m_backgroundBlur = m_style.blur;
        }
        p.drawImage(all, m_backgroundScaled);
    } else {
        QLinearGradient g(all.topLeft(), all.bottomLeft());
        g.setColorAt(0.0, a.darker(330));
        g.setColorAt(0.55, a.darker(700));
        g.setColorAt(1.0, QColor(8, 8, 14));
        p.fillRect(all, g);
        QRadialGradient spot(QPointF(size.width() * 0.5, size.height() * 0.32), std::max(size.width(), size.height()) * 0.55);
        spot.setColorAt(0.0, withAlpha(a, 0.22));
        spot.setColorAt(1.0, withAlpha(a, 0.0));
        p.fillRect(all, spot);
        dim *= 0.4;
    }
    if (dim > 0.0) p.fillRect(all, withAlpha(Qt::black, dim));
    if (m_style.glow && level > 0.0) {
        QRadialGradient pulse(QPointF(size.width() * 0.5, size.height() * 0.5), std::max(size.width(), size.height()) * 0.7);
        pulse.setColorAt(0.0, withAlpha(a, 0.20 * level));
        pulse.setColorAt(1.0, withAlpha(a, 0.0));
        p.fillRect(all, pulse);
    }
}

void ShowcaseScene::paintAmbient(QPainter& p, const QSizeF& size, const Layout& l, double t, double level) {
    // Lights that rise slowly, each on its own path; where one is depends only on the time.
    const QColor a = accent();
    p.setPen(Qt::NoPen);
    const double w = size.width(), h = size.height();
    for (std::uint32_t i = 0; i < 36; ++i) {
        const double r1 = core::showcaseRandom(core::showcaseSeed(i, 1));
        const double r2 = core::showcaseRandom(core::showcaseSeed(i, 2));
        const double r3 = core::showcaseRandom(core::showcaseSeed(i, 3));
        const double speed = (0.015 + 0.035 * r2) * h;
        const double span = h * 1.1;
        const double y = h * 1.05 - std::fmod(r1 * span + t * speed, span);
        const double x = r3 * w + std::sin(t * (0.3 + r2) + r1 * 6.28) * 24.0 * l.unit;
        const double radius = (3.0 + 9.0 * core::showcaseRandom(core::showcaseSeed(i, 4))) * l.unit;
        const double alpha = (0.10 + 0.25 * core::showcaseRandom(core::showcaseSeed(i, 5))) * (0.6 + 0.6 * level);
        QRadialGradient g(QPointF(x, y), radius * 2.5);
        const QColor c = mix(Qt::white, a, 0.5);
        g.setColorAt(0.0, withAlpha(c, alpha));
        g.setColorAt(0.4, withAlpha(c, alpha * 0.5));
        g.setColorAt(1.0, withAlpha(c, 0.0));
        p.setBrush(g);
        p.drawEllipse(QPointF(x, y), radius * 2.5, radius * 2.5);
    }
}

void ShowcaseScene::paintPortrait(QPainter& p, const Layout& l, double t) {
    if (m_portrait.isNull()) return;
    const QRectF area = l.portrait;
    const double size = m_style.portraitSize / 100.0;
    const double dpr = p.device() ? p.device()->devicePixelRatioF() : 1.0;

    // Bounces a little at each note of the main layer.
    double bounce = 1.0;
    if (m_style.portraitReact) {
        const int layer = lyricLayer();
        double last = -1e9;
        for (const auto& n : m_src->notes) {
            if (n.start > t) break;
            if (n.layer == layer && n.end > t - 0.05) last = n.start;
        }
        if (last > -1e8) bounce = 1.0 + 0.035 * std::exp(-6.0 * (t - last));
    }

    // Small pictures (the bank's icon) are shown round, as an avatar; portraits stand on the roll.
    const bool avatar = std::max(m_portrait.width(), m_portrait.height()) < 360;
    p.save();
    if (avatar) {
        const double d = std::min(area.width(), area.height()) * 0.62 * size;
        double cx = area.center().x();
        if (m_style.portraitSide == ShowcaseStyle::Side::Left) cx = area.left() + d * 0.5 + 0.08 * area.width();
        if (m_style.portraitSide == ShowcaseStyle::Side::Right) cx = area.right() - d * 0.5 - 0.08 * area.width();
        const QPointF c(cx, area.center().y());
        p.translate(c);
        p.scale(bounce, bounce);
        const QRectF circle(-d / 2, -d / 2, d, d);
        if (m_style.glow) {
            QRadialGradient g(QPointF(0, 0), d * 0.75);
            g.setColorAt(0.6, withAlpha(accent(), 0.45));
            g.setColorAt(1.0, withAlpha(accent(), 0.0));
            p.setPen(Qt::NoPen);
            p.setBrush(g);
            p.drawEllipse(QPointF(0, 0), d * 0.75, d * 0.75);
        }
        QPainterPath clip;
        clip.addEllipse(circle);
        p.setClipPath(clip);
        const QSize px(static_cast<int>(d * dpr), static_cast<int>(d * dpr));
        const QImage img = m_portrait.scaled(px, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
        const QRectF src((img.width() - px.width()) / 2.0, (img.height() - px.height()) / 2.0, px.width(), px.height());
        p.drawImage(circle, img, src);
        p.setClipping(false);
        p.setPen(QPen(accent(), 6 * l.unit));
        p.setBrush(Qt::NoBrush);
        p.drawEllipse(circle);
    } else {
        double h = area.height() * size;
        double w = h * m_portrait.width() / m_portrait.height();
        if (w > area.width() * 1.2) {
            w = area.width() * 1.2;
            h = w * m_portrait.height() / m_portrait.width();
        }
        double x = area.center().x() - w / 2;
        if (m_style.portraitSide == ShowcaseStyle::Side::Left) x = area.left();
        if (m_style.portraitSide == ShowcaseStyle::Side::Right) x = area.right() - w;
        const QPointF foot(x + w / 2, area.bottom());
        p.translate(foot);
        p.scale(bounce, bounce);
        const QRectF target(-w / 2, -h, w, h);
        const QSize px(static_cast<int>(w * dpr), static_cast<int>(h * dpr));
        p.drawImage(target, m_portrait.scaled(px, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    p.restore();
}

void ShowcaseScene::paintVisualizer(QPainter& p, const QSizeF& size, const Layout& l, double t) {
    const QColor a = accent();
    const int bars = std::max(8, m_style.bars);
    p.save();
    if (m_style.visualizer == ShowcaseStyle::Visualizer::Wave) {
        // The wave of the last 40 ms, a line across the bottom.
        const QRectF r = l.viz;
        const int rate = m_src->sampleRate;
        const int count = std::max(64, rate / 25);
        const long long first = std::llround(t * rate) - count;
        QPainterPath path;
        const int points = 240;
        for (int i = 0; i <= points; ++i) {
            const long long idx = first + static_cast<long long>(i) * count / points;
            const float v = idx >= 0 && idx < static_cast<long long>(m_src->mono.size()) ? m_src->mono[static_cast<size_t>(idx)] : 0.0f;
            const QPointF pt(r.left() + r.width() * i / points, r.center().y() - std::clamp(v * 1.6f, -1.0f, 1.0f) * r.height() * 0.45);
            if (i == 0) path.moveTo(pt);
            else path.lineTo(pt);
        }
        p.setBrush(Qt::NoBrush);
        if (m_style.glow) {
            p.setPen(QPen(withAlpha(a, 0.25), 12 * l.unit, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.drawPath(path);
        }
        p.setPen(QPen(mix(a, Qt::white, 0.3), 3.5 * l.unit, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.drawPath(path);
        p.restore();
        return;
    }

    // Two windows a frame apart, averaged: bars that move smoothly, still from the time alone.
    std::vector<float> spec = core::showcaseSpectrum(m_src->mono, m_src->sampleRate, t, bars);
    const std::vector<float> before = core::showcaseSpectrum(m_src->mono, m_src->sampleRate, t - 1.0 / 30.0, bars);
    for (size_t i = 0; i < spec.size(); ++i) spec[i] = std::pow(0.5f * (spec[i] + before[i]), 1.6f);

    if (m_style.visualizer == ShowcaseStyle::Visualizer::Ring) {
        QPointF c = l.portrait.center();
        // Around a standing portrait: wide enough for the bars to show past its edges.
        double radius = std::min(l.portrait.width(), l.portrait.height()) * 0.5 * m_style.portraitSize / 100.0;
        if (!m_portrait.isNull() && m_style.portrait && std::max(m_portrait.width(), m_portrait.height()) < 360) {
            const double d = std::min(l.portrait.width(), l.portrait.height()) * 0.62 * m_style.portraitSize / 100.0;
            if (m_style.portraitSide == ShowcaseStyle::Side::Left) c.setX(l.portrait.left() + d * 0.5 + 0.08 * l.portrait.width());
            if (m_style.portraitSide == ShowcaseStyle::Side::Right) c.setX(l.portrait.right() - d * 0.5 - 0.08 * l.portrait.width());
            radius = d * 0.5 + 14 * l.unit;
        }
        const double maxLen = std::min(size.width(), size.height()) * 0.11;
        const double width = std::max(2.0, 2 * kPi * radius / bars * 0.55);
        p.setPen(QPen(withAlpha(mix(a, Qt::white, 0.25), 0.9), width, Qt::SolidLine, Qt::RoundCap));
        for (int i = 0; i < bars; ++i) {
            // Mirrored: low notes at the top, on both sides.
            const int band = i < bars / 2 ? i : bars - 1 - i;
            const double v = spec[static_cast<size_t>(std::min(band * 2, bars - 1))];
            const double angle = -kPi / 2 + 2 * kPi * (i + 0.5) / bars;
            const QPointF dir(std::cos(angle), std::sin(angle));
            p.drawLine(c + dir * radius, c + dir * (radius + 4 * l.unit + v * maxLen));
        }
        p.restore();
        return;
    }

    // Bars from the bottom, low notes in the middle.
    const QRectF r = l.viz;
    const double bw = r.width() / bars;
    p.setPen(Qt::NoPen);
    for (int i = 0; i < bars; ++i) {
        const int fromCenter = std::abs(2 * i + 1 - bars) / 2;
        const double v = spec[static_cast<size_t>(std::min(fromCenter * 2, bars - 1))];
        const double h = std::max(2.0 * l.unit, v * r.height());
        const QRectF bar(r.left() + i * bw + bw * 0.15, r.bottom() - h, bw * 0.7, h);
        QLinearGradient g(bar.topLeft(), bar.bottomLeft());
        g.setColorAt(0.0, withAlpha(mix(a, Qt::white, 0.35), 0.85));
        g.setColorAt(1.0, withAlpha(a, 0.15));
        p.setBrush(g);
        p.drawRoundedRect(bar, bw * 0.3, bw * 0.3);
    }
    p.restore();
}

void ShowcaseScene::paintRoll(QPainter& p, const Layout& l, double t) {
    const QRectF r = l.roll;
    const double u = l.unit;
    p.save();
    QPainterPath panel;
    panel.addRoundedRect(r, 18 * u, 18 * u);
    p.fillPath(panel, QColor(0, 0, 0, 115));
    p.setClipPath(panel);

    const int keys = m_highKey - m_lowKey + 1;
    const double rowH = r.height() / keys;
    const auto rowTop = [&](int key) { return r.bottom() - (key - m_lowKey + 1) * rowH; };
    for (int k = m_lowKey; k <= m_highKey; ++k) {
        if (blackKey(k)) p.fillRect(QRectF(r.left(), rowTop(k), r.width(), rowH), QColor(0, 0, 0, 45));
        if (((k % 12) + 12) % 12 == 0) p.fillRect(QRectF(r.left(), rowTop(k) + rowH - u, r.width(), u), QColor(255, 255, 255, 30));
    }

    const double playX = r.left() + r.width() * 0.3;
    const double pps = r.width() / std::max(1.0, m_style.rollSeconds);
    const double tLeft = t - (playX - r.left()) / pps;
    const double tRight = t + (r.right() - playX) / pps;

    p.setPen(Qt::NoPen);
    const auto& notes = m_src->notes;
    for (const auto& n : notes) {
        if (n.start > tRight) break;
        if (n.end < tLeft) continue;
        QColor c = n.layer >= 0 && n.layer < static_cast<int>(m_src->layers.size()) ? m_src->layers[static_cast<size_t>(n.layer)].color : accent();
        if (!c.isValid()) c = accent();
        const double x0 = playX + (n.start - t) * pps;
        const double x1 = playX + (n.end - t) * pps;
        const double h = rowH * 0.76;
        const QRectF rect(x0, rowTop(n.key) + rowH * 0.12, std::max(2 * u, x1 - x0 - 1.5 * u), h);
        const double radius = std::min(h * 0.35, 10 * u);
        const bool active = n.start <= t && t < n.end;
        const bool past = n.end <= t;
        if (active && m_style.glow) {
            for (int i = 3; i >= 1; --i) {
                p.setBrush(withAlpha(c, 0.10));
                p.drawRoundedRect(rect.adjusted(-i * 4 * u, -i * 4 * u, i * 4 * u, i * 4 * u), radius + i * 4 * u, radius + i * 4 * u);
            }
        }
        p.setBrush(active ? c.lighter(140) : withAlpha(c, past ? 0.55 : 0.88));
        p.drawRoundedRect(rect, radius, radius);
        if (active) { // the part already sung, lighter
            p.save();
            p.setClipRect(QRectF(rect.left(), rect.top(), playX - rect.left(), rect.height()), Qt::IntersectClip);
            p.setBrush(QColor(255, 255, 255, 70));
            p.drawRoundedRect(rect, radius, radius);
            p.restore();
        }
        if (!n.lyric.isEmpty() && h > 9 * u) {
            const QFont f = boldFont(h * 0.62);
            const QFontMetricsF fm(f);
            if (fm.horizontalAdvance(n.lyric) + 10 * u < rect.width()) {
                p.setFont(f);
                p.setPen(withAlpha(Qt::white, active ? 1.0 : 0.8));
                p.drawText(QRectF(rect.left() + 5 * u, rect.top(), rect.width() - 5 * u, rect.height()), Qt::AlignVCenter | Qt::AlignLeft, n.lyric);
                p.setPen(Qt::NoPen);
            }
        }
    }

    // Sparks where each note begins, flying back with the roll.
    if (m_style.particles) {
        constexpr double kLife = 0.9;
        for (size_t i = 0; i < notes.size(); ++i) {
            const auto& n = notes[i];
            if (n.start > t) break;
            const double age = t - n.start;
            if (age >= kLife) continue;
            const QColor c = n.layer >= 0 && n.layer < static_cast<int>(m_src->layers.size()) ? m_src->layers[static_cast<size_t>(n.layer)].color : accent();
            const QPointF origin(playX, rowTop(n.key) + rowH * 0.5);
            const double fade = 1.0 - age / kLife;
            for (std::uint32_t k = 0; k < 9; ++k) {
                const std::uint32_t seed = core::showcaseSeed(static_cast<std::uint32_t>(i), k);
                const double angle = core::showcaseRandom(seed) * 2 * kPi;
                const double speed = (0.25 + 0.75 * core::showcaseRandom(seed + 1)) * rowH * 6.0;
                const double vx = std::cos(angle) * speed - pps * 0.35;
                const double vy = std::sin(angle) * speed;
                const QPointF pos = origin + QPointF(vx * age, vy * age + 0.5 * rowH * 20.0 * age * age);
                const double size = (2.5 + 4.0 * core::showcaseRandom(seed + 2)) * u * fade;
                p.setBrush(withAlpha(mix(c, Qt::white, 0.6), std::pow(fade, 1.3)));
                p.drawEllipse(pos, size, size);
            }
        }
    }

    // The playhead.
    if (m_style.glow) p.fillRect(QRectF(playX - 5 * u, r.top(), 10 * u, r.height()), QColor(255, 255, 255, 35));
    p.fillRect(QRectF(playX - 1.25 * u, r.top(), 2.5 * u, r.height()), QColor(255, 255, 255, 230));
    p.setClipping(false);
    p.setPen(QPen(QColor(255, 255, 255, 35), 1.5 * u));
    p.setBrush(Qt::NoBrush);
    p.drawPath(panel);
    p.restore();
}

void ShowcaseScene::paintLyrics(QPainter& p, const Layout& l, double t) {
    constexpr double kLead = 0.4, kHold = 1.2;
    int index = -1;
    for (int i = 0; i < static_cast<int>(m_phrases.size()); ++i) {
        if (m_phrases[static_cast<size_t>(i)].start - kLead <= t) index = i;
        else break;
    }
    if (index < 0) return;
    const auto& cur = m_phrases[static_cast<size_t>(index)];
    const bool nextStarted = index + 1 < static_cast<int>(m_phrases.size()) && m_phrases[static_cast<size_t>(index) + 1].start - kLead <= t;
    const double alpha = std::min(clamp01((t - (cur.start - kLead)) / 0.25), nextStarted ? 1.0 : clamp01((cur.end + kHold - t) / 0.3));
    if (alpha <= 0.0) return;

    const QRectF r = l.lyrics;
    const double u = l.unit;
    QFont f = boldFont(67.0 * u * m_style.lyricSize / 100.0);
    QString text = QString::fromStdString(core::showcasePhraseText(cur));
    QFontMetricsF fm(f);
    const double fullWidth = fm.horizontalAdvance(text);
    if (fullWidth > r.width() * 0.94) {
        f.setPixelSize(std::max(1, static_cast<int>(f.pixelSize() * r.width() * 0.94 / fullWidth)));
        fm = QFontMetricsF(f);
    }
    const double width = fm.horizontalAdvance(text);
    const double x = r.center().x() - width / 2;
    const double baseline = r.top() + r.height() * 0.42 + fm.ascent() * 0.35;

    // Where the sung part ends: whole syllables already sung, and the one being sung up to the time.
    double sungX = x;
    QString prefix;
    for (size_t i = 0; i < cur.syllables.size(); ++i) {
        const auto& s = cur.syllables[i];
        if (cur.spaced && !prefix.isEmpty()) prefix += QLatin1Char(' ');
        const double from = fm.horizontalAdvance(prefix);
        prefix += QString::fromStdString(s.text);
        const double to = fm.horizontalAdvance(prefix);
        if (t >= s.end) sungX = x + to;
        else if (t > s.start) sungX = x + from + (to - from) * clamp01((t - s.start) / std::max(0.01, s.end - s.start));
    }

    p.save();
    p.setFont(f);
    shadowedText(p, QPointF(x, baseline), text, withAlpha(Qt::white, 0.55 * alpha), u);
    const QColor hi = mix(Qt::white, accent(), 0.5);
    p.setClipRect(QRectF(x - 4 * u, r.top() - r.height(), sungX - x + 4 * u, r.height() * 3));
    if (m_style.glow) {
        p.setPen(withAlpha(accent(), 0.35 * alpha));
        for (const QPointF& d : {QPointF(-2, 0), QPointF(2, 0), QPointF(0, -2), QPointF(0, 2)}) p.drawText(QPointF(x, baseline) + d * u, text);
    }
    p.setPen(withAlpha(hi, alpha));
    p.drawText(QPointF(x, baseline), text);
    p.setClipping(false);

    // The next line, smaller, so the singer can be followed.
    if (index + 1 < static_cast<int>(m_phrases.size())) {
        const auto& next = m_phrases[static_cast<size_t>(index) + 1];
        if (next.start - t < 6.0 && !nextStarted) {
            QFont nf = f;
            nf.setPixelSize(std::max(1, static_cast<int>(f.pixelSize() * 0.6)));
            const QString nt = QString::fromStdString(core::showcasePhraseText(next));
            const QFontMetricsF nfm(nf);
            p.setFont(nf);
            const double nx = r.center().x() - nfm.horizontalAdvance(nt) / 2;
            shadowedText(p, QPointF(nx, baseline + fm.descent() + nfm.ascent() + 10 * u), nt, withAlpha(Qt::white, 0.45 * alpha), u);
        }
    }
    p.restore();
}

void ShowcaseScene::paintTitle(QPainter& p, const Layout& l) {
    if (m_style.title.isEmpty() && m_style.subtitle.isEmpty()) return;
    const double u = l.unit;
    const QRectF r = l.title;
    const bool centered = r.width() > 0.8 * (r.left() * 2 + r.width());
    const QFont tf = boldFont(48 * u);
    QFont sf = boldFont(28 * u);
    sf.setBold(false);
    p.save();
    double y = r.top() + QFontMetricsF(tf).ascent();
    const auto line = [&](const QString& text, const QFont& f, const QColor& c) {
        if (text.isEmpty()) return;
        const QFontMetricsF fm(f);
        const QString shown = fm.elidedText(text, Qt::ElideRight, r.width());
        p.setFont(f);
        const double x = centered ? r.center().x() - fm.horizontalAdvance(shown) / 2 : r.left();
        shadowedText(p, QPointF(x, y), shown, c, u);
        y += fm.height() * 1.05;
    };
    line(m_style.title, tf, Qt::white);
    line(m_style.subtitle, sf, withAlpha(Qt::white, 0.8));
    p.restore();
}

void ShowcaseScene::paintProgress(QPainter& p, const QSizeF& size, double t) {
    const double from = m_style.rangeStart;
    const double to = m_style.rangeEnd > from ? m_style.rangeEnd : m_src->duration;
    if (to <= from) return;
    const double u = std::min(size.width(), size.height()) / 1080.0;
    const QRectF bar(0, size.height() - 7 * u, size.width(), 7 * u);
    p.fillRect(bar, QColor(255, 255, 255, 40));
    p.fillRect(QRectF(bar.left(), bar.top(), bar.width() * clamp01((t - from) / (to - from)), bar.height()), accent());
}

} // namespace utau::ui
