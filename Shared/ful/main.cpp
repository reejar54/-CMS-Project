#include <Windows.h> // This header allows us to use window specific functions and types, such as HANDLE and COMMTIMEOUTS
#include <mmsystem.h>// This header allows us to use multimedia functions and types, such as WAVEFORMATEX and waveOutOpen
#include <algorithm>// This header allows us to use algorithms such as std::min and std::max
#include <atomic>// This header allows us to use atomic types for thread-safe operations
#include <cstdint>// This header allows us to use fixed-width integer types such as uint16_t and uint8_t
#include <cstring>// This header allows us to use functions for manipulating C-style strings and memory, such as std::memcpy and std::memcmp
#include <fstream>// This header allows us to use file streams for reading and writing files, such as std::ifstream and std::ofstream
#include <iomanip>// This header allows us to use manipulators for formatting output, such as std::setw and std::setprecision
#include <iostream>// This header allows us to use input/output streams for reading and writing data, such as std::cout and std::ifstream
#include <mutex>// This header allows us to use mutexes for thread synchronization
#include <sstream>// This header allows us to use string streams for formatting and parsing strings
#include <string>// This header allows us to use the std::string class for manipulating strings
#include <thread>// This header allows us to use the std::thread class for creating and managing threads
#include <vector>// This header allows us to use the std::vector container for dynamic arrays
#include "RS232Comm.h"// This header allows us to use functions for RS232 communication, such as initPort and outputToPort
#include "sound.h"// This header allows us to use functions for sound recording and playback, such as InitializeRecording and PlayBuffer
#include "Phonebook.h"// This header allows us to use functions for managing the phonebook, such as phonebookRecord and phonebookDisplay
#include "Codec.h" // This header allows us to use functions for encoding and decoding audio data, such as compressAudio and decompressAudio

//This allows us to use the C functions from message.h and queue.h in our C++ code without name mangling.
extern "C" {
#include "message.h"
#include "queue.h"
}

const uint16_t BROADCAST_ID = 65535; // Reserved ID delivered to all stations

// Outgoing recording buffer from sound.cpp
extern short iBigBuf[];
extern long lBigBufSize;

namespace {
    // Thread synchronization & background state
    std::mutex ioMutex;
    std::mutex txMutex;
    std::mutex rxAudioMutex;
    std::atomic<bool> keepRunning{ true };

    // Protocol & Diagnostics settings (MUST 5.2, 6.1, 7.1, 8)
    CompressionMode activeCompression = CompressionMode::MuLaw;
    bool encryptionEnabled = true;
	std::string cipherKey = "CMS2026";// Default key for XOR cipher (MUST 8)
    std::atomic<unsigned> corruptedPackets{ 0 };

    // Outgoing audio state
    bool txAudioRecorded = false;
    long txRecordedSamples = 0;

    // Incoming audio buffer & state (separate from outgoing iBigBuf)
    std::vector<short> rxAudioBuf;
    bool rxAudioAvailable = false;
    std::atomic<bool> rxAudioUnread{ false };
    long rxReceivedSamples = 0;

    // Persistent phonebook filenames for this station
    std::string sentPhonebookFile;
    std::string receivedPhonebookFile;

    std::string getActiveCipherKey() {
        return encryptionEnabled ? cipherKey : std::string();
    }
	// Helper functions for console output formatting and user input
    int getConsoleWidth() {
        CONSOLE_SCREEN_BUFFER_INFO csbi;
        if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi)) {
            return csbi.srWindow.Right - csbi.srWindow.Left + 1;
        }
        return 80;
    }

    // Centers one or more lines horizontally based on the current Windows console width
    void printCentered(const std::string& text) {
        if (text.empty()) {
            std::cout << '\n';
            return;
        }

        int width = getConsoleWidth();
        std::istringstream stream(text);
        std::string line;

        while (std::getline(stream, line)) {
            int padding = (width - static_cast<int>(line.length())) / 2;
            if (padding > 0) {
                std::cout << std::string(padding, ' ');
            }
            std::cout << line << '\n';
        }
    }

    // Centers a prompt without a newline so user typing starts right after the prompt
    void printCenteredPrompt(const std::string& prompt) {
        int width = getConsoleWidth();
        int padding = (width - static_cast<int>(prompt.length())) / 2;
        if (padding > 0) {
            std::cout << std::string(padding, ' ');
        }
        std::cout << prompt << std::flush;
    }

    // Centers menu options as a uniform 48-character block directly under the header
    void printCenteredMenuOption(const std::string& option) {
        const std::size_t menuWidth = 48;
        std::string padded = option;
        if (padded.length() < menuWidth) {
            padded.append(menuWidth - padded.length(), ' ');
        }
        printCentered(padded);
    }

    bool parseUint(const std::string& line, unsigned max, unsigned& result) {
        try {
            if (line.empty() || line[0] == '-') return false;
            std::size_t used = 0;
            const unsigned long x = std::stoul(line, &used);
            if (used != line.size() || x > max) return false;
            result = static_cast<unsigned>(x);
            return true;
        }
        catch (...) { return false; }
    }

    unsigned askUnsigned(const std::string& prompt, unsigned max) {
        for (;;) {
            printCenteredPrompt(prompt);
            std::string input;
            if (!std::getline(std::cin, input)) return 0;
            unsigned n = 0;
            if (parseUint(input, max, n)) return n;
            printCentered("Enter a whole number from 0 to " + std::to_string(max) + ".");
        }
    }

    std::string extractBaseFilename(const std::string& path) {
        std::size_t pos = path.find_last_of("\\/");
        std::string name = (pos == std::string::npos) ? path : path.substr(pos + 1);
        return name.empty() ? "received_test.bin" : name;
    }

    bool sendBytes(HANDLE hCom, const void* data, DWORD total) {
        std::lock_guard<std::mutex> lock(txMutex);
        const unsigned char* bytes = static_cast<const unsigned char*>(data);
        DWORD sent = 0;

        while (sent < total) {
            DWORD remaining = total - sent;
            DWORD chunk = remaining > 256 ? 256 : remaining;
            DWORD written = 0;

            if (!WriteFile(hCom, bytes + sent, chunk, &written, NULL) || written == 0) {
                return false;
            }
            sent += written;
        }
        return true;
    }

    bool readExactBytes(HANDLE hCom, void* buffer, DWORD totalBytes) {
        unsigned char* out = static_cast<unsigned char*>(buffer);
        DWORD totalRead = 0;
        int emptyReads = 0;

        while (totalRead < totalBytes && keepRunning) {
            DWORD bytesRead = 0;
            if (!ReadFile(hCom, out + totalRead, totalBytes - totalRead, &bytesRead, NULL)) {
                return false;
            }
            if (bytesRead == 0) {
                if (++emptyReads > 100) return false;
                Sleep(10);
            }
            else {
                totalRead += bytesRead;
                emptyReads = 0;
            }
        }
        return totalRead == totalBytes;
    }

    void discardBytes(HANDLE hCom, DWORD totalBytes) {
        char discard[256];
        while (totalBytes > 0 && keepRunning) {
            DWORD chunk = totalBytes > sizeof(discard) ? sizeof(discard) : totalBytes;
            if (!readExactBytes(hCom, discard, chunk)) break;
            totalBytes -= chunk;
        }
    }

    // Background thread: listens for "MSG2" text, "AUD2" compressed audio, and "BIN1" test files
    void backgroundReceiver(HANDLE hCom, uint16_t myId, MsgQueue& inbox) {
        while (keepRunning) {
            DWORD errors = 0;
            COMSTAT status = {};

            if (!ClearCommError(hCom, &errors, &status) || status.cbInQue < 4) {
                Sleep(50);
                continue;
            }

            char tag[4];
            if (!readExactBytes(hCom, tag, 4)) continue;

            // 1. Incoming TEXT packet ("MSG2" + 8-byte meta + encrypted text + 2-byte CRC-16)
            if (std::memcmp(tag, "MSG2", 4) == 0) {
                unsigned char meta[8];
                if (!readExactBytes(hCom, meta, sizeof(meta))) continue;

                unsigned char fullHeader[12];
                std::memcpy(fullHeader, "MSG2", 4);
                std::memcpy(fullHeader + 4, meta, 8);

                Message received = {};
                received.hasHeader = 1;
                received.senderId = static_cast<uint16_t>(meta[0]) | (static_cast<uint16_t>(meta[1]) << 8);
                received.receiverId = static_cast<uint16_t>(meta[2]) | (static_cast<uint16_t>(meta[3]) << 8);
                received.priority = meta[4];
                received.msgId = static_cast<uint16_t>(meta[5]) | (static_cast<uint16_t>(meta[6]) << 8);
                received.textLen = meta[7];

                if (received.textLen == 0 || received.textLen > MSG_MAX_TEXT) continue;

                std::vector<uint8_t> wirePayload(received.textLen);
                unsigned char crcTrailer[2];
                if (!readExactBytes(hCom, wirePayload.data(), received.textLen)) continue;
                if (!readExactBytes(hCom, crcTrailer, 2)) continue;

                if (received.receiverId != myId && received.receiverId != BROADCAST_ID) {
                    continue;
                }

                uint16_t expectedCrc = computeCrc16(fullHeader, sizeof(fullHeader));
                expectedCrc = computeCrc16(wirePayload.data(), wirePayload.size(), expectedCrc);
                uint16_t receivedCrc = static_cast<uint16_t>(crcTrailer[0]) |
                    (static_cast<uint16_t>(crcTrailer[1]) << 8);

                if (expectedCrc != receivedCrc) {
                    ++corruptedPackets;
                    std::lock_guard<std::mutex> lock(ioMutex);
                    Beep(300, 200);
                    std::cout << "\n\n";
                    printCentered("[ERROR] Corrupted text packet from ID " +
                        std::to_string(received.senderId) +
                        " (CRC-16 mismatch - discarded)!");
                    printCenteredPrompt("Enter your choice: ");
                    continue;
                }

                // Decrypt payload and store in queue
                xorCipher(wirePayload.data(), wirePayload.size(), getActiveCipherKey());
                std::memcpy(received.text, wirePayload.data(), received.textLen);
                received.text[received.textLen] = '\0';

                bool isBroadcast = (received.receiverId == BROADCAST_ID);
                std::lock_guard<std::mutex> lock(ioMutex);
                phonebookRecord(received.senderId, PhonebookMode::Received);
                phonebookSave(receivedPhonebookFile.c_str(), PhonebookMode::Received);
                q_enqueue(&inbox, &received);

                Beep(650, 90);
                std::cout << "\n\n";
                std::string alert = "[" + std::string(isBroadcast ? "BROADCAST MESSAGE" : "NEW MESSAGE")
                    + " from ID " + std::to_string(received.senderId)
                    + " | Priority " + std::to_string(received.priority) + "]: "
                    + received.text;
                printCentered(alert);
                printCenteredPrompt("Enter your choice: ");
            }
            // 2. Incoming AUDIO packet ("AUD2" + 13-byte meta + compressed/encrypted audio + 2-byte CRC-16)
            else if (std::memcmp(tag, "AUD2", 4) == 0) {
                unsigned char meta[13];
                if (!readExactBytes(hCom, meta, sizeof(meta))) continue;

                unsigned char fullHeader[17];
                std::memcpy(fullHeader, "AUD2", 4);
                std::memcpy(fullHeader + 4, meta, 13);

                uint16_t senderId = static_cast<uint16_t>(meta[0]) | (static_cast<uint16_t>(meta[1]) << 8);
                uint16_t receiverId = static_cast<uint16_t>(meta[2]) | (static_cast<uint16_t>(meta[3]) << 8);
                CompressionMode compMode = static_cast<CompressionMode>(meta[4]);

                DWORD sampleCount = static_cast<DWORD>(meta[5]) |
                    (static_cast<DWORD>(meta[6]) << 8) |
                    (static_cast<DWORD>(meta[7]) << 16) |
                    (static_cast<DWORD>(meta[8]) << 24);

                DWORD payloadBytes = static_cast<DWORD>(meta[9]) |
                    (static_cast<DWORD>(meta[10]) << 8) |
                    (static_cast<DWORD>(meta[11]) << 16) |
                    (static_cast<DWORD>(meta[12]) << 24);

                if (sampleCount == 0 || sampleCount > static_cast<DWORD>(lBigBufSize) ||
                    payloadBytes == 0 || payloadBytes > static_cast<DWORD>(lBigBufSize * 3)) {
                    continue;
                }

                if (receiverId != myId && receiverId != BROADCAST_ID) {
                    discardBytes(hCom, payloadBytes + 2);
                    continue;
                }

                std::vector<uint8_t> wireAudio(payloadBytes);
                unsigned char crcTrailer[2];
                if (!readExactBytes(hCom, wireAudio.data(), payloadBytes)) continue;
                if (!readExactBytes(hCom, crcTrailer, 2)) continue;

                uint16_t expectedCrc = computeCrc16(fullHeader, sizeof(fullHeader));
                expectedCrc = computeCrc16(wireAudio.data(), wireAudio.size(), expectedCrc);
                uint16_t receivedCrc = static_cast<uint16_t>(crcTrailer[0]) |
                    (static_cast<uint16_t>(crcTrailer[1]) << 8);

                if (expectedCrc != receivedCrc) {
                    ++corruptedPackets;
                    std::lock_guard<std::mutex> lock(ioMutex);
                    Beep(300, 200);
                    std::cout << "\n\n";
                    printCentered("[ERROR] Corrupted audio packet from ID " +
                        std::to_string(senderId) +
                        " (CRC-16 mismatch - discarded)!");
                    printCenteredPrompt("Enter your choice: ");
                    continue;
                }

                // Decrypt and dynamically decompress based on header mode (MUST 5.2.1)
                xorCipher(wireAudio.data(), wireAudio.size(), getActiveCipherKey());
                std::vector<short> decodedSamples;
                if (!decompressAudio(wireAudio.data(), wireAudio.size(), compMode, sampleCount, decodedSamples)) {
                    std::lock_guard<std::mutex> lock(ioMutex);
                    printCentered("[ERROR] Failed to decompress audio from ID " + std::to_string(senderId));
                    printCenteredPrompt("Enter your choice: ");
                    continue;
                }

                {
                    std::lock_guard<std::mutex> aLock(rxAudioMutex);
                    rxAudioBuf = std::move(decodedSamples);
                    rxReceivedSamples = static_cast<long>(sampleCount);
                    rxAudioAvailable = true;
                    rxAudioUnread = true;
                }

                {
                    bool isBroadcast = (receiverId == BROADCAST_ID);
                    std::lock_guard<std::mutex> lock(ioMutex);
                    phonebookRecord(senderId, PhonebookMode::Received);
                    phonebookSave(receivedPhonebookFile.c_str(), PhonebookMode::Received);

                    Beep(850, 120);
                    std::ostringstream oss;
                    oss << "[" << (isBroadcast ? "BROADCAST AUDIO" : "NEW AUDIO MESSAGE")
                        << " from ID " << senderId
                        << " (" << std::fixed << std::setprecision(1)
                        << (static_cast<double>(sampleCount) / SAMPLES_SEC)
                        << "s, " << payloadBytes << "B, " << compressionModeName(compMode)
                        << ")] -> Select option 11 to play!";
                    std::cout << "\n\n";
                    printCentered(oss.str());
                    printCenteredPrompt("Enter your choice: ");
                }
            }
            // 3. Incoming BINARY TEST FILE ("BIN1" + 9-byte meta + name + encrypted file + 2-byte CRC-16)
            else if (std::memcmp(tag, "BIN1", 4) == 0) {
                unsigned char meta[9];
                if (!readExactBytes(hCom, meta, sizeof(meta))) continue;

                unsigned char fullHeader[13];
                std::memcpy(fullHeader, "BIN1", 4);
                std::memcpy(fullHeader + 4, meta, 9);

                uint16_t senderId = static_cast<uint16_t>(meta[0]) | (static_cast<uint16_t>(meta[1]) << 8);
                uint16_t receiverId = static_cast<uint16_t>(meta[2]) | (static_cast<uint16_t>(meta[3]) << 8);
                DWORD fileSize = static_cast<DWORD>(meta[4]) |
                    (static_cast<DWORD>(meta[5]) << 8) |
                    (static_cast<DWORD>(meta[6]) << 16) |
                    (static_cast<DWORD>(meta[7]) << 24);
                uint8_t nameLen = meta[8];

                if (nameLen == 0 || fileSize == 0 || fileSize > 10u * 1024u * 1024u) continue;

                if (receiverId != myId && receiverId != BROADCAST_ID) {
                    discardBytes(hCom, static_cast<DWORD>(nameLen) + fileSize + 2);
                    continue;
                }

                std::string rawName(nameLen, '\0');
                std::vector<uint8_t> fileData(fileSize);
                unsigned char crcTrailer[2];

                if (!readExactBytes(hCom, &rawName[0], nameLen)) continue;
                if (!readExactBytes(hCom, fileData.data(), fileSize)) continue;
                if (!readExactBytes(hCom, crcTrailer, 2)) continue;

                uint16_t expectedCrc = computeCrc16(fullHeader, sizeof(fullHeader));
                expectedCrc = computeCrc16(rawName.data(), rawName.size(), expectedCrc);
                expectedCrc = computeCrc16(fileData.data(), fileData.size(), expectedCrc);
                uint16_t receivedCrc = static_cast<uint16_t>(crcTrailer[0]) |
                    (static_cast<uint16_t>(crcTrailer[1]) << 8);

                if (expectedCrc != receivedCrc) {
                    ++corruptedPackets;
                    std::lock_guard<std::mutex> lock(ioMutex);
                    Beep(300, 200);
                    std::cout << "\n\n";
                    printCentered("[ERROR] Corrupted binary file from ID " +
                        std::to_string(senderId) + " (CRC-16 mismatch)!");
                    printCenteredPrompt("Enter your choice: ");
                    continue;
                }

                xorCipher(fileData.data(), fileData.size(), getActiveCipherKey());
                std::string savedName = "rx_" + extractBaseFilename(rawName);
                std::ofstream outFile(savedName, std::ios::binary);
                if (outFile.is_open()) {
                    outFile.write(reinterpret_cast<const char*>(fileData.data()),
                        static_cast<std::streamsize>(fileData.size()));
                    outFile.close();
                }

                std::lock_guard<std::mutex> lock(ioMutex);
                phonebookRecord(senderId, PhonebookMode::Received);
                phonebookSave(receivedPhonebookFile.c_str(), PhonebookMode::Received);
                Beep(750, 100);
                std::cout << "\n\n";
                printCentered("[DIAGNOSTIC FILE RECEIVED] Saved '" + savedName + "' (" +
                    std::to_string(fileSize) + " bytes, CRC-16 OK)");
                printCenteredPrompt("Enter your choice: ");
            }
        }
    }
	// 4. Other tags are ignored and discarded
    void sendText(HANDLE hCom, uint16_t myId, bool isBroadcast) {
        uint16_t receiverId = isBroadcast
            ? BROADCAST_ID
            : static_cast<uint16_t>(
                askUnsigned("Enter receiver station ID (0..65534, or 65535 for ALL): ", 65535));// This 

        uint8_t priority = static_cast<uint8_t>(
            askUnsigned("Enter priority (0..7): ", MSG_PRIORITY_MAX));

        std::string text;
        printCenteredPrompt("Enter message to send: ");
        if (!std::getline(std::cin, text)) return;

        if (text.empty()) {
            printCentered("Message cannot be empty.");
            return;
        }

        Message msg = {};
        MsgStatus status = msg_init(&msg, myId, receiverId, priority, text.c_str());
        if (status != MSG_OK) {
            printCentered(std::string("Error: ") + msg_status_str(status));
            return;
        }

        // 12-byte header: "MSG2" + senderId(2) + receiverId(2) + priority(1) + msgId(2) + textLen(1)
		unsigned char header[12] = {// The header is constructed with the following fields:
            'M', 'S', 'G', '2',
			static_cast<unsigned char>(msg.senderId),// The sender ID is split into two bytes (little-endian)
			static_cast<unsigned char>(msg.senderId >> 8),// The sender ID is split into two bytes (little-endian)
			static_cast<unsigned char>(msg.receiverId),// The receiver ID is split into two bytes (little-endian)
			static_cast<unsigned char>(msg.receiverId >> 8),// The receiver ID is split into two bytes (little-endian)
            msg.priority,
			static_cast<unsigned char>(msg.msgId),// The message ID is split into two bytes (little-endian)
			static_cast<unsigned char>(msg.msgId >> 8),// The message ID is split into two bytes (little-endian)
			msg.textLen// The length of the text message is stored in one byte
        };

        std::vector<uint8_t> payload(msg.text, msg.text + msg.textLen);
        xorCipher(payload.data(), payload.size(), getActiveCipherKey());

        uint16_t crc = computeCrc16(header, sizeof(header));
        crc = computeCrc16(payload.data(), payload.size(), crc);
        unsigned char crcTrailer[2] = {
            static_cast<unsigned char>(crc & 0xFF),
            static_cast<unsigned char>((crc >> 8) & 0xFF)
        };

        if (sendBytes(hCom, header, sizeof(header)) &&
            sendBytes(hCom, payload.data(), static_cast<DWORD>(payload.size())) &&
            sendBytes(hCom, crcTrailer, sizeof(crcTrailer))) {
            std::lock_guard<std::mutex> lock(ioMutex);
            phonebookRecord(msg.receiverId, PhonebookMode::Sent);
            phonebookSave(sentPhonebookFile.c_str(), PhonebookMode::Sent);

            if (msg.receiverId == BROADCAST_ID) {
                printCentered("Broadcasted message #" + std::to_string(msg.msgId) +
                    " to ALL stations (CRC-16 protected).");
            }
            else {
                printCentered("Sent message #" + std::to_string(msg.msgId) +
                    " to ID " + std::to_string(msg.receiverId) +
                    " (CRC-16 protected).");
            }
        }
        else {
            printCentered("Message transmission failed.");
        }
    }
	// 5. Record audio from microphone into iBigBuf (MUST 6.1)
    void recordAudio() {
        std::string duration;
        int seconds = 0;

		printCenteredPrompt("How many seconds do you want to record (1-" + std::to_string(RECORD_TIME) + ")? ");// Prompt the user for the recording duration
		if (!std::getline(std::cin, duration)) return;// If the user input fails, exit the function early

		// Validate the user input for recording duration
        try {
            size_t used = 0;
            seconds = std::stoi(duration, &used);
            if (used != duration.size() || seconds < 1 || seconds > RECORD_TIME) {
                printCentered("Invalid recording duration.");
                return;
            }
        }
        catch (...) {
            printCentered("Please enter a valid number.");
            return;
        }

        txAudioRecorded = false;
        txRecordedSamples = 0;

        if (InitializeRecording() == 0) {
            printCentered("Unable to initialize recording.");
            return;
        }

        long samples = seconds * SAMPLES_SEC;
        printCentered("Recording audio for " + std::to_string(seconds) + " seconds... Speak into your microphone.");

        int result = RecordBuffer(iBigBuf, samples);
        CloseRecording();

        if (result == 1) {
            txRecordedSamples = samples;
            txAudioRecorded = true;
            printCentered("Recording completed.");
        }
        else {
            printCentered("Recording failed.");
        }
    }

    void playOutgoingAudio() {
        if (!txAudioRecorded || txRecordedSamples <= 0) {
            printCentered("No outgoing audio has been recorded yet.");
            return;
        }

        if (InitializePlayback() == 0) {
            printCentered("Unable to initialize playback.");
            return;
        }

        printCentered("Playing your recorded audio...");
        int result = PlayBuffer(iBigBuf, txRecordedSamples);
        ClosePlayback();

        if (result == 1)
            printCentered("Playback completed.");
        else
            printCentered("Playback failed.");
    }

    void sendAudio(HANDLE hCom, uint16_t myId, bool isBroadcast) {
        if (!txAudioRecorded || txRecordedSamples <= 0) {
            printCentered("No audio has been recorded yet.");
            return;
        }

        uint16_t receiverId = isBroadcast
            ? BROADCAST_ID
            : static_cast<uint16_t>(
                askUnsigned("Enter receiver station ID (0..65534, or 65535 for ALL): ", 65535));

        DWORD sampleCount = static_cast<DWORD>(txRecordedSamples);
        DWORD rawBytes = sampleCount * sizeof(short);

        // Compress & encrypt audio buffer (MUST 5.2 & MUST 8)
        std::vector<uint8_t> payload = compressAudio(iBigBuf, sampleCount, activeCompression);
        if (payload.empty()) {
            printCentered("Audio compression failed.");
            return;
        }
        xorCipher(payload.data(), payload.size(), getActiveCipherKey());
        DWORD payloadBytes = static_cast<DWORD>(payload.size());

        // 17-byte header: "AUD2" + senderId(2) + receiverId(2) + compMode(1) + sampleCount(4) + payloadBytes(4)
        unsigned char header[17] = {
            'A', 'U', 'D', '2',
            static_cast<unsigned char>(myId),
            static_cast<unsigned char>(myId >> 8),
            static_cast<unsigned char>(receiverId),
            static_cast<unsigned char>(receiverId >> 8),
            static_cast<unsigned char>(activeCompression),
            static_cast<unsigned char>(sampleCount),
            static_cast<unsigned char>(sampleCount >> 8),
            static_cast<unsigned char>(sampleCount >> 16),
            static_cast<unsigned char>(sampleCount >> 24),
            static_cast<unsigned char>(payloadBytes),
            static_cast<unsigned char>(payloadBytes >> 8),
            static_cast<unsigned char>(payloadBytes >> 16),
            static_cast<unsigned char>(payloadBytes >> 24)
        };

        uint16_t crc = computeCrc16(header, sizeof(header));
        crc = computeCrc16(payload.data(), payload.size(), crc);
        unsigned char crcTrailer[2] = {
            static_cast<unsigned char>(crc & 0xFF),
            static_cast<unsigned char>((crc >> 8) & 0xFF)
        };

        double ratio = static_cast<double>(rawBytes) / static_cast<double>(payloadBytes);
        std::ostringstream info;
        info << (receiverId == BROADCAST_ID ? "Broadcasting" : "Sending")
            << " audio: " << payloadBytes << "B (raw " << rawBytes << "B, "
            << std::fixed << std::setprecision(2) << ratio << "x compression)...";
        printCentered(info.str());

        if (sendBytes(hCom, header, sizeof(header)) &&
            sendBytes(hCom, payload.data(), payloadBytes) &&
            sendBytes(hCom, crcTrailer, sizeof(crcTrailer))) {
            std::lock_guard<std::mutex> lock(ioMutex);
            phonebookRecord(receiverId, PhonebookMode::Sent);
            phonebookSave(sentPhonebookFile.c_str(), PhonebookMode::Sent);
            printCentered("Audio transmission completed.");
        }
        else {
            printCentered("Audio transmission failed.");
        }
    }

    void playReceivedAudio() {
        std::lock_guard<std::mutex> aLock(rxAudioMutex);
        if (!rxAudioAvailable || rxReceivedSamples <= 0) {
            printCentered("No incoming audio message received yet.");
            return;
        }

        if (InitializePlayback() == 0) {
            printCentered("Unable to initialize playback.");
            return;
        }

        printCentered("Playing received audio...");
        int result = PlayBuffer(rxAudioBuf.data(), rxReceivedSamples);
        ClosePlayback();

        if (result == 1) {
            rxAudioUnread = false;
            printCentered("Playback completed.");
        }
        else {
            printCentered("Playback failed.");
        }
    }

    // Diagnostics Suite (MUST 7.1, 7.2 & MUST 8)
    void runAudioLoopbackTest() {
        const int testSeconds = 3;
        long samples = testSeconds * SAMPLES_SEC;
        if (samples > lBigBufSize) samples = lBigBufSize;

        if (InitializeRecording() == 0) {
            printCentered("Unable to initialize recording for loopback test.");
            return;
        }

        printCentered("Loopback Test: Recording " + std::to_string(testSeconds) + " seconds... Speak now.");
        int recResult = RecordBuffer(iBigBuf, samples);
        CloseRecording();

        if (recResult != 1) {
            printCentered("Loopback recording failed.");
            return;
        }

        std::size_t rawBytes = static_cast<std::size_t>(samples) * sizeof(short);
        std::vector<uint8_t> packet = compressAudio(iBigBuf, static_cast<std::size_t>(samples), activeCompression);
        xorCipher(packet.data(), packet.size(), getActiveCipherKey());
        uint16_t txCrc = computeCrc16(packet.data(), packet.size());

        // Simulate receiver verification, decryption, and decompression
        uint16_t rxCrc = computeCrc16(packet.data(), packet.size());
        xorCipher(packet.data(), packet.size(), getActiveCipherKey());
        std::vector<short> restored;
        bool ok = (txCrc == rxCrc) &&
            decompressAudio(packet.data(), packet.size(), activeCompression,
                static_cast<std::size_t>(samples), restored);

        std::ostringstream report;
        report << "Loopback Codec Test: " << (ok ? "PASS" : "FAIL")
            << " | Raw: " << rawBytes << "B -> Wire: " << packet.size()
            << "B | CRC-16: 0x" << std::hex << std::uppercase << rxCrc;
        printCentered(report.str());

        if (ok && InitializePlayback() != 0) {
            printCentered("Playing back loopback audio...");
            PlayBuffer(restored.data(), samples);
            ClosePlayback();
            printCentered("Loopback playback complete.");
        }
    }

    void sendBinaryTestFile(HANDLE hCom, uint16_t myId) {
        uint16_t receiverId = static_cast<uint16_t>(
            askUnsigned("Enter target station ID for file test (0..65535): ", 65535));

        printCenteredPrompt("Enter local file path to send (e.g., test.bin): ");
        std::string filePath;
        if (!std::getline(std::cin, filePath) || filePath.empty()) return;

        std::ifstream inFile(filePath, std::ios::binary | std::ios::ate);
        if (!inFile.is_open()) {
            printCentered("Could not open file: " + filePath);
            return;
        }

        std::streamsize size = inFile.tellg();
        if (size <= 0 || size > 10 * 1024 * 1024) {
            printCentered("File must be between 1 byte and 10 MB.");
            return;
        }
        inFile.seekg(0, std::ios::beg);

        std::vector<uint8_t> fileBytes(static_cast<std::size_t>(size));
        if (!inFile.read(reinterpret_cast<char*>(fileBytes.data()), size)) {
            printCentered("Error reading file from disk.");
            return;
        }

        std::string baseName = extractBaseFilename(filePath);
        if (baseName.size() > 200) baseName.resize(200);

        DWORD fileSize = static_cast<DWORD>(fileBytes.size());
        uint8_t nameLen = static_cast<uint8_t>(baseName.size());

        xorCipher(fileBytes.data(), fileBytes.size(), getActiveCipherKey());

        unsigned char header[13] = {
            'B', 'I', 'N', '1',
            static_cast<unsigned char>(myId),
            static_cast<unsigned char>(myId >> 8),
            static_cast<unsigned char>(receiverId),
            static_cast<unsigned char>(receiverId >> 8),
            static_cast<unsigned char>(fileSize),
            static_cast<unsigned char>(fileSize >> 8),
            static_cast<unsigned char>(fileSize >> 16),
            static_cast<unsigned char>(fileSize >> 24),
            nameLen
        };

        uint16_t crc = computeCrc16(header, sizeof(header));
        crc = computeCrc16(baseName.data(), baseName.size(), crc);
        crc = computeCrc16(fileBytes.data(), fileBytes.size(), crc);
        unsigned char crcTrailer[2] = {
            static_cast<unsigned char>(crc & 0xFF),
            static_cast<unsigned char>((crc >> 8) & 0xFF)
        };

        std::ostringstream hexCrc;
        hexCrc << std::hex << std::uppercase << crc;

        if (sendBytes(hCom, header, sizeof(header)) &&
            sendBytes(hCom, baseName.data(), nameLen) &&
            sendBytes(hCom, fileBytes.data(), fileSize) &&
            sendBytes(hCom, crcTrailer, sizeof(crcTrailer))) {
            std::lock_guard<std::mutex> lock(ioMutex);
            phonebookRecord(receiverId, PhonebookMode::Sent);
            phonebookSave(sentPhonebookFile.c_str(), PhonebookMode::Sent);
            printCentered("Sent binary file '" + baseName + "' (" +
                std::to_string(fileSize) + " bytes, CRC-16: 0x" +
                hexCrc.str() + ").");
        }
        else {
            printCentered("Binary file transmission failed.");
        }
    }

    void sendCorruptTestPacket(HANDLE hCom, uint16_t myId) {
        uint16_t receiverId = static_cast<uint16_t>(
            askUnsigned("Enter target station ID for CRC error test (0..65535): ", 65535));

        const std::string testText = "Simulated noisy channel packet";
        Message msg = {};
        msg_init(&msg, myId, receiverId, 7, testText.c_str());

        unsigned char header[12] = {
            'M', 'S', 'G', '2',
            static_cast<unsigned char>(msg.senderId),
            static_cast<unsigned char>(msg.senderId >> 8),
            static_cast<unsigned char>(msg.receiverId),
            static_cast<unsigned char>(msg.receiverId >> 8),
            msg.priority,
            static_cast<unsigned char>(msg.msgId),
            static_cast<unsigned char>(msg.msgId >> 8),
            msg.textLen
        };

        std::vector<uint8_t> payload(msg.text, msg.text + msg.textLen);
        xorCipher(payload.data(), payload.size(), getActiveCipherKey());

        uint16_t crc = computeCrc16(header, sizeof(header));
        crc = computeCrc16(payload.data(), payload.size(), crc);

        // Intentionally flip a bit in the payload after computing CRC to simulate line noise
        payload[0] ^= 0xFF;

        unsigned char crcTrailer[2] = {
            static_cast<unsigned char>(crc & 0xFF),
            static_cast<unsigned char>((crc >> 8) & 0xFF)
        };

        if (sendBytes(hCom, header, sizeof(header)) &&
            sendBytes(hCom, payload.data(), static_cast<DWORD>(payload.size())) &&
            sendBytes(hCom, crcTrailer, sizeof(crcTrailer))) {
            printCentered("Sent intentionally corrupted packet to test receiver CRC-16 detection.");
        }
    }

    void openDiagnosticsMenu(HANDLE hCom, uint16_t myId) {
        while (true) {
            std::cout << '\n';
            printCentered("============= DIAGNOSTICS & TESTING =============");
            printCentered(std::string("Compression: ") + compressionModeName(activeCompression));
            printCentered(std::string("Encryption:  ") + (encryptionEnabled ? ("ON (Key: " + cipherKey + ")") : "OFF"));
            printCentered("Corrupted RX packets caught: " + std::to_string(corruptedPackets.load()));
            printCentered("-------------------------------------------------");
            printCenteredMenuOption("  1. Audio loopback test (record & playback)");
            printCenteredMenuOption("  2. Cycle audio compression (u-Law / RLE / OFF)");
            printCenteredMenuOption("  3. Toggle XOR encryption ON / OFF");
            printCenteredMenuOption("  4. Change XOR encryption key");
            printCenteredMenuOption("  5. Send binary test file (integrity test)");
            printCenteredMenuOption("  6. Send simulated noisy packet (CRC-16 test)");
            printCenteredMenuOption("  0. Back to main menu");
            std::cout << '\n';
            printCenteredPrompt("Select diagnostic option: ");

            std::string sub;
            if (!std::getline(std::cin, sub) || sub == "0") break;

            if (sub == "1") {
                runAudioLoopbackTest();
            }
            else if (sub == "2") {
                if (activeCompression == CompressionMode::MuLaw)
                    activeCompression = CompressionMode::Rle;
                else if (activeCompression == CompressionMode::Rle)
                    activeCompression = CompressionMode::None;
                else
                    activeCompression = CompressionMode::MuLaw;

                printCentered(std::string("Compression set to: ") + compressionModeName(activeCompression));
            }
            else if (sub == "3") {
                encryptionEnabled = !encryptionEnabled;
                printCentered(std::string("XOR Encryption is now ") + (encryptionEnabled ? "ON." : "OFF."));
            }
            else if (sub == "4") {
                printCenteredPrompt("Enter new shared encryption key: ");
                std::string newKey;
                if (std::getline(std::cin, newKey) && !newKey.empty()) {
                    cipherKey = newKey;
                    encryptionEnabled = true;
                    printCentered("Updated encryption key to: " + cipherKey);
                }
            }
            else if (sub == "5") {
                sendBinaryTestFile(hCom, myId);
            }
            else if (sub == "6") {
                sendCorruptTestPacket(hCom, myId);
            }
            else {
                printCentered("Invalid diagnostic choice.");
            }
        }
    }
}

/* ============================================================================
 * Function: main()
 * Purpose:  Entry point and interactive control loop for the Two-Way CMS
 *           Management Station.
 *
 * What this part does:
 *   1. Serial Setup: Prompts for a local COM port (1-256), validates the input,
 *      and opens the Windows serial connection at 115200 baud.
 *   2. Station Identity & History: Asks for this station's unique ID (0..65534)
 *      and loads its saved Sent and Received phonebooks from disk.
 *   3. Background Listening: Creates an inbox message queue and starts a
 *      separate background thread to listen for incoming text and audio at all
 *      times without blocking the menu.
 *   4. Interactive Menu Loop: Lets the user send or broadcast text/audio, read
 *      queued messages (in arrival or priority order), view phonebooks, and
 *      adjust diagnostics, compression, and security settings.
 *   5. Clean Shutdown: Signals the background thread to stop, waits for it to
 *      finish, clears allocated memory, and closes the COM port before exiting.
 * ============================================================================ */
int main() {
    // 1. Display the startup title banner
    std::cout << '\n'; // std::cout prints output to the console; '\n' adds a blank line
	printCentered("================================================"); // The printCentered function ensures the text is centered in the console window
    printCentered("CMS MANAGEMENT STATION (TWO-WAY)");
    printCentered("================================================");
    std::cout << '\n';

    // 2. Ask for the local COM port number and verify it only contains digits
    std::string portNumber;
    printCenteredPrompt("Enter your local COM port number (1-256): ");
    if (!std::getline(std::cin, portNumber)) return 1;
    if (portNumber.empty() || portNumber.find_first_not_of("0123456789") != std::string::npos) {
        printCentered("Invalid COM port number.");
        return 1;
    }

    // Format the Windows serial device path (e.g., "\\.\COM5") and open the port
    std::wstring port = L"\\\\.\\COM";
    port.append(portNumber.begin(), portNumber.end());
    HANDLE hCom = INVALID_HANDLE_VALUE;
    COMMTIMEOUTS timeout = {};

	initPort(&hCom, &port[0], 115200, 8, timeout);//byte size 8, no parity, 1 stop bit, 115200 baud
    if (hCom == INVALID_HANDLE_VALUE) return 1; // Exit if the port failed to open

    // 3. Assign this station's unique ID (65535 is reserved for Broadcast to all stations)
    const uint16_t myId = static_cast<uint16_t>(
        askUnsigned("Enter this management station's ID (0..65534): ", 65534));

    // Load previously saved Sent and Received contact logs for this station ID
    sentPhonebookFile = "sent_phonebook_" + std::to_string(myId) + ".txt";
    receivedPhonebookFile = "received_phonebook_" + std::to_string(myId) + ".txt";
    phonebookLoad(sentPhonebookFile.c_str(), PhonebookMode::Sent);
    phonebookLoad(receivedPhonebookFile.c_str(), PhonebookMode::Received);

    // 4. Initialize the incoming text message queue (FIFO)
    MsgQueue inbox;
    q_init(&inbox, 0);

    // Launch the background receiver thread so incoming packets are caught automatically
    // while the user is navigating the menu
    std::thread listenerThread(backgroundReceiver, hCom, myId, std::ref(inbox));
    std::cout << '\n';
    printCentered("Station " + std::to_string(myId) + " is online (ID "
        + std::to_string(myId) + " & Broadcast 65535 | CRC-16 + Encryption ON)...");

    // 5. Main interactive menu loop
    std::string choice;
    while (true) {
        {
            // Lock console output so background alerts don't print in the middle of the menu
            std::lock_guard<std::mutex> lock(ioMutex);

            // Show a status tag next to option 11 if new or replayable audio is stored
            std::string rxAudioTag;
            if (rxAudioUnread) {
                rxAudioTag = " [UNREAD]";
            }
            else if (rxAudioAvailable) {
                rxAudioTag = " [REPLAY AVAILABLE]";
            }

            // Print station status bar and all menu categories
            std::cout << '\n';
            printCentered("============= CMS STATION (ID: " + std::to_string(myId) + ") =============");
            printCentered("Messages waiting: " + std::to_string(q_count(&inbox)) +
                " | Compression: " + (activeCompression == CompressionMode::None ? "OFF" : "ON"));
            printCentered("--------------------- SEND ---------------------");
            printCenteredMenuOption("  1. Send text message (specific ID)");
            printCenteredMenuOption("  2. Broadcast text message to ALL stations");
            printCentered("----------------- INBOX QUEUE ------------------");
            printCenteredMenuOption("  3. View queued messages (FIFO arrival order)");
            printCenteredMenuOption("  4. View queued messages (Priority order 7->0)");
            printCenteredMenuOption("  5. View oldest message (peek front)");
            printCenteredMenuOption("  6. Read and remove oldest message (dequeue)");
            printCentered("---------------- VOICE / AUDIO -----------------");
            printCenteredMenuOption("  7. Record outgoing audio");
            printCenteredMenuOption("  8. Preview outgoing audio");
            printCenteredMenuOption("  9. Send audio (specific ID)");
            printCenteredMenuOption(" 10. Broadcast audio to ALL stations");
            printCenteredMenuOption(" 11. Play received audio" + rxAudioTag);
            printCentered("------------ PHONEBOOKS & TESTING --------------");
            printCenteredMenuOption(" 12. View phonebook (SENT messages)");
            printCenteredMenuOption(" 13. View phonebook (RECEIVED messages)");
            printCenteredMenuOption(" 14. Diagnostics, Compression & Security");
            printCentered("------------------------------------------------");
            printCenteredMenuOption("  0. Exit");
            std::cout << '\n';
            printCenteredPrompt("Enter your choice: ");
        }

        // Read the user's menu selection (break out of loop if input stream closes)
        if (!std::getline(std::cin, choice)) {
            break;
        }

        // --- Handle User Selection ---
        if (choice == "0") {
            // Signal the background thread to stop and exit the loop
            keepRunning = false;
            std::cout << '\n';
            printCentered("Good Bye");
            break;
        }
        else if (choice == "1") {
            // Send a text message to one target station ID (isBroadcast = false)
            sendText(hCom, myId, false);
        }
        else if (choice == "2") {
            // Broadcast a text message to every station (isBroadcast = true -> ID 65535)
            sendText(hCom, myId, true);
        }
        else if (choice == "3") {
            // Display all waiting messages in First-In, First-Out (arrival) order
            std::lock_guard<std::mutex> lock(ioMutex);
            if (q_is_empty(&inbox)) {
                printCentered("Queue is empty.");
            }
            else {
                std::cout << '\n';
                printCentered("========== QUEUED MESSAGES (FIFO ORDER) ==========");
                for (size_t i = 0; i < q_count(&inbox); ++i) {
                    const Message* m = q_at(&inbox, i);
                    std::string line = std::to_string(i + 1) + ". [From: " + std::to_string(m->senderId)
                        + (m->receiverId == BROADCAST_ID ? " | BROADCAST" : "")
                        + " | Prio: " + std::to_string(m->priority)
                        + " | ID: #" + std::to_string(m->msgId) + "] "
                        + m->text;
                    printCentered(line);
                }
            }
        }
        else if (choice == "4") {
            // Display waiting messages sorted by highest priority first (7 down to 0)
            // Uses a temporary vector of pointers so the actual FIFO queue order is preserved
            std::lock_guard<std::mutex> lock(ioMutex);
            if (q_is_empty(&inbox)) {
                printCentered("Queue is empty.");
            }
            else {
                std::vector<const Message*> sorted;
                sorted.reserve(q_count(&inbox));
                for (size_t i = 0; i < q_count(&inbox); ++i) {
                    sorted.push_back(q_at(&inbox, i));
                }
                std::stable_sort(sorted.begin(), sorted.end(),
                    [](const Message* a, const Message* b) {
                        return a->priority > b->priority;
                    });

                std::cout << '\n';
                printCentered("======== QUEUED MESSAGES (PRIORITY 7 -> 0) ========");
                for (size_t i = 0; i < sorted.size(); ++i) {
                    const Message* m = sorted[i];
                    std::string line = std::to_string(i + 1) + ". [Prio: " + std::to_string(m->priority)
                        + " | From: " + std::to_string(m->senderId)
                        + (m->receiverId == BROADCAST_ID ? " | BROADCAST" : "")
                        + " | ID: #" + std::to_string(m->msgId) + "] "
                        + m->text;
                    printCentered(line);
                }
            }
        }
        else if (choice == "5") {
            // Peek at the oldest message at the front of the queue without removing it
            std::lock_guard<std::mutex> lock(ioMutex);
            if (q_is_empty(&inbox)) {
                printCentered("Queue is empty.");
            }
            else {
                const Message* m = q_at(&inbox, 0);
                std::string headerLine = "[Front Message | From: " + std::to_string(m->senderId)
                    + (m->receiverId == BROADCAST_ID ? " | BROADCAST" : "")
                    + " | Prio: " + std::to_string(m->priority)
                    + " | ID: #" + std::to_string(m->msgId) + "]";
                printCentered(headerLine);
                printCentered(std::string("Message: ") + m->text);
            }
        }
        else if (choice == "6") {
            // Read and permanently remove (dequeue) the oldest message from the inbox
            std::lock_guard<std::mutex> lock(ioMutex);
            Message m = {};
            if (q_dequeue(&inbox, &m) == Q_OK) {
                std::string headerLine = "[From: " + std::to_string(m.senderId)
                    + (m.receiverId == BROADCAST_ID ? " | BROADCAST" : "")
                    + " | Prio: " + std::to_string(m.priority)
                    + " | ID: #" + std::to_string(m.msgId) + "]";
                printCentered(headerLine);
                printCentered(std::string("Message: ") + m.text);
                printCentered("Messages remaining: " + std::to_string(q_count(&inbox)));
            }
            else {
                printCentered("Queue is empty.");
            }
        }
        else if (choice == "7") {
            recordAudio(); // Record voice from the microphone into the outgoing buffer
        }
        else if (choice == "8") {
            playOutgoingAudio(); // Play back the locally recorded outgoing audio
        }
        else if (choice == "9") {
            sendAudio(hCom, myId, false); // Send recorded audio to one specific station ID
        }
        else if (choice == "10") {
            sendAudio(hCom, myId, true); // Broadcast recorded audio to all stations
        }
        else if (choice == "11") {
            // Play the latest audio message received by the background listener
            std::lock_guard<std::mutex> lock(ioMutex);
            playReceivedAudio();
        }
        else if (choice == "12") {
            // Display history of station IDs this station has sent messages/audio to
            std::lock_guard<std::mutex> lock(ioMutex);
            phonebookDisplay(PhonebookMode::Sent);
        }
        else if (choice == "13") {
            // Display history of station IDs this station has received messages/audio from
            std::lock_guard<std::mutex> lock(ioMutex);
            phonebookDisplay(PhonebookMode::Received);
        }
        else if (choice == "14") {
            // Open submenu for loopback/link testing, compression modes, and encryption
            openDiagnosticsMenu(hCom, myId);
        }
        else {
            std::lock_guard<std::mutex> lock(ioMutex);
            printCentered("Invalid choice.");
        }
    }

    // 6. Graceful shutdown: stop the background thread and wait for it to finish
    // before freeing the queue and closing the COM port
    keepRunning = false;
    if (listenerThread.joinable()) {
        listenerThread.join();
    }

    phonebookClearAll(); // Free phonebook data in memory
    q_clear(&inbox);     // Free any remaining messages in the queue
    CloseHandle(hCom);   // Release the Windows serial port handle
    return 0;
}