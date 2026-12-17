#include "Codec.h"

#include <cstring>
#include <cstdlib>
#include <algorithm>

namespace {
    // Standard ITU-T G.711 u-law encoding: 16-bit linear PCM -> 8-bit compressed byte
    std::uint8_t linearToMuLaw(short sample) {
        const int BIAS = 0x84;   // 132
        const int CLIP = 32635;

        int sign = (sample < 0) ? 0x80 : 0x00;
        int magnitude = (sample < 0) ? -static_cast<int>(sample) : static_cast<int>(sample);
        if (magnitude > CLIP) {
            magnitude = CLIP;
        }
        magnitude += BIAS;

        int exponent = 7;
        for (int expMask = 0x4000; (magnitude & expMask) == 0 && exponent > 0; expMask >>= 1) {
            --exponent;
        }

        int mantissa = (magnitude >> (exponent + 3)) & 0x0F;
        return static_cast<std::uint8_t>(~(sign | (exponent << 4) | mantissa));
    }

    // Standard ITU-T G.711 u-law decoding: 8-bit compressed byte -> 16-bit linear PCM
    short muLawToLinear(std::uint8_t ulawByte) {
        const int BIAS = 0x84;

        std::uint8_t u = static_cast<std::uint8_t>(~ulawByte);
        int sign = u & 0x80;
        int exponent = (u >> 4) & 0x07;
        int mantissa = u & 0x0F;

        int magnitude = ((mantissa << 3) + BIAS) << exponent;
        magnitude -= BIAS;

        return static_cast<short>(sign ? -magnitude : magnitude);
    }
}

const char* compressionModeName(CompressionMode mode) {
    switch (mode) {
    case CompressionMode::None:  return "OFF (Raw 16-bit PCM)";
    case CompressionMode::MuLaw: return "ON (8-bit u-Law 2:1 Voice)";
    case CompressionMode::Rle:   return "ON (Run-Length Encoding)";
    default:                     return "UNKNOWN";
    }
}

std::uint16_t computeCrc16(const void* data, std::size_t length, std::uint16_t initial) {
    const auto* bytes = static_cast<const std::uint8_t*>(data);
    std::uint16_t crc = initial;

    for (std::size_t i = 0; i < length; ++i) {
        crc ^= static_cast<std::uint16_t>(bytes[i]) << 8;
        for (int bit = 0; bit < 8; ++bit) {
            if (crc & 0x8000) {
                crc = static_cast<std::uint16_t>((crc << 1) ^ 0x1021);
            }
            else {
                crc = static_cast<std::uint16_t>(crc << 1);
            }
        }
    }
    return crc;
}

// XOR cipher for simple encryption/decryption (MUST 8)
void xorCipher(void* data, std::size_t length, const std::string& key) {
    if (key.empty() || data == nullptr || length == 0) {
        return;
    }

    auto* bytes = static_cast<std::uint8_t*>(data);
    const std::size_t keyLen = key.size();

    for (std::size_t i = 0; i < length; ++i) {
        bytes[i] ^= static_cast<std::uint8_t>(key[i % keyLen]);
    }
}

std::vector<std::uint8_t> compressAudio(const short* samples,
    std::size_t sampleCount,
    CompressionMode mode) {
    std::vector<std::uint8_t> out;
    if (samples == nullptr || sampleCount == 0) {
        return out;
    }

    if (mode == CompressionMode::None) {
        out.resize(sampleCount * sizeof(short));
        std::memcpy(out.data(), samples, out.size());
        return out;
    }

    if (mode == CompressionMode::MuLaw) {
        out.resize(sampleCount);
        for (std::size_t i = 0; i < sampleCount; ++i) {
            out[i] = linearToMuLaw(samples[i]);
        }
        return out;
    }

    if (mode == CompressionMode::Rle) {
        // Format: [runCount: 1..255][sampleLowByte][sampleHighByte]
        out.reserve(sampleCount);
        std::size_t i = 0;
        while (i < sampleCount) {
            short current = samples[i];
            std::uint8_t run = 1;
            while (i + run < sampleCount && samples[i + run] == current && run < 255) {
                ++run;
            }
            auto rawSample = static_cast<std::uint16_t>(current);
            out.push_back(run);
            out.push_back(static_cast<std::uint8_t>(rawSample & 0xFF));
            out.push_back(static_cast<std::uint8_t>((rawSample >> 8) & 0xFF));
            i += run;
        }
        return out;
    }

    return out;
}

bool decompressAudio(const std::uint8_t* compressedData,
    std::size_t compressedBytes,
    CompressionMode mode,
    std::size_t expectedSamples,
    std::vector<short>& outSamples) {
    if (compressedData == nullptr || expectedSamples == 0) {
        return false;
    }

    if (mode == CompressionMode::None) {
        if (compressedBytes != expectedSamples * sizeof(short)) {
            return false;
        }
        outSamples.resize(expectedSamples);
        std::memcpy(outSamples.data(), compressedData, compressedBytes);
        return true;
    }

    if (mode == CompressionMode::MuLaw) {
        if (compressedBytes != expectedSamples) {
            return false;
        }
        outSamples.resize(expectedSamples);
        for (std::size_t i = 0; i < expectedSamples; ++i) {
            outSamples[i] = muLawToLinear(compressedData[i]);
        }
        return true;
    }

    if (mode == CompressionMode::Rle) {
        if (compressedBytes % 3 != 0) {
            return false;
        }
        outSamples.clear();
        outSamples.reserve(expectedSamples);

        for (std::size_t i = 0; i < compressedBytes; i += 3) {
            std::uint8_t run = compressedData[i];
            std::uint16_t rawSample = static_cast<std::uint16_t>(compressedData[i + 1]) |
                (static_cast<std::uint16_t>(compressedData[i + 2]) << 8);
            short value = static_cast<short>(rawSample);

            if (run == 0 || outSamples.size() + run > expectedSamples) {
                return false;
            }
            outSamples.insert(outSamples.end(), run, value);
        }
        return outSamples.size() == expectedSamples;
    }

    return false;
}