#pragma once

#include <array>
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

#include "core/nbt.h"

namespace ender {

constexpr size_t kRegionChunksPerSide = 32;
constexpr size_t kRegionChunkCount    = kRegionChunksPerSide * kRegionChunksPerSide; // 1024
constexpr size_t kRegionSectorBytes   = 4096;

enum class AnvilCompression : uint8_t {
    Gzip         = 1,
    Zlib         = 2,
    Uncompressed = 3,
    Lz4          = 4
};

struct RegionChunkSlot {
    bool                 present         = false;
    uint32_t             timestamp       = 0;
    uint8_t              compressionType = static_cast<uint8_t>(AnvilCompression::Zlib);
    std::vector<uint8_t> compressedData; // Raw payload after the 1-byte compression type
};

class RegionFile {
public:
    bool load(const std::filesystem::path& path, std::string& err);
    bool save(const std::filesystem::path& path, std::string& err) const;

    bool hasChunk(size_t index) const { return index < kRegionChunkCount && slots_[index].present; }
    bool canDecodeChunk(size_t index) const;
    size_t presentChunkCount() const;

    const RegionChunkSlot& slot(size_t index) const { return slots_[index]; }
    RegionChunkSlot& slot(size_t index) { return slots_[index]; }

    // Decode a chunk's NBT payload from slot [0..1023].
    bool decodeChunk(size_t index, std::string& rootName, NbtPtr& rootTag, std::string& err) const;

    // Encode modified NBT payload back into slot [0..1023] (updates timestamp).
    bool encodeChunk(size_t index,
                     const std::string& rootName,
                     const NbtPtr& rootTag,
                     std::string& err,
                     uint8_t compressionType = static_cast<uint8_t>(AnvilCompression::Zlib));

    static bool parseRegionFilename(const std::string& filename, int32_t& regionX, int32_t& regionZ);

private:
    std::array<RegionChunkSlot, kRegionChunkCount> slots_{};
};

} // namespace ender
