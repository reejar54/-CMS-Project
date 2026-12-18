#pragma once

#include <QObject>
#include <QVector>
#include <QtGlobal>

class AudioEngine : public QObject {
    Q_OBJECT

public:
    static constexpr int SampleRate = 8000;

    explicit AudioEngine(QObject* parent = nullptr);
    ~AudioEngine() override = default;

    bool startRecording(int durationSeconds, QString* errorOut = nullptr);
    void stopRecording();
    bool isRecording() const;

    bool playSamples(const QVector<qint16>& samples, QString* errorOut = nullptr);
    void stopPlayback();
    bool isPlaying() const;

signals:
    void recordingProgress(int elapsedSec, int totalSec);
    void recordingFinished(const QVector<qint16>& samples);
    void playbackFinished();

private:
    bool recording_ = false;
    bool playing_ = false;
};