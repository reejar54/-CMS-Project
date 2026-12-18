#include "ManagerWindow.h"
#include "Phonebook.h"
#include "sound.h"
#include "Codec.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QGridLayout>
#include <QGroupBox>
#include <QHeaderView>
#include <QApplication>
#include <QPointer>
#include <QTime>
#include <QDateTime>
#include <algorithm>
#include <cmath>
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

    // FIX 5: QPointer so the thread never touches a destroyed button.
    QPointer<QPushButton> safeBtn(button);
    if (safeBtn) safeBtn->setEnabled(false);
    QVector<qint16> bufferCopy = samples;

    std::thread([safeBtn, buf = std::move(bufferCopy), logFn]() mutable {
        bool ok = false;
        if (InitializePlayback() != 0) {
            ok = (PlayBuffer(buf.data(), static_cast<long>(buf.size())) == 1);
            ClosePlayback();
        }
        QMetaObject::invokeMethod(qApp, [safeBtn, ok, logFn]() {
            if (safeBtn) safeBtn->setEnabled(true);
            logFn(ok ? "Audio playback finished." : "Audio playback failed (check output device).");
        }, Qt::QueuedConnection);
    }).detach();
}

QByteArray buildAudioPacketV2(std::uint16_t senderId,
                              std::uint16_t receiverId,
                              std::uint8_t compMode,
                              std::uint32_t sampleCount,
                              const std::uint8_t* payload,
                              std::uint32_t payloadBytes) {
    const unsigned char header[17] = {
        'A', 'U', 'D', '2',
        static_cast<unsigned char>(senderId),
        static_cast<unsigned char>(senderId >> 8),
        static_cast<unsigned char>(receiverId),
        static_cast<unsigned char>(receiverId >> 8),
        compMode,
        static_cast<unsigned char>(sampleCount),
        static_cast<unsigned char>(sampleCount >> 8),
        static_cast<unsigned char>(sampleCount >> 16),
        static_cast<unsigned char>(sampleCount >> 24),
        static_cast<unsigned char>(payloadBytes),
        static_cast<unsigned char>(payloadBytes >> 8),
        static_cast<unsigned char>(payloadBytes >> 16),
        static_cast<unsigned char>(payloadBytes >> 24)
    };

    QByteArray out;
    out.reserve(17 + static_cast<int>(payloadBytes));
    out.append(reinterpret_cast<const char*>(header), sizeof(header));
    if (payload && payloadBytes > 0) {
        out.append(reinterpret_cast<const char*>(payload), static_cast<int>(payloadBytes));
    }
    return out;
}
} // namespace

ManagerWindow::ManagerWindow(QWidget* parent)
    : QMainWindow(parent),
    serial_(new QSerialPort(this)),
    recordTimer_(new QTimer(this)) {
    setupUi();
    refreshPorts();
    loadPhonebooksForCurrentId();

    recordTimer_->setInterval(1000);
    connect(recordTimer_, &QTimer::timeout, this, &ManagerWindow::onRecordingTick);

    connect(refreshBtn_, &QPushButton::clicked, this, &ManagerWindow::refreshPorts);
    connect(connectBtn_, &QPushButton::clicked, this, &ManagerWindow::toggleConnection);
    connect(myIdSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        if (!serial_->isOpen()) {
            loadPhonebooksForCurrentId();
        }
    });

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
    connect(playReceivedAudioBtn_, &QPushButton::clicked, this, &ManagerWindow::playReceivedAudio);

    connect(viewModeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &ManagerWindow::refreshQueueView);
    connect(peekBtn_, &QPushButton::clicked, this, &ManagerWindow::peekOldestMessage);
    connect(dequeueBtn_, &QPushButton::clicked, this, &ManagerWindow::dequeueOldestMessage);
    connect(clearQueueBtn_, &QPushButton::clicked, this, &ManagerWindow::clearQueuedMessages);
    connect(clearLogBtn_, &QPushButton::clicked, this, &ManagerWindow::clearActivityLog);
    connect(serial_, &QSerialPort::readyRead, this, &ManagerWindow::onSerialReadyRead);
}

ManagerWindow::~ManagerWindow() {
    savePhonebooksForCurrentId();
    if (serial_->isOpen()) {
        serial_->close();
    }
}

void ManagerWindow::setupUi() {
    setWindowTitle("CMS Manager Station — Dispatch, Queue, Phonebooks & Audio");
    resize(1020, 760);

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
    myIdSpin_->setValue(123);

    targetIdSpin_ = new QSpinBox(this);
    targetIdSpin_->setRange(0, 65534);
    targetIdSpin_->setValue(101);

    prioritySpin_ = new QSpinBox(this);
    prioritySpin_->setRange(0, 7);
    prioritySpin_->setValue(3);

    connGrid->addWidget(new QLabel("COM Port:", this), 0, 0);
    connGrid->addWidget(portCombo_, 0, 1, 1, 3);
    connGrid->addWidget(refreshBtn_, 0, 4);
    connGrid->addWidget(connectBtn_, 0, 5);
    connGrid->addWidget(statusBadge_, 0, 6);

    connGrid->addWidget(new QLabel("Manager ID (0-65534):", this), 1, 0);
    connGrid->addWidget(myIdSpin_, 1, 1);
    connGrid->addWidget(new QLabel("Target ID:", this), 1, 2);
    connGrid->addWidget(targetIdSpin_, 1, 3);
    connGrid->addWidget(new QLabel("Priority (0-7):", this), 1, 4);
    connGrid->addWidget(prioritySpin_, 1, 5, 1, 2);

    rootLayout->addWidget(connGroup);

    // 2. Text Dispatch & Broadcast
    auto* textGroup = new QGroupBox("Text Dispatch & All-Hands Broadcast", this);
    auto* textRow = new QHBoxLayout(textGroup);
    messageEdit_ = new QLineEdit(this);
    messageEdit_->setPlaceholderText("Enter dispatch message (1..140 bytes)...");
    sendTextBtn_ = new QPushButton("Send Text", this);
    broadcastTextBtn_ = new QPushButton("Broadcast (65535)", this);
    broadcastTextBtn_->setObjectName("broadcastBtn");

    sendTextBtn_->setEnabled(false);
    broadcastTextBtn_->setEnabled(false);

    textRow->addWidget(messageEdit_, 1);
    textRow->addWidget(sendTextBtn_);
    textRow->addWidget(broadcastTextBtn_);
    rootLayout->addWidget(textGroup);

    // 3. Voice Recording Duration Picker & Audio Controls
    auto* audioGroup = new QGroupBox("Voice Message — Pick Duration, Preview & Transmit", this);
    auto* audioLayout = new QVBoxLayout(audioGroup);

    auto* durRow = new QHBoxLayout();
    durationSpin_ = new QSpinBox(this);
    durationSpin_->setRange(1, Cms::MAX_RECORD_SECONDS);
    durationSpin_->setValue(4);
    durationSpin_->setSuffix(" sec");

    durationSlider_ = new QSlider(Qt::Horizontal, this);
    durationSlider_->setRange(1, Cms::MAX_RECORD_SECONDS);
    durationSlider_->setValue(4);

    recordAudioBtn_ = new QPushButton("Record Audio", this);
    previewAudioBtn_ = new QPushButton("Preview Outgoing", this);
    previewAudioBtn_->setObjectName("secondaryBtn");
    previewAudioBtn_->setEnabled(false);

    sendAudioBtn_ = new QPushButton("Send Audio", this);
    sendAudioBtn_->setEnabled(false);

    broadcastAudioBtn_ = new QPushButton("Broadcast Audio", this);
    broadcastAudioBtn_->setObjectName("broadcastBtn");
    broadcastAudioBtn_->setEnabled(false);

    playReceivedAudioBtn_ = new QPushButton("Play Received Audio", this);
    playReceivedAudioBtn_->setEnabled(false);

    durRow->addWidget(new QLabel("Duration:", this));
    durRow->addWidget(durationSpin_);
    durRow->addWidget(durationSlider_, 1);
    durRow->addWidget(recordAudioBtn_);
    durRow->addWidget(previewAudioBtn_);
    durRow->addWidget(sendAudioBtn_);
    durRow->addWidget(broadcastAudioBtn_);
    durRow->addWidget(playReceivedAudioBtn_);

    recordProgress_ = new QProgressBar(this);
    recordProgress_->setValue(0);
    recordProgress_->setFormat("Idle — Pick duration (1-20s) and click Record Audio");

    audioStatusLabel_ = new QLabel("Outgoing: None | Received: None", this);
    audioStatusLabel_->setStyleSheet("color: #94a3b8;");

    audioLayout->addLayout(durRow);
    audioLayout->addWidget(recordProgress_);
    audioLayout->addWidget(audioStatusLabel_);
    rootLayout->addWidget(audioGroup);

    // 4. Lower Tabs: Dispatch & Inbox Queue | Phonebooks | Diagnostics
    tabs_ = new QTabWidget(this);

    // Tab 1: Inbox Queue (FIFO / Priority 7->0) + Activity Log
    auto* dispatchTab = new QWidget(this);
    auto* dispatchLayout = new QVBoxLayout(dispatchTab);

    auto* queueBar = new QHBoxLayout();
    queueCountLabel_ = new QLabel("Messages waiting: 0", this);
    queueCountLabel_->setStyleSheet("font-weight: 600; color: #93c5fd;");

    viewModeCombo_ = new QComboBox(this);
    viewModeCombo_->addItem("View: FIFO Arrival Order", 0);
    viewModeCombo_->addItem("View: Priority Order (7 -> 0)", 1);

    peekBtn_ = new QPushButton("Peek Oldest", this);
    peekBtn_->setObjectName("secondaryBtn");
    peekBtn_->setEnabled(false);

    dequeueBtn_ = new QPushButton("Read & Dequeue", this);
    dequeueBtn_->setObjectName("secondaryBtn");
    dequeueBtn_->setEnabled(false);

    clearQueueBtn_ = new QPushButton("Clear Queue", this);
    clearQueueBtn_->setObjectName("secondaryBtn");
    clearQueueBtn_->setEnabled(false);

    clearLogBtn_ = new QPushButton("Clear Log", this);
    clearLogBtn_->setObjectName("secondaryBtn");

    queueBar->addWidget(queueCountLabel_);
    queueBar->addWidget(viewModeCombo_);
    queueBar->addStretch(1);
    queueBar->addWidget(peekBtn_);
    queueBar->addWidget(dequeueBtn_);
    queueBar->addWidget(clearQueueBtn_);
    queueBar->addWidget(clearLogBtn_);
    dispatchLayout->addLayout(queueBar);

    auto* splitRow = new QHBoxLayout();
    queueTable_ = new QTableWidget(0, 5, this);
    queueTable_->setHorizontalHeaderLabels({ "Order", "From ID", "Prio", "Msg #", "Message" });
    queueTable_->horizontalHeader()->setStretchLastSection(true);
    queueTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    queueTable_->setSelectionBehavior(QAbstractItemView::SelectRows);

    logView_ = new QTextEdit(this);
    logView_->setReadOnly(true);

    splitRow->addWidget(queueTable_, 1);
    splitRow->addWidget(logView_, 1);
    dispatchLayout->addLayout(splitRow, 1);
    tabs_->addTab(dispatchTab, "Inbox Queue & Log");

    // Tab 2: Sent & Received Phonebooks
    auto* pbTab = new QWidget(this);
    auto* pbLayout = new QHBoxLayout(pbTab);

    auto* sentGroup = new QGroupBox("Sent Phonebook (Dispatched IDs)", this);
    auto* sentLayout = new QVBoxLayout(sentGroup);
    sentTable_ = new QTableWidget(0, 3, this);
    sentTable_->setHorizontalHeaderLabels({ "Receiver ID", "Sent Count", "Last Sent" });
    sentTable_->horizontalHeader()->setStretchLastSection(true);
    sentTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    sentLayout->addWidget(sentTable_);

    auto* recvGroup = new QGroupBox("Received Phonebook (Incoming IDs)", this);
    auto* recvLayout = new QVBoxLayout(recvGroup);
    receivedTable_ = new QTableWidget(0, 3, this);
    receivedTable_->setHorizontalHeaderLabels({ "Sender ID", "Received Count", "Last Seen" });
    receivedTable_->horizontalHeader()->setStretchLastSection(true);
    receivedTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    recvLayout->addWidget(receivedTable_);

    pbLayout->addWidget(sentGroup, 1);
    pbLayout->addWidget(recvGroup, 1);
    tabs_->addTab(pbTab, "Phonebooks (Sent / Received)");

    // Tab 3: Diagnostics, Compression & Security
    auto* diagTab = new QWidget(this);
    auto* diagLayout = new QVBoxLayout(diagTab);

    auto* controlsGrid = new QGridLayout();
    compressionCombo_ = new QComboBox(this);
    compressionCombo_->addItem("8-bit u-Law (2:1 Voice)", static_cast<int>(CompressionMode::MuLaw));
    compressionCombo_->addItem("IMA ADPCM (4:1 Voice)", static_cast<int>(CompressionMode::Adpcm));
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
        savePhonebooksForCurrentId();
        serial_->close();
        connectBtn_->setText("Connect");
        portCombo_->setEnabled(true);
        refreshBtn_->setEnabled(true);
        myIdSpin_->setEnabled(true);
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
    loadPhonebooksForCurrentId();
    connectBtn_->setText("Disconnect");
    portCombo_->setEnabled(false);
    refreshBtn_->setEnabled(false);
    myIdSpin_->setEnabled(false);
    sendTextBtn_->setEnabled(true);
    broadcastTextBtn_->setEnabled(true);
    if (hasOutgoingAudio_) {
        sendAudioBtn_->setEnabled(true);
        broadcastAudioBtn_->setEnabled(true);
    }
    statusBadge_->setText(QString("Status: Connected (%1 @ 115200)").arg(portName));
    statusBadge_->setStyleSheet("color: #34d399; font-weight: 600;");
    appendLog(QString("Station %1 online on %2 (115200 baud).").arg(myIdSpin_->value()).arg(portName));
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

    // FIX 5: QPointer so the thread never touches a destroyed window.
    QPointer<ManagerWindow> self(this);

    std::thread([self, samples]() {
        int ok = 0;
        if (InitializeRecording() != 0) {
            ok = RecordBuffer(iBigBuf, samples);
            CloseRecording();
        }

        if (!self) return;

        QMetaObject::invokeMethod(self.data(), [self, ok, samples]() {
            if (!self) return;

            self->recordTimer_->stop();
            self->recordAudioBtn_->setEnabled(true);
            self->durationSpin_->setEnabled(true);
            self->durationSlider_->setEnabled(true);

            if (ok == 1 && samples > 0) {
                self->outgoingSamples_.resize(static_cast<int>(samples));
                std::memcpy(self->outgoingSamples_.data(), iBigBuf,
                            static_cast<size_t>(samples) * sizeof(short));
                self->hasOutgoingAudio_ = true;

                self->previewAudioBtn_->setEnabled(true);
                if (self->serial_->isOpen()) {
                    self->sendAudioBtn_->setEnabled(true);
                    self->broadcastAudioBtn_->setEnabled(true);
                }

                self->recordProgress_->setValue(self->targetRecordSeconds_);
                self->recordProgress_->setFormat(
                    QString("Completed (%1s clip ready)").arg(self->targetRecordSeconds_));
                self->updateAudioStatusLabel();
                self->appendLog("Microphone recording completed.");
            } else {
                self->hasOutgoingAudio_ = false;
                self->recordProgress_->setFormat("Recording failed — check microphone");
                self->appendLog("Recording failed (check Windows microphone permissions/device).");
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

    const auto sampleCount = static_cast<std::uint32_t>(outgoingSamples_.size());
    const int rawBytes = static_cast<int>(sampleCount * sizeof(qint16));

    std::vector<std::uint8_t> payload = compressAudio(
        outgoingSamples_.constData(),
        static_cast<std::size_t>(outgoingSamples_.size()),
        activeCompression_);

    // FIX 4: never call xorCipher with an empty key.
    const bool useXor = (encryptionCheck_ && encryptionCheck_->isChecked());
    if (useXor) {
        const std::string key = cipherKeyEdit_->text().toStdString();
        if (key.empty()) {
            appendLog("XOR encryption is ON but the key is empty. Enter a key or turn encryption off.");
            return;
        }
        if (!payload.empty()) {
            xorCipher(payload.data(), payload.size(), key);
        }
    }

    QByteArray packet = buildAudioPacketV2(
        myId,
        receiverId,
        static_cast<std::uint8_t>(activeCompression_),
        sampleCount,
        payload.data(),
        static_cast<std::uint32_t>(payload.size()));

    const std::uint16_t crc = computeCrc16(
        packet.constData(),
        static_cast<std::size_t>(packet.size()));
    packet.append(static_cast<char>(crc & 0xFF));
    packet.append(static_cast<char>((crc >> 8) & 0xFF));

    if (serial_->write(packet) == packet.size()) {
        recordSentContact(receiverId);
        const double ratio = (payload.size() > 0)
                                 ? static_cast<double>(rawBytes) / static_cast<double>(payload.size())
                                 : 0.0;
        appendLog(QString("Sent %1s audio [%2]: %3 B payload (%4 B wire, raw %5 B, %6x) ID %7 -> %8.")
                      .arg(targetRecordSeconds_)
                      .arg(compressionModeName(activeCompression_))
                      .arg(payload.size())
                      .arg(packet.size())
                      .arg(rawBytes)
                      .arg(ratio, 0, 'f', 2)
                      .arg(myId)
                      .arg(isBroadcast ? "ALL (65535)" : QString::number(receiverId)));
    } else {
        appendLog(QString("Audio send failed: %1").arg(serial_->errorString()));
    }
}

void ManagerWindow::playReceivedAudio() {
    if (!hasReceivedAudio_ || receivedSamples_.isEmpty()) {
        appendLog("No incoming audio clip received yet.");
        return;
    }

    const double secs = static_cast<double>(receivedSamples_.size()) / Cms::DEFAULT_SAMPLE_RATE;
    receivedAudioUnread_ = false;
    updateAudioStatusLabel();
    appendLog(QString("Playing received audio (%1s, %2 samples)...")
                  .arg(secs, 0, 'f', 1)
                  .arg(receivedSamples_.size()));

    playSamplesAsync(playReceivedAudioBtn_, receivedSamples_, [this](const QString& msg) {
        appendLog(msg);
    });
}

void ManagerWindow::onSerialReadyRead() {
    rxBuffer_.append(serial_->readAll());
    const auto myId = static_cast<std::uint16_t>(myIdSpin_->value());

    const std::uint64_t maxSamples =
        static_cast<std::uint64_t>(Cms::DEFAULT_SAMPLE_RATE) * Cms::MAX_RECORD_SECONDS;

    while (rxBuffer_.size() >= 12) {
        const bool isMsg = (std::memcmp(rxBuffer_.constData(), "MSG1", 4) == 0);
        const bool isAud = (std::memcmp(rxBuffer_.constData(), "AUD1", 4) == 0);
        const bool isAud2 = (std::memcmp(rxBuffer_.constData(), "AUD2", 4) == 0);

        if (!isMsg && !isAud && !isAud2) {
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
                Cms::TextPacket pkt;
                pkt.senderId = static_cast<std::uint16_t>(senderId);
                pkt.receiverId = static_cast<std::uint16_t>(receiverId);
                pkt.priority = priority;
                pkt.msgId = static_cast<std::uint16_t>(msgId);
                pkt.text = text;
                pkt.isBroadcast = (receiverId == Cms::BROADCAST_ID);
                inboxQueue_.enqueue(pkt);
                refreshQueueView();
                recordReceivedContact(senderId);

                ++rxTextCount_;
                updateDiagnosticsSummary();
                QApplication::beep();

                appendLog(QString("[INCOMING %1 from ID %2 | Prio %3]: %4")
                              .arg(receiverId == Cms::BROADCAST_ID ? "BROADCAST" : "REPLY")
                              .arg(senderId)
                              .arg(priority)
                              .arg(text));
            } else {
                ++ignoredIdCount_;
                updateDiagnosticsSummary();
            }
        } else if (isAud2) {
            constexpr int hdrLen = 17;
            if (rxBuffer_.size() < hdrLen + 2) break;

            const auto compMode = static_cast<CompressionMode>(h[8]);
            const std::uint32_t sampleCount =
                static_cast<std::uint32_t>(h[9]) |
                (static_cast<std::uint32_t>(h[10]) << 8) |
                (static_cast<std::uint32_t>(h[11]) << 16) |
                (static_cast<std::uint32_t>(h[12]) << 24);
            const std::uint32_t payloadBytes =
                static_cast<std::uint32_t>(h[13]) |
                (static_cast<std::uint32_t>(h[14]) << 8) |
                (static_cast<std::uint32_t>(h[15]) << 16) |
                (static_cast<std::uint32_t>(h[16]) << 24);

            // FIX 3: tight size limits, same as the Receiver.
            if (sampleCount == 0 || sampleCount > maxSamples ||
                payloadBytes == 0 || payloadBytes > maxSamples * 3) {
                rxBuffer_.remove(0, 4);
                continue;
            }

            // FIX 1: include the 2 CRC bytes in the packet size.
            const int totalSize = hdrLen + static_cast<int>(payloadBytes) + 2;
            if (rxBuffer_.size() < totalSize) break;

            std::vector<std::uint8_t> buf(payloadBytes);
            std::memcpy(buf.data(), rxBuffer_.constData() + hdrLen, payloadBytes);

            const auto* crcPtr = reinterpret_cast<const unsigned char*>(
                rxBuffer_.constData() + hdrLen + payloadBytes);
            const std::uint16_t recvCrc =
                static_cast<std::uint16_t>(crcPtr[0]) | (static_cast<std::uint16_t>(crcPtr[1]) << 8);

            const std::uint16_t calcCrc = computeCrc16(
                rxBuffer_.constData(),
                static_cast<std::size_t>(hdrLen + static_cast<int>(payloadBytes)));

            rxBuffer_.remove(0, totalSize);

            if (receiverId == myId || receiverId == Cms::BROADCAST_ID) {
                if (calcCrc != recvCrc) {
                    ++crcErrorCount_;
                    updateDiagnosticsSummary();
                    appendLog(QString("[ERROR] Corrupted AUD2 from ID %1 (CRC-16 mismatch).").arg(senderId));
                    continue;
                }

                // FIX 4: skip XOR if the key is empty.
                const bool useXor = (encryptionCheck_ && encryptionCheck_->isChecked());
                if (useXor) {
                    const std::string key = cipherKeyEdit_->text().toStdString();
                    if (!key.empty()) {
                        xorCipher(buf.data(), buf.size(), key);
                    }
                }

                std::vector<short> pcmOut;
                if (!decompressAudio(buf.data(), buf.size(), compMode, sampleCount, pcmOut)) {
                    appendLog(QString("[AUD2 DECOMPRESS FAILED from ID %1 (%2)]")
                                  .arg(senderId)
                                  .arg(compressionModeName(compMode)));
                    continue;
                }

                receivedSamples_.resize(static_cast<int>(pcmOut.size()));
                if (!pcmOut.empty()) {
                    std::memcpy(receivedSamples_.data(), pcmOut.data(), pcmOut.size() * sizeof(short));
                }

                hasReceivedAudio_ = true;
                receivedAudioUnread_ = true;
                playReceivedAudioBtn_->setEnabled(true);
                updateAudioStatusLabel();
                recordReceivedContact(senderId);

                ++rxAudioCount_;
                updateDiagnosticsSummary();
                QApplication::beep();

                const double secs = static_cast<double>(pcmOut.size()) / Cms::DEFAULT_SAMPLE_RATE;
                appendLog(QString("[INCOMING AUD2 from ID %1 (%2s, %3, %4 B)] -> Click 'Play Received Audio'.")
                              .arg(senderId)
                              .arg(secs, 0, 'f', 1)
                              .arg(compressionModeName(compMode))
                              .arg(payloadBytes));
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

            // FIX 2: bad header is dropped instead of stalling the buffer.
            if (samples == 0 || samples > maxSamples) {
                rxBuffer_.remove(0, 4);
                continue;
            }

            const int audioBytes = static_cast<int>(samples * sizeof(qint16));
            const int totalSize = 12 + audioBytes;
            if (rxBuffer_.size() < totalSize) break;

            const QByteArray rawPcm = rxBuffer_.mid(12, audioBytes);
            rxBuffer_.remove(0, totalSize);

            if (receiverId == myId || receiverId == Cms::BROADCAST_ID) {
                receivedSamples_.resize(static_cast<int>(samples));
                std::memcpy(receivedSamples_.data(), rawPcm.constData(), static_cast<size_t>(audioBytes));
                hasReceivedAudio_ = true;
                receivedAudioUnread_ = true;
                playReceivedAudioBtn_->setEnabled(true);
                updateAudioStatusLabel();
                recordReceivedContact(senderId);

                ++rxAudioCount_;
                updateDiagnosticsSummary();
                QApplication::beep();

                const double secs = static_cast<double>(samples) / Cms::DEFAULT_SAMPLE_RATE;
                appendLog(QString("[INCOMING AUDIO from ID %1 (%2s)] -> Click 'Play Received Audio'.")
                              .arg(senderId)
                              .arg(secs, 0, 'f', 1));
            } else {
                ++ignoredIdCount_;
                updateDiagnosticsSummary();
            }
        }
    }
}

void ManagerWindow::refreshQueueView() {
    const bool byPriority = (viewModeCombo_ && viewModeCombo_->currentData().toInt() == 1);
    QVector<Cms::TextPacket> items;
    items.reserve(inboxQueue_.size());
    for (qsizetype i = 0; i < inboxQueue_.size(); ++i) {
        items.push_back(inboxQueue_.at(i));
    }

    if (byPriority) {
        std::stable_sort(items.begin(), items.end(),
                         [](const Cms::TextPacket& a, const Cms::TextPacket& b) {
                             return a.priority > b.priority;
                         });
    }

    queueTable_->setRowCount(items.size());
    for (int i = 0; i < items.size(); ++i) {
        const auto& m = items[i];
        queueTable_->setItem(i, 0, new QTableWidgetItem(QString::number(i + 1)));
        queueTable_->setItem(i, 1, new QTableWidgetItem(QString::number(m.senderId)));
        queueTable_->setItem(i, 2, new QTableWidgetItem(QString::number(m.priority)));
        queueTable_->setItem(i, 3, new QTableWidgetItem(QString("#%1").arg(m.msgId)));
        queueTable_->setItem(i, 4, new QTableWidgetItem(m.text));
    }

    const bool hasItems = !inboxQueue_.isEmpty();
    queueCountLabel_->setText(QString("Messages waiting: %1").arg(inboxQueue_.size()));
    peekBtn_->setEnabled(hasItems);
    dequeueBtn_->setEnabled(hasItems);
    clearQueueBtn_->setEnabled(hasItems);
}

void ManagerWindow::peekOldestMessage() {
    if (inboxQueue_.isEmpty()) return;
    const auto& m = inboxQueue_.head();
    appendLog(QString("[PEEK #%1 from ID %2 | Prio %3]: %4")
                  .arg(m.msgId).arg(m.senderId).arg(m.priority).arg(m.text));
}

void ManagerWindow::dequeueOldestMessage() {
    if (inboxQueue_.isEmpty()) return;
    const auto m = inboxQueue_.dequeue();
    refreshQueueView();
    appendLog(QString("[READ & POPPED #%1 from ID %2 | Prio %3]: %4")
                  .arg(m.msgId).arg(m.senderId).arg(m.priority).arg(m.text));
}

void ManagerWindow::clearQueuedMessages() {
    inboxQueue_.clear();
    refreshQueueView();
    appendLog("Cleared queued incoming replies.");
}

void ManagerWindow::clearActivityLog() {
    logView_->clear();
    appendLog("Cleared station activity log.");
}

void ManagerWindow::loadPhonebooksForCurrentId() {
    const int id = myIdSpin_->value();
    const QByteArray sentFile = QString("sent_phonebook_%1.txt").arg(id).toUtf8();
    const QByteArray recvFile = QString("received_phonebook_%1.txt").arg(id).toUtf8();

    phonebookClearAll();
    phonebookLoad(sentFile.constData(), PhonebookMode::Sent);
    phonebookLoad(recvFile.constData(), PhonebookMode::Received);

    sentContacts_.clear();
    receivedContacts_.clear();
    refreshSentPhonebookTable();
    refreshReceivedPhonebookTable();
}

void ManagerWindow::savePhonebooksForCurrentId() {
    const int id = myIdSpin_->value();
    const QByteArray sentFile = QString("sent_phonebook_%1.txt").arg(id).toUtf8();
    const QByteArray recvFile = QString("received_phonebook_%1.txt").arg(id).toUtf8();
    phonebookSave(sentFile.constData(), PhonebookMode::Sent);
    phonebookSave(recvFile.constData(), PhonebookMode::Received);
}

void ManagerWindow::recordSentContact(std::uint16_t receiverId) {
    phonebookRecord(receiverId, PhonebookMode::Sent);
    ContactStats& entry = sentContacts_[receiverId];
    entry.count += 1;
    entry.lastTime = QDateTime::currentDateTime();
    refreshSentPhonebookTable();
    savePhonebooksForCurrentId();
}

void ManagerWindow::recordReceivedContact(std::uint16_t senderId) {
    phonebookRecord(senderId, PhonebookMode::Received);
    ContactStats& entry = receivedContacts_[senderId];
    entry.count += 1;
    entry.lastTime = QDateTime::currentDateTime();
    refreshReceivedPhonebookTable();
    savePhonebooksForCurrentId();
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

void ManagerWindow::refreshReceivedPhonebookTable() {
    receivedTable_->setRowCount(receivedContacts_.size());
    int row = 0;
    for (auto it = receivedContacts_.constBegin(); it != receivedContacts_.constEnd(); ++it, ++row) {
        receivedTable_->setItem(row, 0, new QTableWidgetItem(QString::number(it.key())));
        receivedTable_->setItem(row, 1, new QTableWidgetItem(QString::number(it.value().count)));
        receivedTable_->setItem(row, 2, new QTableWidgetItem(it.value().lastTime.toString("hh:mm:ss")));
    }
}

void ManagerWindow::updateAudioStatusLabel() {
    const QString outStr = hasOutgoingAudio_
                               ? QString("%1 samples").arg(outgoingSamples_.size())
                               : QString("None");

    QString inStr = "None";
    if (hasReceivedAudio_) {
        const double secs = static_cast<double>(receivedSamples_.size()) / Cms::DEFAULT_SAMPLE_RATE;
        inStr = QString("%1s (%2)")
                    .arg(secs, 0, 'f', 1)
                    .arg(receivedAudioUnread_ ? "UNREAD" : "REPLAY");
    }

    audioStatusLabel_->setText(QString("Outgoing: %1 | Received: %2").arg(outStr, inStr));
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
    if (!diagLogView_) return;

    // Use the recorded clip if there is one; otherwise a 1-second synthetic test tone,
    // so the test also works without a microphone.
    std::vector<short> pcm;
    QString source;
    if (hasOutgoingAudio_ && !outgoingSamples_.isEmpty()) {
        pcm.assign(outgoingSamples_.constBegin(), outgoingSamples_.constEnd());
        source = QString("recorded clip, %1 samples").arg(pcm.size());
    } else {
        const int n = Cms::DEFAULT_SAMPLE_RATE;
        pcm.resize(static_cast<std::size_t>(n));
        for (int i = 0; i < n; ++i) {
            const double t = static_cast<double>(i) / Cms::DEFAULT_SAMPLE_RATE;
            const double env = 0.5 + 0.5 * std::sin(2.0 * 3.14159265358979 * 3.0 * t);
            pcm[static_cast<std::size_t>(i)] = static_cast<short>(
                env * (9000.0 * std::sin(2.0 * 3.14159265358979 * 220.0 * t) +
                       4000.0 * std::sin(2.0 * 3.14159265358979 * 880.0 * t)));
        }
        source = QString("synthetic tone, %1 samples (no clip recorded)").arg(pcm.size());
    }

    const QString stamp = QTime::currentTime().toString("hh:mm:ss");
    diagLogView_->append(QString("[%1] Codec loopback on %2, XOR %3 (compress -> XOR -> CRC -> un-XOR -> decompress):")
                             .arg(stamp, source, stdKey.empty() ? "OFF" : "ON"));

    const CompressionMode modes[] = { CompressionMode::None, CompressionMode::MuLaw,
                                     CompressionMode::Adpcm, CompressionMode::Rle };
    for (const CompressionMode m : modes) {
        const CodecTestResult r = runCodecRoundTrip(pcm.data(), pcm.size(), m, stdKey);
        const bool lossless = (m == CompressionMode::None || m == CompressionMode::Rle);
        const bool pass = r.ran && r.decoded && r.crcOk && (!lossless || r.exact);

        QString quality;
        if (!r.decoded) {
            quality = "decode failed";
        } else if (r.exact) {
            quality = "exact match";
        } else {
            quality = QString("max error %1, SNR %2 dB").arg(r.maxError).arg(r.snrDb, 0, 'f', 1);
        }

        diagLogView_->append(QString("    %1%2: %3 | %4 B (%5x) | %6")
                                 .arg(compressionModeName(m))
                                 .arg(m == activeCompression_ ? " [selected]" : "")
                                 .arg(pass ? "PASS" : "FAIL")
                                 .arg(r.compressedBytes)
                                 .arg(r.ratio, 0, 'f', 2)
                                 .arg(quality));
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