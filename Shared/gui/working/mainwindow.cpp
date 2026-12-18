#include "MainWindow.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QFormLayout>
#include <cstring>

MainWindow::MainWindow(QWidget* parent)
    : QMainWindow(parent), serialPort(new QSerialPort(this)) {
    setupUi();
    refreshComPorts();

    connect(refreshButton, &QPushButton::clicked, this, &MainWindow::refreshComPorts);
    connect(connectButton, &QPushButton::clicked, this, &MainWindow::toggleConnection);
    connect(sendButton, &QPushButton::clicked, this, [this]() { sendTextMessage(false); });
    connect(broadcastButton, &QPushButton::clicked, this, [this]() { sendTextMessage(true); });
    connect(serialPort, &QSerialPort::readyRead, this, &MainWindow::onSerialReadyRead);
}

MainWindow::~MainWindow() {
    if (serialPort->isOpen()) {
        serialPort->close();
    }
}

void MainWindow::setupUi() {
    auto* central = new QWidget(this);
    auto* mainLayout = new QVBoxLayout(central);

    auto* portRow = new QHBoxLayout();
    portComboBox = new QComboBox(this);
    refreshButton = new QPushButton("Refresh Ports", this);
    connectButton = new QPushButton("Connect", this);
    portRow->addWidget(new QLabel("COM Port:", this));
    portRow->addWidget(portComboBox, 1);
    portRow->addWidget(refreshButton);
    portRow->addWidget(connectButton);
    mainLayout->addLayout(portRow);

    auto* idForm = new QFormLayout();
    myIdSpinBox = new QSpinBox(this);
    myIdSpinBox->setRange(0, 65534);
    myIdSpinBox->setValue(101);

    targetIdSpinBox = new QSpinBox(this);
    targetIdSpinBox->setRange(0, 65534);
    targetIdSpinBox->setValue(202);

    prioritySpinBox = new QSpinBox(this);
    prioritySpinBox->setRange(0, 7);
    prioritySpinBox->setValue(1);

    idForm->addRow("This Station ID (0-65534):", myIdSpinBox);
    idForm->addRow("Receiver Station ID:", targetIdSpinBox);
    idForm->addRow("Priority (0-7):", prioritySpinBox);
    mainLayout->addLayout(idForm);

    auto* msgRow = new QHBoxLayout();
    messageInput = new QLineEdit(this);
    messageInput->setPlaceholderText("Type message (1..140 chars)...");
    sendButton = new QPushButton("Send", this);
    broadcastButton = new QPushButton("Broadcast (65535)", this);
    sendButton->setEnabled(false);
    broadcastButton->setEnabled(false);

    msgRow->addWidget(messageInput, 1);
    msgRow->addWidget(sendButton);
    msgRow->addWidget(broadcastButton);
    mainLayout->addLayout(msgRow);

    statusCountLabel = new QLabel("Messages received: 0", this);
    mainLayout->addWidget(statusCountLabel);

    logOutput = new QTextEdit(this);
    logOutput->setReadOnly(true);
    mainLayout->addWidget(logOutput, 1);

    setCentralWidget(central);
    setWindowTitle("CMS Station - Qt Serial GUI");
    resize(640, 460);
}

void MainWindow::refreshComPorts() {
    const QString previousPort = portComboBox->currentData().toString();
    portComboBox->clear();

    const QList<QSerialPortInfo> ports = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo& info : ports) {
        const QString desc = info.description().isEmpty() ? "Serial Port" : info.description();
        const QString label = QString("%1 — %2").arg(info.portName(), desc);
        portComboBox->addItem(label, info.portName());
    }

    if (portComboBox->count() == 0) {
        portComboBox->addItem("No COM ports detected", QString());
        connectButton->setEnabled(false);
        appendLog("No COM ports detected. Plug in a device or virtual COM pair and click Refresh Ports.");
        return;
    }

    connectButton->setEnabled(true);
    const int prevIndex = portComboBox->findData(previousPort);
    if (prevIndex >= 0) {
        portComboBox->setCurrentIndex(prevIndex);
    }
    appendLog(QString("Detected %1 COM port(s).").arg(portComboBox->count()));
}

void MainWindow::toggleConnection() {
    if (serialPort->isOpen()) {
        serialPort->close();
        connectButton->setText("Connect");
        portComboBox->setEnabled(true);
        refreshButton->setEnabled(true);
        sendButton->setEnabled(false);
        broadcastButton->setEnabled(false);
        appendLog("Disconnected.");
        return;
    }

    const QString selectedPort = portComboBox->currentData().toString();
    if (selectedPort.isEmpty()) {
        appendLog("Select a valid COM port first.");
        return;
    }

    serialPort->setPortName(selectedPort);
    serialPort->setBaudRate(QSerialPort::Baud115200);
    serialPort->setDataBits(QSerialPort::Data8);
    serialPort->setParity(QSerialPort::NoParity);
    serialPort->setStopBits(QSerialPort::OneStop);
    serialPort->setFlowControl(QSerialPort::NoFlowControl);

    if (!serialPort->open(QIODevice::ReadWrite)) {
        appendLog(QString("Failed to open %1: %2").arg(selectedPort, serialPort->errorString()));
        return;
    }

    rxBuffer.clear();
    connectButton->setText("Disconnect");
    portComboBox->setEnabled(false);
    refreshButton->setEnabled(false);
    sendButton->setEnabled(true);
    broadcastButton->setEnabled(true);
    appendLog(QString("Connected to %1 at 115200 baud.").arg(selectedPort));
}

void MainWindow::sendTextMessage(bool isBroadcast) {
    if (!serialPort->isOpen()) {
        appendLog("Port is not open.");
        return;
    }

    const QByteArray utf8 = messageInput->text().toUtf8();
    if (utf8.isEmpty() || utf8.size() > MAX_TEXT_LEN) {
        appendLog(QString("Message length must be 1 to %1 bytes.").arg(MAX_TEXT_LEN));
        return;
    }

    const auto senderId = static_cast<std::uint16_t>(myIdSpinBox->value());
    const auto receiverId = isBroadcast
                                ? BROADCAST_ID
                                : static_cast<std::uint16_t>(targetIdSpinBox->value());
    const auto priority = static_cast<std::uint8_t>(prioritySpinBox->value());
    const std::uint16_t msgId = nextMsgId++;
    const auto textLen = static_cast<std::uint8_t>(utf8.size());

    unsigned char header[12] = {
        'M', 'S', 'G', '1',
        static_cast<unsigned char>(senderId),
        static_cast<unsigned char>(senderId >> 8),
        static_cast<unsigned char>(receiverId),
        static_cast<unsigned char>(receiverId >> 8),
        priority,
        static_cast<unsigned char>(msgId),
        static_cast<unsigned char>(msgId >> 8),
        textLen
    };

    QByteArray packet;
    packet.append(reinterpret_cast<const char*>(header), sizeof(header));
    packet.append(utf8);

    if (serialPort->write(packet) == packet.size()) {
        messageInput->clear();
        appendLog(QString("Sent #%1 from ID %2 to %3.")
                      .arg(msgId)
                      .arg(senderId)
                      .arg(receiverId == BROADCAST_ID ? "ALL (65535)" : QString::number(receiverId)));
    } else {
        appendLog(QString("Write failed: %1").arg(serialPort->errorString()));
    }
}

void MainWindow::onSerialReadyRead() {
    rxBuffer.append(serialPort->readAll());

    while (rxBuffer.size() >= 12) {
        if (std::memcmp(rxBuffer.constData(), "MSG1", 4) != 0) {
            rxBuffer.remove(0, 1);
            continue;
        }

        const auto* h = reinterpret_cast<const unsigned char*>(rxBuffer.constData());
        const std::uint8_t textLen = h[11];
        if (textLen == 0 || textLen > MAX_TEXT_LEN) {
            rxBuffer.remove(0, 4);
            continue;
        }

        const int packetSize = 12 + static_cast<int>(textLen);
        if (rxBuffer.size() < packetSize) {
            break;
        }

        const std::uint16_t senderId =
            static_cast<std::uint16_t>(h[4]) | (static_cast<std::uint16_t>(h[5]) << 8);
        const std::uint16_t receiverId =
            static_cast<std::uint16_t>(h[6]) | (static_cast<std::uint16_t>(h[7]) << 8);
        const std::uint8_t priority = h[8];
        const QString text = QString::fromUtf8(rxBuffer.constData() + 12, textLen);
        rxBuffer.remove(0, packetSize);

        const auto myId = static_cast<std::uint16_t>(myIdSpinBox->value());
        if (receiverId == myId || receiverId == BROADCAST_ID) {
            ++receivedCount;
            statusCountLabel->setText(QString("Messages received: %1").arg(receivedCount));
            appendLog(QString("[%1 from ID %2 | Prio %3]: %4")
                          .arg(receiverId == BROADCAST_ID ? "BROADCAST" : "MSG")
                          .arg(senderId)
                          .arg(priority)
                          .arg(text));
        }
    }
}

void MainWindow::appendLog(const QString& text) {
    logOutput->append(text);
}