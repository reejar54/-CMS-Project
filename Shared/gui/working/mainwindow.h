#pragma once

#include <QMainWindow>
#include <QComboBox>
#include <QPushButton>
#include <QSpinBox>
#include <QLineEdit>
#include <QTextEdit>
#include <QLabel>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <cstdint>

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

private slots:
    void refreshComPorts();
    void toggleConnection();
    void sendTextMessage(bool isBroadcast);
    void onSerialReadyRead();

private:
    void setupUi();
    void appendLog(const QString& text);

    QComboBox* portComboBox = nullptr;
    QPushButton* refreshButton = nullptr;
    QPushButton* connectButton = nullptr;
    QSpinBox* myIdSpinBox = nullptr;
    QSpinBox* targetIdSpinBox = nullptr;
    QSpinBox* prioritySpinBox = nullptr;
    QLineEdit* messageInput = nullptr;
    QPushButton* sendButton = nullptr;
    QPushButton* broadcastButton = nullptr;
    QLabel* statusCountLabel = nullptr;
    QTextEdit* logOutput = nullptr;

    QSerialPort* serialPort = nullptr;
    QByteArray rxBuffer;
    std::uint16_t nextMsgId = 1;
    int receivedCount = 0;

    static constexpr std::uint16_t BROADCAST_ID = 65535;
    static constexpr int MAX_TEXT_LEN = 140;
};