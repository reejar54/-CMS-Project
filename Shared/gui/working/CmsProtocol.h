// CmsProtocol.h
#pragma once

#include <QString>
#include <QComboBox>
#include <QSerialPortInfo>
#include <QByteArray>
#include <QVector>
#include <cstdint>
#include <cstring>

namespace Cms {

constexpr std::uint16_t BROADCAST_ID = 65535;
constexpr int MAX_TEXT_LEN = 140;
constexpr int DEFAULT_SAMPLE_RATE = 8000;
constexpr int MAX_RECORD_SECONDS = 20;

struct TextPacket {
    std::uint16_t senderId = 0;
    std::uint16_t receiverId = 0;
    std::uint8_t priority = 1;
    std::uint16_t msgId = 0;
    QString text;
    bool isBroadcast = false;
};

struct AudioPacket {
    std::uint16_t senderId = 0;
    std::uint16_t receiverId = 0;
    std::uint32_t sampleRate = DEFAULT_SAMPLE_RATE;
    QVector<qint16> samples;
    bool isBroadcast = false;
};

inline QString appStyleSheet() {
    return R"(
        QMainWindow, QDialog {
            background-color: #12161f;
            color: #e6edf7;
            font-family: "Segoe UI", Arial, sans-serif;
            font-size: 13px;
        }
        QGroupBox {
            background-color: #19202c;
            border: 1px solid #2a3446;
            border-radius: 8px;
            margin-top: 12px;
            padding: 14px 12px 12px 12px;
            font-weight: 600;
            color: #93c5fd;
        }
        QGroupBox::title {
            subcontrol-origin: margin;
            left: 12px;
            padding: 0 6px;
        }
        QComboBox, QSpinBox, QLineEdit, QTextEdit, QTableWidget {
            background-color: #10151e;
            color: #f1f5f9;
            border: 1px solid #334155;
            border-radius: 6px;
            padding: 6px 8px;
            selection-background-color: #2563eb;
        }
        QComboBox::drop-down {
            border: none;
            width: 24px;
        }
        QPushButton {
            background-color: #2563eb;
            color: #ffffff;
            border: none;
            border-radius: 6px;
            padding: 7px 14px;
            font-weight: 600;
        }
        QPushButton:hover {
            background-color: #3b82f6;
        }
        QPushButton:pressed {
            background-color: #1d4ed8;
        }
        QPushButton:disabled {
            background-color: #263042;
            color: #7c8aa3;
        }
        QPushButton#secondaryBtn {
            background-color: #242e3f;
            color: #e2e8f0;
            border: 1px solid #3a4861;
        }
        QPushButton#secondaryBtn:hover {
            background-color: #2f3b52;
        }
        QPushButton#broadcastBtn {
            background-color: #0d9488;
            color: #ffffff;
        }
        QPushButton#broadcastBtn:hover {
            background-color: #14b8a6;
        }
        QPushButton#dangerBtn {
            background-color: #b91c1c;
            color: #ffffff;
        }
        QPushButton#dangerBtn:hover {
            background-color: #dc2626;
        }
        QProgressBar {
            background-color: #10151e;
            border: 1px solid #334155;
            border-radius: 6px;
            text-align: center;
            height: 18px;
        }
        QProgressBar::chunk {
            background-color: #10b981;
            border-radius: 5px;
        }
        QHeaderView::section {
            background-color: #1e2736;
            color: #cbd5e1;
            padding: 6px;
            border: none;
            border-bottom: 1px solid #334155;
            font-weight: 600;
        }
    )";
}

inline void populateComPorts(QComboBox* combo) {
    if (!combo) return;
    const QString prev = combo->currentData().toString();
    combo->clear();

    const QList<QSerialPortInfo> ports = QSerialPortInfo::availablePorts();
    for (const QSerialPortInfo& info : ports) {
        const QString desc = info.description().isEmpty() ? "Serial Port" : info.description();
        combo->addItem(QString("%1 — %2").arg(info.portName(), desc), info.portName());
    }

    if (combo->count() == 0) {
        combo->addItem("No COM ports detected", QString());
        return;
    }

    const int idx = combo->findData(prev);
    if (idx >= 0) {
        combo->setCurrentIndex(idx);
    }
}

inline QByteArray buildTextPacket(std::uint16_t senderId,
                                  std::uint16_t receiverId,
                                  std::uint8_t priority,
                                  std::uint16_t msgId,
                                  const QByteArray& utf8Text) {
    const auto len = static_cast<std::uint8_t>(utf8Text.size());
    const unsigned char header[12] = {
        'M', 'S', 'G', '1',
        static_cast<unsigned char>(senderId),
        static_cast<unsigned char>(senderId >> 8),
        static_cast<unsigned char>(receiverId),
        static_cast<unsigned char>(receiverId >> 8),
        priority,
        static_cast<unsigned char>(msgId),
        static_cast<unsigned char>(msgId >> 8),
        len
    };

    QByteArray out;
    out.reserve(12 + utf8Text.size());
    out.append(reinterpret_cast<const char*>(header), sizeof(header));
    out.append(utf8Text);
    return out;
}

inline QByteArray buildAudioPacket(std::uint16_t senderId,
                                   std::uint16_t receiverId,
                                   const QVector<qint16>& pcmSamples) {
    const auto sampleCount = static_cast<std::uint32_t>(pcmSamples.size());
    const unsigned char header[12] = {
        'A', 'U', 'D', '1',
        static_cast<unsigned char>(senderId),
        static_cast<unsigned char>(senderId >> 8),
        static_cast<unsigned char>(receiverId),
        static_cast<unsigned char>(receiverId >> 8),
        static_cast<unsigned char>(sampleCount),
        static_cast<unsigned char>(sampleCount >> 8),
        static_cast<unsigned char>(sampleCount >> 16),
        static_cast<unsigned char>(sampleCount >> 24)
    };

    QByteArray out;
    out.reserve(12 + static_cast<int>(sampleCount * sizeof(qint16)));
    out.append(reinterpret_cast<const char*>(header), sizeof(header));
    out.append(reinterpret_cast<const char*>(pcmSamples.constData()),
               static_cast<int>(sampleCount * sizeof(qint16)));
    return out;
}

inline QByteArray buildAudioPacketV2(std::uint16_t senderId,
                                     std::uint16_t receiverId,
                                     std::uint8_t compMode,
                                     std::uint32_t sampleCount,
                                     const std::uint8_t* payload,
                                     std::uint32_t payloadBytes) {
    // [0..3]   "AUD2"
    // [4..5]   senderId (LE)
    // [6..7]   receiverId (LE)
    // [8]      compMode (0=None, 1=MuLaw, 2=Rle)
    // [9..12]  sampleCount (uint32 LE)
    // [13..16] payloadBytes (uint32 LE)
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

} // namespace Cms