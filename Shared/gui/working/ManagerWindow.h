#pragma once

#include "CmsProtocol.h"
#include "Codec.h"
#include <QMainWindow>
#include <QTabWidget>
#include <QComboBox>
#include <QPushButton>
#include <QSpinBox>
#include <QSlider>
#include <QLineEdit>
#include <QCheckBox>
#include <QTextEdit>
#include <QLabel>
#include <QProgressBar>
#include <QTableWidget>
#include <QTimer>
#include <QSerialPort>
#include <QQueue>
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
    void clearQueuedMessages();
    void clearActivityLog();
    void runAudioLoopbackTest();
    void sendCorruptTestPacket();
    void resetDiagnostics();

private:
    struct ContactStats {
        int count = 0;
        QDateTime lastTime;
    };

    void setupUi();
    void recordSentContact(std::uint16_t receiverId);
    void refreshSentPhonebookTable();
    void updateDiagnosticsSummary();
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

    // Queue & Log controls
    QLabel* queueCountLabel_ = nullptr;
    QPushButton* clearQueueBtn_ = nullptr;
    QPushButton* clearLogBtn_ = nullptr;

    // Tabs: Dispatch/Phonebook + Diagnostics
    QTabWidget* tabs_ = nullptr;
    QTableWidget* sentTable_ = nullptr;
    QTextEdit* logView_ = nullptr;

    // Diagnostics tab controls
    QComboBox* compressionCombo_ = nullptr;
    QCheckBox* encryptionCheck_ = nullptr;
    QLineEdit* cipherKeyEdit_ = nullptr;
    QPushButton* loopbackBtn_ = nullptr;
    QPushButton* corruptTestBtn_ = nullptr;
    QPushButton* resetDiagBtn_ = nullptr;
    QLabel* diagStatsLabel_ = nullptr;
    QTextEdit* diagLogView_ = nullptr;

    // Serial & state
    QSerialPort* serial_ = nullptr;
    QByteArray rxBuffer_;
    std::uint16_t nextMsgId_ = 1;
    QQueue<Cms::TextPacket> inboxQueue_;

    QTimer* recordTimer_ = nullptr;
    int targetRecordSeconds_ = 3;
    int elapsedRecordSeconds_ = 0;
    QVector<qint16> outgoingSamples_;
    bool hasOutgoingAudio_ = false;

    // Diagnostics counters & settings
    unsigned rxTextCount_ = 0;
    unsigned rxAudioCount_ = 0;
    unsigned ignoredIdCount_ = 0;
    unsigned crcErrorCount_ = 0;
    CompressionMode activeCompression_ = CompressionMode::MuLaw;

    QMap<std::uint16_t, ContactStats> sentContacts_;
};