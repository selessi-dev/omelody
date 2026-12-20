#pragma once

#include <QMutex>
#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>
#include <QVector>

#include <array>
#include <atomic>

#include "models.h"
#include "listeningprogress.h"

struct _GstDeviceMonitor;
struct _GstElement;
struct _GstPad;

struct AudioAnalysisFrame {
    static constexpr int kSpectrumBands = 64;
    static constexpr int kWaveformPoints = 128;

    std::array<float, kSpectrumBands> spectrum{};
    std::array<float, kSpectrumBands> peaks{};
    std::array<float, kWaveformPoints> waveform{};
    float rms = 0.0f;
    float peak = 0.0f;
    float leftRms = 0.0f;
    float rightRms = 0.0f;
    float bass = 0.0f;
    float mid = 0.0f;
    float treble = 0.0f;
    bool active = false;
};

class AudioEngine : public QObject {
    Q_OBJECT

public:
    enum class Status {
        Stopped,
        Playing,
        Paused,
        Buffering,
    };
    Q_ENUM(Status)

    explicit AudioEngine(bool useFakeSink = false, QObject *parent = nullptr);
    ~AudioEngine() override;

    Status status() const { return m_status; }
    QString statusString() const;
    double positionSeconds() const { return m_positionSeconds; }
    double durationSeconds() const { return m_durationSeconds; }
    double volume() const { return m_volume; }
    bool muted() const { return m_muted; }
    bool analysisEnabled() const { return m_analysisEnabled.load(std::memory_order_relaxed); }

    bool playFile(const QString &filePath, int fallbackDurationSeconds, double startPositionSeconds = 0.0,
                  bool fadeIn = false, QString *error = nullptr);
    bool pause(QString *error = nullptr);
    bool resume(QString *error = nullptr);
    void stop();
    bool seek(double positionSeconds, QString *error = nullptr);
    void setVolume(double volume);
    void setMuted(bool muted);
    void setAnalysisEnabled(bool enabled);
    void acquireAnalysis();
    void releaseAnalysis();

    // Gapless & crossfade
    void setGapless(bool enabled);
    void setNextFile(const QString &filePath);
    void setCrossfadeSeconds(double seconds);

    // DSP: ReplayGain & 10-band Equalizer
    void setReplayGain(const QString &mode, double preampDb);
    void setEqualizer(bool enabled, const QVector<double> &bandsDb);

    // Output devices (PipeWire / PulseAudio via GstDeviceMonitor)
    QVector<OutputDevice> outputDevices() const { return m_outputDevices; }
    QString outputDevice() const { return m_outputDeviceId; }
    void prewarm();
    void ensureDeviceMonitor();
    void refreshOutputDevices();
    bool setOutputDevice(const QString &deviceId, QString *error = nullptr);

    // Computes a fresh smoothed spectrum + zero-crossing-stabilized PCM
    // waveform from the lock-free audio tap. Safe to call at 60 FPS on GUI thread.
    AudioAnalysisFrame sampleAnalysis();

    // Pure FFT helper exposed for deterministic unit tests.
    static void computeLogSpectrum(const float *pcm, int count, int sampleRate,
                                   std::array<float, AudioAnalysisFrame::kSpectrumBands> &outBands);

    // Called from GStreamer pad probe / bus sync handler / about-to-finish (internal).
    quint64 playbackGeneration() const { return m_playbackGeneration.load(std::memory_order_acquire); }
    void ingestPcm(const void *data, size_t size, int formatCode, int channels, int sampleRate);
    void handleAboutToFinish();
    void onBusEos(quint64 generation);
    void onBusError(quint64 generation, const QString &message);
    void onBusBuffering(quint64 generation, int percent);
    void onBusDurationChanged(quint64 generation);
    void onBusAsyncDone(quint64 generation);
    void onBusStreamStart(quint64 generation);
    void onDevicesChanged();

Q_SIGNALS:
    void statusChanged();
    void positionChanged();
    void durationChanged();
    void endOfStream();
    void gaplessTransitioned();
    void playbackError(const QString &message);
    void outputDevicesChanged();
    void listeningProgress(qint64 milliseconds);

private:
    QElapsedTimer m_listeningClock;
    ListeningProgress m_listeningProgress;
    bool ensurePipeline(QString *error);
    _GstElement *buildAudioFilterBin();
    _GstElement *createSinkForDevice(const QString &deviceId);
    void rebuildFilterAndRestore();
    void applyEqualizerProperties();
    void applyReplayGainProperties();
    void refreshTiming();
    void updateCrossfade();
    void resetAnalysisBuffers();
    void startDeviceMonitor();

    static constexpr int kFftSize = 1024;

    bool m_useFakeSink = false;
    _GstElement *m_playbin = nullptr;
    _GstElement *m_rgVolume = nullptr;
    _GstElement *m_rgLimiter = nullptr;
    _GstElement *m_equalizer = nullptr;
    _GstElement *m_fadeVolume = nullptr;
    _GstDeviceMonitor *m_deviceMonitor = nullptr;

    Status m_status = Status::Stopped;
    QString m_currentFilePath;
    int m_currentFallbackDuration = 0;
    double m_positionSeconds = 0.0;
    double m_durationSeconds = 0.0;
    double m_pendingSeekSeconds = -1.0;
    bool m_playAfterPendingSeek = false;
    double m_volume = 1.0;
    bool m_muted = false;
    QTimer m_positionTimer;

    // Gapless & crossfade state
    std::atomic<quint64> m_playbackGeneration{0};
    std::atomic<bool> m_gapless{true};
    std::atomic<bool> m_gaplessQueued{false};
    QMutex m_nextUriMutex;
    QByteArray m_nextUri;
    double m_crossfadeSeconds = 0.0;
    bool m_fadingIn = false;
    bool m_crossfadeTriggered = false;
    double m_fadeElapsed = 0.0;
    QTimer m_fadeTimer;

    // DSP state
    QString m_replayGainMode = QStringLiteral("off");
    double m_replayGainPreamp = 0.0;
    bool m_filterHasReplayGain = false;
    bool m_eqEnabled = false;
    QVector<double> m_eqBands = QVector<double>(10, 0.0);

    // Output devices
    QString m_outputDeviceId;
    QVector<OutputDevice> m_outputDevices;

    // PCM / FFT tap
    std::atomic<bool> m_analysisEnabled{false};
    int m_analysisConsumers = 0;
    QMutex m_pcmMutex;
    std::array<float, kFftSize> m_pcmRing{};
    int m_pcmWritePos = 0;
    int m_sampleRate = 44100;
    float m_latestLeftRms = 0.0f;
    float m_latestRightRms = 0.0f;
    bool m_hasNewAudio = false;
    AudioAnalysisFrame m_smoothed;
};
