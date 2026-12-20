#include "audioengine.h"

#include <QFileInfo>
#include <QUrl>

#include <algorithm>
#include <cmath>
#include <complex>
#include <cstring>

// Keep GLib/GStreamer headers strictly inside this .cpp file so GLib's
// `#define signals` macro never collides with Qt headers.
#undef signals
#include <gst/audio/audio.h>
#include <gst/gst.h>

namespace {

constexpr double kPi = 3.14159265358979323846;

enum SampleFmt {
    FmtUnsupported = 0,
    FmtF32LE = 1,
    FmtS16LE = 2,
    FmtS32LE = 3,
    FmtF64LE = 4,
};

struct ProbeContext {
    AudioEngine *engine = nullptr;
    std::atomic<int> format{FmtUnsupported};
    std::atomic<int> channels{2};
    std::atomic<int> sampleRate{44100};
};

void ensureGstInitialized() {
    static std::atomic<bool> ready{false};
    if (!ready.exchange(true))
        gst_init(nullptr, nullptr);
}

void destroyProbeContext(gpointer data) {
    delete static_cast<ProbeContext *>(data);
}

GstPadProbeReturn onAudioTap(GstPad *, GstPadProbeInfo *info, gpointer userData) {
    auto *ctx = static_cast<ProbeContext *>(userData);
    const GstPadProbeType type = GST_PAD_PROBE_INFO_TYPE(info);

    if (type & GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM) {
        GstEvent *event = GST_PAD_PROBE_INFO_EVENT(info);
        if (event && GST_EVENT_TYPE(event) == GST_EVENT_CAPS) {
            GstCaps *caps = nullptr;
            gst_event_parse_caps(event, &caps);
            if (caps) {
                GstAudioInfo audioInfo;
                if (gst_audio_info_from_caps(&audioInfo, caps)) {
                    int code = FmtUnsupported;
                    switch (GST_AUDIO_INFO_FORMAT(&audioInfo)) {
                    case GST_AUDIO_FORMAT_F32LE:
                        code = FmtF32LE;
                        break;
                    case GST_AUDIO_FORMAT_S16LE:
                        code = FmtS16LE;
                        break;
                    case GST_AUDIO_FORMAT_S32LE:
                        code = FmtS32LE;
                        break;
                    case GST_AUDIO_FORMAT_F64LE:
                        code = FmtF64LE;
                        break;
                    default:
                        code = FmtUnsupported;
                        break;
                    }
                    ctx->format.store(code, std::memory_order_relaxed);
                    ctx->channels.store(qMax(1, GST_AUDIO_INFO_CHANNELS(&audioInfo)), std::memory_order_relaxed);
                    ctx->sampleRate.store(qMax(8000, GST_AUDIO_INFO_RATE(&audioInfo)), std::memory_order_relaxed);
                }
            }
        }
        return GST_PAD_PROBE_OK;
    }

    if (!(type & GST_PAD_PROBE_TYPE_BUFFER) || !ctx->engine->analysisEnabled())
        return GST_PAD_PROBE_OK;

    const int fmt = ctx->format.load(std::memory_order_relaxed);
    if (fmt == FmtUnsupported)
        return GST_PAD_PROBE_OK;

    GstBuffer *buffer = GST_PAD_PROBE_INFO_BUFFER(info);
    if (!buffer)
        return GST_PAD_PROBE_OK;

    GstMapInfo map;
    if (gst_buffer_map(buffer, &map, GST_MAP_READ)) {
        ctx->engine->ingestPcm(map.data, map.size, fmt, ctx->channels.load(std::memory_order_relaxed),
                               ctx->sampleRate.load(std::memory_order_relaxed));
        gst_buffer_unmap(buffer, &map);
    }
    return GST_PAD_PROBE_OK;
}

void onAboutToFinishCallback(GstElement *, gpointer userData) {
    static_cast<AudioEngine *>(userData)->handleAboutToFinish();
}

GstBusSyncReply onBusSyncMessage(GstBus *, GstMessage *message, gpointer userData) {
    auto *engine = static_cast<AudioEngine *>(userData);
    const quint64 gen = engine->playbackGeneration();
    switch (GST_MESSAGE_TYPE(message)) {
    case GST_MESSAGE_EOS:
        QMetaObject::invokeMethod(
            engine, [engine, gen] { engine->onBusEos(gen); }, Qt::QueuedConnection);
        break;
    case GST_MESSAGE_ERROR: {
        GError *err = nullptr;
        gst_message_parse_error(message, &err, nullptr);
        const QString text = err && err->message ? QString::fromUtf8(err->message) : QStringLiteral("Playback error");
        if (err)
            g_error_free(err);
        QMetaObject::invokeMethod(
            engine, [engine, gen, text] { engine->onBusError(gen, text); }, Qt::QueuedConnection);
        break;
    }
    case GST_MESSAGE_BUFFERING: {
        gint percent = 100;
        gst_message_parse_buffering(message, &percent);
        QMetaObject::invokeMethod(
            engine, [engine, gen, percent] { engine->onBusBuffering(gen, percent); }, Qt::QueuedConnection);
        break;
    }
    case GST_MESSAGE_DURATION_CHANGED:
        QMetaObject::invokeMethod(
            engine, [engine, gen] { engine->onBusDurationChanged(gen); }, Qt::QueuedConnection);
        break;
    case GST_MESSAGE_ASYNC_DONE:
        QMetaObject::invokeMethod(
            engine, [engine, gen] { engine->onBusAsyncDone(gen); }, Qt::QueuedConnection);
        break;
    case GST_MESSAGE_STREAM_START:
        QMetaObject::invokeMethod(
            engine, [engine, gen] { engine->onBusStreamStart(gen); }, Qt::QueuedConnection);
        break;
    default:
        break;
    }
    gst_message_unref(message);
    return GST_BUS_DROP;
}

GstBusSyncReply onDeviceMonitorMessage(GstBus *, GstMessage *message, gpointer userData) {
    auto *engine = static_cast<AudioEngine *>(userData);
    const GstMessageType type = GST_MESSAGE_TYPE(message);
    if (type == GST_MESSAGE_DEVICE_ADDED || type == GST_MESSAGE_DEVICE_REMOVED
        || type == GST_MESSAGE_DEVICE_CHANGED) {
        QMetaObject::invokeMethod(engine, &AudioEngine::onDevicesChanged, Qt::QueuedConnection);
    }
    gst_message_unref(message);
    return GST_BUS_DROP;
}

QString deviceIdentifier(GstDevice *device) {
    if (!device)
        return {};
    if (GstStructure *props = gst_device_get_properties(device)) {
        const char *nodeName = gst_structure_get_string(props, "node.name");
        if (!nodeName)
            nodeName = gst_structure_get_string(props, "object.serial");
        QString id = nodeName ? QString::fromUtf8(nodeName) : QString();
        gst_structure_free(props);
        if (!id.isEmpty())
            return id;
    }
    gchar *name = gst_device_get_display_name(device);
    QString fallback = name ? QString::fromUtf8(name) : QString();
    g_free(name);
    return fallback;
}

// Precomputed tables for radix-2 Cooley-Tukey FFT of size 1024 (zero heap allocs, zero per-frame trig).
struct FftTables1024 {
    static constexpr size_t kN = 1024;
    std::array<uint16_t, kN> bitRev{};
    std::array<float, kN> hann{};
    std::array<std::complex<float>, kN / 2> twiddles{};

    FftTables1024() {
        for (size_t i = 0; i < kN; ++i) {
            size_t x = i;
            size_t r = 0;
            for (int b = 0; b < 10; ++b) {
                r = (r << 1) | (x & 1u);
                x >>= 1;
            }
            bitRev[i] = static_cast<uint16_t>(r);
            hann[i] = 0.5f * (1.0f - std::cos(static_cast<float>(2.0 * kPi * static_cast<double>(i) / (kN - 1))));
        }
        for (size_t k = 0; k < kN / 2; ++k) {
            const double angle = -2.0 * kPi * static_cast<double>(k) / static_cast<double>(kN);
            twiddles[k] = {static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle))};
        }
    }
};

const FftTables1024 &fftTables() {
    static const FftTables1024 tables;
    return tables;
}

void fftInPlace1024(std::array<std::complex<float>, 1024> &data) {
    const auto &t = fftTables();
    constexpr size_t n = FftTables1024::kN;
    for (size_t i = 0; i < n; ++i) {
        const size_t j = t.bitRev[i];
        if (i < j)
            std::swap(data[i], data[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const size_t half = len >> 1;
        const size_t step = n / len;
        for (size_t i = 0; i < n; i += len) {
            for (size_t j = 0; j < half; ++j) {
                const auto u = data[i + j];
                const auto v = data[i + j + half] * t.twiddles[j * step];
                data[i + j] = u + v;
                data[i + j + half] = u - v;
            }
        }
    }
}

} // namespace

AudioEngine::AudioEngine(bool useFakeSink, QObject *parent) : QObject(parent), m_useFakeSink(useFakeSink) {
    m_listeningClock.start();
    m_positionTimer.setInterval(250);
    connect(&m_positionTimer, &QTimer::timeout, this, &AudioEngine::refreshTiming);

    m_fadeTimer.setInterval(30);
    connect(&m_fadeTimer, &QTimer::timeout, this, &AudioEngine::updateCrossfade);

    m_outputDevices.append({QString(), tr("System default"), true});
    // Defer GStreamer + PipeWire/PulseAudio probing until prewarm() or Settings opens
    // so cold launch paints the first frame immediately.
}

AudioEngine::~AudioEngine() {
    m_positionTimer.stop();
    m_fadeTimer.stop();
    m_analysisEnabled.store(false, std::memory_order_relaxed);

    if (m_deviceMonitor) {
        if (GstBus *bus = gst_device_monitor_get_bus(m_deviceMonitor)) {
            gst_bus_set_sync_handler(bus, nullptr, nullptr, nullptr);
            gst_object_unref(bus);
        }
        gst_device_monitor_stop(m_deviceMonitor);
        gst_object_unref(m_deviceMonitor);
        m_deviceMonitor = nullptr;
    }

    if (m_playbin) {
        g_signal_handlers_disconnect_by_data(m_playbin, this);
        if (GstBus *bus = gst_element_get_bus(m_playbin)) {
            gst_bus_set_sync_handler(bus, nullptr, nullptr, nullptr);
            gst_object_unref(bus);
        }
        gst_element_set_state(m_playbin, GST_STATE_NULL);
        gst_object_unref(m_playbin);
        m_playbin = nullptr;
        m_rgVolume = nullptr;
        m_rgLimiter = nullptr;
        m_equalizer = nullptr;
        m_fadeVolume = nullptr;
    }
}

QString AudioEngine::statusString() const {
    switch (m_status) {
    case Status::Playing:
        return QStringLiteral("playing");
    case Status::Paused:
        return QStringLiteral("paused");
    case Status::Buffering:
        return QStringLiteral("buffering");
    case Status::Stopped:
    default:
        return QStringLiteral("stopped");
    }
}

void AudioEngine::prewarm() {
    if (m_useFakeSink)
        return;
    if (!m_outputDeviceId.isEmpty())
        ensureDeviceMonitor();
    if (!m_playbin && ensurePipeline(nullptr) && m_playbin) {
        // Bring playbin + audio sink to READY while idle so first Play click starts instantly.
        gst_element_set_state(m_playbin, GST_STATE_READY);
    }
}

void AudioEngine::ensureDeviceMonitor() {
    if (m_useFakeSink || m_deviceMonitor)
        return;
    startDeviceMonitor();
}

void AudioEngine::startDeviceMonitor() {
    if (m_deviceMonitor)
        return;
    ensureGstInitialized();
    m_deviceMonitor = gst_device_monitor_new();
    if (!m_deviceMonitor)
        return;

    GstCaps *caps = gst_caps_new_empty_simple("audio/x-raw");
    gst_device_monitor_add_filter(m_deviceMonitor, "Audio/Sink", caps);
    gst_caps_unref(caps);

    if (GstBus *bus = gst_device_monitor_get_bus(m_deviceMonitor)) {
        gst_bus_set_sync_handler(bus, onDeviceMonitorMessage, this, nullptr);
        gst_object_unref(bus);
    }
    gst_device_monitor_start(m_deviceMonitor);
    refreshOutputDevices();
}

void AudioEngine::refreshOutputDevices() {
    if (!m_useFakeSink && !m_deviceMonitor) {
        startDeviceMonitor();
        return;
    }
    QVector<OutputDevice> list;
    list.append({QString(), tr("System default"), true});

    if (m_deviceMonitor) {
        GList *devices = gst_device_monitor_get_devices(m_deviceMonitor);
        QSet<QString> seen;
        for (GList *it = devices; it != nullptr; it = it->next) {
            auto *dev = static_cast<GstDevice *>(it->data);
            const QString id = deviceIdentifier(dev);
            gchar *display = gst_device_get_display_name(dev);
            const QString label = display ? QString::fromUtf8(display) : id;
            g_free(display);
            if (!id.isEmpty() && !seen.contains(id)) {
                seen.insert(id);
                list.append({id, label, false});
            }
        }
        g_list_free_full(devices, gst_object_unref);
    }

    m_outputDevices = std::move(list);
    Q_EMIT outputDevicesChanged();
}

void AudioEngine::onDevicesChanged() {
    refreshOutputDevices();
}

_GstElement *AudioEngine::createSinkForDevice(const QString &deviceId) {
    if (m_useFakeSink) {
        if (GstElement *sink = gst_element_factory_make("fakesink", "omelody-fakesink")) {
            g_object_set(sink, "sync", TRUE, nullptr);
            return sink;
        }
        return nullptr;
    }

    if (!deviceId.isEmpty()) {
        if (!m_deviceMonitor)
            startDeviceMonitor();
        if (m_deviceMonitor) {
            GList *devices = gst_device_monitor_get_devices(m_deviceMonitor);
            GstElement *matchedSink = nullptr;
            for (GList *it = devices; it != nullptr; it = it->next) {
                auto *dev = static_cast<GstDevice *>(it->data);
                if (deviceIdentifier(dev) == deviceId) {
                    matchedSink = gst_device_create_element(dev, nullptr);
                    break;
                }
            }
            g_list_free_full(devices, gst_object_unref);
            if (matchedSink)
                return matchedSink;
        }
    }

    return gst_element_factory_make("autoaudiosink", "omelody-audiosink");
}

_GstElement *AudioEngine::buildAudioFilterBin() {
    GstElement *bin = gst_bin_new("omelody-dsp");
    if (!bin)
        return nullptr;

    GstElement *convert1 = gst_element_factory_make("audioconvert", "omelody-conv1");
    GstElement *eq = gst_element_factory_make("equalizer-10bands", "omelody-eq");
    GstElement *fadeVol = gst_element_factory_make("volume", "omelody-fadevol");
    GstElement *tap = gst_element_factory_make("identity", "omelody-tap");
    if (!convert1 || !tap) {
        if (convert1)
            gst_object_unref(convert1);
        if (eq)
            gst_object_unref(eq);
        if (fadeVol)
            gst_object_unref(fadeVol);
        if (tap)
            gst_object_unref(tap);
        gst_object_unref(bin);
        return nullptr;
    }

    g_object_set(tap, "signal-handoffs", FALSE, nullptr);
    if (GstPad *srcPad = gst_element_get_static_pad(tap, "src")) {
        auto *ctx = new ProbeContext;
        ctx->engine = this;
        gst_pad_add_probe(
            srcPad, static_cast<GstPadProbeType>(GST_PAD_PROBE_TYPE_BUFFER | GST_PAD_PROBE_TYPE_EVENT_DOWNSTREAM),
            onAudioTap, ctx, destroyProbeContext);
        gst_object_unref(srcPad);
    }

    QVector<GstElement *> chain;
    chain.append(convert1);

    m_rgVolume = nullptr;
    m_rgLimiter = nullptr;
    m_filterHasReplayGain = (m_replayGainMode != QStringLiteral("off"));
    if (m_filterHasReplayGain) {
        if (GstElement *rgv = gst_element_factory_make("rgvolume", "omelody-rgv")) {
            m_rgVolume = rgv;
            chain.append(rgv);
            if (GstElement *rgl = gst_element_factory_make("rglimiter", "omelody-rgl")) {
                m_rgLimiter = rgl;
                chain.append(rgl);
            }
        }
    }

    m_equalizer = eq;
    if (eq)
        chain.append(eq);

    m_fadeVolume = fadeVol;
    if (fadeVol) {
        g_object_set(fadeVol, "volume", 1.0, nullptr);
        chain.append(fadeVol);
    }

    chain.append(tap);

    for (GstElement *el : chain)
        gst_bin_add(GST_BIN(bin), el);

    for (int i = 0; i + 1 < chain.size(); ++i) {
        if (!gst_element_link(chain[i], chain[i + 1])) {
            gst_object_unref(bin);
            m_rgVolume = nullptr;
            m_rgLimiter = nullptr;
            m_equalizer = nullptr;
            m_fadeVolume = nullptr;
            return nullptr;
        }
    }

    if (GstPad *sinkPad = gst_element_get_static_pad(chain.first(), "sink")) {
        gst_element_add_pad(bin, gst_ghost_pad_new("sink", sinkPad));
        gst_object_unref(sinkPad);
    }
    if (GstPad *srcPad = gst_element_get_static_pad(chain.last(), "src")) {
        gst_element_add_pad(bin, gst_ghost_pad_new("src", srcPad));
        gst_object_unref(srcPad);
    }

    applyReplayGainProperties();
    applyEqualizerProperties();
    return bin;
}

bool AudioEngine::ensurePipeline(QString *error) {
    if (m_playbin)
        return true;

    ensureGstInitialized();

    m_playbin = gst_element_factory_make("playbin", "omelody-playbin");
    if (!m_playbin) {
        if (error)
            *error = QStringLiteral("GStreamer playbin is not available. Install gst-plugins-base.");
        return false;
    }

    // Audio-only playback flags (GST_PLAY_FLAG_AUDIO | GST_PLAY_FLAG_SOFT_VOLUME = 0x12).
    g_object_set(m_playbin, "flags", 0x00000012, nullptr);

    if (GstElement *sink = createSinkForDevice(m_outputDeviceId))
        g_object_set(m_playbin, "audio-sink", sink, nullptr);

    if (GstElement *filter = buildAudioFilterBin())
        g_object_set(m_playbin, "audio-filter", filter, nullptr);

    g_signal_connect(m_playbin, "about-to-finish", G_CALLBACK(onAboutToFinishCallback), this);

    if (GstBus *bus = gst_element_get_bus(m_playbin)) {
        gst_bus_set_sync_handler(bus, onBusSyncMessage, this, nullptr);
        gst_object_unref(bus);
    }

    g_object_set(m_playbin, "volume", m_volume, "mute", m_muted ? TRUE : FALSE, nullptr);
    return true;
}

bool AudioEngine::playFile(const QString &filePath, int fallbackDurationSeconds, double startPositionSeconds,
                           bool fadeIn, QString *error) {
    const QFileInfo fi(filePath);
    if (!fi.exists() || !fi.isFile()) {
        if (error)
            *error = QStringLiteral("File is unavailable: %1").arg(filePath);
        return false;
    }
    if (!ensurePipeline(error))
        return false;

    m_playbackGeneration.fetch_add(1, std::memory_order_acq_rel);
    m_gaplessQueued.store(false, std::memory_order_relaxed);
    m_crossfadeTriggered = false;
    m_currentFilePath = filePath;
    m_currentFallbackDuration = fallbackDurationSeconds;
    const bool hasResumeSeek = std::isfinite(startPositionSeconds) && startPositionSeconds > 0.5;
    m_pendingSeekSeconds = hasResumeSeek ? qMin(startPositionSeconds, 86400.0 * 30.0) : -1.0;
    m_playAfterPendingSeek = hasResumeSeek;

    const QByteArray uri = QUrl::fromLocalFile(filePath).toEncoded();
    gst_element_set_state(m_playbin, GST_STATE_READY);
    g_object_set(m_playbin, "uri", uri.constData(), nullptr);

    if (m_fadeVolume) {
        if (fadeIn && m_crossfadeSeconds > 0.1) {
            m_fadingIn = true;
            m_fadeElapsed = 0.0;
            g_object_set(m_fadeVolume, "volume", 0.0, nullptr);
            m_fadeTimer.start();
        } else {
            m_fadingIn = false;
            g_object_set(m_fadeVolume, "volume", 1.0, nullptr);
            if (m_crossfadeSeconds > 0.1)
                m_fadeTimer.start();
            else
                m_fadeTimer.stop();
        }
    }

    // When resuming at a saved position, preroll in PAUSED so onBusAsyncDone() can seek
    // cleanly before audible playback starts (eliminates 0:00 audio blip & double preroll).
    const GstState targetState = hasResumeSeek ? GST_STATE_PAUSED : GST_STATE_PLAYING;
    const GstStateChangeReturn ret = gst_element_set_state(m_playbin, targetState);
    if (ret == GST_STATE_CHANGE_FAILURE) {
        m_pendingSeekSeconds = -1.0;
        m_playAfterPendingSeek = false;
        if (error)
            *error = QStringLiteral("GStreamer could not start playback.");
        return false;
    }

    resetAnalysisBuffers();
    m_listeningProgress.reset();
    m_status = Status::Playing;
    m_positionSeconds = hasResumeSeek ? m_pendingSeekSeconds : 0.0;
    m_durationSeconds = fallbackDurationSeconds > 0 ? static_cast<double>(fallbackDurationSeconds) : 0.0;
    m_positionTimer.start();

    Q_EMIT statusChanged();
    Q_EMIT positionChanged();
    Q_EMIT durationChanged();
    return true;
}

bool AudioEngine::pause(QString *error) {
    if (!m_playbin || m_status == Status::Stopped)
        return true;
    if (gst_element_set_state(m_playbin, GST_STATE_PAUSED) == GST_STATE_CHANGE_FAILURE) {
        if (error)
            *error = QStringLiteral("Could not pause playback.");
        return false;
    }
    m_positionTimer.stop();
    m_fadeTimer.stop();
    m_status = Status::Paused;
    m_listeningProgress.reset();
    Q_EMIT statusChanged();
    return true;
}

bool AudioEngine::resume(QString *error) {
    if (!m_playbin)
        return false;
    if (gst_element_set_state(m_playbin, GST_STATE_PLAYING) == GST_STATE_CHANGE_FAILURE) {
        if (error)
            *error = QStringLiteral("Could not resume playback.");
        return false;
    }
    m_status = Status::Playing;
    m_listeningProgress.reset();
    m_positionTimer.start();
    if (m_crossfadeSeconds > 0.1 || m_fadingIn)
        m_fadeTimer.start();
    Q_EMIT statusChanged();
    return true;
}

void AudioEngine::stop() {
    m_playbackGeneration.fetch_add(1, std::memory_order_acq_rel);
    m_listeningProgress.reset();
    m_positionTimer.stop();
    m_fadeTimer.stop();
    m_playbackGeneration.fetch_add(1, std::memory_order_acq_rel);
    m_gaplessQueued.store(false, std::memory_order_relaxed);
    m_pendingSeekSeconds = -1.0;
    m_playAfterPendingSeek = false;
    m_fadingIn = false;
    m_crossfadeTriggered = false;
    if (m_playbin)
        gst_element_set_state(m_playbin, GST_STATE_NULL);
    resetAnalysisBuffers();
    m_status = Status::Stopped;
    m_positionSeconds = 0.0;
    Q_EMIT statusChanged();
    Q_EMIT positionChanged();
}

bool AudioEngine::seek(double positionSeconds, QString *error) {
    if (!m_playbin || m_status == Status::Stopped || !std::isfinite(positionSeconds))
        return false;
    constexpr double kMaxSeekSeconds = 86400.0 * 30.0;
    const double upper = m_durationSeconds > 0.0 ? m_durationSeconds : kMaxSeekSeconds;
    const double clamped = qBound(0.0, positionSeconds, upper);
    const gint64 ns = static_cast<gint64>(clamped * 1e9);
    if (!gst_element_seek_simple(m_playbin, GST_FORMAT_TIME,
                                 static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT), ns)) {
        if (error)
            *error = QStringLiteral("GStreamer could not seek in this track.");
        return false;
    }
    resetAnalysisBuffers();
    m_pendingSeekSeconds = -1.0;
    m_playAfterPendingSeek = false;
    m_gaplessQueued.store(false, std::memory_order_relaxed);
    m_crossfadeTriggered = false;
    m_listeningProgress.reset();
    if (m_fadeVolume && !m_fadingIn)
        g_object_set(m_fadeVolume, "volume", 1.0, nullptr);
    m_positionSeconds = clamped;
    Q_EMIT positionChanged();
    return true;
}

void AudioEngine::setVolume(double volume) {
    if (!std::isfinite(volume))
        return;
    m_volume = qBound(0.0, volume, 1.0);
    if (m_playbin)
        g_object_set(m_playbin, "volume", m_volume, nullptr);
}

void AudioEngine::setMuted(bool muted) {
    m_muted = muted;
    if (m_playbin)
        g_object_set(m_playbin, "mute", m_muted ? TRUE : FALSE, nullptr);
}

void AudioEngine::setAnalysisEnabled(bool enabled) {
    m_analysisEnabled.store(enabled, std::memory_order_relaxed);
    if (!enabled)
        resetAnalysisBuffers();
}

void AudioEngine::acquireAnalysis() {
    ++m_analysisConsumers;
    if (m_analysisConsumers == 1)
        setAnalysisEnabled(true);
}

void AudioEngine::releaseAnalysis() {
    if (m_analysisConsumers > 0)
        --m_analysisConsumers;
    if (m_analysisConsumers == 0)
        setAnalysisEnabled(false);
}

void AudioEngine::setGapless(bool enabled) {
    m_gapless.store(enabled, std::memory_order_relaxed);
    if (enabled && m_crossfadeSeconds > 0.0)
        setCrossfadeSeconds(0.0);
}

void AudioEngine::setNextFile(const QString &filePath) {
    QMutexLocker lock(&m_nextUriMutex);
    if (!filePath.isEmpty() && QFileInfo::exists(filePath) && QFileInfo(filePath).isFile())
        m_nextUri = QUrl::fromLocalFile(filePath).toEncoded();
    else
        m_nextUri.clear();
}

void AudioEngine::setCrossfadeSeconds(double seconds) {
    m_crossfadeSeconds = qBound(0.0, seconds, 12.0);
    if (m_crossfadeSeconds > 0.1) {
        m_gapless.store(false, std::memory_order_relaxed);
        if (m_status == Status::Playing)
            m_fadeTimer.start();
    } else {
        m_fadeTimer.stop();
        m_fadingIn = false;
        m_crossfadeTriggered = false;
        if (m_fadeVolume)
            g_object_set(m_fadeVolume, "volume", 1.0, nullptr);
    }
}

void AudioEngine::setReplayGain(const QString &mode, double preampDb) {
    const QString cleanMode =
        (mode == QStringLiteral("track") || mode == QStringLiteral("album")) ? mode : QStringLiteral("off");
    const double cleanPreamp = qBound(-12.0, preampDb, 12.0);
    const bool needsFilterSwap = (cleanMode != QStringLiteral("off")) != m_filterHasReplayGain;

    m_replayGainMode = cleanMode;
    m_replayGainPreamp = cleanPreamp;

    if (!m_playbin)
        return;

    if (needsFilterSwap) {
        rebuildFilterAndRestore();
    } else {
        applyReplayGainProperties();
    }
}

void AudioEngine::setEqualizer(bool enabled, const QVector<double> &bandsDb) {
    m_eqEnabled = enabled;
    m_eqBands.resize(10);
    for (int i = 0; i < 10; ++i)
        m_eqBands[i] = i < bandsDb.size() ? qBound(-12.0, bandsDb[i], 12.0) : 0.0;
    applyEqualizerProperties();
}

void AudioEngine::applyReplayGainProperties() {
    if (m_rgVolume) {
        g_object_set(m_rgVolume, "album-mode", m_replayGainMode == QStringLiteral("album") ? TRUE : FALSE, "pre-amp",
                     m_replayGainPreamp, "fallback-gain", 0.0, nullptr);
    }
    if (m_rgLimiter)
        g_object_set(m_rgLimiter, "enabled", TRUE, nullptr);
}

void AudioEngine::applyEqualizerProperties() {
    if (!m_equalizer)
        return;
    for (int i = 0; i < 10; ++i) {
        const QByteArray prop = QByteArray("band") + QByteArray::number(i);
        const double gain = m_eqEnabled ? m_eqBands[i] : 0.0;
        g_object_set(m_equalizer, prop.constData(), gain, nullptr);
    }
}

void AudioEngine::rebuildFilterAndRestore() {
    m_listeningProgress.reset();
    if (!m_playbin)
        return;
    const Status prevStatus = m_status;
    const double savedPos = m_positionSeconds;

    m_playbackGeneration.fetch_add(1, std::memory_order_acq_rel);
    gst_element_set_state(m_playbin, GST_STATE_NULL);
    if (GstElement *filter = buildAudioFilterBin())
        g_object_set(m_playbin, "audio-filter", filter, nullptr);

    if (prevStatus == Status::Playing || prevStatus == Status::Paused) {
        m_pendingSeekSeconds = savedPos > 0.5 ? savedPos : -1.0;
        gst_element_set_state(m_playbin, prevStatus == Status::Playing ? GST_STATE_PLAYING : GST_STATE_PAUSED);
    }
}

bool AudioEngine::setOutputDevice(const QString &deviceId, QString *error) {
    if (m_outputDeviceId == deviceId)
        return true;
    const QString prevDeviceId = m_outputDeviceId;
    m_outputDeviceId = deviceId;
    m_listeningProgress.reset();

    if (!m_playbin)
        return true;

    const Status prevStatus = m_status;
    const double savedPos = m_positionSeconds;

    m_playbackGeneration.fetch_add(1, std::memory_order_acq_rel);
    gst_element_set_state(m_playbin, GST_STATE_NULL);
    if (GstElement *sink = createSinkForDevice(m_outputDeviceId)) {
        g_object_set(m_playbin, "audio-sink", sink, nullptr);
    } else {
        m_outputDeviceId = prevDeviceId;
        m_positionTimer.stop();
        m_fadeTimer.stop();
        m_status = Status::Stopped;
        Q_EMIT statusChanged();
        if (error)
            *error = QStringLiteral("Could not initialize selected audio output device.");
        return false;
    }

    if (prevStatus == Status::Playing || prevStatus == Status::Paused) {
        m_pendingSeekSeconds = savedPos > 0.5 ? savedPos : -1.0;
        if (gst_element_set_state(m_playbin, prevStatus == Status::Playing ? GST_STATE_PLAYING : GST_STATE_PAUSED)
            == GST_STATE_CHANGE_FAILURE) {
            m_positionTimer.stop();
            m_fadeTimer.stop();
            m_status = Status::Stopped;
            Q_EMIT statusChanged();
            if (error)
                *error = QStringLiteral("Audio output device failed to start.");
            return false;
        }
    }
    return true;
}

void AudioEngine::handleAboutToFinish() {
    if (!m_gapless.load(std::memory_order_relaxed) || !m_playbin)
        return;
    QByteArray next;
    {
        QMutexLocker lock(&m_nextUriMutex);
        next = m_nextUri;
        m_nextUri.clear();
    }
    if (next.isEmpty())
        return;
    m_gaplessQueued.store(true, std::memory_order_relaxed);
    g_object_set(m_playbin, "uri", next.constData(), nullptr);
}

void AudioEngine::onBusStreamStart(quint64 generation) {
    if (generation != m_playbackGeneration.load(std::memory_order_acquire))
        return;
    if (!m_gaplessQueued.exchange(false, std::memory_order_relaxed))
        return;
    m_listeningProgress.reset();
    m_positionSeconds = 0.0;
    Q_EMIT gaplessTransitioned();
    refreshTiming();
    Q_EMIT positionChanged();
}

void AudioEngine::onBusAsyncDone(quint64 generation) {
    if (generation != m_playbackGeneration.load(std::memory_order_acquire))
        return;
    if (m_pendingSeekSeconds > 0.0 && m_playbin) {
        const double target = m_pendingSeekSeconds;
        const bool shouldPlay = m_playAfterPendingSeek;
        m_pendingSeekSeconds = -1.0;
        m_playAfterPendingSeek = false;
        m_listeningProgress.reset();
        const gint64 ns = static_cast<gint64>(qBound(0.0, target, 86400.0 * 30.0) * 1e9);
        gst_element_seek_simple(m_playbin, GST_FORMAT_TIME,
                                static_cast<GstSeekFlags>(GST_SEEK_FLAG_FLUSH | GST_SEEK_FLAG_KEY_UNIT), ns);
        if (shouldPlay && m_status == Status::Playing)
            gst_element_set_state(m_playbin, GST_STATE_PLAYING);
    }
    refreshTiming();
}

void AudioEngine::updateCrossfade() {
    if (!m_fadeVolume || m_status != Status::Playing) {
        m_fadeTimer.stop();
        return;
    }

    if (m_fadingIn) {
        m_fadeElapsed += 0.03;
        const double fadeInDur = qMin(m_crossfadeSeconds, 2.0);
        const double frac = fadeInDur > 0.0 ? qBound(0.0, m_fadeElapsed / fadeInDur, 1.0) : 1.0;
        g_object_set(m_fadeVolume, "volume", frac, nullptr);
        if (frac >= 1.0)
            m_fadingIn = false;
        return;
    }

    if (m_crossfadeSeconds <= 0.1 || m_durationSeconds < m_crossfadeSeconds * 2.0) {
        g_object_set(m_fadeVolume, "volume", 1.0, nullptr);
        return;
    }

    gint64 pos = 0;
    if (m_playbin && gst_element_query_position(m_playbin, GST_FORMAT_TIME, &pos) && pos >= 0) {
        const double posSec = static_cast<double>(pos) / 1e9;
        const double remaining = m_durationSeconds - posSec;
        if (remaining <= m_crossfadeSeconds && remaining > 0.0) {
            const double frac = qBound(0.0, remaining / m_crossfadeSeconds, 1.0);
            g_object_set(m_fadeVolume, "volume", frac, nullptr);
            if (remaining <= 0.12 && !m_crossfadeTriggered) {
                m_crossfadeTriggered = true;
                Q_EMIT endOfStream();
            }
        } else if (remaining > m_crossfadeSeconds) {
            g_object_set(m_fadeVolume, "volume", 1.0, nullptr);
        }
    }
}

void AudioEngine::refreshTiming() {
    if (!m_playbin || m_status != Status::Playing)
        return;

    gint64 pos = 0;
    if (gst_element_query_position(m_playbin, GST_FORMAT_TIME, &pos) && pos >= 0) {
        const double seconds = static_cast<double>(pos) / 1e9;
        const qint64 listened = m_listeningProgress.sample(pos / GST_MSECOND, m_listeningClock.elapsed());
        if (listened > 0)
            Q_EMIT listeningProgress(listened);
        if (std::abs(seconds - m_positionSeconds) >= 0.05) {
            m_positionSeconds = seconds;
            Q_EMIT positionChanged();
        }
    }

    gint64 dur = 0;
    if (gst_element_query_duration(m_playbin, GST_FORMAT_TIME, &dur) && dur > 0) {
        const double seconds = static_cast<double>(dur) / 1e9;
        if (std::abs(seconds - m_durationSeconds) >= 0.2) {
            m_durationSeconds = seconds;
            Q_EMIT durationChanged();
        }
    }
}

void AudioEngine::onBusEos(quint64 generation) {
    if (generation != m_playbackGeneration.load(std::memory_order_acquire))
        return;
    m_positionTimer.stop();
    m_fadeTimer.stop();
    if (m_crossfadeTriggered) {
        m_crossfadeTriggered = false;
        return;
    }
    Q_EMIT endOfStream();
}

void AudioEngine::onBusError(quint64 generation, const QString &message) {
    if (generation != m_playbackGeneration.load(std::memory_order_acquire))
        return;
    m_positionTimer.stop();
    m_fadeTimer.stop();
    Q_EMIT playbackError(message);
}

void AudioEngine::onBusBuffering(quint64 generation, int percent) {
    if (generation != m_playbackGeneration.load(std::memory_order_acquire))
        return;
    if (m_status == Status::Stopped || m_status == Status::Paused)
        return;
    const Status next = percent < 100 ? Status::Buffering : Status::Playing;
    if (next != m_status) {
        m_listeningProgress.reset();
        m_status = next;
        if (m_status == Status::Playing)
            m_positionTimer.start();
        else
            m_positionTimer.stop();
        Q_EMIT statusChanged();
    }
}

void AudioEngine::onBusDurationChanged(quint64 generation) {
    if (generation != m_playbackGeneration.load(std::memory_order_acquire))
        return;
    refreshTiming();
}

void AudioEngine::resetAnalysisBuffers() {
    QMutexLocker lock(&m_pcmMutex);
    m_pcmRing.fill(0.0f);
    m_pcmWritePos = 0;
    m_latestLeftRms = 0.0f;
    m_latestRightRms = 0.0f;
    m_hasNewAudio = false;
    m_smoothed = AudioAnalysisFrame{};
}

void AudioEngine::ingestPcm(const void *data, size_t size, int formatCode, int channels, int sampleRate) {
    // Never block the GStreamer audio streaming thread!
    if (!m_pcmMutex.tryLock())
        return;

    const int ch = qMax(1, channels);
    m_sampleRate = qMax(8000, sampleRate);

    auto sampleAt = [&](size_t idx) -> float {
        switch (formatCode) {
        case FmtF32LE: {
            float v = 0.0f;
            std::memcpy(&v, static_cast<const char *>(data) + idx * sizeof(float), sizeof(float));
            return std::isfinite(v) ? qBound(-1.0f, v, 1.0f) : 0.0f;
        }
        case FmtS16LE: {
            int16_t v = 0;
            std::memcpy(&v, static_cast<const char *>(data) + idx * sizeof(int16_t), sizeof(int16_t));
            return static_cast<float>(v) / 32768.0f;
        }
        case FmtS32LE: {
            int32_t v = 0;
            std::memcpy(&v, static_cast<const char *>(data) + idx * sizeof(int32_t), sizeof(int32_t));
            return static_cast<float>(v) / 2147483648.0f;
        }
        case FmtF64LE: {
            double v = 0.0;
            std::memcpy(&v, static_cast<const char *>(data) + idx * sizeof(double), sizeof(double));
            return std::isfinite(v) ? qBound(-1.0f, static_cast<float>(v), 1.0f) : 0.0f;
        }
        default:
            return 0.0f;
        }
    };

    size_t bytesPerSample = 0;
    switch (formatCode) {
    case FmtF32LE:
    case FmtS32LE:
        bytesPerSample = 4;
        break;
    case FmtS16LE:
        bytesPerSample = 2;
        break;
    case FmtF64LE:
        bytesPerSample = 8;
        break;
    default:
        m_pcmMutex.unlock();
        return;
    }

    const size_t totalFrames = size / (bytesPerSample * static_cast<size_t>(ch));
    if (totalFrames == 0) {
        m_pcmMutex.unlock();
        return;
    }

    const size_t startFrame = totalFrames > static_cast<size_t>(kFftSize)
                                  ? (totalFrames - static_cast<size_t>(kFftSize))
                                  : 0;

    double sumL = 0.0;
    double sumR = 0.0;
    size_t counted = 0;
    for (size_t f = startFrame; f < totalFrames; ++f) {
        const size_t base = f * static_cast<size_t>(ch);
        const float left = sampleAt(base);
        const float right = ch >= 2 ? sampleAt(base + 1) : left;
        float mono = 0.0f;
        if (ch == 1) {
            mono = left;
        } else if (ch == 2) {
            mono = 0.5f * (left + right);
        } else {
            // Include center/LFE/surround channels in the FFT downmix so multi-channel tracks never drop out.
            float sum = left + right;
            for (int c = 2; c < ch; ++c)
                sum += sampleAt(base + static_cast<size_t>(c));
            mono = sum / static_cast<float>(ch);
        }
        m_pcmRing[m_pcmWritePos] = mono;
        m_pcmWritePos = (m_pcmWritePos + 1) & (kFftSize - 1);
        sumL += static_cast<double>(left) * left;
        sumR += static_cast<double>(right) * right;
        ++counted;
    }

    if (counted > 0) {
        m_latestLeftRms = static_cast<float>(std::sqrt(sumL / static_cast<double>(counted)));
        m_latestRightRms = static_cast<float>(std::sqrt(sumR / static_cast<double>(counted)));
        m_hasNewAudio = true;
    }
    m_pcmMutex.unlock();
}

void AudioEngine::computeLogSpectrum(const float *pcm, int count, int sampleRate,
                                     std::array<float, AudioAnalysisFrame::kSpectrumBands> &outBands) {
    outBands.fill(0.0f);
    if (!pcm || count < 64)
        return;

    constexpr int n = kFftSize;
    std::array<std::complex<float>, n> fft{};
    const auto &tables = fftTables();
    const int useCount = qMin(count, n);
    if (useCount == n) {
        for (int i = 0; i < n; ++i)
            fft[static_cast<size_t>(i)] = {pcm[i] * tables.hann[static_cast<size_t>(i)], 0.0f};
    } else {
        for (int i = 0; i < useCount; ++i) {
            const float hann = 0.5f * (1.0f - std::cos(static_cast<float>(2.0 * kPi * i / (useCount - 1))));
            fft[static_cast<size_t>(i)] = {pcm[i] * hann, 0.0f};
        }
    }

    fftInPlace1024(fft);

    const int nyquistBin = n / 2;
    const int safeSr = qMax(8000, sampleRate);

    // Cache log-spaced frequency bin edges per sample rate (thread-local, lock-free).
    thread_local int cachedSr = 0;
    thread_local std::array<std::pair<int, int>, AudioAnalysisFrame::kSpectrumBands> bandBins{};
    if (cachedSr != safeSr) {
        cachedSr = safeSr;
        const double sr = static_cast<double>(safeSr);
        const double minFreq = 32.0;
        const double maxFreq = qMin(16500.0, sr * 0.48);
        const double ratio = maxFreq / minFreq;
        for (int band = 0; band < AudioAnalysisFrame::kSpectrumBands; ++band) {
            const double f0 = minFreq * std::pow(ratio, static_cast<double>(band) / AudioAnalysisFrame::kSpectrumBands);
            const double f1 =
                minFreq * std::pow(ratio, static_cast<double>(band + 1) / AudioAnalysisFrame::kSpectrumBands);
            const int b0 = qBound(1, static_cast<int>(std::floor(f0 * n / sr)), nyquistBin - 1);
            const int b1 = qBound(b0 + 1, static_cast<int>(std::ceil(f1 * n / sr)), nyquistBin);
            bandBins[static_cast<size_t>(band)] = {b0, b1};
        }
    }

    constexpr float kNormInv = 1.0f / (static_cast<float>(n) * 0.25f);
    for (int band = 0; band < AudioAnalysisFrame::kSpectrumBands; ++band) {
        const auto [b0, b1] = bandBins[static_cast<size_t>(band)];
        float mag = 0.0f;
        for (int b = b0; b < b1; ++b) {
            const float m = std::abs(fft[static_cast<size_t>(b)]) * kNormInv;
            mag = qMax(mag, m);
        }

        const float db = 20.0f * std::log10(qMax(mag, 1e-6f));
        const float tilt = static_cast<float>(band) / AudioAnalysisFrame::kSpectrumBands * 6.0f;
        outBands[static_cast<size_t>(band)] = qBound(0.0f, (db + 66.0f + tilt) / 66.0f, 1.0f);
    }
}

AudioAnalysisFrame AudioEngine::sampleAnalysis() {
    if (m_status != Status::Playing || !m_analysisEnabled.load(std::memory_order_relaxed)) {
        for (int i = 0; i < AudioAnalysisFrame::kSpectrumBands; ++i) {
            m_smoothed.spectrum[static_cast<size_t>(i)] *= 0.80f;
            m_smoothed.peaks[static_cast<size_t>(i)] =
                qMax(0.0f, m_smoothed.peaks[static_cast<size_t>(i)] - 0.015f);
        }
        for (float &s : m_smoothed.waveform)
            s *= 0.78f;
        m_smoothed.rms *= 0.80f;
        m_smoothed.peak *= 0.80f;
        m_smoothed.leftRms *= 0.80f;
        m_smoothed.rightRms *= 0.80f;
        m_smoothed.bass *= 0.80f;
        m_smoothed.mid *= 0.80f;
        m_smoothed.treble *= 0.80f;
        m_smoothed.active = false;
        return m_smoothed;
    }

    std::array<float, kFftSize> linear{};
    int sampleRate = 44100;
    float leftRms = 0.0f;
    float rightRms = 0.0f;
    bool hasAudio = false;
    {
        QMutexLocker lock(&m_pcmMutex);
        const int tail = kFftSize - m_pcmWritePos;
        std::memcpy(linear.data(), m_pcmRing.data() + m_pcmWritePos, static_cast<size_t>(tail) * sizeof(float));
        std::memcpy(linear.data() + tail, m_pcmRing.data(), static_cast<size_t>(m_pcmWritePos) * sizeof(float));
        sampleRate = m_sampleRate;
        leftRms = m_latestLeftRms;
        rightRms = m_latestRightRms;
        hasAudio = m_hasNewAudio;
    }

    if (!hasAudio) {
        m_smoothed.active = false;
        return m_smoothed;
    }

    std::array<float, AudioAnalysisFrame::kSpectrumBands> rawBands{};
    computeLogSpectrum(linear.data(), kFftSize, sampleRate, rawBands);

    constexpr float kAttack = 0.58f;
    constexpr float kRelease = 0.18f;
    constexpr float kPeakFall = 0.012f;

    float peakVal = 0.0f;
    float bass = 0.0f, mid = 0.0f, treble = 0.0f;
    for (int i = 0; i < AudioAnalysisFrame::kSpectrumBands; ++i) {
        const size_t idx = static_cast<size_t>(i);
        const float old = m_smoothed.spectrum[idx];
        const float next = rawBands[idx];
        const float smoothed = old + (next - old) * (next > old ? kAttack : kRelease);
        m_smoothed.spectrum[idx] = smoothed;
        m_smoothed.peaks[idx] = qMax(smoothed, qMax(0.0f, m_smoothed.peaks[idx] - kPeakFall));
        peakVal = qMax(peakVal, smoothed);
        if (i < 16)
            bass += smoothed;
        else if (i < 44)
            mid += smoothed;
        else
            treble += smoothed;
    }

    constexpr int kWaveSpan = 512;
    int trigger = 0;
    for (int i = 1; i < kFftSize - kWaveSpan; ++i) {
        if (linear[static_cast<size_t>(i - 1)] <= 0.0f && linear[static_cast<size_t>(i)] > 0.0f) {
            trigger = i;
            break;
        }
    }
    for (int i = 0; i < AudioAnalysisFrame::kWaveformPoints; ++i) {
        const int src = trigger + (i * kWaveSpan) / AudioAnalysisFrame::kWaveformPoints;
        m_smoothed.waveform[static_cast<size_t>(i)] = linear[static_cast<size_t>(src)];
    }

    const float rms = 0.5f * (leftRms + rightRms);
    m_smoothed.rms = m_smoothed.rms + (rms - m_smoothed.rms) * 0.35f;
    m_smoothed.leftRms = m_smoothed.leftRms + (leftRms - m_smoothed.leftRms) * 0.35f;
    m_smoothed.rightRms = m_smoothed.rightRms + (rightRms - m_smoothed.rightRms) * 0.35f;
    m_smoothed.peak = peakVal;
    m_smoothed.bass = bass / 16.0f;
    m_smoothed.mid = mid / 28.0f;
    m_smoothed.treble = treble / 20.0f;
    m_smoothed.active = rms > 0.001f || peakVal > 0.02f;
    return m_smoothed;
}
