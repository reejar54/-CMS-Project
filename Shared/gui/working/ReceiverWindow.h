#pragma once

#include "CmsProtocol.h"
#include <QMainWindow>
#include <QComboBox>
#include <QPushButton>
#include <QSpinBox>
#include <QTextEdit>
#include <QLabel>
#include <QTableWidget>
#include <QSerialPort>
#include <QQueue>
#include <QVector>
#include <QMap>
#include <QDateTime>
#include <cstdint>

class ReceiverWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit ReceiverWindow(QWidget* parent = nullptr);
    ~ReceiverWindow() override;

private slots:
    void refreshPorts();
    void toggleConnection();
    void onSerialReadyRead();
    void refreshQueueView();
    void peekOldestMessage();
    void readNextQueuedMessage();
    void clearQueuedMessages();
    void clearInboxLog();
    void playReceivedAudio();

private:
    struct ContactStats {
        int count = 0;
        QDateTime lastTime;
    };

    void setupUi();
    void loadPhonebookForCurrentId();
    void savePhonebookForCurrentId();
    void recordReceivedContact(std::uint16_t senderId);
    void refreshReceivedPhonebookTable();
    void updateAudioBadge();
    void appendLog(const QString& line);

    QComboBox* portCombo_ = nullptr;
    QPushButton* refreshBtn_ = nullptr;
    QPushButton* connectBtn_ = nullptr;
    QSpinBox* myIdSpin_ = nullptr;
    QLabel* alertBanner_ = nullptr;

    QLabel* queueCountLabel_ = nullptr;
    QComboBox* viewModeCombo_ = nullptr;
    QPushButton* peekBtn_ = nullptr;
    QPushButton* dequeueBtn_ = nullptr;
    QPushButton* clearQueueBtn_ = nullptr;
    QPushButton* clearLogBtn_ = nullptr;
    QPushButton* playAudioBtn_ = nullptr;
    QLabel* audioStateLabel_ = nullptr;

    QTableWidget* queueTable_ = nullptr;
    QTableWidget* receivedTable_ = nullptr;
    QTextEdit* inboxView_ = nullptr;

    QSerialPort* serial_ = nullptr;
    QByteArray rxBuffer_;
    QQueue<Cms::TextPacket> inboxQueue_;

    QVector<qint16> receivedSamples_;
    bool hasReceivedAudio_ = false;
    bool audioUnread_ = false;

    QMap<std::uint16_t, ContactStats> receivedContacts_;
};