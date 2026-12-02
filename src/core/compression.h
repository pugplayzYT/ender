#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace ender {

enum class CompressionFormat {
    Auto,   // Detect GZip or Zlib automatically on decompress
    Zlib,   // RFC 1950 (Anvil .mca compression type 2)
    Gzip,   // RFC 1952 (level.dat, playerdata/*.dat, .mca compression type 1)
    None    // Raw uncompressed
};

// Decompress bytes using zlib/gzip. Returns true on success; populates err on failure.
bool decompressBytes(const uint8_t* data,
                     size_t size,
                     CompressionFormat fmt,
                     std::vector<uint8_t>& out,
                     std::string& err);

// Compress bytes using zlib or gzip. Returns true on success; populates err on failure.
bool compressBytes(const uint8_t* data,
                   size_t size,
                   CompressionFormat fmt,
                   std::vector<uint8_t>& out,
                   std::string& err,
                   int level = -1);

// Inspect first bytes to detect GZip vs Zlib vs Uncompressed.
CompressionFormat detectCompression(const uint8_t* data, size_t size);

} // namespace ender
