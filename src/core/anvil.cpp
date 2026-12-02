#include "core/anvil.h"

#include <cstring>
#include <ctime>
#include <fstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace ender {

namespace {

uint32_t readU32BE(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) |
           (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) |
           static_cast<uint32_t>(p[3]);
}

void writeU32BE(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>((v >> 24) & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[3] = static_cast<uint8_t>(v & 0xFF);
}

bool atomicReplaceFile(const std::filesystem::path& tmpPath,
                       const std::filesystem::path& dstPath,
                       std::string& err) {
#ifdef _WIN32
    if (!MoveFileExW(tmpPath.c_str(), dstPath.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD code = GetLastError();
        err = "Failed to atomically replace region file (Win32 error " + std::to_string(code) + ")";
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);
        return false;
    }
    return true;
#else
    std::error_code ec;
    std::filesystem::rename(tmpPath, dstPath, ec);
    if (ec) {
        err = "Failed to replace region file: " + ec.message();
        std::filesystem::remove(tmpPath, ec);
        return false;
    }
    return true;
#endif
}

} // namespace

bool RegionFile::load(const std::filesystem::path& path, std::string& err) {
    for (auto& s : slots_) {
        s = RegionChunkSlot{};
    }

    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        err = "Failed to open region file: " + path.u8string();
        return false;
    }
    auto endPos = ifs.tellg();
    if (endPos < 0) {
        err = "Failed to query region file size";
        return false;
    }
    size_t fileSize = static_cast<size_t>(endPos);
    if (fileSize == 0) {
        // Minecraft may create 0-byte region placeholders with no generated chunks yet.
        return true;
    }
    if (fileSize < kRegionSectorBytes * 2) {
        err = "Truncated region file header (< 8192 bytes)";
        return false;
    }

    ifs.seekg(0, std::ios::beg);
    std::vector<uint8_t> raw(fileSize);
    if (!ifs.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(fileSize))) {
        err = "Failed reading region file bytes";
        return false;
    }

    const uint8_t* locations  = raw.data();
    const uint8_t* timestamps = raw.data() + kRegionSectorBytes;

    for (size_t i = 0; i < kRegionChunkCount; ++i) {
        const uint8_t* loc = locations + i * 4;
        uint32_t sectorOffset = (static_cast<uint32_t>(loc[0]) << 16) |
                                (static_cast<uint32_t>(loc[1]) << 8) |
                                static_cast<uint32_t>(loc[2]);
        uint8_t sectorCount = loc[3];
        uint32_t ts = readU32BE(timestamps + i * 4);

        if (sectorOffset == 0 && sectorCount == 0) {
            continue;
        }
        if (sectorOffset < 2 || sectorCount == 0) {
            // Corrupt/unused slot; skip safely rather than crashing
            continue;
        }

        size_t byteOffset = static_cast<size_t>(sectorOffset) * kRegionSectorBytes;
        if (byteOffset + 5 > fileSize) {
            continue;
        }

        uint32_t chunkLen = readU32BE(raw.data() + byteOffset);
        if (chunkLen < 1) {
            continue;
        }
        size_t payloadLen = static_cast<size_t>(chunkLen - 1);
        if (byteOffset + 5 + payloadLen > fileSize) {
            continue;
        }

        RegionChunkSlot& slot = slots_[i];
        slot.present = true;
        slot.timestamp = ts;
        slot.compressionType = raw[byteOffset + 4];
        slot.compressedData.assign(raw.data() + byteOffset + 5,
                                   raw.data() + byteOffset + 5 + payloadLen);
    }

    return true;
}

bool RegionFile::save(const std::filesystem::path& path, std::string& err) const {
    std::vector<uint8_t> header(kRegionSectorBytes * 2, 0);
    std::vector<uint8_t> body;

    uint32_t nextSector = 2;
    for (size_t i = 0; i < kRegionChunkCount; ++i) {
        const RegionChunkSlot& slot = slots_[i];
        if (!slot.present) {
            continue;
        }

        // Chunk record = 4-byte length + 1-byte compression type + compressedData
        size_t lengthField = 1 + slot.compressedData.size();
        size_t totalBytes  = 4 + lengthField;
        size_t sectorsNeeded = (totalBytes + kRegionSectorBytes - 1) / kRegionSectorBytes;

        if (sectorsNeeded > 255) {
            err = "Chunk #" + std::to_string(i) + " exceeds 255 sectors (~1 MiB); cannot pack inline";
            return false;
        }
        if (nextSector > 0xFFFFFFu) {
            err = "Region file exceeded maximum 24-bit sector offset";
            return false;
        }

        uint8_t* loc = header.data() + i * 4;
        loc[0] = static_cast<uint8_t>((nextSector >> 16) & 0xFF);
        loc[1] = static_cast<uint8_t>((nextSector >> 8) & 0xFF);
        loc[2] = static_cast<uint8_t>(nextSector & 0xFF);
        loc[3] = static_cast<uint8_t>(sectorsNeeded);

        writeU32BE(header.data() + kRegionSectorBytes + i * 4, slot.timestamp);

        size_t recordStart = body.size();
        body.resize(recordStart + sectorsNeeded * kRegionSectorBytes, 0);
        writeU32BE(body.data() + recordStart, static_cast<uint32_t>(lengthField));
        body[recordStart + 4] = slot.compressionType;
        if (!slot.compressedData.empty()) {
            std::memcpy(body.data() + recordStart + 5,
                        slot.compressedData.data(),
                        slot.compressedData.size());
        }

        nextSector += static_cast<uint32_t>(sectorsNeeded);
    }

    std::filesystem::path tmpPath = path;
    tmpPath += ".ender.tmp";

    {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            err = "Failed to open temporary region file for writing";
            return false;
        }
        ofs.write(reinterpret_cast<const char*>(header.data()), static_cast<std::streamsize>(header.size()));
        if (!body.empty()) {
            ofs.write(reinterpret_cast<const char*>(body.data()), static_cast<std::streamsize>(body.size()));
        }
        ofs.flush();
        if (!ofs.good()) {
            err = "Failed writing region file data";
            return false;
        }
    }

    return atomicReplaceFile(tmpPath, path, err);
}

bool RegionFile::canDecodeChunk(size_t index) const {
    if (!hasChunk(index)) return false;
    uint8_t c = slots_[index].compressionType;
    return c == static_cast<uint8_t>(AnvilCompression::Gzip) ||
           c == static_cast<uint8_t>(AnvilCompression::Zlib) ||
           c == static_cast<uint8_t>(AnvilCompression::Uncompressed);
}

size_t RegionFile::presentChunkCount() const {
    size_t count = 0;
    for (const auto& s : slots_) {
        if (s.present) ++count;
    }
    return count;
}

bool RegionFile::decodeChunk(size_t index, std::string& rootName, NbtPtr& rootTag, std::string& err) const {
    if (!hasChunk(index)) {
        err = "Chunk slot is empty";
        return false;
    }
    const RegionChunkSlot& s = slots_[index];
    if (s.compressionType >= 128) {
        err = "External .mcc chunk is not decoded inline";
        return false;
    }

    CompressionFormat fmt = CompressionFormat::Zlib;
    switch (s.compressionType) {
        case static_cast<uint8_t>(AnvilCompression::Gzip):
            fmt = CompressionFormat::Gzip;
            break;
        case static_cast<uint8_t>(AnvilCompression::Zlib):
            fmt = CompressionFormat::Zlib;
            break;
        case static_cast<uint8_t>(AnvilCompression::Uncompressed):
            fmt = CompressionFormat::None;
            break;
        case static_cast<uint8_t>(AnvilCompression::Lz4):
            err = "LZ4 chunk compression is unsupported (preserved untouched)";
            return false;
        default:
            err = "Unsupported chunk compression type " + std::to_string(s.compressionType);
            return false;
    }

    std::vector<uint8_t> rawNbt;
    if (!decompressBytes(s.compressedData.data(), s.compressedData.size(), fmt, rawNbt, err)) {
        return false;
    }
    return parseNbt(rawNbt.data(), rawNbt.size(), rootName, rootTag, err);
}

bool RegionFile::encodeChunk(size_t index,
                             const std::string& rootName,
                             const NbtPtr& rootTag,
                             std::string& err,
                             uint8_t compressionType) {
    if (index >= kRegionChunkCount) {
        err = "Chunk index out of range";
        return false;
    }

    std::vector<uint8_t> rawNbt;
    if (!writeNbt(rootName, rootTag, rawNbt, err)) {
        return false;
    }

    CompressionFormat fmt = CompressionFormat::Zlib;
    if (compressionType == static_cast<uint8_t>(AnvilCompression::Gzip)) {
        fmt = CompressionFormat::Gzip;
    } else if (compressionType == static_cast<uint8_t>(AnvilCompression::Uncompressed)) {
        fmt = CompressionFormat::None;
    } else {
        compressionType = static_cast<uint8_t>(AnvilCompression::Zlib);
        fmt = CompressionFormat::Zlib;
    }

    std::vector<uint8_t> compressed;
    if (!compressBytes(rawNbt.data(), rawNbt.size(), fmt, compressed, err)) {
        return false;
    }

    RegionChunkSlot& s = slots_[index];
    s.present = true;
    s.compressionType = compressionType;
    s.compressedData = std::move(compressed);
    s.timestamp = static_cast<uint32_t>(std::time(nullptr));
    return true;
}

bool RegionFile::parseRegionFilename(const std::string& filename, int32_t& regionX, int32_t& regionZ) {
    // Expected: r.<x>.<z>.mca
    if (filename.size() < 8 || filename.compare(0, 2, "r.") != 0) {
        return false;
    }
    if (filename.size() < 4 || filename.compare(filename.size() - 4, 4, ".mca") != 0) {
        return false;
    }
    std::string inner = filename.substr(2, filename.size() - 6);
    auto dot = inner.find('.');
    if (dot == std::string::npos || inner.find('.', dot + 1) != std::string::npos) {
        return false;
    }
    try {
        size_t pos1 = 0, pos2 = 0;
        std::string sx = inner.substr(0, dot);
        std::string sz = inner.substr(dot + 1);
        int32_t rx = std::stoi(sx, &pos1);
        int32_t rz = std::stoi(sz, &pos2);
        if (pos1 != sx.size() || pos2 != sz.size()) return false;
        regionX = rx;
        regionZ = rz;
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace ender
