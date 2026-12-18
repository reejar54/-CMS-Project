#pragma once

#include <cstdint>
#include <cstddef>
#include <string>
#include <vector>

// Compression modes stored in the packet header so the receiver
// can dynamically detect and decompress incoming audio (MUST 5.2 & 5.2.1).
enum class CompressionMode : std::uint8_t {
    None = 0,  // Raw 16-bit PCM samples (uncompressed)
    MuLaw = 1,  // ITU-T G.711 8-bit u-law voice companding (2:1 compression)
    Rle = 2,  // Run-Length Encoding (lossless for repeated samples)
    Adpcm = 3 // IMA ADPCM, 4 bits/sample (about 4:1, lossy, good for voice)
};

// Result of a full compress -> XOR -> CRC -> un-XOR -> decompress round trip.
struct CodecTestResult {
    bool ran = false;            // false if input was empty or compress failed
    bool decoded = false;        // decompressAudio succeeded
    bool crcOk = false;          // CRC of the encrypted payload matched after the trip
    bool exact = false;          // every sample identical to the original
    std::size_t sampleCount = 0;
    std::size_t compressedBytes = 0;
    double ratio = 0.0;          // raw bytes / compressed bytes
    int maxError = 0;            // largest |original - decoded|
    double snrDb = 0.0;          // 99.0 when lossless
};

// Runs the whole pipeline in memory (no serial port) and compares the result.
// Pass an empty key to skip the XOR step.
CodecTestResult runCodecRoundTrip(const short* samples,
                                  std::size_t sampleCount,
                                  CompressionMode mode,
                                  const std::string& xorKey);

// Returns human-readable label for diagnostics display
const char* compressionModeName(CompressionMode mode);

// CRC-16 (CCITT-FALSE, poly 0x1021) for error detection on all packets (MUST 6.1)
std::uint16_t computeCrc16(const void* data, std::size_t length, std::uint16_t initial = 0xFFFF);

// Symmetric XOR cipher for text and audio payloads (MUST 8)
void xorCipher(void* data, std::size_t length, const std::string& key);

// Compresses 16-bit PCM audio samples into a byte vector using the selected mode
std::vector<std::uint8_t> compressAudio(const short* samples,
                                        std::size_t sampleCount,
                                        CompressionMode mode);

// Dynamically decompresses incoming audio bytes back into 16-bit PCM samples
bool decompressAudio(const std::uint8_t* compressedData,
                     std::size_t compressedBytes,
                     CompressionMode mode,
                     std::size_t expectedSamples,
                     std::vector<short>& outSamples);