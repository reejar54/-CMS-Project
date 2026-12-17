#include <Windows.h>
#include <mmsystem.h>
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <mutex>
#include <sstream>
#include <string>
#include <thread>
#include <vector>
#include "RS232Comm.h"
#include "Phonebook.h"
#include "sound.h"
#include "Codec.h"

extern "C" {
#include "message.h"
#include "queue.h"
}

// Audio globals from sound.cpp
extern short iBigBuf[];
extern long lBigBufSize;

namespace {
    const uint16_t BROADCAST_ID = 65535;
    std::string phonebookFilename;

    std::mutex ioMutex;
    std::mutex audioMutex;
    std::atomic<bool> keepRunning{ true };

    bool encryptionEnabled = true;
	std::string cipherKey = "CMS2026"; // This is my XOR cipher key for encryption/decryption of messages and audio.
    std::atomic<unsigned> corruptedPackets{ 0 };

    bool audioAvailable = false;
    std::atomic<bool> audioUnread{ false };
    long receivedSamples = 0;

    std::string getActiveCipherKey() {
        return encryptionEnabled ? cipherKey : std::string();
    }

    int getConsoleWidth() {
        CONSOLE_SCREEN_BUFFER_INFO csbi;
        if (GetConsoleScreenBufferInfo(GetStdHandle(STD_OUTPUT_HANDLE), &csbi)) {
            return csbi.srWindow.Right - csbi.srWindow.Left + 1;
        }
        return 80;
    }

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

    void printCenteredPrompt(const std::string& prompt) {
        int width = getConsoleWidth();
        int padding = (width - static_cast<int>(prompt.length())) / 2;
        if (padding > 0) {
            std::cout << std::string(padding, ' ');
        }
        std::cout << prompt << std::flush;
    }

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
                    printCenteredPrompt("Enter choice: ");
                    continue;
                }

                xorCipher(wirePayload.data(), wirePayload.size(), getActiveCipherKey());
                std::memcpy(received.text, wirePayload.data(), received.textLen);
                received.text[received.textLen] = '\0';

                bool isBroadcast = (received.receiverId == BROADCAST_ID);
                std::lock_guard<std::mutex> lock(ioMutex);
                phonebookRecord(received.senderId, PhonebookMode::Received);
                phonebookSave(phonebookFilename.c_str(), PhonebookMode::Received);
                q_enqueue(&inbox, &received);

                Beep(650, 90);
                std::cout << "\n\n";
                std::string alert = "[" + std::string(isBroadcast ? "BROADCAST MESSAGE" : "NEW MESSAGE")
                    + " from ID " + std::to_string(received.senderId)
                    + " | Priority " + std::to_string(received.priority) + "]: "
                    + received.text;
                printCentered(alert);
                printCenteredPrompt("Enter choice: ");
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
                    printCenteredPrompt("Enter choice: ");
                    continue;
                }

                xorCipher(wireAudio.data(), wireAudio.size(), getActiveCipherKey());
                std::vector<short> decodedSamples;
                if (!decompressAudio(wireAudio.data(), wireAudio.size(), compMode, sampleCount, decodedSamples)) {
                    std::lock_guard<std::mutex> lock(ioMutex);
                    printCentered("[ERROR] Failed to decompress audio from ID " + std::to_string(senderId));
                    printCenteredPrompt("Enter choice: ");
                    continue;
                }

                {
                    std::lock_guard<std::mutex> aLock(audioMutex);
                    std::memcpy(iBigBuf, decodedSamples.data(), sampleCount * sizeof(short));
                    receivedSamples = static_cast<long>(sampleCount);
                    audioAvailable = true;
                    audioUnread = true;
                }

                {
                    bool isBroadcast = (receiverId == BROADCAST_ID);
                    std::lock_guard<std::mutex> lock(ioMutex);
                    phonebookRecord(senderId, PhonebookMode::Received);
                    phonebookSave(phonebookFilename.c_str(), PhonebookMode::Received);

                    Beep(850, 120);
                    std::ostringstream oss;
                    oss << "[" << (isBroadcast ? "BROADCAST AUDIO" : "NEW AUDIO MESSAGE")
                        << " from ID " << senderId
                        << " (" << std::fixed << std::setprecision(1)
                        << (static_cast<double>(sampleCount) / SAMPLES_SEC)
                        << "s, " << payloadBytes << "B, " << compressionModeName(compMode)
                        << ")] -> Select option 6 to play!";
                    std::cout << "\n\n";
                    printCentered(oss.str());
                    printCenteredPrompt("Enter choice: ");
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
                    printCenteredPrompt("Enter choice: ");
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
                phonebookSave(phonebookFilename.c_str(), PhonebookMode::Received);
                Beep(750, 100);
                std::cout << "\n\n";
                printCentered("[DIAGNOSTIC FILE RECEIVED] Saved '" + savedName + "' (" +
                    std::to_string(fileSize) + " bytes, CRC-16 OK)");
                printCenteredPrompt("Enter choice: ");
            }
        }
    }

    void playReceivedAudio() {
        std::lock_guard<std::mutex> aLock(audioMutex);
        if (!audioAvailable || receivedSamples <= 0) {
            printCentered("No audio message received yet.");
            return;
        }

        if (InitializePlayback() == 0) {
            printCentered("Unable to initialize playback.");
            return;
        }

        printCentered("Playing received audio...");
        int result = PlayBuffer(iBigBuf, receivedSamples);
        ClosePlayback();

        if (result == 1) {
            audioUnread = false;
            printCentered("Playback completed.");
        }
        else {
            printCentered("Playback failed.");
        }
    }
}

int main() {
    std::cout << '\n';
    printCentered("================================================");
    printCentered("CMS WORKER RECEIVING STATION");
    printCentered("================================================");
    std::cout << '\n';

    std::string portNumber;
    printCenteredPrompt("Enter receiver COM port number (1-256): ");
    if (!std::getline(std::cin, portNumber)) return 1;
    if (portNumber.empty() || portNumber.find_first_not_of("0123456789") != std::string::npos) {
        printCentered("Invalid COM port number.");
        return 1;
    }

    std::wstring port = L"\\\\.\\COM";
    port.append(portNumber.begin(), portNumber.end());

    HANDLE hComRx = INVALID_HANDLE_VALUE;
    COMMTIMEOUTS timeout = {};
    initPort(&hComRx, &port[0], 115200, 8, timeout);
    if (hComRx == INVALID_HANDLE_VALUE) return 1;

    const uint16_t myId = static_cast<uint16_t>(
        askUnsigned("Enter this worker station's ID (0..65534): ", 65534));

    phonebookFilename = "received_phonebook_" + std::to_string(myId) + ".txt";
    phonebookLoad(phonebookFilename.c_str(), PhonebookMode::Received);

    MsgQueue inbox;
    q_init(&inbox, 0);

    std::thread listenerThread(backgroundReceiver, hComRx, myId, std::ref(inbox));
    std::cout << '\n';
    printCentered("Worker Station " + std::to_string(myId) +
        " is online (ID " + std::to_string(myId) +
        " & Broadcast 65535 | CRC-16 + Encryption ON)...");

    std::string choice;
    while (true) {
        {
            std::lock_guard<std::mutex> lock(ioMutex);
            std::string audioTag;
            if (audioUnread) {
                audioTag = " [UNREAD]";
            }
            else if (audioAvailable) {
                audioTag = " [REPLAY AVAILABLE]";
            }

            std::cout << '\n';
            printCentered("============= CMS RECEIVER (ID: " + std::to_string(myId) + ") =============");
            printCentered("Messages waiting: " + std::to_string(q_count(&inbox)) +
                " | CRC errors caught: " + std::to_string(corruptedPackets.load()));
            printCentered("------------------------------------------------");
            printCenteredMenuOption("  1. View queued messages (FIFO arrival order)");
            printCenteredMenuOption("  2. View queued messages (Priority order 7->0)");
            printCenteredMenuOption("  3. View oldest message (peek front)");
            printCenteredMenuOption("  4. Read and remove oldest message (dequeue)");
            printCenteredMenuOption("  5. View phonebook (received messages)");
            printCenteredMenuOption("  6. Play received audio" + audioTag);
            printCenteredMenuOption("  7. Toggle XOR encryption (" +
                std::string(encryptionEnabled ? "ON" : "OFF") + ")");
            printCentered("------------------------------------------------");
            printCenteredMenuOption("  0. Exit");
            std::cout << '\n';
            printCenteredPrompt("Enter choice: ");
        }

        if (!std::getline(std::cin, choice)) break;

        if (choice == "0") {
            keepRunning = false;
            std::cout << '\n';
            printCentered("Good Bye!");
            break;
        }
        else if (choice == "1") {
            std::lock_guard<std::mutex> lock(ioMutex);
            if (q_is_empty(&inbox)) {
                printCentered("Queue is empty.");
            }
            else {
                std::cout << '\n';
                printCentered("========== QUEUED MESSAGES (FIFO ORDER) ==========");
                for (size_t i = 0; i < q_count(&inbox); ++i) {
                    const Message* m = q_at(&inbox, i);
                    std::string line = std::to_string(i + 1) + ". [From ID " + std::to_string(m->senderId)
                        + (m->receiverId == BROADCAST_ID ? " | BROADCAST" : "")
                        + " | Prio " + std::to_string(m->priority)
                        + " | ID: #" + std::to_string(m->msgId) + "]: "
                        + m->text;
                    printCentered(line);
                }
            }
        }
        else if (choice == "2") {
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
                    std::string line = std::to_string(i + 1) + ". [Prio " + std::to_string(m->priority)
                        + " | From ID " + std::to_string(m->senderId)
                        + (m->receiverId == BROADCAST_ID ? " | BROADCAST" : "")
                        + " | ID: #" + std::to_string(m->msgId) + "]: "
                        + m->text;
                    printCentered(line);
                }
            }
        }
        else if (choice == "3") {
            std::lock_guard<std::mutex> lock(ioMutex);
            if (q_is_empty(&inbox)) {
                printCentered("Queue is empty.");
            }
            else {
                const Message* m = q_at(&inbox, 0);
                std::string headerLine = "[Front Message | From ID " + std::to_string(m->senderId)
                    + (m->receiverId == BROADCAST_ID ? " | BROADCAST" : "")
                    + " | Prio " + std::to_string(m->priority)
                    + " | ID: #" + std::to_string(m->msgId) + "]";
                printCentered(headerLine);
                printCentered(std::string("Message: ") + m->text);
            }
        }
        else if (choice == "4") {
            std::lock_guard<std::mutex> lock(ioMutex);
            Message m = {};
            if (q_dequeue(&inbox, &m) == Q_OK) {
                std::string headerLine = "[From ID " + std::to_string(m.senderId)
                    + (m.receiverId == BROADCAST_ID ? " | BROADCAST" : "")
                    + " | Prio " + std::to_string(m.priority)
                    + " | ID: #" + std::to_string(m.msgId) + "]";
                printCentered(headerLine);
                printCentered(std::string("Message: ") + m.text);
                printCentered("Messages remaining: " + std::to_string(q_count(&inbox)));
            }
            else {
                printCentered("Queue is empty.");
            }
        }
        else if (choice == "5") {
            std::lock_guard<std::mutex> lock(ioMutex);
            phonebookDisplay(PhonebookMode::Received);
        }
        else if (choice == "6") {
            std::lock_guard<std::mutex> lock(ioMutex);
            playReceivedAudio();
        }
        else if (choice == "7") {
            std::lock_guard<std::mutex> lock(ioMutex);
            encryptionEnabled = !encryptionEnabled;
            printCentered(std::string("XOR Encryption is now ") + (encryptionEnabled ? "ON." : "OFF."));
        }
        else {
            std::lock_guard<std::mutex> lock(ioMutex);
            printCentered("Invalid choice.");
        }
    }

    keepRunning = false;
    if (listenerThread.joinable()) {
        listenerThread.join();
    }

    phonebookClear(PhonebookMode::Received);
    q_clear(&inbox);
    CloseHandle(hComRx);
    return 0;
}