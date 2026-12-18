#include "ReceiverWindow.h"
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
#include <cstring>
#include <thread>
#include <functional>
#include <vector>

namespace {
void playSamplesAsync(QPushButton* button, const QVector<qint16>& samples,
                      std::function<void(const QString&)> logFn) {
    if (samples.isEmpty()) {
        logFn("No audio samples to play.");
        return;
    }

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
} // namespace

ReceiverWindow::ReceiverWindow(QWidget* parent)
    : QMainWindow(parent),
    serial_(new QSerialPort(this)) {
    setupUi();
    refreshPorts();
    loadPhonebookForCurrentId();

    connect(refreshBtn_, &QPushButton::clicked, this, &ReceiverWindow::refreshPorts);
    connect(connectBtn_, &QPushButton::clicked, this, &ReceiverWindow::toggleConnection);
    connect(myIdSpin_, QOverload<int>::of(&QSpinBox::valueChanged), this, [this](int) {
        if (!serial_->isOpen()) {
            loadPhonebookForCurrentId();
        }
    });

    connect(viewModeCombo_, QOverload<int>::of(&QComboBox::currentIndexChanged),
            this, &ReceiverWindow::refreshQueueView);
    connect(peekBtn_, &QPushButton::clicked, this, &ReceiverWindow::peekOldestMessage);
    connect(dequeueBtn_, &QPushButton::clicked, this, &ReceiverWindow::readNextQueuedMessage);
    connect(clearQueueBtn_, &QPushButton::clicked, this, &ReceiverWindow::clearQueuedMessages);
    connect(clearLogBtn_, &QPushButton::clicked, this, &ReceiverWindow::clearInboxLog);
    connect(playAudioBtn_, &QPushButton::clicked, this, &ReceiverWindow::playReceivedAudio);
    connect(serial_, &QSerialPort::readyRead, this, &ReceiverWindow::onSerialReadyRead);
}

ReceiverWindow::~ReceiverWindow() {
    savePhonebookForCurrentId();
    if (serial_->isOpen()) {
        serial_->close();
    }
}

void ReceiverWindow::setupUi() {
    setWindowTitle("CMS Worker Receiver Station — Automatic Inbox, Queue & Voice");
    resize(980, 700);

    auto* central = new QWidget(this);
    auto* rootLayout = new QVBoxLayout(central);
    rootLayout->setSpacing(10);
    rootLayout->setContentsMargins(14, 14, 14, 14);

    // 1. Port & Worker ID
    auto* topGroup = new QGroupBox("Worker Station Setup (Auto-Listens for ID & Broadcast 65535)", this);
    auto* topGrid = new QGridLayout(topGroup);

    portCombo_ = new QComboBox(this);
    refreshBtn_ = new QPushButton("Refresh Ports", this);
    refreshBtn_->setObjectName("secondaryBtn");
    connectBtn_ = new QPushButton("Start Listening", this);

    myIdSpin_ = new QSpinBox(this);
    myIdSpin_->setRange(0, 65534);
    myIdSpin_->setValue(101);

    alertBanner_ = new QLabel("Standby — Connect a COM port to receive messages automatically", this);
    alertBanner_->setStyleSheet(
        "background-color: #1e293b; color: #cbd5e1; padding: 8px 12px; border-radius: 6px; font-weight: 600;");

    topGrid->addWidget(new QLabel("COM Port:", this), 0, 0);
    topGrid->addWidget(portCombo_, 0, 1, 1, 2);
    topGrid->addWidget(refreshBtn_, 0, 3);
    topGrid->addWidget(connectBtn_, 0, 4);

    topGrid->addWidget(new QLabel("Worker ID (0-65534):", this), 1, 0);
    topGrid->addWidget(myIdSpin_, 1, 1);
    topGrid->addWidget(alertBanner_, 1, 2, 1, 3);

    rootLayout->addWidget(topGroup);

    // 2. Inbox Queue & Voice Notification Controls
    auto* actionGroup = new QGroupBox("Inbox Queue Controls & Voice Playback", this);
    auto* actionRow = new QHBoxLayout(actionGroup);

    queueCountLabel_ = new QLabel("Messages waiting: 0", this);
    queueCountLabel_->setStyleSheet("font-weight: 600; color: #93c5fd;");

    viewModeCombo_ = new QComboBox(this);
    viewModeCombo_->addItem("View: FIFO Arrival Order", 0);
    viewModeCombo_->addItem("View: Priority Order (7 -> 0)", 1);

    peekBtn_ = new QPushButton("Peek Oldest", this);
    peekBtn_->setObjectName("secondaryBtn");
    peekBtn_->setEnabled(false);

    dequeueBtn_ = new QPushButton("Read & Pop Oldest", this);
    dequeueBtn_->setObjectName("secondaryBtn");
    dequeueBtn_->setEnabled(false);

    clearQueueBtn_ = new QPushButton("Clear Queue", this);
    clearQueueBtn_->setObjectName("secondaryBtn");
    clearQueueBtn_->setEnabled(false);

    clearLogBtn_ = new QPushButton("Clear Log", this);
    clearLogBtn_->setObjectName("secondaryBtn");

    playAudioBtn_ = new QPushButton("Play Received Audio", this);
    playAudioBtn_->setEnabled(false);

    audioStateLabel_ = new QLabel("Voice clip: None", this);
    audioStateLabel_->setStyleSheet("color: #94a3b8;");

    actionRow->addWidget(queueCountLabel_);
    actionRow->addWidget(viewModeCombo_);
    actionRow->addWidget(peekBtn_);
    actionRow->addWidget(dequeueBtn_);
    actionRow->addWidget(clearQueueBtn_);
    actionRow->addWidget(clearLogBtn_);
    actionRow->addSpacing(8);
    actionRow->addWidget(playAudioBtn_);
    actionRow->addWidget(audioStateLabel_, 1);

    rootLayout->addWidget(actionGroup);

    // 3. Queue Table + Received Phonebook + Activity Feed
    auto* midTable = new QTableWidget(0, 5, this);
    midTable->setHorizontalHeaderLabels({ "Order", "From ID", "Prio", "Msg #", "Message" });
    midTable->horizontalHeader()->setStretchLastSection(true);
    midTable->setEditTriggers(QAbstractItemView::NoEditTriggers);
    midTable->setSelectionBehavior(QAbstractItemView::SelectRows);
    queueTable_ = midTable;

    auto* lowerRow = new QHBoxLayout();

    auto* pbGroup = new QGroupBox("Received Phonebook (Sender IDs)", this);
    auto* pbLayout = new QVBoxLayout(pbGroup);
    receivedTable_ = new QTableWidget(0, 3, this);
    receivedTable_->setHorizontalHeaderLabels({ "Sender ID", "Received", "Last Seen" });
    receivedTable_->horizontalHeader()->setStretchLastSection(true);
    receivedTable_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    receivedTable_->setSelectionBehavior(QAbstractItemView::SelectRows);
    pbLayout->addWidget(receivedTable_);

    auto* feedGroup = new QGroupBox("Incoming Messages & Notifications", this);
    auto* feedLayout = new QVBoxLayout(feedGroup);
    inboxView_ = new QTextEdit(this);
    inboxView_->setReadOnly(true);
    feedLayout->addWidget(inboxView_);

    lowerRow->addWidget(pbGroup, 1);
    lowerRow->addWidget(feedGroup, 1);

    rootLayout->addWidget(queueTable_, 1);
    rootLayout->addLayout(lowerRow, 1);

    setCentralWidget(central);
}

void ReceiverWindow::refreshPorts() {
    Cms::populateComPorts(portCombo_);
    const bool hasPort = !portCombo_->currentData().toString().isEmpty();
    if (!serial_->isOpen()) {
        connectBtn_->setEnabled(hasPort);
    }
    appendLog(QString("Scanned COM ports: %1 found.")
                  .arg(hasPort ? QString::number(portCombo_->count()) : QString("0")));
}

void ReceiverWindow::toggleConnection() {
    if (serial_->isOpen()) {
        savePhonebookForCurrentId();
        serial_->close();
        connectBtn_->setText("Start Listening");
        portCombo_->setEnabled(true);
        refreshBtn_->setEnabled(true);
        myIdSpin_->setEnabled(true);
        alertBanner_->setText("Stopped listening — COM port closed");
        alertBanner_->setStyleSheet(
            "background-color: #2a1d24; color: #fca5a5; padding: 8px 12px; border-radius: 6px; font-weight: 600;");
        appendLog("Stopped serial listener.");
        return;
    }

    const QString portName = portCombo_->currentData().toString();
    if (portName.isEmpty()) {
        appendLog("Select a valid COM port first.");
        return;
    }

    serial_->setPortName(portName);
    serial_->setBaudRate(QSerialPort::Baud115200); // baud rate
    serial_->setDataBits(QSerialPort::Data8);
    serial_->setParity(QSerialPort::NoParity);
    serial_->setStopBits(QSerialPort::OneStop);
    serial_->setFlowControl(QSerialPort::NoFlowControl);

    if (!serial_->open(QIODevice::ReadOnly)) {
        appendLog(QString("Failed to open %1: %2").arg(portName, serial_->errorString()));
        return;
    }

    rxBuffer_.clear();
    loadPhonebookForCurrentId();
    connectBtn_->setText("Stop Listening");
    portCombo_->setEnabled(false);
    refreshBtn_->setEnabled(false);
    myIdSpin_->setEnabled(false);
    alertBanner_->setText(QString("Listening on %1 for ID %2 & Broadcast (65535)")
                              .arg(portName)
                              .arg(myIdSpin_->value()));
    alertBanner_->setStyleSheet(
        "background-color: #132a24; color: #6ee7b7; padding: 8px 12px; border-radius: 6px; font-weight: 600;");
    appendLog(QString("Worker Station %1 online on %2 (115200 baud).")
                  .arg(myIdSpin_->value())
                  .arg(portName));
}

void ReceiverWindow::onSerialReadyRead() {
    rxBuffer_.append(serial_->readAll());
    const auto myId = static_cast<std::uint16_t>(myIdSpin_->value());

    while (rxBuffer_.size() >= 12) {
        const bool isMsg1 = (std::memcmp(rxBuffer_.constData(), "MSG1", 4) == 0);
        const bool isAud1 = (std::memcmp(rxBuffer_.constData(), "AUD1", 4) == 0);
        const bool isAud2 = (std::memcmp(rxBuffer_.constData(), "AUD2", 4) == 0);

        if (!isMsg1 && !isAud1 && !isAud2) {
            rxBuffer_.remove(0, 1);
            continue;
        }

        const auto* h = reinterpret_cast<const unsigned char*>(rxBuffer_.constData());
        const auto senderId   = static_cast<std::uint16_t>(h[4]) | (static_cast<std::uint16_t>(h[5]) << 8);
        const auto receiverId = static_cast<std::uint16_t>(h[6]) | (static_cast<std::uint16_t>(h[7]) << 8);

        if (isMsg1) {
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
                pkt.senderId = senderId;
                pkt.receiverId = receiverId;
                pkt.priority = priority;
                pkt.msgId = msgId;
                pkt.text = text;
                pkt.isBroadcast = (receiverId == Cms::BROADCAST_ID);

                inboxQueue_.enqueue(pkt);
                refreshQueueView();
                recordReceivedContact(senderId);

                QApplication::beep();
                alertBanner_->setText(QString("NEW %1 from ID %2 (Prio %3)")
                                          .arg(pkt.isBroadcast ? "BROADCAST" : "MESSAGE")
                                          .arg(senderId)
                                          .arg(priority));
                alertBanner_->setStyleSheet(
                    "background-color: #1e3a5f; color: #bae6fd; padding: 8px 12px; border-radius: 6px; font-weight: 700;");
                appendLog(QString("[%1 from ID %2 | Prio %3 | #%4]: %5")
                              .arg(pkt.isBroadcast ? "BROADCAST" : "MSG")
                              .arg(senderId)
                              .arg(priority)
                              .arg(msgId)
                              .arg(text));
            }
        } else if (isAud2) {
            constexpr int hdrLen = 17;
            if (rxBuffer_.size() < hdrLen + 2) break;

            const auto compMode = static_cast<CompressionMode>(h[8]);
            const std::uint32_t sampleCount =
                static_cast<std::uint32_t>(h[9])  | (static_cast<std::uint32_t>(h[10]) << 8) |
                (static_cast<std::uint32_t>(h[11]) << 16) | (static_cast<std::uint32_t>(h[12]) << 24);
            const std::uint32_t payloadBytes =
                static_cast<std::uint32_t>(h[13]) | (static_cast<std::uint32_t>(h[14]) << 8) |
                (static_cast<std::uint32_t>(h[15]) << 16) | (static_cast<std::uint32_t>(h[16]) << 24);

            const std::uint64_t maxSamples =
                static_cast<std::uint64_t>(Cms::DEFAULT_SAMPLE_RATE) * Cms::MAX_RECORD_SECONDS;
            if (sampleCount == 0 || sampleCount > maxSamples ||
                payloadBytes == 0 || payloadBytes > maxSamples * 3) {
                rxBuffer_.remove(0, 4);
                continue;
            }

            const int totalSize = hdrLen + static_cast<int>(payloadBytes) + 2;
            if (rxBuffer_.size() < totalSize) break;

            std::vector<std::uint8_t> wireAudio(payloadBytes);
            if (payloadBytes > 0) {
                std::memcpy(wireAudio.data(), rxBuffer_.constData() + hdrLen, payloadBytes);
            }

            const auto* crcPtr = reinterpret_cast<const unsigned char*>(
                rxBuffer_.constData() + hdrLen + payloadBytes);
            const std::uint16_t recvCrc =
                static_cast<std::uint16_t>(crcPtr[0]) | (static_cast<std::uint16_t>(crcPtr[1]) << 8);

            const std::uint16_t calcCrc = computeCrc16(
                rxBuffer_.constData(),
                static_cast<std::size_t>(hdrLen + static_cast<int>(payloadBytes)));

            rxBuffer_.remove(0, totalSize);

            if (receiverId != myId && receiverId != Cms::BROADCAST_ID) continue;

            if (calcCrc != recvCrc) {
                appendLog(QString("[ERROR] Corrupted AUD2 from ID %1 (CRC-16 mismatch).").arg(senderId));
                continue;
            }

            // FIX: the Manager encrypts the audio with XOR, so the receiver has to undo it
            // before decompressing. This flag and key must match the Manager's exactly.
            constexpr bool kUseXorOnReceive = true;
            const std::string rxCipherKey = "CMS2026";
            if (kUseXorOnReceive && !wireAudio.empty() && !rxCipherKey.empty()) {
                xorCipher(wireAudio.data(), wireAudio.size(), rxCipherKey);
            }

            std::vector<short> decoded;
            if (!decompressAudio(wireAudio.data(), wireAudio.size(), compMode, sampleCount, decoded)) {
                appendLog(QString("[ERROR] Failed to decompress AUD2 from ID %1.").arg(senderId));
                continue;
            }

            receivedSamples_.resize(static_cast<int>(decoded.size()));
            if (!decoded.empty()) {
                std::memcpy(receivedSamples_.data(), decoded.data(), decoded.size() * sizeof(short));
            }
            hasReceivedAudio_ = true;
            audioUnread_ = true;
            playAudioBtn_->setEnabled(true);
            updateAudioBadge();
            recordReceivedContact(senderId);

            QApplication::beep();
            const double secs = static_cast<double>(decoded.size()) / Cms::DEFAULT_SAMPLE_RATE;
            alertBanner_->setText(QString("NEW VOICE CLIP from ID %1 (%2s) — Ready to Play")
                                      .arg(senderId)
                                      .arg(secs, 0, 'f', 1));
            alertBanner_->setStyleSheet(
                "background-color: #3b2612; color: #fde68a; padding: 8px 12px; border-radius: 6px; font-weight: 700;");
            appendLog(QString("[AUD2 %1 from ID %2 (%3s, %4 B)] -> Ready to play.")
                          .arg(compressionModeName(compMode))
                          .arg(senderId)
                          .arg(secs, 0, 'f', 1)
                          .arg(payloadBytes));
        } else {
            const std::uint32_t samples =
                static_cast<std::uint32_t>(h[8])  | (static_cast<std::uint32_t>(h[9]) << 8) |
                (static_cast<std::uint32_t>(h[10]) << 16) | (static_cast<std::uint32_t>(h[11]) << 24);
            const std::uint64_t maxSamples =
                static_cast<std::uint64_t>(Cms::DEFAULT_SAMPLE_RATE) * Cms::MAX_RECORD_SECONDS;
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
                audioUnread_ = true;
                playAudioBtn_->setEnabled(true);
                updateAudioBadge();
                recordReceivedContact(senderId);

                QApplication::beep();
                const double secs = static_cast<double>(samples) / Cms::DEFAULT_SAMPLE_RATE;
                alertBanner_->setText(QString("NEW VOICE CLIP from ID %1 (%2s) — Ready to Play")
                                          .arg(senderId)
                                          .arg(secs, 0, 'f', 1));
                alertBanner_->setStyleSheet(
                    "background-color: #3b2612; color: #fde68a; padding: 8px 12px; border-radius: 6px; font-weight: 700;");
                appendLog(QString("[NEW AUDIO from ID %1 (%2s)] -> Click 'Play Received Audio' to listen.")
                              .arg(senderId)
                              .arg(secs, 0, 'f', 1));
            }
        }
    }
}

void ReceiverWindow::refreshQueueView() {
    const bool byPriority = (viewModeCombo_ && viewModeCombo_->currentData().toInt() == 1);
    QVector<Cms::TextPacket> items;
    items.reserve(inboxQueue_.size());
    for (int i = 0; i < inboxQueue_.size(); ++i) {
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

void ReceiverWindow::peekOldestMessage() {
    if (inboxQueue_.isEmpty()) return;
    const auto& pkt = inboxQueue_.head();
    appendLog(QString("[PEEK #%1 from ID %2 | Prio %3]: %4")
                  .arg(pkt.msgId).arg(pkt.senderId).arg(pkt.priority).arg(pkt.text));
}

void ReceiverWindow::readNextQueuedMessage() {
    if (inboxQueue_.isEmpty()) {
        refreshQueueView();
        return;
    }

    const Cms::TextPacket pkt = inboxQueue_.dequeue();
    refreshQueueView();

    appendLog(QString("[POPPED #%1 from ID %2 | Prio %3]: %4")
                  .arg(pkt.msgId)
                  .arg(pkt.senderId)
                  .arg(pkt.priority)
                  .arg(pkt.text));
}

void ReceiverWindow::clearQueuedMessages() {
    inboxQueue_.clear();
    refreshQueueView();
    appendLog("Cleared all queued messages.");
}

void ReceiverWindow::clearInboxLog() {
    inboxView_->clear();
    appendLog("Cleared incoming messages log.");
}

void ReceiverWindow::playReceivedAudio() {
    if (!hasReceivedAudio_ || receivedSamples_.isEmpty()) {
        appendLog("No received audio clip available.");
        return;
    }

    const double secs = static_cast<double>(receivedSamples_.size()) / Cms::DEFAULT_SAMPLE_RATE;
    audioUnread_ = false;
    updateAudioBadge();
    appendLog(QString("Playing received voice message (%1s, %2 samples)...")
                  .arg(secs, 0, 'f', 1)
                  .arg(receivedSamples_.size()));

    playSamplesAsync(playAudioBtn_, receivedSamples_, [this](const QString& msg) {
        appendLog(msg);
    });
}

void ReceiverWindow::loadPhonebookForCurrentId() {
    const int id = myIdSpin_->value();
    const QByteArray file = QString("received_phonebook_%1.txt").arg(id).toUtf8();
    phonebookClear(PhonebookMode::Received);
    phonebookLoad(file.constData(), PhonebookMode::Received);
    receivedContacts_.clear();
    refreshReceivedPhonebookTable();
}

void ReceiverWindow::savePhonebookForCurrentId() {
    const int id = myIdSpin_->value();
    const QByteArray file = QString("received_phonebook_%1.txt").arg(id).toUtf8();
    phonebookSave(file.constData(), PhonebookMode::Received);
}

void ReceiverWindow::recordReceivedContact(std::uint16_t senderId) {
    phonebookRecord(senderId, PhonebookMode::Received);
    ContactStats& stats = receivedContacts_[senderId];
    stats.count += 1;
    stats.lastTime = QDateTime::currentDateTime();
    refreshReceivedPhonebookTable();
    savePhonebookForCurrentId();
}

void ReceiverWindow::refreshReceivedPhonebookTable() {
    receivedTable_->setRowCount(receivedContacts_.size());
    int row = 0;
    for (auto it = receivedContacts_.constBegin(); it != receivedContacts_.constEnd(); ++it, ++row) {
        receivedTable_->setItem(row, 0, new QTableWidgetItem(QString::number(it.key())));
        receivedTable_->setItem(row, 1, new QTableWidgetItem(QString::number(it.value().count)));
        receivedTable_->setItem(row, 2, new QTableWidgetItem(it.value().lastTime.toString("hh:mm:ss")));
    }
}

void ReceiverWindow::updateAudioBadge() {
    if (!hasReceivedAudio_) {
        audioStateLabel_->setText("Voice clip: None");
        audioStateLabel_->setStyleSheet("color: #94a3b8;");
        return;
    }
    const double secs = static_cast<double>(receivedSamples_.size()) / Cms::DEFAULT_SAMPLE_RATE;
    if (audioUnread_) {
        audioStateLabel_->setText(QString("Voice clip: %1s [UNREAD]").arg(secs, 0, 'f', 1));
        audioStateLabel_->setStyleSheet("color: #fbbf24; font-weight: 700;");
    } else {
        audioStateLabel_->setText(QString("Voice clip: %1s [REPLAY AVAILABLE]").arg(secs, 0, 'f', 1));
        audioStateLabel_->setStyleSheet("color: #60a5fa; font-weight: 600;");
    }
}

void ReceiverWindow::appendLog(const QString& line) {
    inboxView_->append(QString("[%1] %2")
                           .arg(QTime::currentTime().toString("hh:mm:ss"), line));
}