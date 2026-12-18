#include "Codec.h"

#include <cstring>
#include <cstdlib>
#include <cmath>
#include <algorithm>

namespace {
// ---- IMA ADPCM (4 bits/sample) ----
const int kImaIndexTable[16] = { -1, -1, -1, -1, 2, 4, 6, 8,
                                -1, -1, -1, -1, 2, 4, 6, 8 };
const int kImaStepTable[89] = {
    7, 8, 9, 10, 11, 12, 13, 14, 16, 17, 19, 21, 23, 25, 28, 31, 34, 37, 41, 45,
    50, 55, 60, 66, 73, 80, 88, 97, 107, 118, 130, 143, 157, 173, 190, 209, 230,
    253, 279, 307, 337, 371, 408, 449, 494, 544, 598, 658, 724, 796, 876, 963,
    1060, 1166, 1282, 1411, 1552, 1707, 1878, 2066, 2272, 2499, 2749, 3024, 3327,
    3660, 4026, 4428, 4871, 5358, 5894, 6484, 7132, 7845, 8630, 9493, 10442,
    11487, 12635, 13899, 15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794,
    32767 };

struct AdpcmState {
    int predictor = 0;
    int index = 0;
};

inline void adpcmUpdate(AdpcmState& st, int code, int vpdiff) {
    st.predictor += (code & 8) ? -vpdiff : vpdiff;
    st.predictor = std::max(-32768, std::min(32767, st.predictor));
    st.index += kImaIndexTable[code & 0x0F];
    st.index = std::max(0, std::min(88, st.index));
}

std::uint8_t adpcmEncodeSample(AdpcmState& st, short sample) {
    int step = kImaStepTable[st.index];
    int diff = static_cast<int>(sample) - st.predictor;
    int code = 0;
    if (diff < 0) { code = 8; diff = -diff; }

    int vpdiff = step >> 3;
    if (diff >= step) { code |= 4; diff -= step; vpdiff += step; }
    step >>= 1;
    if (diff >= step) { code |= 2; diff -= step; vpdiff += step; }
    step >>= 1;
    if (diff >= step) { code |= 1; vpdiff += step; }

    adpcmUpdate(st, code, vpdiff);
    return static_cast<std::uint8_t>(code);
}

short adpcmDecodeSample(AdpcmState& st, int code) {
    int step = kImaStepTable[st.index];
    int vpdiff = step >> 3;
    if (code & 4) vpdiff += step;
    if (code & 2) vpdiff += step >> 1;
    if (code & 1) vpdiff += step >> 2;
    adpcmUpdate(st, code, vpdiff);
    return static_cast<short>(st.predictor);
}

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
    case CompressionMode::Adpcm: return "ON (IMA ADPCM 4:1)";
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

    if (mode == CompressionMode::Adpcm) {
        // Format: [predictor lo][predictor hi][stepIndex] then 2 samples per byte
        // (first sample in the low nibble). Total = 3 + ceil(n/2) bytes.
        AdpcmState st;
        st.predictor = samples[0];
        st.index = 0;
        out.reserve(3 + (sampleCount + 1) / 2);
        const auto start = static_cast<std::uint16_t>(static_cast<short>(st.predictor));
        out.push_back(static_cast<std::uint8_t>(start & 0xFF));
        out.push_back(static_cast<std::uint8_t>((start >> 8) & 0xFF));
        out.push_back(static_cast<std::uint8_t>(st.index));

        for (std::size_t i = 0; i < sampleCount; i += 2) {
            const std::uint8_t lo = adpcmEncodeSample(st, samples[i]);
            std::uint8_t hi = 0;
            if (i + 1 < sampleCount) {
                hi = adpcmEncodeSample(st, samples[i + 1]);
            }
            out.push_back(static_cast<std::uint8_t>(lo | (hi << 4)));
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

    if (mode == CompressionMode::Adpcm) {
        if (compressedBytes != 3 + (expectedSamples + 1) / 2) {
            return false;
        }
        AdpcmState st;
        st.predictor = static_cast<short>(static_cast<std::uint16_t>(compressedData[0]) |
                                          (static_cast<std::uint16_t>(compressedData[1]) << 8));
        st.index = compressedData[2];
        if (st.index > 88) {
            return false;
        }

        outSamples.resize(expectedSamples);
        for (std::size_t i = 0; i < expectedSamples; ++i) {
            const std::uint8_t b = compressedData[3 + i / 2];
            const int code = (i % 2 == 0) ? (b & 0x0F) : (b >> 4);
            outSamples[i] = adpcmDecodeSample(st, code);
        }
        return true;
    }

    return false;
}

CodecTestResult runCodecRoundTrip(const short* samples,
                                  std::size_t sampleCount,
                                  CompressionMode mode,
                                  const std::string& xorKey) {
    CodecTestResult r;
    r.sampleCount = sampleCount;
    if (samples == nullptr || sampleCount == 0) {
        return r;
    }

    std::vector<std::uint8_t> wire = compressAudio(samples, sampleCount, mode);
    if (wire.empty()) {
        return r;
    }
    r.ran = true;
    r.compressedBytes = wire.size();
    r.ratio = static_cast<double>(sampleCount * sizeof(short)) / static_cast<double>(wire.size());

    // Sender side: encrypt, then CRC over the encrypted bytes (same order as the real packet).
    xorCipher(wire.data(), wire.size(), xorKey);
    const std::uint16_t crcSent = computeCrc16(wire.data(), wire.size());

    // Receiver side: CRC check, then undo XOR, then decompress.
    r.crcOk = (computeCrc16(wire.data(), wire.size()) == crcSent);
    xorCipher(wire.data(), wire.size(), xorKey);

    std::vector<short> decoded;
    r.decoded = decompressAudio(wire.data(), wire.size(), mode, sampleCount, decoded) &&
                decoded.size() == sampleCount;
    if (!r.decoded) {
        return r;
    }

    double errEnergy = 0.0;
    double sigEnergy = 0.0;
    int maxErr = 0;
    for (std::size_t i = 0; i < sampleCount; ++i) {
        const int d = static_cast<int>(samples[i]) - static_cast<int>(decoded[i]);
        errEnergy += static_cast<double>(d) * d;
        sigEnergy += static_cast<double>(samples[i]) * samples[i];
        maxErr = std::max(maxErr, std::abs(d));
    }
    r.maxError = maxErr;
    r.exact = (maxErr == 0);
    if (errEnergy <= 0.0) {
        r.snrDb = 99.0;
    } else if (sigEnergy <= 0.0) {
        r.snrDb = 0.0;
    } else {
        r.snrDb = 10.0 * std::log10(sigEnergy / errEnergy);
    }
    return r;
}