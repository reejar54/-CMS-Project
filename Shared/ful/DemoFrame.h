#pragma once
#include "Comms.h"
#include <cstdint>
#include <vector>

// A self-contained *temporary* packet codec for proof-of-concept testing.
// It is NOT a verified implementation of Juan's frame.c format.
// 0x7E | flag (0 or 1) | text length (0..140) | optional 7-byte header | text
// Header in THIS demo: messageId(2), senderId(2), receiverId(2), priority(1),
// with uint16_t fields in big-endian order.
namespace demo_frame {
    constexpr std::size_t kMaxText = 140;
    std::vector<std::uint8_t> encode(const CmsMessage& m);
    std::size_t consume(std::vector<std::uint8_t>& bytes,
                        std::vector<CmsMessage>& output);
}
