#pragma once
#include <cstdint>
#include <string>
#include <vector>

// Temporary CMS text-message type for the standalone test harness.
// Replace/adapt it to Juan's Message type when integrating his modules.
struct CmsMessage {
    std::uint16_t messageId = 0;
    std::uint16_t senderId = 0;
    std::uint16_t receiverId = 0;
    std::uint8_t priority = 0;
    bool hasHeader = true;
    std::string text;
};

// One serial port per computer, used for BOTH sending and receiving.
// Windows COM port name examples: "COM7", "COM9", "COM12".
bool commsOpen(const std::string& portName, unsigned baudRate = 9600);
void commsClose();
bool commsIsOpen();
std::string commsPortName();
std::string commsLastError();

// Demo-only codec uses the 0x7E / flag / length structure discussed in the
// update, but its seven-byte header layout has NOT been verified against
// Juan's frame.c. Do not mix this prototype with Juan's frames yet.
bool commsSendText(std::uint16_t sender,
                   std::uint16_t receiver,
                   std::uint8_t priority,
                   const std::string& text);

// Read available bytes, accumulate partial frames, append decoded messages.
// Waits up to waitMilliseconds (zero = poll) for at least one decoded message.
std::size_t commsReceive(std::vector<CmsMessage>& outMessages,
                         unsigned waitMilliseconds = 1500);

void commsSetHeadersEnabled(bool enabled);
bool commsHeadersEnabled();
