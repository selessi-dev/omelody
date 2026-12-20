#include "visualizeritem.h"

#include <QFontDatabase>
#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QRadialGradient>

#include <cmath>

namespace {
constexpr double kTwoPi = 6.28318530717958647692;

QColor lerpColor(const QColor &a, const QColor &b, qreal t) {
    const qreal u = qBound<qreal>(0.0, t, 1.0);
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * u,
                            a.greenF() + (b.greenF() - a.greenF()) * u,
                            a.blueF() + (b.blueF() - a.blueF()) * u,
                            a.alphaF() + (b.alphaF() - a.alphaF()) * u);
}

QColor threeStop(const QColor &c0, const QColor &c1, const QColor &c2, qreal t) {
    const qreal u = qBound<qreal>(0.0, t, 1.0);
    if (u < 0.5)
        return lerpColor(c0, c1, u * 2.0);
    return lerpColor(c1, c2, (u - 0.5) * 2.0);
}

// Exact toward-center Braille dot fill orders from ~/.config/cliamp/plugins/nova.lua.
// Indexed by [dirx + 1][diry + 1] where dirx, diry in {-1, 0, +1}.
constexpr quint8 kNovaFillOrders[3][3][8] = {
    {
        {128, 32, 64, 16, 4, 8, 2, 1}, // left, up
        {16, 32, 8, 128, 2, 4, 1, 64}, // left, mid
        {8, 16, 1, 32, 2, 128, 4, 64}, // left, down
    },
    {
        {64, 128, 4, 32, 2, 16, 1, 8}, // mid, up
        {2, 4, 16, 32, 1, 64, 8, 128}, // center
        {1, 8, 2, 16, 4, 32, 64, 128}, // mid, down
    },
    {
        {64, 4, 128, 2, 32, 1, 16, 8}, // right, up
        {2, 4, 1, 64, 16, 32, 8, 128}, // right, mid
        {1, 2, 8, 4, 16, 64, 32, 128}, // right, down
    },
};

// Authentic warm amber-to-red-overdrive tube glow ramp from tubeamp.lua.
QColor tubeAmberColor(qreal level, bool hot) {
    if (hot)
        return threeStop(QColor("#dc2626"), QColor("#ff2a2a"), QColor("#ff6b8b"), level);
    if (level < 0.35)
        return lerpColor(QColor("#2c1408"), QColor("#9a3412"), level / 0.35);
    return threeStop(QColor("#c2410c"), QColor("#f59e0b"), QColor("#fef08a"), (level - 0.35) / 0.65);
}

// Authentic K.I.T.T. palette from nightrider.lua (White -> Green -> Yellow -> Red).
QColor kittColor(int idx) {
    static const QColor kColors[4] = {
        QColor("#e5e7eb"), // White (outer)
        QColor("#22c55e"), // Green
        QColor("#facc15"), // Yellow
        QColor("#ef4444"), // Red (hot center)
    };
    return kColors[qBound(0, idx, 3)];
}

// Authentic LED Burst tier colors from led-burst.lua (Bright Green -> Green -> Yellow -> Red).
QColor ledTierColor(qreal d) {
    if (d < 0.30)
        return QColor("#4ade80");
    if (d < 0.60)
        return QColor("#22c55e");
    if (d < 0.85)
        return QColor("#facc15");
    return QColor("#ef4444");
}
QColor makeVibrantAlbumColor(const QColor &raw, bool lightBg) {
    if (!raw.isValid())
        return QColor("#f472b6");
    float h = 0.0f, s = 0.0f, l = 0.0f;
    raw.getHslF(&h, &s, &l);
    if (h < 0.0f || s < 0.08f) {
        // Genuine grayscale/monochrome cover: keep crisp high-contrast silver/slate.
        return QColor::fromHslF(0.0f, 0.0f, lightBg ? 0.36f : 0.72f);
    }
    const float liftedS = qBound(0.68f, s * 1.25f, 0.96f);
    const float liftedL = lightBg ? qBound(0.34f, l, 0.50f) : qBound(0.50f, l, 0.66f);
    return QColor::fromHslF(h, liftedS, liftedL);
}

QColor shiftHueL(const QColor &c, float hueDelta, float lightDelta) {
    float h = 0.0f, s = 0.0f, l = 0.0f;
    c.getHslF(&h, &s, &l);
    const float nextL = qBound(0.18f, l + lightDelta, 0.86f);
    if (h < 0.0f || s < 0.08f)
        return QColor::fromHslF(0.0f, 0.0f, nextL);
    float nextH = std::fmod(h + hueDelta, 1.0f);
    if (nextH < 0.0f)
        nextH += 1.0f;
    return QColor::fromHslF(nextH, s, nextL);
}

} // namespace


VisualizerItem::VisualizerItem(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    setOpaquePainting(true);
    m_timer.setInterval(16); // ~60 FPS only while active
    connect(&m_timer, &QTimer::timeout, this, &VisualizerItem::tick);
}

VisualizerItem::~VisualizerItem() {
    m_timer.stop();
    if (m_engine && m_analysisAcquired) {
        m_engine->releaseAnalysis();
        m_analysisAcquired = false;
    }
}

void VisualizerItem::setAccent(const QColor &color) {
    if (m_accent == color)
        return;
    m_accent = color;
    emit accentChanged();
    emit primaryColorChanged();
    update();
}

void VisualizerItem::setBackground(const QColor &color) {
    if (m_background == color)
        return;
    m_background = color;
    emit backgroundChanged();
    update();
}

void VisualizerItem::setActive(bool active) {
    if (m_active == active)
        return;
    m_active = active;
    syncActiveState();
    emit activeChanged();
    update();
}

void VisualizerItem::setMode(int mode) {
    const int clamped = qBound(0, mode, 10);
    if (m_mode == clamped)
        return;
    m_mode = clamped;
    emit modeChanged();
    emit primaryColorChanged();
    update();
}

void VisualizerItem::setReducedMotion(bool reduced) {
    if (m_reducedMotion == reduced)
        return;
    m_reducedMotion = reduced;
    m_timer.setInterval(m_reducedMotion ? 50 : 16);
    emit reducedMotionChanged();
}

void VisualizerItem::setColorPalette(const QString &palette) {
    if (m_palette == palette)
        return;
    m_palette = palette;
    emit styleChanged();
    emit primaryColorChanged();
    update();
}

void VisualizerItem::setCustomColor(const QColor &color) {
    if (!color.isValid() || m_customColor == color)
        return;
    m_customColor = color;
    emit styleChanged();
    emit primaryColorChanged();
    update();
}

void VisualizerItem::setSensitivity(qreal sensitivity) {
    const qreal clamped = qBound<qreal>(0.4, sensitivity, 2.2);
    if (qFuzzyCompare(m_sensitivity, clamped))
        return;
    m_sensitivity = clamped;
    emit styleChanged();
    update();
}

void VisualizerItem::setBarStyle(const QString &style) {
    if (m_barStyle == style)
        return;
    m_barStyle = style;
    emit styleChanged();
    update();
}

void VisualizerItem::setPeakCaps(bool enabled) {
    if (m_peakCaps == enabled)
        return;
    m_peakCaps = enabled;
    emit styleChanged();
    update();
}

void VisualizerItem::setShowGrid(bool enabled) {
    if (m_showGrid == enabled)
        return;
    m_showGrid = enabled;
    emit styleChanged();
    update();
}

void VisualizerItem::setBloomSpin(bool enabled) {
    if (m_bloomSpin == enabled)
        return;
    m_bloomSpin = enabled;
    emit styleChanged();
    update();
}

void VisualizerItem::setTrackTitle(const QString &title) {
    if (m_trackTitle == title)
        return;
    m_trackTitle = title;
    emit trackInfoChanged();
}

void VisualizerItem::setTrackArtist(const QString &artist) {
    if (m_trackArtist == artist)
        return;
    m_trackArtist = artist;
    emit trackInfoChanged();
}

void VisualizerItem::setHideCenterBanner(bool hide) {
    if (m_hideCenterBanner == hide)
        return;
    m_hideCenterBanner = hide;
    emit styleChanged();
}

void VisualizerItem::setMiniMode(bool mini) {
    if (m_miniMode == mini)
        return;
    m_miniMode = mini;
    setOpaquePainting(!m_miniMode);
    emit styleChanged();
    update();
}

void VisualizerItem::setEngine(QObject *engine) {
    auto *audio = qobject_cast<AudioEngine *>(engine);
    if (m_engine == audio)
        return;
    if (m_engine && m_analysisAcquired) {
        m_engine->releaseAnalysis();
        m_analysisAcquired = false;
    }
    m_engine = audio;
    syncActiveState();
    emit engineChanged();
}

QColor VisualizerItem::samplePalette(qreal t, qreal energy) const {
    const qreal u = qBound<qreal>(0.0, t, 1.0);
    QColor base;
    if (m_palette == QStringLiteral("neon")) {
        base = threeStop(QColor("#00f5d4"), QColor("#9b5de5"), QColor("#f15bb5"), u);
    } else if (m_palette == QStringLiteral("sunset")) {
        base = threeStop(QColor("#ff595e"), QColor("#ffca3a"), QColor("#c77dff"), u);
    } else if (m_palette == QStringLiteral("aurora")) {
        base = threeStop(QColor("#34d399"), QColor("#06b6d4"), QColor("#818cf8"), u);
    } else if (m_palette == QStringLiteral("fire")) {
        base = threeStop(QColor("#dc2626"), QColor("#f97316"), QColor("#fde047"), u);
    } else if (m_palette == QStringLiteral("ocean")) {
        base = threeStop(QColor("#2563eb"), QColor("#38bdf8"), QColor("#a5f3fc"), u);
    } else if (m_palette == QStringLiteral("rainbow")) {
        const qreal hue = std::fmod(u * 0.92 + m_shaderTime * 0.04, 1.0);
        base = QColor::fromHslF(hue < 0.0 ? hue + 1.0 : hue, 0.92, 0.58);
    } else if (m_palette == QStringLiteral("custom") && m_customColor.isValid()) {
        base = threeStop(m_customColor.darker(135), m_customColor, m_customColor.lighter(135), u);
    } else if (m_palette == QStringLiteral("auto")) {
        // Album palette: lift dull/dark album accents and synthesize a lush 3-stop analogous gradient.
        const bool lightBg = m_background.alpha() > 0 && m_background.lightness() > 140;
        const QColor mid = makeVibrantAlbumColor(m_accent, lightBg);
        const QColor c0 = shiftHueL(mid, -24.0f / 360.0f, lightBg ? -0.06f : -0.11f);
        const QColor c2 = shiftHueL(mid, 26.0f / 360.0f, lightBg ? 0.10f : 0.14f);
        base = threeStop(c0, mid, c2, u);
    } else {
        base = threeStop(m_accent.darker(135), m_accent, m_accent.lighter(135), u);
    }
    if (energy > 0.01)
        return base.lighter(100 + static_cast<int>(qBound<qreal>(0.0, energy, 1.0) * 32.0));
    return base;
}

QColor VisualizerItem::primaryColor() const {
    if (m_palette == QStringLiteral("classic")) {
        if (m_mode == 8)
            return QColor("#f59e0b"); // TubeAmp warm amber
        if (m_mode == 9)
            return QColor("#ef4444"); // Nightrider K.I.T.T. red
        if (m_mode == 10)
            return QColor("#22c55e"); // LED Burst green
    }
    return samplePalette(0.45, 0.0);
}

void VisualizerItem::computeTenBands(std::array<qreal, 10> &outBands) const {
    // Collapse our 64-band log FFT cleanly into cliamp's 10 EQ bands (32 Hz .. 16 kHz).
    constexpr int kBins = AudioAnalysisFrame::kSpectrumBands;
    for (int i = 0; i < 10; ++i) {
        const int b0 = (i * kBins) / 10;
        const int b1 = qMax(b0 + 1, ((i + 1) * kBins) / 10);
        qreal peak = 0.0;
        qreal sum = 0.0;
        for (int b = b0; b < b1 && b < kBins; ++b) {
            const qreal v = static_cast<qreal>(m_frame.spectrum[static_cast<size_t>(b)]);
            peak = qMax(peak, v);
            sum += v;
        }
        const qreal avg = sum / static_cast<qreal>(b1 - b0);
        outBands[static_cast<size_t>(i)] = qBound<qreal>(0.0, (peak * 0.65 + avg * 0.35) * m_sensitivity, 1.0);
    }
}

void VisualizerItem::syncActiveState() {
    const bool wantAnalysis = m_active && m_engine != nullptr;
    if (wantAnalysis && !m_analysisAcquired) {
        m_engine->acquireAnalysis();
        m_analysisAcquired = true;
    } else if (!wantAnalysis && m_analysisAcquired) {
        if (m_engine)
            m_engine->releaseAnalysis();
        m_analysisAcquired = false;
    }
    if (m_active && m_engine) {
        if (!m_timer.isActive())
            m_timer.start();
    } else {
        m_timer.stop();
        m_history.clear();
        m_frame = AudioAnalysisFrame{};
        if (m_receivingAudio) {
            m_receivingAudio = false;
            emit telemetryChanged();
        }
    }
}

void VisualizerItem::tick() {
    if (!m_engine)
        return;

    m_frame = m_engine->sampleAnalysis();
    const qreal dt = m_reducedMotion ? 0.012 : 0.016;
    const qreal reactiveBass = bassLevel();
    m_shaderTime += dt * (1.0 + reactiveBass * (m_reducedMotion ? 0.25 : 0.85));
    if (m_bloomSpin && !m_reducedMotion)
        m_bloomAngle += dt * (0.18 + midLevel() * 0.55);

    std::array<qreal, 10> tenBands{};
    if (m_mode >= 7 && m_mode <= 10) {
        computeTenBands(tenBands);

        // 1. Update TubeAmp & LED Burst 10-band phosphor smoothing + peak hold.
        for (int i = 0; i < 10; ++i) {
            const qreal raw = tenBands[static_cast<size_t>(i)];
            qreal &sm = m_tenSmoothed[static_cast<size_t>(i)];
            sm += (raw - sm) * (raw > sm ? 0.48 : 0.14);

            qreal &pk = m_tenPeaks[static_cast<size_t>(i)];
            int &age = m_tenPeakAge[static_cast<size_t>(i)];
            if (sm >= pk) {
                pk = sm;
                age = 0;
            } else {
                ++age;
                if (age > 14)
                    pk = qMax(sm, pk - 0.014);
            }
        }
    }

    // 2. Update Nova (nova.lua) 10-ring concentric EQ + transient kick flare + bloom sustain.
    if (m_mode == 7) {
        constexpr qreal kAttack = 0.45;
        constexpr qreal kRelease = 0.12;
        constexpr qreal kOverdrive = 0.78;
        constexpr qreal kSustain = 0.86;
        constexpr qreal kBloomAttack = 0.55;
        constexpr qreal kBloomRelease = 0.10;

        for (int i = 0; i < 10; ++i) {
            // Gentle spectral tilt (+25% toward outer treble rings) as in nova.lua
            const qreal raw = qBound<qreal>(0.0, tenBands[static_cast<size_t>(i)] * (1.0 + 0.25 * i / 9.0), 1.0);
            qreal &sm = m_novaSmoothed[static_cast<size_t>(i)];
            sm += (raw - sm) * (raw > sm ? kAttack : kRelease);
            m_novaEffective[static_cast<size_t>(i)] = sm;
        }
        // Transient kick onset flare on bass rings 0 & 1
        for (int i = 0; i < 2; ++i) {
            const qreal s = m_novaSmoothed[static_cast<size_t>(i)];
            const bool onset = (s >= kOverdrive) && (s >= m_novaBassBase[static_cast<size_t>(i)] + 0.14);
            if (onset && s > m_novaHeat[static_cast<size_t>(i)]) {
                m_novaHeat[static_cast<size_t>(i)] = s;
            } else {
                m_novaHeat[static_cast<size_t>(i)] = qMax(s, m_novaHeat[static_cast<size_t>(i)] * kSustain);
            }
            m_novaEffective[static_cast<size_t>(i)] =
                qMax(m_novaEffective[static_cast<size_t>(i)], m_novaHeat[static_cast<size_t>(i)]);
            m_novaBassBase[static_cast<size_t>(i)] += (s - m_novaBassBase[static_cast<size_t>(i)]) * 0.04;
        }
        // Ring-to-ring peak-flare bleed
        for (int i = 0; i < 10; ++i)
            m_novaBleed[static_cast<size_t>(i)] *= kSustain;
        for (int i = 0; i < 2; ++i) {
            if (m_novaHeat[static_cast<size_t>(i)] >= 0.88) {
                const qreal over = (m_novaHeat[static_cast<size_t>(i)] - 0.88) / 0.12;
                const qreal spill = 0.45 * over;
                m_novaEffective[static_cast<size_t>(i + 1)] =
                    qMin<qreal>(1.0, m_novaEffective[static_cast<size_t>(i + 1)] + spill);
                m_novaBleed[static_cast<size_t>(i + 1)] = qMax(m_novaBleed[static_cast<size_t>(i + 1)], spill);
                if (i + 2 < 10)
                    m_novaBleed[static_cast<size_t>(i + 2)] = qMax(m_novaBleed[static_cast<size_t>(i + 2)], spill * 0.5);
            }
        }
        // Independent CRT phosphor bloom envelope
        for (int i = 0; i < 10; ++i) {
            const qreal target = m_novaEffective[static_cast<size_t>(i)];
            qreal &bl = m_novaBloom[static_cast<size_t>(i)];
            bl += (target - bl) * (target > bl ? kBloomAttack : kBloomRelease);
            bl = qMin<qreal>(1.0, bl + m_novaBleed[static_cast<size_t>(i)]);
        }
    }

    // 3. Nightrider idle/active tracker (exact logic from nightrider.lua)
    if (m_mode == 9) {
        qreal peak = 0.0;
        for (qreal v : tenBands)
            peak = qMax(peak, v);
        if (peak < 0.025)
            ++m_silentFrames;
        else
            m_silentFrames = 0;
        const qreal sweepRate = m_reducedMotion ? 0.35 : 0.85;
        m_nightriderPhase = std::fmod(m_nightriderPhase + dt * sweepRate, 2.0);
    }

    if (m_frame.active) {
        m_history.push_back(m_frame.waveform);
        while (m_history.size() > (m_reducedMotion ? 4 : kHistoryFrames))
            m_history.pop_front();
        ++m_frameCount;
    } else if (!m_history.empty()) {
        m_history.pop_front();
    }

    if (m_receivingAudio != m_frame.active || (m_frame.active && (m_frameCount % 6 == 0))) {
        m_receivingAudio = m_frame.active;
        emit telemetryChanged();
    }
    if (m_palette == QStringLiteral("rainbow") && (m_frameCount % 3 == 0))
        emit primaryColorChanged();

    if (!m_miniMode && (m_mode == 4 || m_mode == 5)) {
        emit shaderUniformsChanged();
    } else {
        update();
    }
}

void VisualizerItem::paint(QPainter *painter) {
    const QRectF bounds(0.0, 0.0, width(), height());
    if (bounds.width() <= 1.0 || bounds.height() <= 1.0)
        return;

    painter->setRenderHint(QPainter::Antialiasing, true);

    if (m_miniMode) {
        paintMiniRibbon(painter, bounds);
        return;
    }

    const QColor stageBg = m_background.lightness() > 140 ? m_background.darker(104) : m_background.darker(150);
    painter->fillRect(bounds, stageBg);

    const QColor leadColor = primaryColor();
    if (m_showGrid) {
        QRadialGradient glow(bounds.width() * 0.5, bounds.height() * 0.18, bounds.width() * 0.72);
        QColor halo = leadColor;
        halo.setAlphaF(qBound<qreal>(0.07, 0.10 + bassLevel() * 0.14, 0.32));
        glow.setColorAt(0.0, halo);
        halo.setAlphaF(0.0);
        glow.setColorAt(1.0, halo);
        painter->fillRect(bounds, glow);

        QColor grid = leadColor;
        grid.setAlphaF(0.06);
        painter->setPen(QPen(grid, 1.0));
        for (int i = 1; i <= 3; ++i) {
            const qreal y = bounds.height() * (i / 4.0);
            painter->drawLine(QPointF(16.0, y), QPointF(bounds.width() - 16.0, y));
        }
    }

    const QRectF inner = bounds.adjusted(20.0, 20.0, -20.0, -20.0);
    switch (m_mode) {
    case 0:
        paintSpectrumBars(painter, inner, true);
        break;
    case 1:
        paintSpectrumBars(painter, inner, false);
        break;
    case 2:
        paintOscilloscope(painter, inner, true);
        break;
    case 3:
        paintRadialBloom(painter, inner);
        break;
    case 6:
        paintCliampBricks(painter, inner);
        break;
    case 7:
        paintCliampNova(painter, inner);
        break;
    case 8:
        paintCliampTubeAmp(painter, inner);
        break;
    case 9:
        paintCliampNightrider(painter, inner);
        break;
    case 10:
        paintCliampLedBurst(painter, inner);
        break;
    default:
        paintRadialBloom(painter, inner);
        break;
    }
}

// Mode 0: cliamp "Bricks" — classic chunky stacked glowing brick columns with peak-hold bricks.
void VisualizerItem::paintCliampBricks(QPainter *p, const QRectF &rect) {
    constexpr int kCols = 32;
    const qreal slotW = rect.width() / kCols;
    const qreal gapX = qMax(3.0, slotW * 0.18);
    const qreal brickW = qMax(6.0, slotW - gapX);
    const qreal brickH = 10.0;
    const qreal gapY = 4.0;
    const int totalRows = qMax(4, static_cast<int>(rect.height() / (brickH + gapY)));
    const bool isGlow = (m_barStyle == QStringLiteral("glow"));
    const bool isMirror = (m_barStyle == QStringLiteral("mirror"));

    p->setPen(Qt::NoPen);
    for (int c = 0; c < kCols; ++c) {
        const int b0 = (c * AudioAnalysisFrame::kSpectrumBands) / kCols;
        const int b1 = qMax(b0 + 1, ((c + 1) * AudioAnalysisFrame::kSpectrumBands) / kCols);
        qreal level = 0.0;
        qreal peak = 0.0;
        for (int b = b0; b < b1 && b < AudioAnalysisFrame::kSpectrumBands; ++b) {
            level = qMax(level, static_cast<qreal>(m_frame.spectrum[static_cast<size_t>(b)]) * m_sensitivity);
            peak = qMax(peak, static_cast<qreal>(m_frame.peaks[static_cast<size_t>(b)]) * m_sensitivity);
        }
        level = qBound<qreal>(0.02, level, 1.0);
        peak = qBound<qreal>(0.02, peak, 1.0);

        const qreal x = rect.left() + c * slotW + gapX * 0.5;
        const qreal freqT = static_cast<qreal>(c) / static_cast<qreal>(kCols - 1);

        if (isMirror) {
            const int halfRows = totalRows / 2;
            const int lit = qMax(1, static_cast<int>(level * halfRows + 0.5));
            const int pkRow = static_cast<int>(peak * halfRows + 0.5);
            const qreal midY = rect.center().y();
            for (int r = 0; r < halfRows; ++r) {
                const qreal heightT = static_cast<qreal>(r) / static_cast<qreal>(qMax(1, halfRows - 1));
                const bool isLit = (r < lit);
                const bool isPeak = m_peakCaps && (r == pkRow) && (pkRow >= lit);
                const qreal yUp = midY - (r + 1) * (brickH + gapY) + gapY * 0.5;
                const qreal yDn = midY + r * (brickH + gapY) + gapY * 0.5;
                if (isLit || isPeak) {
                    QColor col = samplePalette(freqT, heightT * 0.65);
                    if (isPeak)
                        col = lerpColor(col, QColor(Qt::white), 0.55);
                    if (isGlow) {
                        QColor h = col;
                        h.setAlphaF(0.24);
                        p->setBrush(h);
                        p->drawRoundedRect(QRectF(x - 2, yUp - 2, brickW + 4, brickH + 4), 3, 3);
                        p->drawRoundedRect(QRectF(x - 2, yDn - 2, brickW + 4, brickH + 4), 3, 3);
                    }
                    p->setBrush(col);
                    p->drawRoundedRect(QRectF(x, yUp, brickW, brickH), 2.0, 2.0);
                    p->drawRoundedRect(QRectF(x, yDn, brickW, brickH), 2.0, 2.0);
                } else {
                    QColor off = samplePalette(freqT, 0.0);
                    off.setAlphaF(0.06);
                    p->setBrush(off);
                    p->drawRoundedRect(QRectF(x, yUp, brickW, brickH), 2.0, 2.0);
                    p->drawRoundedRect(QRectF(x, yDn, brickW, brickH), 2.0, 2.0);
                }
            }
            continue;
        }

        const int lit = qMax(1, static_cast<int>(level * totalRows + 0.5));
        const int pkRow = qMin(totalRows - 1, static_cast<int>(peak * totalRows));
        for (int r = 0; r < totalRows; ++r) {
            const qreal y = rect.bottom() - (r + 1) * (brickH + gapY) + gapY;
            if (y < rect.top())
                break;
            const qreal heightT = static_cast<qreal>(r) / static_cast<qreal>(qMax(1, totalRows - 1));
            const bool isLit = (r < lit);
            const bool isPeak = m_peakCaps && (r == pkRow) && (pkRow >= lit);
            if (isLit || isPeak) {
                QColor col = samplePalette(m_palette == QStringLiteral("auto") ? heightT : freqT, heightT * 0.65);
                if (isPeak)
                    col = lerpColor(col, QColor(Qt::white), 0.6);
                if (isGlow) {
                    QColor h = col;
                    h.setAlphaF(0.24);
                    p->setBrush(h);
                    p->drawRoundedRect(QRectF(x - 2, y - 2, brickW + 4, brickH + 4), 3.0, 3.0);
                }
                p->setBrush(col);
                p->drawRoundedRect(QRectF(x, y, brickW, brickH), 2.0, 2.0);
            } else {
                QColor off = samplePalette(freqT, 0.0);
                off.setAlphaF(0.055);
                p->setBrush(off);
                p->drawRoundedRect(QRectF(x, y, brickW, brickH), 2.0, 2.0);
            }
        }
    }
}

// Mode 0 (Hybrid) & Mode 1 (Spectrum)
void VisualizerItem::paintSpectrumBars(QPainter *p, const QRectF &rect, bool withScope) {
    constexpr int kBars = AudioAnalysisFrame::kSpectrumBands;
    const qreal scopeReserve = withScope ? rect.height() * 0.30 : 0.0;
    const QRectF barRect(rect.left(), rect.top() + scopeReserve, rect.width(), rect.height() - scopeReserve);
    const qreal slot = barRect.width() / kBars;
    const qreal gap = qMax(1.5, slot * 0.22);
    const qreal barW = qMax(2.0, slot - gap);
    const bool isMirror = (m_barStyle == QStringLiteral("mirror"));
    const bool isLed = (m_barStyle == QStringLiteral("led"));
    const bool isGlow = (m_barStyle == QStringLiteral("glow"));

    p->setPen(Qt::NoPen);
    for (int i = 0; i < kBars; ++i) {
        const qreal freqT = static_cast<qreal>(i) / static_cast<qreal>(kBars - 1);
        const qreal raw = static_cast<qreal>(m_frame.spectrum[static_cast<size_t>(i)]) * m_sensitivity;
        const qreal level = qBound<qreal>(0.015, raw, 1.0);
        const qreal x = barRect.left() + i * slot + gap * 0.5;
        const QColor barColor = samplePalette(freqT, level * 0.4);

        if (isMirror) {
            const qreal halfH = level * (barRect.height() * 0.48);
            const qreal midY = barRect.center().y();
            QLinearGradient g(x, midY - halfH, x, midY + halfH);
            g.setColorAt(0.0, barColor.lighter(135));
            g.setColorAt(0.5, barColor);
            g.setColorAt(1.0, barColor.darker(120));
            if (isGlow) {
                QColor halo = barColor;
                halo.setAlphaF(0.24);
                p->setBrush(halo);
                p->drawRoundedRect(QRectF(x - 2.0, midY - halfH - 2.0, barW + 4.0, halfH * 2.0 + 4.0), 4.0, 4.0);
            }
            p->setBrush(g);
            p->drawRoundedRect(QRectF(x, midY - halfH, barW, halfH * 2.0), qMin(3.0, barW * 0.4),
                               qMin(3.0, barW * 0.4));
            if (m_peakCaps) {
                const qreal peak =
                    qBound<qreal>(0.02, static_cast<qreal>(m_frame.peaks[static_cast<size_t>(i)]) * m_sensitivity, 1.0);
                if (peak > 0.04) {
                    const qreal pOff = peak * (barRect.height() * 0.48);
                    QColor cap = barColor.lighter(160);
                    cap.setAlphaF(0.92);
                    p->setBrush(cap);
                    p->drawRoundedRect(QRectF(x, qMax(barRect.top(), midY - pOff - 3.0), barW, 2.5), 1.0, 1.0);
                    p->drawRoundedRect(QRectF(x, qMin(barRect.bottom() - 2.5, midY + pOff + 0.5), barW, 2.5), 1.0, 1.0);
                }
            }
            continue;
        }

        const qreal h = level * barRect.height();
        const qreal y = barRect.bottom() - h;

        if (isLed) {
            constexpr qreal kSegH = 5.0;
            constexpr qreal kSegGap = 2.5;
            const int litCount = qMax(1, static_cast<int>(h / (kSegH + kSegGap)));
            for (int seg = 0; seg < litCount; ++seg) {
                const qreal sy = barRect.bottom() - (seg + 1) * (kSegH + kSegGap) + kSegGap;
                if (sy < barRect.top())
                    break;
                const qreal heightRatio = qBound<qreal>(0.0, (barRect.bottom() - sy) / barRect.height(), 1.0);
                QColor segCol = samplePalette(freqT, heightRatio * 0.65);
                segCol.setAlphaF(0.75 + heightRatio * 0.25);
                p->setBrush(segCol);
                p->drawRoundedRect(QRectF(x, sy, barW, kSegH), 1.5, 1.5);
            }
        } else {
            QLinearGradient barGrad(x, barRect.bottom(), x, barRect.top());
            QColor low = barColor.darker(145);
            low.setAlphaF(0.78);
            QColor mid = barColor;
            mid.setAlphaF(0.96);
            QColor high = barColor.lighter(140);
            high.setAlphaF(1.0);
            barGrad.setColorAt(0.0, low);
            barGrad.setColorAt(0.65, mid);
            barGrad.setColorAt(1.0, high);

            if (isGlow) {
                QColor halo = barColor;
                halo.setAlphaF(0.26);
                p->setBrush(halo);
                p->drawRoundedRect(QRectF(x - 2.5, qMax(barRect.top(), y - 3.0), barW + 5.0, h + 3.0), 4.0, 4.0);
            }
            p->setBrush(barGrad);
            p->drawRoundedRect(QRectF(x, y, barW, h), qMin(3.0, barW * 0.4), qMin(3.0, barW * 0.4));
        }

        if (m_peakCaps) {
            const qreal peak = static_cast<qreal>(m_frame.peaks[static_cast<size_t>(i)]) * m_sensitivity;
            if (peak > 0.03) {
                const qreal py = barRect.bottom() - qBound<qreal>(0.02, peak, 1.0) * barRect.height() - 3.0;
                QColor capColor = barColor.lighter(160);
                capColor.setAlphaF(0.94);
                p->setBrush(capColor);
                p->drawRoundedRect(QRectF(x, qMax(barRect.top(), py), barW, 2.5), 1.0, 1.0);
            }
        }
    }

    if (withScope) {
        const QRectF scopeRect(rect.left(), rect.top(), rect.width(), rect.height() * 0.28);
        paintOscilloscope(p, scopeRect, false);
    }
}

// Mode 2: Omelody Radial Bloom
void VisualizerItem::paintRadialBloom(QPainter *p, const QRectF &rect) {
    constexpr int kBars = AudioAnalysisFrame::kSpectrumBands;
    const QPointF center = rect.center();
    const qreal minDim = qMin(rect.width(), rect.height());
    const qreal baseR = minDim * (0.19 + qMin<qreal>(0.10, bassLevel() * 0.065));
    const qreal maxReach = minDim * 0.27;
    const bool isGlow = (m_barStyle == QStringLiteral("glow"));
    const bool isMirror = (m_barStyle == QStringLiteral("mirror"));

    if (m_showGrid || isGlow) {
        QRadialGradient coreGlow(center, baseR * 1.9);
        QColor c0 = samplePalette(0.5, rmsLevel() * 0.5);
        c0.setAlphaF(qBound<qreal>(0.10, (isGlow ? 0.28 : 0.16) + bassLevel() * 0.22, 0.52));
        coreGlow.setColorAt(0.0, c0);
        c0.setAlphaF(0.0);
        coreGlow.setColorAt(1.0, c0);
        p->setPen(Qt::NoPen);
        p->setBrush(coreGlow);
        p->drawEllipse(center, baseR * 1.9, baseR * 1.9);
    }

    QColor ringColor = samplePalette(0.35, rmsLevel() * 0.4);
    ringColor.setAlphaF(qBound<qreal>(0.25, 0.30 + rmsLevel() * 0.45, 0.90));
    p->setPen(QPen(ringColor, isGlow ? 3.0 : 2.0));
    p->setBrush(Qt::NoBrush);
    p->drawEllipse(center, baseR - 6.0, baseR - 6.0);

    for (int i = 0; i < kBars; ++i) {
        const qreal freqT = static_cast<qreal>(i) / static_cast<qreal>(kBars);
        const double angle = freqT * kTwoPi - kTwoPi * 0.25 + m_bloomAngle;
        const qreal level =
            qBound<qreal>(0.04, static_cast<qreal>(m_frame.spectrum[static_cast<size_t>(i)]) * m_sensitivity, 1.0);
        const qreal r0 = isMirror ? qMax<qreal>(baseR * 0.45, baseR - level * maxReach * 0.35) : baseR;
        const qreal r1 = baseR + level * maxReach;
        const QPointF p0(center.x() + std::cos(angle) * r0, center.y() + std::sin(angle) * r0);
        const QPointF p1(center.x() + std::cos(angle) * r1, center.y() + std::sin(angle) * r1);

        QColor ray = samplePalette(freqT, level * 0.55);
        const qreal rayW = qMax(2.2, minDim * 0.0085);
        if (isGlow) {
            QColor halo = ray;
            halo.setAlphaF(0.28);
            p->setPen(QPen(halo, rayW * 2.4, Qt::SolidLine, Qt::RoundCap));
            p->drawLine(p0, p1);
        }
        ray.setAlphaF(0.60 + level * 0.40);
        p->setPen(QPen(ray, rayW, Qt::SolidLine, Qt::RoundCap));
        p->drawLine(p0, p1);

        if (m_peakCaps) {
            const qreal peak =
                qBound<qreal>(0.04, static_cast<qreal>(m_frame.peaks[static_cast<size_t>(i)]) * m_sensitivity, 1.0);
            const qreal pr = baseR + peak * maxReach + 5.0;
            const QPointF dot(center.x() + std::cos(angle) * pr, center.y() + std::sin(angle) * pr);
            QColor cap = ray.lighter(155);
            cap.setAlphaF(0.9);
            p->setPen(Qt::NoPen);
            p->setBrush(cap);
            p->drawEllipse(dot, qMax(1.6, rayW * 0.45), qMax(1.6, rayW * 0.45));
        }
    }

    constexpr int kPts = AudioAnalysisFrame::kWaveformPoints;
    QPainterPath loop;
    for (int i = 0; i <= kPts; ++i) {
        const int idx = i % kPts;
        const double angle = (static_cast<double>(idx) / kPts) * kTwoPi - m_bloomAngle * 0.5;
        const qreal sample =
            qBound<qreal>(-1.0, static_cast<qreal>(m_frame.waveform[static_cast<size_t>(idx)]) * m_sensitivity, 1.0);
        const qreal r = baseR * 0.62 + sample * (baseR * 0.28);
        const QPointF pt(center.x() + std::cos(angle) * r, center.y() + std::sin(angle) * r);
        if (i == 0)
            loop.moveTo(pt);
        else
            loop.lineTo(pt);
    }
    QColor waveCol = samplePalette(0.65, 0.55);
    waveCol.setAlphaF(0.88);
    p->setPen(QPen(waveCol, isGlow ? 2.4 : 1.8));
    p->setBrush(Qt::NoBrush);
    p->drawPath(loop);
}

// Mode 3: Exact C++ 60 FPS port of ~/.config/cliamp/plugins/nova.lua
// Concentric 10-band Braille Light Wall where Braille dots bloom toward center as each ring heats.
void VisualizerItem::paintCliampNova(QPainter *p, const QRectF &rect) {
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPixelSize(16);
    mono.setBold(false);
    p->setFont(mono);

    const int cols = qBound(34, static_cast<int>(rect.width() / 13.0), 86);
    const int rows = qBound(14, static_cast<int>(rect.height() / 20.0), 34);
    const qreal cellW = rect.width() / cols;
    const qreal cellH = rect.height() / rows;
    const bool isGlow = (m_barStyle == QStringLiteral("glow"));
    const bool isDiamond = (m_barStyle == QStringLiteral("mirror"));

    const qreal cx = (cols - 1) * 0.5;
    const qreal cy = (rows - 1) * 0.5;
    const qreal cellAspect = cellW / qMax<qreal>(1.0, cellH);
    const qreal maxDx = cx * cellAspect;
    const qreal maxDy = cy;
    const qreal maxD = isDiamond ? (maxDx + maxDy) : std::sqrt(maxDx * maxDx + maxDy * maxDy);
    const qreal nineOverMax = maxD > 0.0 ? (9.0 / maxD) : 1.0;

    // Gentle breathing floor when silent so Nova's concentric Braille light wall always glows cleanly.
    const bool idle = !m_frame.active;
    std::array<qreal, 10> eff = m_novaEffective;
    std::array<qreal, 10> blm = m_novaBloom;
    if (idle) {
        for (int i = 0; i < 10; ++i) {
            const qreal pulse = 0.24 + 0.18 * std::sin(m_shaderTime * 1.4 - i * 0.55);
            eff[static_cast<size_t>(i)] = qMax(eff[static_cast<size_t>(i)], pulse);
            blm[static_cast<size_t>(i)] = qMax(blm[static_cast<size_t>(i)], pulse * 0.85);
        }
    }

    for (int oy = 0; oy < rows; ++oy) {
        const qreal dy = std::abs(oy - cy);
        const int diry = (oy < cy) ? -1 : ((oy > cy) ? 1 : 0);
        for (int ox = 0; ox < cols; ++ox) {
            const qreal dx = std::abs(ox - cx) * cellAspect;
            const int dirx = (ox < cx) ? -1 : ((ox > cx) ? 1 : 0);
            const qreal d = isDiamond ? (dx + dy) : std::sqrt(dx * dx + dy * dy);
            const qreal pos = qBound<qreal>(0.0, d * nineOverMax, 9.0);
            const int lo = qMin(8, static_cast<int>(pos));
            const qreal frac = pos - lo;

            // Smooth ring-blended level & bloom envelope (from nova.lua ring_blend = true)
            const qreal lvl = eff[static_cast<size_t>(lo)]
                              + (eff[static_cast<size_t>(lo + 1)] - eff[static_cast<size_t>(lo)]) * frac;
            const qreal dlvl = blm[static_cast<size_t>(lo)]
                               + (blm[static_cast<size_t>(lo + 1)] - blm[static_cast<size_t>(lo)]) * frac;

            // Toward-center Braille dot accretion using nova.lua's exact 9-quadrant FILL_ORDERS.
            const int dots = qBound(0, static_cast<int>(dlvl * 8.0 + 0.45), 8);
            quint8 mask = 0x24; // subtle stipple floor (⠤) when dim, thickens to solid ⣿ (0xFF) on peaks
            if (dlvl < 0.08)
                mask = 0x00;
            else {
                mask = 0;
                const auto &order = kNovaFillOrders[dirx + 1][diry + 1];
                const int count = (dirx == 0 && diry == 0) ? ((dots + 3) / 4) * 4
                                  : ((dirx == 0 || diry == 0) ? ((dots + 1) / 2) * 2 : dots);
                for (int k = 0; k < qMin(8, count); ++k)
                    mask |= order[k];
            }
            if (mask == 0)
                continue;

            const QRectF cell(rect.left() + ox * cellW, rect.top() + oy * cellH, cellW, cellH);
            const qreal ringT = pos / 9.0;
            const bool hot = (lvl >= 0.78);
            QColor col = samplePalette(m_palette == QStringLiteral("auto") ? (1.0 - ringT * 0.85) : ringT,
                                       qMax<qreal>(0.0, lvl - 0.45));
            if (hot)
                col = lerpColor(col, QColor(Qt::white), qBound<qreal>(0.25, (lvl - 0.78) * 3.0, 0.85));
            col.setAlphaF(qBound<qreal>(0.18, 0.22 + lvl * 0.78, 1.0));

            if (isGlow && lvl > 0.58) {
                QColor halo = col;
                halo.setAlphaF(qBound<qreal>(0.08, (lvl - 0.55) * 0.35, 0.30));
                p->fillRect(cell.adjusted(-1, -1, 1, 1), halo);
            }
            p->setPen(col);
            p->drawText(cell, Qt::AlignCenter, QString(QChar(0x2800 + mask)));
        }
    }
}

// Mode 4: Exact C++ 60 FPS port of ~/.config/cliamp/plugins/tubeamp.lua
// 10 glowing vintage vacuum tubes with chrome envelopes, amber->red overdrive filaments,
// peak markers (●), VU bars ([▬▬▬··]), and chassis frequency labels (32..16k).
void VisualizerItem::paintCliampTubeAmp(QPainter *p, const QRectF &rect) {
    static const char *kLabels[10] = {"32", "64", "125", "250", "500", "1k", "2k", "4k", "8k", "16k"};
    const bool useCustomPalette = (m_palette != QStringLiteral("classic"));
    const bool isGlow = (m_barStyle == QStringLiteral("glow"));

    const qreal marginX = qMin(rect.width() * 0.06, 48.0);
    const QRectF chassis = rect.adjusted(marginX, 12.0, -marginX, -12.0);
    const qreal tubeSlot = chassis.width() / 10.0;
    const qreal gap = qMax(8.0, tubeSlot * 0.20);
    const qreal tubeW = qMax(24.0, tubeSlot - gap);
    const qreal labelH = 22.0;
    const qreal vuH = 20.0;
    const qreal tubeTop = chassis.top() + 10.0;
    const qreal tubeBot = chassis.bottom() - labelH - vuH - 18.0;
    const qreal tubeH = qMax(60.0, tubeBot - tubeTop);
    const int innerRows = qBound(6, static_cast<int>(tubeH / 16.0), 16);
    const qreal rowH = tubeH / innerRows;

    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPixelSize(13);
    mono.setBold(true);

    // Chrome side chassis rails (║ ... ║)
    const QColor chromeDim = m_background.lightness() > 140 ? QColor("#64748b") : QColor("#52525b");
    const QColor chromeBright = m_background.lightness() > 140 ? QColor("#334155") : QColor("#a1a1aa");
    p->setPen(QPen(chromeDim, 2.0));
    p->drawLine(QPointF(chassis.left() - 10.0, tubeTop), QPointF(chassis.left() - 10.0, tubeBot + vuH + 10.0));
    p->drawLine(QPointF(chassis.right() + 10.0, tubeTop), QPointF(chassis.right() + 10.0, tubeBot + vuH + 10.0));

    for (int i = 0; i < 10; ++i) {
        const qreal level = m_tenSmoothed[static_cast<size_t>(i)];
        const qreal peak = m_tenPeaks[static_cast<size_t>(i)];
        const bool hot = (level >= 0.78);
        const qreal x = chassis.left() + i * tubeSlot + gap * 0.5;
        const QRectF glass(x, tubeTop, tubeW, tubeH);

        // Warm ambient tube glow behind glass envelope
        const QColor tubeCol = useCustomPalette ? samplePalette(i / 9.0, level * 0.65) : tubeAmberColor(qMax(0.18, level), hot);
        if (level > 0.05 || isGlow) {
            QRadialGradient aura(glass.center(), qMax(tubeW, tubeH * 0.55));
            QColor a0 = tubeCol;
            a0.setAlphaF(qBound<qreal>(0.06, (isGlow ? 0.28 : 0.16) * (0.3 + level), 0.42));
            aura.setColorAt(0.0, a0);
            a0.setAlphaF(0.0);
            aura.setColorAt(1.0, a0);
            p->setPen(Qt::NoPen);
            p->setBrush(aura);
            p->drawEllipse(glass.center(), tubeW * 0.95, tubeH * 0.65);
        }

        // Glass tube envelope (╭──╮ / │ │ / ╰──╯)
        QColor glassBg = m_background;
        glassBg.setAlphaF(0.55);
        p->setBrush(glassBg);
        p->setPen(QPen(chromeBright, 1.5));
        p->drawRoundedRect(glass, qMin(14.0, tubeW * 0.35), qMin(14.0, tubeW * 0.35));

        // Filament rows inside tube (░▒▓█ + phosphor afterglow when idle)
        p->setFont(mono);
        const int peakRow = static_cast<int>(std::ceil(peak * innerRows + 0.001));
        for (int r = 1; r <= innerRows; ++r) {
            const qreal rowBot = static_cast<qreal>(r - 1) / innerRows;
            const qreal rowTop = static_cast<qreal>(r) / innerRows;
            qreal fill = 0.0;
            if (level >= rowTop)
                fill = 1.0;
            else if (level > rowBot)
                fill = (level - rowBot) / (rowTop - rowBot);

            const bool isAfterglow = (fill <= 0.0);
            const qreal density = isAfterglow ? 0.22 : fill;
            QString ch = QStringLiteral("░");
            if (density >= 0.85)
                ch = QStringLiteral("█");
            else if (density >= 0.55)
                ch = QStringLiteral("▓");
            else if (density >= 0.25)
                ch = QStringLiteral("▒");

            QColor filCol;
            if (isAfterglow) {
                filCol = useCustomPalette ? samplePalette(i / 9.0, 0.0) : tubeAmberColor(level * 0.18 + 0.06, false);
                filCol.setAlphaF(0.32);
            } else if (useCustomPalette) {
                filCol = samplePalette(i / 9.0, hot ? 0.85 : (rowTop * 0.5));
                if (hot)
                    filCol = lerpColor(filCol, QColor(Qt::white), 0.35);
            } else {
                const qreal hotAmt = hot ? qMin<qreal>(1.0, (level - 0.78) / 0.22 + rowTop * 0.4) : level;
                filCol = tubeAmberColor(hotAmt, hot);
            }

            const QRectF rRect(x + 5.0, tubeBot - r * rowH + 2.0, tubeW - 10.0, rowH - 2.0);
            const int reps = qMax(1, static_cast<int>((tubeW - 12.0) / 8.5));
            p->setPen(filCol);
            p->drawText(rRect, Qt::AlignCenter, ch.repeated(reps));

            if (m_peakCaps && peakRow == r && peak > 0.05 && m_tenPeakAge[static_cast<size_t>(i)] <= 34) {
                p->setPen(hot ? QColor("#ff2a2a") : QColor("#fde047"));
                p->drawText(rRect, Qt::AlignCenter, QStringLiteral("●"));
            }
        }

        // VU meter bar below tube ([▬▬▬··])
        const QRectF vuRect(x, tubeBot + 8.0, tubeW, vuH);
        const int vuSegs = qBound(4, static_cast<int>((tubeW - 8.0) / 7.0), 8);
        const int vuLit = static_cast<int>(level * vuSegs + 0.5);
        const qreal segW = (vuRect.width() - 6.0) / vuSegs;
        for (int s = 0; s < vuSegs; ++s) {
            const QRectF sr(vuRect.left() + 3.0 + s * segW, vuRect.center().y() - 3.0, qMax(2.0, segW - 2.5), 5.0);
            if (s < vuLit) {
                const qreal segLvl = static_cast<qreal>(s) / qMax(1, vuSegs - 1);
                QColor sc = useCustomPalette ? samplePalette(i / 9.0, segLvl * 0.5)
                                             : tubeAmberColor(segLvl, hot && segLvl > 0.7);
                p->setPen(Qt::NoPen);
                p->setBrush(sc);
                p->drawRoundedRect(sr, 1.5, 1.5);
            } else {
                p->setPen(Qt::NoPen);
                p->setBrush(Qt::NoBrush);
                QColor dot = chromeDim;
                dot.setAlphaF(0.45);
                p->setBrush(dot);
                p->drawEllipse(sr.center(), 1.2, 1.2);
            }
        }

        // Frequency chassis label (32 .. 16k)
        QFont lblFont = mono;
        lblFont.setPixelSize(11);
        lblFont.setBold(false);
        p->setFont(lblFont);
        p->setPen(chromeBright);
        p->drawText(QRectF(x, tubeBot + vuH + 10.0, tubeW, labelH), Qt::AlignCenter, QLatin1String(kLabels[i]));
    }
}

// Mode 5: Exact C++ 60 FPS port of ~/.config/cliamp/plugins/nightrider.lua
// K.I.T.T. center-expanding voice-box spectrum with █/· needle texture + ping-pong idle scanner sweep!
void VisualizerItem::paintCliampNightrider(QPainter *p, const QRectF &rect) {
    QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    mono.setPixelSize(14);
    mono.setBold(true);
    p->setFont(mono);

    const int cols = qBound(29, static_cast<int>(rect.width() / 14.0), 75);
    const int rows = qBound(11, static_cast<int>(rect.height() / 19.0), 31);
    const qreal cellW = rect.width() / cols;
    const qreal cellH = rect.height() / rows;
    const int midX = cols / 2;
    const int midY = rows / 2;
    const bool useCustomPalette = (m_palette != QStringLiteral("classic"));
    const bool isGlow = (m_barStyle == QStringLiteral("glow"));

    std::array<qreal, 10> bands{};
    computeTenBands(bands);
    qreal peak = 0.0;
    for (qreal v : bands)
        peak = qMax(peak, v);
    const bool idle = (m_silentFrames >= 18) || !m_frame.active;

    auto drawColumn = [&](int c, int height, const QColor &col) {
        for (int h = 0; h <= height; ++h) {
            const QString ch = (h % 3 == 0) ? QStringLiteral("█") : QStringLiteral("·");
            auto drawAt = [&](int r) {
                if (r < 0 || r >= rows)
                    return;
                const QRectF cell(rect.left() + c * cellW, rect.top() + r * cellH, cellW, cellH);
                if (isGlow && h % 3 == 0) {
                    QColor halo = col;
                    halo.setAlphaF(0.24);
                    p->fillRect(cell.adjusted(-1, -1, 1, 1), halo);
                }
                p->setPen(col);
                p->drawText(cell, Qt::AlignCenter, ch);
            };
            drawAt(midY + h);
            if (h > 0)
                drawAt(midY - h);
        }
    };

    if (idle) {
        // Real-time ping-pong K.I.T.T. scanner sweep when paused/silent (exact nightrider.lua formula)
        const qreal tri = m_nightriderPhase < 1.0 ? m_nightriderPhase : (2.0 - m_nightriderPhase);
        const qreal sweepX = tri * (cols - 1);
        const qreal reach = qMax<qreal>(1.0, cols * 0.40);
        for (int c = 0; c < cols; ++c) {
            if (std::abs(c - midX) % 2 != 0)
                continue;
            const qreal prox = qMax<qreal>(0.0, 1.0 - std::abs(c - sweepX) / reach);
            const int gradIdx = qBound(0, static_cast<int>(prox * 3.0 + 0.5), 3);
            const QColor col = useCustomPalette ? samplePalette(prox, prox * 0.5) : kittColor(gradIdx);
            const int h = static_cast<int>((rows * 0.5) * (0.24 + 0.56 * prox));
            drawColumn(c, h, col);
        }
    } else {
        // Active K.I.T.T. center-expanding voice box
        const int expansion = static_cast<int>(qMin<qreal>(1.0, peak) * (cols * 0.5));
        for (int c = 0; c < cols; ++c) {
            const int dist = std::abs(c - midX);
            if (dist % 2 != 0 || dist > expansion)
                continue;
            const int bandIdx = qBound(0, static_cast<int>((static_cast<qreal>(dist) / (cols * 0.5)) * 10.0), 9);
            const qreal val = qMin<qreal>(1.0, bands[static_cast<size_t>(bandIdx)]);
            const int h = static_cast<int>(val * (rows * 0.5) * 0.92);
            const qreal ratio = expansion > 0 ? static_cast<qreal>(dist) / expansion : 0.0;
            const int gradIdx = qBound(0, 3 - static_cast<int>(ratio * 3.0), 3);
            const QColor col = useCustomPalette ? samplePalette(1.0 - ratio, val * 0.5) : kittColor(gradIdx);
            drawColumn(c, h, col);
        }
    }
}

// Mode 6: Exact C++ 60 FPS port of ~/.config/cliamp/plugins/led-burst.lua
// Horizontal 10-band stereo LED matrix bursting outward from a center divider (■ / ·) with peak hold.
void VisualizerItem::paintCliampLedBurst(QPainter *p, const QRectF &rect) {
    constexpr int kRows = 10;
    const bool useCustomPalette = (m_palette != QStringLiteral("classic"));
    const bool isGlow = (m_barStyle == QStringLiteral("glow"));

    const qreal marginX = qMin(rect.width() * 0.05, 42.0);
    const QRectF board = rect.adjusted(marginX, 16.0, -marginX, -16.0);
    const qreal rowH = board.height() / kRows;
    const qreal centerX = board.center().x();
    const qreal halfW = board.width() * 0.5 - 14.0;
    const int nLeds = qBound(8, static_cast<int>(halfW / 18.0), 26);
    const qreal ledStep = halfW / nLeds;
    const qreal ledSize = qMin(rowH * 0.56, ledStep * 0.64);

    // Center stereo divider (│)
    QColor divCol = useCustomPalette ? samplePalette(0.85, 0.4) : QColor("#ef4444");
    p->setPen(QPen(divCol, 2.2));
    p->drawLine(QPointF(centerX, board.top() + 4.0), QPointF(centerX, board.bottom() - 4.0));

    p->setPen(Qt::NoPen);
    const QColor dimDot = m_background.lightness() > 140 ? QColor(0, 0, 0, 35) : QColor(255, 255, 255, 34);

    for (int r = 0; r < kRows; ++r) {
        const qreal level = m_tenSmoothed[static_cast<size_t>(r)];
        const qreal pk = m_tenPeaks[static_cast<size_t>(r)];
        const int lit = static_cast<int>(level * nLeds + 0.5);
        const int pkCell = static_cast<int>(pk * nLeds + 0.5);
        const qreal cy = board.top() + (r + 0.5) * rowH;

        for (int i = 1; i <= nLeds; ++i) {
            const qreal d = static_cast<qreal>(i - 1) / static_cast<qreal>(qMax(1, nLeds - 1));
            const bool on = (i <= lit);
            const bool isPeak = m_peakCaps && (i == pkCell) && (pkCell > lit) && (pkCell > 0);
            const qreal xLeft = centerX - 10.0 - (i - 0.5) * ledStep;
            const qreal xRight = centerX + 10.0 + (i - 0.5) * ledStep;

            auto drawCell = [&](qreal cx) {
                if (on || isPeak) {
                    QColor col = useCustomPalette ? samplePalette(d, isPeak ? 0.8 : 0.25) : ledTierColor(d);
                    if (isPeak)
                        col = lerpColor(col, QColor(Qt::white), 0.45);
                    if (isGlow) {
                        QColor halo = col;
                        halo.setAlphaF(0.28);
                        p->setBrush(halo);
                        p->drawRoundedRect(QRectF(cx - ledSize * 0.65, cy - ledSize * 0.65,
                                                  ledSize * 1.3, ledSize * 1.3),
                                           3.0, 3.0);
                    }
                    p->setBrush(col);
                    p->drawRoundedRect(QRectF(cx - ledSize * 0.5, cy - ledSize * 0.5, ledSize, ledSize), 2.0, 2.0);
                } else {
                    p->setBrush(dimDot);
                    p->drawEllipse(QPointF(cx, cy), 1.8, 1.8);
                }
            };
            drawCell(xLeft);
            drawCell(xRight);
        }
    }
}

// Mode 2: Real zero-crossing PCM phosphor-trail Oscilloscope
void VisualizerItem::paintOscilloscope(QPainter *p, const QRectF &rect, bool fullHeight) {
    constexpr int kPts = AudioAnalysisFrame::kWaveformPoints;
    const qreal midY = rect.center().y();
    const qreal amp = rect.height() * (fullHeight ? 0.42 : 0.44);
    const QColor lead = samplePalette(0.5, 0.0);

    QColor base = lead;
    base.setAlphaF(0.18);
    p->setPen(QPen(base, 1.0));
    p->drawLine(QPointF(rect.left(), midY), QPointF(rect.right(), midY));

    QLinearGradient strokeGrad(rect.left(), midY, rect.right(), midY);
    strokeGrad.setColorAt(0.0, samplePalette(0.05, 0.2));
    strokeGrad.setColorAt(0.5, samplePalette(0.50, 0.3));
    strokeGrad.setColorAt(1.0, samplePalette(0.95, 0.2));

    auto drawTrace = [&](const std::array<float, kPts> &wave, qreal alpha, qreal widthPx, bool gradient) {
        QPainterPath path;
        for (int i = 0; i < kPts; ++i) {
            const qreal x = rect.left() + (rect.width() * i) / (kPts - 1);
            const qreal sample =
                qBound<qreal>(-1.0, static_cast<qreal>(wave[static_cast<size_t>(i)]) * m_sensitivity, 1.0);
            const qreal y = midY - sample * amp;
            if (i == 0)
                path.moveTo(x, y);
            else
                path.lineTo(x, y);
        }
        p->save();
        p->setOpacity(alpha);
        QPen pen(gradient ? QBrush(strokeGrad) : QBrush(lead), widthPx, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p->setPen(pen);
        p->setBrush(Qt::NoBrush);
        p->drawPath(path);
        p->restore();
    };

    const bool isGlow = (m_barStyle == QStringLiteral("glow"));
    const size_t total = m_history.size();
    for (size_t i = 0; i < total; ++i) {
        const bool newest = (i + 1 == total);
        const qreal age = static_cast<qreal>(i + 1) / static_cast<qreal>(qMax<size_t>(1, total));
        if (newest) {
            drawTrace(m_history[i], isGlow ? 0.42 : 0.28, fullHeight ? (isGlow ? 9.0 : 6.0) : 4.5, true);
            drawTrace(m_history[i], 0.98, fullHeight ? 2.6 : 2.0, true);
        } else {
            drawTrace(m_history[i], age * 0.22, fullHeight ? 1.5 : 1.1, false);
        }
    }

    if (m_history.empty())
        drawTrace(m_frame.waveform, 0.5, 1.6, true);
}

void VisualizerItem::paintMiniRibbon(QPainter *p, const QRectF &rect) {
    // Whisper-subtle, center-symmetrical live spectrum ribbon for the bottom player bar
    // and floating mini-player: bass breathes gently behind transport controls while
    // treble feathers smoothly toward both edges.
    const int bars = qBound(24, static_cast<int>(rect.width() / 11.0), 64);
    const qreal slot = rect.width() / static_cast<qreal>(bars);
    const qreal barW = qMax<qreal>(2.0, slot * 0.52);
    const qreal half = static_cast<qreal>(bars - 1) * 0.5;

    for (int i = 0; i < bars; ++i) {
        // Distance from center (0.0 at center bass, 1.0 at outer treble edges)
        const qreal dist = half > 0.0 ? std::abs(static_cast<qreal>(i) - half) / half : 0.0;
        const int srcIdx = qBound(0, static_cast<int>(dist * (AudioAnalysisFrame::kSpectrumBands - 1)),
                                  AudioAnalysisFrame::kSpectrumBands - 1);
        const qreal raw = qBound<qreal>(0.0, static_cast<qreal>(m_frame.spectrum[static_cast<size_t>(srcIdx)]) * m_sensitivity, 1.0);
        // Smooth raised-cosine edge fade so outer ends dissolve softly into the bar
        const qreal edgeFade = 0.25 + 0.75 * std::cos(dist * 1.38);
        const qreal level = qBound<qreal>(0.04, raw * edgeFade, 1.0);
        const qreal barH = qMax<qreal>(2.0, level * (rect.height() - 2.0));

        const qreal x = rect.left() + i * slot + (slot - barW) * 0.5;
        const qreal y = rect.bottom() - barH;
        const qreal t = static_cast<qreal>(i) / static_cast<qreal>(qMax(1, bars - 1));

        QColor topColor = samplePalette(t, raw);
        topColor.setAlphaF(qBound<qreal>(0.22, 0.28 + raw * 0.62, 0.92) * edgeFade);
        QColor botColor = topColor;
        botColor.setAlphaF(topColor.alphaF() * 0.12);

        QLinearGradient grad(x, y, x, rect.bottom());
        grad.setColorAt(0.0, topColor);
        grad.setColorAt(1.0, botColor);

        p->setPen(Qt::NoPen);
        p->setBrush(grad);
        p->drawRoundedRect(QRectF(x, y, barW, barH), barW * 0.5, barW * 0.5);
    }
}
