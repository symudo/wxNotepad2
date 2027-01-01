#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <vector>

// Style and position compression/decompression
// V2: high 4 bits mapped style + low 28 bits position (supports notes up to 256MB without truncation)
// Backward-compatible with legacy 16-bit V1 STYLEDATA format
constexpr int32_t STYLE_BLOB_V2_MAGIC = -2;

inline uint32_t CompressStyleInfo(int style, int pos) {
    int mappedStyle = (style == 0) ? 0 : (style - 39);
    uint32_t highStyle = (static_cast<uint32_t>(mappedStyle) & 0x0Fu) << 28;
    uint32_t lowPos = static_cast<uint32_t>(pos < 0 ? 0 : pos) & 0x0FFFFFFFu;
    return highStyle | lowPos;
}

inline std::pair<int, int> DecompressStyleInfo(uint32_t compressed) {
    int pos = static_cast<int>(compressed & 0x0FFFFFFFu);
    int mappedStyle = static_cast<int>(compressed >> 28);
    int actualStyle = (mappedStyle == 0) ? 0 : (mappedStyle + 39);
    return { actualStyle, pos };
}

inline std::pair<int, int> DecompressStyleInfoV1(uint16_t compressed) {
    int pos = compressed & 0x0FFF;
    int mappedStyle = compressed >> 12;
    int actualStyle = (mappedStyle == 0) ? 0 : (mappedStyle + 39);
    return { actualStyle, pos };
}

// V2 blob layout: [int32_t magic=-2][int32_t elementCount][uint32_t * elementCount]
inline std::vector<unsigned char> EncodeStyleBlobV2(const std::vector<uint32_t>& styleData) {
    if (styleData.empty()) {
        return {};
    }
    const int32_t magic = STYLE_BLOB_V2_MAGIC;
    const int32_t elementCount = static_cast<int32_t>(styleData.size());
    const size_t totalBytes = sizeof(int32_t) * 2 + styleData.size() * sizeof(uint32_t);
    std::vector<unsigned char> buffer(totalBytes);
    std::memcpy(buffer.data(), &magic, sizeof(int32_t));
    std::memcpy(buffer.data() + sizeof(int32_t), &elementCount, sizeof(int32_t));
    std::memcpy(buffer.data() + sizeof(int32_t) * 2, styleData.data(), styleData.size() * sizeof(uint32_t));
    return buffer;
}

inline std::vector<unsigned char> EncodeStyleBlob(const std::vector<uint32_t>& styleData) {
    return EncodeStyleBlobV2(styleData);
}

inline void DecodeStyleBlob(const void* blobData, size_t totalBytes, std::vector<uint32_t>& styleData) {
    styleData.clear();
    if (!blobData || totalBytes < sizeof(int32_t)) {
        return;
    }
    const unsigned char* bytes = static_cast<const unsigned char*>(blobData);
    int32_t header = 0;
    std::memcpy(&header, bytes, sizeof(int32_t));
    if (header == STYLE_BLOB_V2_MAGIC) {
        if (totalBytes < sizeof(int32_t) * 2) {
            return;
        }
        int32_t elementCount = 0;
        std::memcpy(&elementCount, bytes + sizeof(int32_t), sizeof(int32_t));
        const size_t payloadBytes = totalBytes - sizeof(int32_t) * 2;
        if (elementCount > 0 && static_cast<size_t>(elementCount) <= payloadBytes / sizeof(uint32_t)) {
            styleData.resize(static_cast<size_t>(elementCount));
            std::memcpy(styleData.data(), bytes + sizeof(int32_t) * 2, static_cast<size_t>(elementCount) * sizeof(uint32_t));
        }
    } else if (header > 0) {
        // Backward compatibility with legacy 16-bit V1 STYLEDATA format
        const int32_t elementCount = header;
        const size_t payloadBytes = totalBytes - sizeof(int32_t);
        if (static_cast<size_t>(elementCount) <= payloadBytes / sizeof(uint16_t)) {
            std::vector<uint16_t> legacyData(static_cast<size_t>(elementCount));
            std::memcpy(legacyData.data(), bytes + sizeof(int32_t), static_cast<size_t>(elementCount) * sizeof(uint16_t));
            styleData.reserve(static_cast<size_t>(elementCount));
            for (uint16_t entry : legacyData) {
                auto [st, pos] = DecompressStyleInfoV1(entry);
                styleData.push_back(CompressStyleInfo(st, pos));
            }
        }
    }
}

inline std::vector<uint32_t> DecodeStyleBlob(const void* blobData, int totalBytes) {
    std::vector<uint32_t> styleData;
    if (totalBytes <= 0) {
        return styleData;
    }
    DecodeStyleBlob(blobData, static_cast<size_t>(totalBytes), styleData);
    return styleData;
}
