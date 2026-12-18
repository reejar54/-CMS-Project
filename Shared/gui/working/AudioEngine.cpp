// AudioEngine.cpp
#include "AudioEngine.h"

AudioEngine::AudioEngine(QObject* parent)
    : QObject(parent) {}

bool AudioEngine::startRecording(int /*durationSeconds*/, QString* errorOut) {
    if (errorOut) {
        *errorOut = "Qt Multimedia is not installed for Qt 6.12.1 MinGW. Install it in Qt Maintenance Tool to record.";
    }
    return false;
}

void AudioEngine::stopRecording() {
    recording_ = false;
}

bool AudioEngine::isRecording() const {
    return recording_;
}

bool AudioEngine::playSamples(const QVector<qint16>& /*samples*/, QString* errorOut) {
    if (errorOut) {
        *errorOut = "Qt Multimedia is not installed for Qt 6.12.1 MinGW. Install it in Qt Maintenance Tool to play audio.";
    }
    return false;
}

void AudioEngine::stopPlayback() {
    playing_ = false;
}

bool AudioEngine::isPlaying() const {
    return playing_;
}