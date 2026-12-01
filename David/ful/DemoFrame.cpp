#include "DemoFrame.h"
#include <algorithm>

namespace {
    constexpr std::uint8_t kStart = 0x7E;
    void put16(std::vector<std::uint8_t>& v, std::uint16_t n) {
        v.push_back(static_cast<std::uint8_t>((n >> 8) & 0xFF));
        v.push_back(static_cast<std::uint8_t>(n & 0xFF));
    }
    std::uint16_t get16(const std::vector<std::uint8_t>& v, std::size_t i) {
        return static_cast<std::uint16_t>((static_cast<unsigned>(v[i]) << 8) | v[i + 1]);
    }
}

std::vector<std::uint8_t> demo_frame::encode(const CmsMessage& m) {
    if (m.text.size() > kMaxText || m.priority > 7) return {};
    std::vector<std::uint8_t> data;
    data.reserve(3 + (m.hasHeader ? 7 : 0) + m.text.size());
    data.push_back(kStart);
    data.push_back(m.hasHeader ? 1 : 0);
    data.push_back(static_cast<std::uint8_t>(m.text.size()));
    if (m.hasHeader) {
        put16(data, m.messageId);
        put16(data, m.senderId);
        put16(data, m.receiverId);
        data.push_back(m.priority);
    }
    data.insert(data.end(), m.text.begin(), m.text.end());
    return data;
}

std::size_t demo_frame::consume(std::vector<std::uint8_t>& bytes,
                                 std::vector<CmsMessage>& output) {
    const std::size_t before = output.size();
    std::size_t cursor = 0;
    while (cursor < bytes.size()) {
        if (bytes[cursor] != kStart) { ++cursor; continue; }
        if (bytes.size() - cursor < 3) break; // partial prefix
        const std::uint8_t flags = bytes[cursor + 1];
        const std::uint8_t len = bytes[cursor + 2];
        if (flags > 1 || len > kMaxText) { ++cursor; continue; }
        const std::size_t headerBytes = flags ? 7 : 0;
        const std::size_t frameSize = 3 + headerBytes + len;
        if (bytes.size() - cursor < frameSize) break; // preserve partial frame
        const std::size_t base = cursor + 3;
        CmsMessage m;
        m.hasHeader = flags == 1;
        if (m.hasHeader) {
            m.messageId = get16(bytes, base);
            m.senderId = get16(bytes, base + 2);
            m.receiverId = get16(bytes, base + 4);
            m.priority = bytes[base + 6];
            if (m.priority > 7) { ++cursor; continue; }
        }
        const std::size_t payloadPos = base + headerBytes;
        m.text.assign(reinterpret_cast<const char*>(bytes.data() + payloadPos), len);
        output.push_back(std::move(m));
        cursor += frameSize;
    }
    if (cursor > 0) bytes.erase(bytes.begin(), bytes.begin() + static_cast<std::ptrdiff_t>(cursor));
    return output.size() - before;
}
