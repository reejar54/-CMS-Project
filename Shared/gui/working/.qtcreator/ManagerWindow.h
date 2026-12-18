#pragma once

#include "CmsProtocol.h"
#include <QMainWindow>
#include <QComboBox>
#include <QPushButton>
#include <QSpinBox>
#include <QSlider>
#include <QLineEdit>
#include <QTextEdit>
#include <QLabel>
#include <QProgressBar>
#include <QTableWidget>
#include <QTimer>
#include <QSerialPort>
#include <QMap>
#include <QDateTime>
#include <cstdint>

class ManagerWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit ManagerWindow(QWidget* parent = nullptr);
    ~ManagerWindow() override;

private slots:
    void refreshPorts();
    void toggleConnection();
    void sendText(bool isBroadcast);
    void startTimedRecording();
    void onRecordingTick();
    void previewOutgoingAudio();
    void sendAudio(bool isBroadcast);
    void onSerialReadyRead();

private:
    struct ContactStats {
        int count = 0;
        QDateTime lastTime;
    };

    void setupUi();
    void recordSentContact(std::uint16_t receiverId);
    void refreshSentPhonebookTable();
    void appendLog(const QString& line);

    // Connection & IDs
    QComboBox* portCombo_ = nullptr;
    QPushButton* refreshBtn_ = nullptr;
    QPushButton* connectBtn_ = nullptr;
    QLabel* statusBadge_ = nullptr;
    QSpinBox* myIdSpin_ = nullptr;
    QSpinBox* targetIdSpin_ = nullptr;
    QSpinBox* prioritySpin_ = nullptr;

    // Text dispatch
    QLineEdit* messageEdit_ = nullptr;
    QPushButton* sendTextBtn_ = nullptr;
    QPushButton* broadcastTextBtn_ = nullptr;

    // Audio recording duration picker & controls
    QSpinBox* durationSpin_ = nullptr;
    QSlider* durationSlider_ = nullptr;
    QPushButton* recordAudioBtn_ = nullptr;
    QPushButton* previewAudioBtn_ = nullptr;
    QPushButton* sendAudioBtn_ = nullptr;
    QPushButton* broadcastAudioBtn_ = nullptr;
    QProgressBar* recordProgress_ = nullptr;
    QLabel* audioStatusLabel_ = nullptr;

    // Sent phonebook & activity log
    QTableWidget* sentTable_ = nullptr;
    QTextEdit* logView_ = nullptr;

    // Serial & state
    QSerialPort* serial_ = nullptr;
    QByteArray rxBuffer_;
    std::uint16_t nextMsgId_ = 1;

    QTimer* recordTimer_ = nullptr;
    int targetRecordSeconds_ = 3;
    int elapsedRecordSeconds_ = 0;
    QVector<qint16> outgoingSamples_;
    bool hasOutgoingAudio_ = false;

    QMap<std::uint16_t, ContactStats> sentContacts_;
};