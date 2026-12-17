#define NOMINMAX
#include <Windows.h>
#include "Comms.h"
#include "DemoFrame.h"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <vector>

namespace {
    HANDLE portHandle = INVALID_HANDLE_VALUE;
    std::string portName;
    std::string lastError;
    bool headersEnabled = true;
    std::uint16_t nextMessageId = 1;
    std::vector<std::uint8_t> pendingBytes;

    std::string windowsError(const char* action) {
        return std::string(action) + " (Win32 error " + std::to_string(GetLastError()) + ")";
    }
    std::wstring normalizePort(const std::string& input) {
        std::string p = input;
        // Trim surrounding whitespace; allow COM10+ without special user syntax.
        const auto first = p.find_first_not_of(" \t\r\n");
        if (first == std::string::npos) return L"";
        const auto last = p.find_last_not_of(" \t\r\n");
        p = p.substr(first, last - first + 1);
        std::transform(p.begin(), p.end(), p.begin(), [](unsigned char c) {
            return static_cast<char>(std::toupper(c));
        });
        if (p.size() < 4 || p.compare(0, 3, "COM") != 0) return L"";
        for (std::size_t i = 3; i < p.size(); ++i)
            if (!std::isdigit(static_cast<unsigned char>(p[i]))) return L"";
        return L"\\\\.\\" + std::wstring(p.begin(), p.end());
    }
}

bool commsOpen(const std::string& requestedPort, unsigned baudRate) {
    commsClose();
    const std::wstring path = normalizePort(requestedPort);
    if (path.empty()) { lastError = "Port must look like COM7 or COM12."; return false; }
    portHandle = CreateFileW(path.c_str(), GENERIC_READ | GENERIC_WRITE,
                             0, nullptr, OPEN_EXISTING, 0, nullptr);
    if (portHandle == INVALID_HANDLE_VALUE) {
        lastError = windowsError("Cannot open serial port"); return false;
    }
    DCB state = {};
    state.DCBlength = sizeof(state);
    if (!GetCommState(portHandle, &state)) {
        lastError = windowsError("GetCommState failed"); commsClose(); return false;
    }
    state.BaudRate = baudRate;
    state.ByteSize = 8;
    state.Parity = NOPARITY;
    state.StopBits = ONESTOPBIT;
    state.fBinary = TRUE;
    state.fParity = FALSE;
    state.fOutxCtsFlow = FALSE;
    state.fOutxDsrFlow = FALSE;
    state.fDtrControl = DTR_CONTROL_ENABLE;
    state.fDsrSensitivity = FALSE;
    state.fRtsControl = RTS_CONTROL_ENABLE;
    state.fOutX = FALSE;
    state.fInX = FALSE;
    if (!SetCommState(portHandle, &state)) {
        lastError = windowsError("SetCommState failed"); commsClose(); return false;
    }
    COMMTIMEOUTS tm = {};
    tm.ReadIntervalTimeout = MAXDWORD; // Read currently available bytes promptly.
    tm.ReadTotalTimeoutMultiplier = 0;
    tm.ReadTotalTimeoutConstant = 0;
    tm.WriteTotalTimeoutMultiplier = 0;
    tm.WriteTotalTimeoutConstant = 2000;
    if (!SetCommTimeouts(portHandle, &tm)) {
        lastError = windowsError("SetCommTimeouts failed"); commsClose(); return false;
    }
    // On initial open only: discard stale bytes from previous test sessions.
    PurgeComm(portHandle, PURGE_RXCLEAR | PURGE_TXCLEAR);
    portName = requestedPort;
    pendingBytes.clear();
    lastError.clear();
    return true;
}

void commsClose() {
    if (portHandle != INVALID_HANDLE_VALUE) {
        CloseHandle(portHandle);
        portHandle = INVALID_HANDLE_VALUE;
    }
    portName.clear();
    pendingBytes.clear();
}

bool commsIsOpen() { return portHandle != INVALID_HANDLE_VALUE; }
std::string commsPortName() { return portName; }
std::string commsLastError() { return lastError; }
void commsSetHeadersEnabled(bool enabled) { headersEnabled = enabled; }
bool commsHeadersEnabled() { return headersEnabled; }

bool commsSendText(std::uint16_t sender, std::uint16_t receiver,
                   std::uint8_t priority, const std::string& text) {
    if (!commsIsOpen()) { lastError = "COM port is not open."; return false; }
    CmsMessage msg;
    msg.messageId = nextMessageId;
    msg.senderId = sender;
    msg.receiverId = receiver;
    msg.priority = priority;
    msg.hasHeader = headersEnabled;
    msg.text = text;
    const auto packet = demo_frame::encode(msg);
    if (packet.empty()) {
        lastError = "Text too long (max 140 bytes) or priority outside 0..7.";
        return false;
    }
    DWORD wrote = 0;
    if (!WriteFile(portHandle, packet.data(), static_cast<DWORD>(packet.size()), &wrote, nullptr)
        || wrote != packet.size()) {
        lastError = windowsError("WriteFile failed or sent fewer bytes than requested");
        return false;
    }
    ++nextMessageId;
    lastError.clear();
    return true;
}

std::size_t commsReceive(std::vector<CmsMessage>& outMessages,
                         unsigned waitMilliseconds) {
    if (!commsIsOpen()) { lastError = "COM port is not open."; return 0; }
    const std::size_t before = outMessages.size();
    const auto start = std::chrono::steady_clock::now();
    for (;;) {
        std::uint8_t bytes[256];
        DWORD received = 0;
        if (!ReadFile(portHandle, bytes, sizeof(bytes), &received, nullptr)) {
            lastError = windowsError("ReadFile failed");
            return outMessages.size() - before;
        }
        if (received) {
            pendingBytes.insert(pendingBytes.end(), bytes, bytes + received);
            // Protect memory if random noise or a malformed stream is received.
            if (pendingBytes.size() > 8192) {
                pendingBytes.erase(pendingBytes.begin(), pendingBytes.end() - 256);
            }
            demo_frame::consume(pendingBytes, outMessages);
            if (outMessages.size() > before) { lastError.clear(); break; }
        }
        if (std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count() >= waitMilliseconds) break;
        Sleep(25);
    }
    return outMessages.size() - before;
}
