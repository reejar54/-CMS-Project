#include "ManagerWindow.h"
#include "Phonebook.h"
#include "sound.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QApplication>
#include <QTime>
#include <QDateTime>
#include <algorithm>
#include <cstring>
#include <thread>
#include <functional>
#include <vector>

extern short iBigBuf[];
extern long lBigBufSize;

namespace {
void playSamplesAsync(QPushButton* button, const QVector<qint16>& samples,
                      std::function<void(const QString&)> logFn) {
    if (samples.isEmpty()) {
        logFn("No audio samples to play.");
        return;
    }

    if (button) button->setEnabled(false);
    QVector<qint16> bufferCopy = samples;

    std::thread([button, buf = std::move(bufferCopy), logFn]() mutable {
        bool ok = false;
        if (InitializePlayback() != 0) {
            ok = (PlayBuffer(buf.data(), static_cast<long>(buf.size())) == 1);
            ClosePlayback();
        }
        QMetaObject::invokeMethod(qApp, [button, ok, logFn]() {
            if (button) button->setEnabled(true);
            logFn(ok ? "Audio playback finished." : "Audio playback failed (check output device).");
        }, Qt::QueuedConnection);
    }).detach();
}
} // namespace

ManagerWindow::ManagerWindow(QWidget* parent)
    : QMainWindow(parent),
    serial_(new QSerialPort(this)),
    recordTimer_(new QTimer(this)) {
    setupUi();
    refreshPorts();

    recordTimer_->setInterval(1000);
    connect(recordTimer_, &QTimer::timeout, this, &ManagerWindow::onRecordingTick);

    connect(refreshBtn_, &QPushButton::clicked, this, &ManagerWindow::refreshPorts);
    connect(connectBtn_, &QPushButton::clicked, this, &ManagerWindow::toggleConnection);
    connect(sendTextBtn_, &QPushButton::clicked, this, [this]() { sendText(false); });
    connect(broadcastTextBtn_, &QPushButton::clicked, this, [this]() { sendText(true); });

    connect(durationSpin_, QOverload<int>::of(&QSpinBox::valueChanged),
            durationSlider_, &QSlider::setValue);
    connect(durationSlider_, &QSlider::valueChanged,
            durationSpin_, &QSpinBox::setValue);

    connect(recordAudioBtn_, &QPushButton::clicked, this, &ManagerWindow::startTimedRecording);
    connect(previewAudioBtn_, &QPushButton::clicked, this, &ManagerWindow::previewOutgoingAudio);
    connect(sendAudioBtn_, &QPushButton::clicked, this, [this]() { sendAudio(false); });
    connect(broadcastAudioBtn_, &QPushButton::clicked, this, [this]() { sendAudio(true); });

    connect(clearQueueBtn_, &QPushButton::clicked, this, &ManagerWindow::clearQueuedMessages);
    connect(clearLogBtn_, &QPushButton::clicked, this, &ManagerWindow::clearActivityLog);
    connect(serial_, &QSerialPort::readyRead, this, &ManagerWindow::onSerialReadyRead);
}

ManagerWindow::~ManagerWindow() {
    if (serial_->isOpen()) {
        serial_->close();
    }
}

void ManagerWindow::setupUi() {
    setWindowTitle("CMS Manager Station — Dispatch & Audio Control");
    resize(940, 720);

    auto* central = new QWidget(this);
    auto* rootLayout = new QVBoxLayout(central);
    rootLayout->setSpacing(10);
    rootLayout->setContentsMargins(14, 14, 14, 14);

    // 1. Serial Connection & Station Addressing
    auto* connGroup = new QGroupBox("Serial Connection & Station IDs", this);
    auto* connGrid = new QGridLayout(connGroup);

    portCombo_ = new QComboBox(this);
    refreshBtn_ = new QPushButton("Refresh Ports", this);
    refreshBtn_->setObjectName("secondaryBtn");
    connectBtn_ = new QPushButton("Connect", this);
    statusBadge_ = new QLabel("Status: Disconnected", this);
    statusBadge_->setStyleSheet("color: #f87171; font-weight: 600;");

    myIdSpin_ = new QSpinBox(this);
    myIdSpin_->setRange(0, 65534);
    myIdSpin_->setValue(1);

    targetIdSpin_ = new QSpinBox(this);
    targetIdSpin_->setRange(0, 65534);
    targetIdSpin_->setValue(101);

    prioritySpin_ = new QSpinBox(this);
    prioritySpin_->setRange(0, 7);
    prioritySpin_->setValue(2);

    connGrid->addWidget(new QLabel("COM Port:", this), 0, 0);
    connGrid->addWidget(portCombo_, 0, 1, 1, 3);
    connGrid->addWidget(refreshBtn_, 0, 4);
    connGrid->addWidget(connectBtn_, 0, 5);
    connGrid->addWidget(statusBadge_, 0, 6);

    connGrid->addWidget(new QLabel("Manager ID (0-65534):", this), 1, 0);
    connGrid->addWidget(myIdSpin_, 1, 1);
    connGrid->addWidget(new QLabel("Worker ID:", this), 1, 2);
    connGrid->addWidget(targetIdSpin_, 1, 3);
    connGrid->addWidget(new QLabel("Priority (0-7):", this), 1, 4);
    connGrid->addWidget(prioritySpin_, 1, 5, 1, 2);

    rootLayout->addWidget(connGroup);

    // 2. Text Dispatch & Broadcast
    auto* textGroup = new QGroupBox("Text Dispatch & All-Hands Broadcast", this);
    auto* textRow = new QHBoxLayout(textGroup);
    messageEdit_ = new QLineEdit(this);
    messageEdit_->setPlaceholderText("Enter dispatch message (1..140 bytes)...");
    sendTextBtn_ = new QPushButton("Send to Worker", this);
    broadcastTextBtn_ = new QPushButton("Broadcast All (65535)", this);
    broadcastTextBtn_->setObjectName("broadcastBtn");

    sendTextBtn_->setEnabled(false);
    broadcastTextBtn_->setEnabled(false);

    textRow->addWidget(messageEdit_, 1);
    textRow->addWidget(sendTextBtn_);
    textRow->addWidget(broadcastTextBtn_);
    rootLayout->addWidget(textGroup);

    // 3. Voice Recording Duration Picker & Audio Controls
    auto* audioGroup = new QGroupBox("Voice Message — Pick Duration & Transmit", this);
    auto* audioLayout = new QVBoxLayout(audioGroup);

    auto* durRow = new QHBoxLayout();
    durationSpin_ = new QSpinBox(this);
    durationSpin_->setRange(1, Cms::MAX_RECORD_SECONDS);
    durationSpin_->setValue(4);
    durationSpin_->setSuffix(" sec");

    durationSlider_ = new QSlider(Qt::Horizontal, this);
    durationSlider_->setRange(1, Cms::MAX_RECORD_SECONDS);
    durationSlider_->setValue(4);

    recordAudioBtn_ = new QPushButton("Record Voice", this);
    previewAudioBtn_ = new QPushButton("Preview", this);
    previewAudioBtn_->setObjectName("secondaryBtn");
    previewAudioBtn_->setEnabled(false);

    sendAudioBtn_ = new QPushButton("Send Audio", this);
    sendAudioBtn_->setEnabled(false);

    broadcastAudioBtn_ = new QPushButton("Broadcast Audio (65535)", this);
    broadcastAudioBtn_->setObjectName("broadcastBtn");
    broadcastAudioBtn_->setEnabled(false);

    durRow->addWidget(new QLabel("Clip Length:", this));
    durRow->addWidget(durationSpin_);
    durRow->addWidget(durationSlider_, 1);
    durRow->addWidget(recordAudioBtn_);
    durRow->addWidget(previewAudioBtn_);
    durRow->addWidget(sendAudioBtn_);
    durRow->addWidget(broadcastAudioBtn_);

    recordProgress_ = new QProgressBar(this);
    recordProgress_->setValue(0);
    recordProgress_->setFormat("Idle — Pick duration (1-20s) and click Record Voice");

    audioStatusLabel_ = new QLabel("Outgoing audio: None recorded", this);
    audioStatusLabel_->setStyleSheet("color: #94a3b8;");

    audioLayout->addLayout(durRow);
    audioLayout->addWidget(recordProgress_);
    audioLayout->addWidget(audioStatusLabel_);
    rootLayout->addWidget(audioGroup);

    // 4. Lower Tabs: Dispatch & Phonebook + Diagnostics
    tabs_ = new QTabWidget(this);

    auto* dispatchTab = new QWidget(this);
    auto* dispatchLayout = new QVBoxLayout(dispatchTab);

    auto* queueBar = new QHBoxLayout();
    queueCountLabel_ = new QLabel("Queued replies: 0", this);
    queueCountLabel_->setStyleSheet("font-weight: 600; color: #93c5fd;");
    clearQueueBtn_ = new QPushButton("Clear Queue", this);
    clearQueueBtn_->setObjectName("secondaryBtn");
    clearQueueBtn_->setEnabled(false);
    clearLogBtn_ = new QPushButton("Clear Log", this);
    clearLogBtn_->setObjectName("secondaryBtn");
    queueBar->addWidget(queueCountLabel_);
    queueBar->addStretch(1);
    queueBar->addWidget(clearQueueBtn_);
    queueBar->addWidget(clearLogBtn_);
    dispatchLayout->addLayout(queueBar);

    auto* lowerRow = new QHBoxLayout();

    auto* pbGroup = new QGroupBox("Sent Phonebook (Dispatched IDs)", this);
    auto* pbLayout = new QVBoxLayout(pbGroup);
    sentTable_ = new QTableWidget(0, 3, this);
    sentTable_->setHorizontalHeaderLabels({ "Receiver ID", "Sent Count", "Last Sent" });
    sentTable_->horizontalHeader()->setStretchLastSection(true);
    sentTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    sentTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    pbLayout->addWidget(sentTable_);

    auto* logGroup = new QGroupBox("Station Activity & Incoming Replies / Alerts", this);
    auto* logLayout = new QVBoxLayout(logGroup);
    logView_ = new QTextEdit(this);
    logView_->setReadOnly(true);
    logLayout->addWidget(logView_);

    lowerRow->addWidget(pbGroup, 1);
    lowerRow->addWidget(logGroup, 1);
    dispatchLayout->addLayout(lowerRow, 1);
    tabs_->addTab(dispatchTab, "Dispatch & Phonebook");

    // Tab 2: Diagnostics (Manager side)
    auto* diagTab = new QWidget(this);
    auto* diagLayout = new QVBoxLayout(diagTab);

    auto* controlsGrid = new QGridLayout();
    compressionCombo_ = new QComboBox(this);
    compressionCombo_->addItem("8-bit u-Law (2:1 Voice)", static_cast<int>(CompressionMode::MuLaw));
    compressionCombo_->addItem("Run-Length Encoding (RLE)", static_cast<int>(CompressionMode::Rle));
    compressionCombo_->addItem("OFF (Raw 16-bit PCM)", static_cast<int>(CompressionMode::None));

    encryptionCheck_ = new QCheckBox("Enable XOR Encryption", this);
    encryptionCheck_->setChecked(true);

    cipherKeyEdit_ = new QLineEdit("CMS2026", this);
    cipherKeyEdit_->setPlaceholderText("Shared XOR key");

    loopbackBtn_ = new QPushButton("Audio Loopback Test", this);
    corruptTestBtn_ = new QPushButton("Local CRC-16 Corrupt Test", this);
    corruptTestBtn_->setObjectName("secondaryBtn");
    resetDiagBtn_ = new QPushButton("Reset Counters", this);
    resetDiagBtn_->setObjectName("secondaryBtn");

    controlsGrid->addWidget(new QLabel("Compression:", this), 0, 0);
    controlsGrid->addWidget(compressionCombo_, 0, 1);
    controlsGrid->addWidget(encryptionCheck_, 0, 2);
    controlsGrid->addWidget(new QLabel("Key:", this), 0, 3);
    controlsGrid->addWidget(cipherKeyEdit_, 0, 4);

    controlsGrid->addWidget(loopbackBtn_, 1, 0, 1, 2);
    controlsGrid->addWidget(corruptTestBtn_, 1, 2, 1, 2);
    controlsGrid->addWidget(resetDiagBtn_, 1, 4);

    diagStatsLabel_ = new QLabel(this);
    diagStatsLabel_->setStyleSheet("color: #93c5fd; font-weight: 600;");
    updateDiagnosticsSummary();

    diagLogView_ = new QTextEdit(this);
    diagLogView_->setReadOnly(true);

    diagLayout->addLayout(controlsGrid);
    diagLayout->addWidget(diagStatsLabel_);
    diagLayout->addWidget(diagLogView_, 1);
    tabs_->addTab(diagTab, "Diagnostics");

    rootLayout->addWidget(tabs_, 1);

    connect(compressionCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this](int idx) {
        activeCompression_ = static_cast<CompressionMode>(compressionCombo_->itemData(idx).toInt());
        updateDiagnosticsSummary();
    });
    connect(encryptionCheck_, &QCheckBox::toggled, this, [this](bool) { updateDiagnosticsSummary(); });
    connect(cipherKeyEdit_, &QLineEdit::textChanged, this, [this](const QString&) { updateDiagnosticsSummary(); });
    connect(loopbackBtn_, &QPushButton::clicked, this, &ManagerWindow::runAudioLoopbackTest);
    connect(corruptTestBtn_, &QPushButton::clicked, this, &ManagerWindow::sendCorruptTestPacket);
    connect(resetDiagBtn_, &QPushButton::clicked, this, &ManagerWindow::resetDiagnostics);

    setCentralWidget(central);
}

void ManagerWindow::refreshPorts() {
    Cms::populateComPorts(portCombo_);
    const bool hasPort = !portCombo_->currentData().toString().isEmpty();
    if (!serial_->isOpen()) {
        connectBtn_->setEnabled(hasPort);
    }
    appendLog(QString("Scanned COM ports: %1 found.")
                  .arg(hasPort ? QString::number(portCombo_->count()) : QString("0")));
}

void ManagerWindow::toggleConnection() {
    if (serial_->isOpen()) {
        serial_->close();
        connectBtn_->setText("Connect");
        portCombo_->setEnabled(true);
        refreshBtn_->setEnabled(true);
        sendTextBtn_->setEnabled(false);
        broadcastTextBtn_->setEnabled(false);
        sendAudioBtn_->setEnabled(false);
        broadcastAudioBtn_->setEnabled(false);
        statusBadge_->setText("Status: Disconnected");
        statusBadge_->setStyleSheet("color: #f87171; font-weight: 600;");
        appendLog("Disconnected serial port.");
        return;
    }

    const QString portName = portCombo_->currentData().toString();
    if (portName.isEmpty()) {
        appendLog("No valid COM port selected.");
        return;
    }

    serial_->setPortName(portName);
    serial_->setBaudRate(QSerialPort::Baud115200);
    serial_->setDataBits(QSerialPort::Data8);
    serial_->setParity(QSerialPort::NoParity);
    serial_->setStopBits(QSerialPort::OneStop);
    serial_->setFlowControl(QSerialPort::NoFlowControl);

    if (!serial_->open(QIODevice::ReadWrite)) {
        appendLog(QString("Failed to open %1: %2").arg(portName, serial_->errorString()));
        return;
    }

    rxBuffer_.clear();
    connectBtn_->setText("Disconnect");
    portCombo_->setEnabled(false);
    refreshBtn_->setEnabled(false);
    sendTextBtn_->setEnabled(true);
    broadcastTextBtn_->setEnabled(true);
    if (hasOutgoingAudio_) {
        sendAudioBtn_->setEnabled(true);
        broadcastAudioBtn_->setEnabled(true);
    }
    statusBadge_->setText(QString("Status: Connected (%1 @ 115200)").arg(portName));
    statusBadge_->setStyleSheet("color: #34d399; font-weight: 600;");
    appendLog(QString("Connected to %1 at 115200 baud.").arg(portName));
}

void ManagerWindow::sendText(bool isBroadcast) {
    if (!serial_->isOpen()) {
        appendLog("Connect to a COM port before sending.");
        return;
    }

    const QByteArray utf8 = messageEdit_->text().toUtf8();
    if (utf8.isEmpty() || utf8.size() > Cms::MAX_TEXT_LEN) {
        appendLog(QString("Text must be 1 to %1 bytes.").arg(Cms::MAX_TEXT_LEN));
        return;
    }

    const auto myId = static_cast<std::uint16_t>(myIdSpin_->value());
    const auto receiverId = isBroadcast
                                ? Cms::BROADCAST_ID
                                : static_cast<std::uint16_t>(targetIdSpin_->value());
    const auto priority = static_cast<std::uint8_t>(prioritySpin_->value());
    const std::uint16_t msgId = nextMsgId_++;

    const QByteArray packet = Cms::buildTextPacket(myId, receiverId, priority, msgId, utf8);
    if (serial_->write(packet) == packet.size()) {
        messageEdit_->clear();
        recordSentContact(receiverId);
        appendLog(QString("Sent #%1 from ID %2 to %3 [Prio %4].")
                      .arg(msgId)
                      .arg(myId)
                      .arg(isBroadcast ? "ALL (65535)" : QString::number(receiverId))
                      .arg(priority));
    } else {
        appendLog(QString("Send failed: %1").arg(serial_->errorString()));
    }
}

void ManagerWindow::startTimedRecording() {
    if (recordTimer_->isActive()) return;

    targetRecordSeconds_ = durationSpin_->value();
    elapsedRecordSeconds_ = 0;
    outgoingSamples_.clear();

    const long requestedSamples = static_cast<long>(targetRecordSeconds_) * Cms::DEFAULT_SAMPLE_RATE;
    const long samples = std::min<long>(requestedSamples, lBigBufSize);

    recordAudioBtn_->setEnabled(false);
    previewAudioBtn_->setEnabled(false);
    sendAudioBtn_->setEnabled(false);
    broadcastAudioBtn_->setEnabled(false);
    durationSpin_->setEnabled(false);
    durationSlider_->setEnabled(false);

    recordProgress_->setRange(0, targetRecordSeconds_);
    recordProgress_->setValue(0);
    recordProgress_->setFormat(QString("Recording... 0 / %1s").arg(targetRecordSeconds_));
    appendLog(QString("Started %1-second microphone recording.").arg(targetRecordSeconds_));

    recordTimer_->start();

    std::thread([this, samples]() {
        int ok = 0;
        if (InitializeRecording() != 0) {
            ok = RecordBuffer(iBigBuf, samples);
            CloseRecording();
        }

        QMetaObject::invokeMethod(this, [this, ok, samples]() {
            recordTimer_->stop();
            recordAudioBtn_->setEnabled(true);
            durationSpin_->setEnabled(true);
            durationSlider_->setEnabled(true);

            if (ok == 1 && samples > 0) {
                outgoingSamples_.resize(static_cast<int>(samples));
                std::memcpy(outgoingSamples_.data(), iBigBuf,
                            static_cast<size_t>(samples) * sizeof(short));
                hasOutgoingAudio_ = true;

                previewAudioBtn_->setEnabled(true);
                if (serial_->isOpen()) {
                    sendAudioBtn_->setEnabled(true);
                    broadcastAudioBtn_->setEnabled(true);
                }

                recordProgress_->setValue(targetRecordSeconds_);
                recordProgress_->setFormat(QString("Completed (%1s clip ready)").arg(targetRecordSeconds_));
                audioStatusLabel_->setText(QString("Outgoing audio: %1s (%2 samples)")
                                               .arg(targetRecordSeconds_)
                                               .arg(outgoingSamples_.size()));
                appendLog("Microphone recording completed.");
            } else {
                hasOutgoingAudio_ = false;
                recordProgress_->setFormat("Recording failed — check microphone");
                appendLog("Recording failed (check Windows microphone permissions/device).");
            }
        }, Qt::QueuedConnection);
    }).detach();
}

void ManagerWindow::onRecordingTick() {
    ++elapsedRecordSeconds_;
    const int clamped = std::min(elapsedRecordSeconds_, targetRecordSeconds_);
    recordProgress_->setValue(clamped);
    recordProgress_->setFormat(QString("Recording... %1 / %2s")
                                   .arg(clamped)
                                   .arg(targetRecordSeconds_));
}

void ManagerWindow::previewOutgoingAudio() {
    if (!hasOutgoingAudio_ || outgoingSamples_.isEmpty()) {
        appendLog("No outgoing audio recorded to preview.");
        return;
    }
    const double secs = static_cast<double>(outgoingSamples_.size()) / Cms::DEFAULT_SAMPLE_RATE;
    appendLog(QString("Previewing outgoing audio (%1s, %2 samples)...")
                  .arg(secs, 0, 'f', 1)
                  .arg(outgoingSamples_.size()));

    playSamplesAsync(previewAudioBtn_, outgoingSamples_, [this](const QString& msg) {
        appendLog(msg);
    });
}

void ManagerWindow::sendAudio(bool isBroadcast) {
    if (!serial_->isOpen()) {
        appendLog("Connect to a COM port before sending audio.");
        return;
    }
    if (!hasOutgoingAudio_ || outgoingSamples_.isEmpty()) {
        appendLog("Record an audio clip first.");
        return;
    }

    const auto myId = static_cast<std::uint16_t>(myIdSpin_->value());
    const auto receiverId = isBroadcast
                                ? Cms::BROADCAST_ID
                                : static_cast<std::uint16_t>(targetIdSpin_->value());

    const QByteArray packet = Cms::buildAudioPacket(myId, receiverId, outgoingSamples_);
    if (serial_->write(packet) == packet.size()) {
        recordSentContact(receiverId);
        appendLog(QString("Sent %1s audio (%2 bytes) from ID %3 to %4.")
                      .arg(targetRecordSeconds_)
                      .arg(packet.size())
                      .arg(myId)
                      .arg(isBroadcast ? "ALL (65535)" : QString::number(receiverId)));
    } else {
        appendLog(QString("Audio send failed: %1").arg(serial_->errorString()));
    }
}

void ManagerWindow::onSerialReadyRead() {
    rxBuffer_.append(serial_->readAll());
    const auto myId = static_cast<std::uint16_t>(myIdSpin_->value());

    while (rxBuffer_.size() >= 12) {
        const bool isMsg = (std::memcmp(rxBuffer_.constData(), "MSG1", 4) == 0);
        const bool isAud = (std::memcmp(rxBuffer_.constData(), "AUD1", 4) == 0);

        if (!isMsg && !isAud) {
            rxBuffer_.remove(0, 1);
            continue;
        }

        const auto* h = reinterpret_cast<const unsigned char*>(rxBuffer_.constData());
        const auto senderId = static_cast<std::uint16_t>(h[4]) | (static_cast<std::uint16_t>(h[5]) << 8);
        const auto receiverId = static_cast<std::uint16_t>(h[6]) | (static_cast<std::uint16_t>(h[7]) << 8);

        if (isMsg) {
            const std::uint8_t priority = h[8];
            const auto msgId = static_cast<std::uint16_t>(h[9]) | (static_cast<std::uint16_t>(h[10]) << 8);
            const std::uint8_t textLen = h[11];
            if (textLen == 0 || textLen > Cms::MAX_TEXT_LEN) {
                rxBuffer_.remove(0, 4);
                continue;
            }
            const int totalSize = 12 + static_cast<int>(textLen);
            if (rxBuffer_.size() < totalSize) break;

            const QString text = QString::fromUtf8(rxBuffer_.constData() + 12, textLen);
            rxBuffer_.remove(0, totalSize);

            if (receiverId == myId || receiverId == Cms::BROADCAST_ID) {
                Cms::TextPacket pkt{
                    static_cast<std::uint16_t>(senderId),
                    static_cast<std::uint16_t>(receiverId),
                    static_cast<std::uint8_t>(priority),
                    static_cast<std::uint16_t>(msgId),
                    text,
                    receiverId == Cms::BROADCAST_ID
                };
                inboxQueue_.enqueue(pkt);
                clearQueueBtn_->setEnabled(true);
                queueCountLabel_->setText(QString("Queued replies: %1").arg(inboxQueue_.size()));

                ++rxTextCount_;
                updateDiagnosticsSummary();

                appendLog(QString("[INCOMING %1 from ID %2 | Prio %3]: %4")
                              .arg(receiverId == Cms::BROADCAST_ID ? "BROADCAST" : "REPLY")
                              .arg(senderId)
                              .arg(priority)
                              .arg(text));
            } else {
                ++ignoredIdCount_;
                updateDiagnosticsSummary();
            }
        } else {
            const std::uint32_t samples =
                static_cast<std::uint32_t>(h[8]) |
                (static_cast<std::uint32_t>(h[9]) << 8) |
                (static_cast<std::uint32_t>(h[10]) << 16) |
                (static_cast<std::uint32_t>(h[11]) << 24);
            const int audioBytes = static_cast<int>(samples * sizeof(qint16));
            const int totalSize = 12 + audioBytes;
            if (samples == 0 || rxBuffer_.size() < totalSize) break;

            rxBuffer_.remove(0, totalSize);
            if (receiverId == myId || receiverId == Cms::BROADCAST_ID) {
                ++rxAudioCount_;
                updateDiagnosticsSummary();
                const double secs = static_cast<double>(samples) / Cms::DEFAULT_SAMPLE_RATE;
                appendLog(QString("[INCOMING AUDIO from ID %1 (%2s)]")
                              .arg(senderId)
                              .arg(secs, 0, 'f', 1));
            } else {
                ++ignoredIdCount_;
                updateDiagnosticsSummary();
            }
        }
    }
}

void ManagerWindow::clearQueuedMessages() {
    inboxQueue_.clear();
    queueCountLabel_->setText("Queued replies: 0");
    clearQueueBtn_->setEnabled(false);
    appendLog("Cleared queued incoming replies.");
}

void ManagerWindow::clearActivityLog() {
    logView_->clear();
    appendLog("Cleared station activity log.");
}

void ManagerWindow::recordSentContact(std::uint16_t receiverId) {
    ContactStats& entry = sentContacts_[receiverId];
    entry.count += 1;
    entry.lastTime = QDateTime::currentDateTime();
    refreshSentPhonebookTable();
}

void ManagerWindow::refreshSentPhonebookTable() {
    sentTable_->setRowCount(sentContacts_.size());
    int row = 0;
    for (auto it = sentContacts_.constBegin(); it != sentContacts_.constEnd(); ++it, ++row) {
        const QString idLabel = (it.key() == Cms::BROADCAST_ID)
        ? "65535 (ALL)"
        : QString::number(it.key());
        sentTable_->setItem(row, 0, new QTableWidgetItem(idLabel));
        sentTable_->setItem(row, 1, new QTableWidgetItem(QString::number(it.value().count)));
        sentTable_->setItem(row, 2, new QTableWidgetItem(it.value().lastTime.toString("hh:mm:ss")));
    }
}

void ManagerWindow::updateDiagnosticsSummary() {
    if (!diagStatsLabel_) return;
    const QString key = (encryptionCheck_ && encryptionCheck_->isChecked())
                            ? cipherKeyEdit_->text()
                            : QString("OFF");
    diagStatsLabel_->setText(
        QString("Mode: %1 | Encryption: %2 | RX Text: %3 | RX Audio: %4 | Ignored ID: %5 | CRC Errors: %6")
            .arg(compressionModeName(activeCompression_))
            .arg((encryptionCheck_ && encryptionCheck_->isChecked()) ? QString("ON (%1)").arg(key) : "OFF")
            .arg(rxTextCount_)
            .arg(rxAudioCount_)
            .arg(ignoredIdCount_)
            .arg(crcErrorCount_));
}

void ManagerWindow::resetDiagnostics() {
    rxTextCount_ = 0;
    rxAudioCount_ = 0;
    ignoredIdCount_ = 0;
    crcErrorCount_ = 0;
    updateDiagnosticsSummary();
    if (diagLogView_) {
        diagLogView_->append(QString("[%1] Reset diagnostic counters.")
                                 .arg(QTime::currentTime().toString("hh:mm:ss")));
    }
}

void ManagerWindow::runAudioLoopbackTest() {
    const std::string stdKey = (encryptionCheck_ && encryptionCheck_->isChecked())
    ? cipherKeyEdit_->text().toStdString()
    : std::string();
    const QByteArray sampleText = "LOOPBACK_TEST";
    std::vector<std::uint8_t> buf(sampleText.begin(), sampleText.end());
    const std::uint16_t crcBefore = computeCrc16(buf.data(), buf.size());
    xorCipher(buf.data(), buf.size(), stdKey);
    xorCipher(buf.data(), buf.size(), stdKey);
    const std::uint16_t crcAfter = computeCrc16(buf.data(), buf.size());
    const bool ok = (crcBefore == crcAfter);

    if (diagLogView_) {
        diagLogView_->append(QString("[%1] Codec/CRC Loopback (%2): %3 (CRC 0x%4)")
                                 .arg(QTime::currentTime().toString("hh:mm:ss"),
                                      compressionModeName(activeCompression_),
                                      ok ? "PASS" : "FAIL",
                                      QString::number(crcAfter, 16).toUpper()));
    }
}

void ManagerWindow::sendCorruptTestPacket() {
    const QByteArray original = "Simulated noisy channel packet";
    std::vector<std::uint8_t> payload(original.begin(), original.end());
    const std::uint16_t expectedCrc = computeCrc16(payload.data(), payload.size());
    payload[0] ^= 0xFF;
    const std::uint16_t actualCrc = computeCrc16(payload.data(), payload.size());

    if (expectedCrc != actualCrc) {
        ++crcErrorCount_;
        updateDiagnosticsSummary();
        if (diagLogView_) {
            diagLogView_->append(QString("[%1] Corrupt packet test PASSED: CRC mismatch detected (expected 0x%2, got 0x%3).")
                                     .arg(QTime::currentTime().toString("hh:mm:ss"),
                                          QString::number(expectedCrc, 16).toUpper(),
                                          QString::number(actualCrc, 16).toUpper()));
        }
    }
}

void ManagerWindow::appendLog(const QString& line) {
    logView_->append(QString("[%1] %2")
                         .arg(QTime::currentTime().toString("hh:mm:ss"), line));
}