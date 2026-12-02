#include "core/compression.h"

#include <algorithm>
#include <cstring>
#include <limits>
#include "zlib.h"

namespace ender {

namespace {
constexpr size_t kMaxDecompressedBytes = 256u * 1024u * 1024u; // 256 MiB safety cap
}

CompressionFormat detectCompression(const uint8_t* data, size_t size) {
    if (!data || size < 2) {
        return CompressionFormat::None;
    }
    // GZip magic: 0x1F 0x8B
    if (data[0] == 0x1F && data[1] == 0x8B) {
        return CompressionFormat::Gzip;
    }
    // Zlib header check: CMF lower 4 bits == 8 (deflate), (CMF*256 + FLG) % 31 == 0
    if ((data[0] & 0x0F) == 0x08 && ((data[0] >> 4) <= 7)) {
        uint16_t hdr = static_cast<uint16_t>((static_cast<uint16_t>(data[0]) << 8) | data[1]);
        if (hdr % 31 == 0) {
            return CompressionFormat::Zlib;
        }
    }
    return CompressionFormat::None;
}

bool decompressBytes(const uint8_t* data,
                     size_t size,
                     CompressionFormat fmt,
                     std::vector<uint8_t>& out,
                     std::string& err) {
    out.clear();
    if (!data && size > 0) {
        err = "Null input buffer";
        return false;
    }
    if (fmt == CompressionFormat::None) {
        out.assign(data, data + size);
        return true;
    }
    if (size == 0) {
        return true;
    }

    int windowBits = 15;
    switch (fmt) {
        case CompressionFormat::Auto: windowBits = 15 + 32; break; // auto-detect zlib or gzip
        case CompressionFormat::Zlib: windowBits = 15; break;
        case CompressionFormat::Gzip: windowBits = 15 + 16; break;
        case CompressionFormat::None: break;
    }

    z_stream strm{};
    int ret = inflateInit2(&strm, windowBits);
    if (ret != Z_OK) {
        err = "inflateInit2 failed (code " + std::to_string(ret) + ")";
        return false;
    }

    const size_t kChunk = 64 * 1024;
    std::vector<uint8_t> buf(kChunk);

    size_t inOffset = 0;
    while (true) {
        if (strm.avail_in == 0 && inOffset < size) {
            size_t take = std::min(size - inOffset, static_cast<size_t>(std::numeric_limits<uInt>::max()));
            strm.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(data + inOffset));
            strm.avail_in = static_cast<uInt>(take);
            inOffset += take;
        }

        strm.next_out = reinterpret_cast<Bytef*>(buf.data());
        strm.avail_out = static_cast<uInt>(buf.size());

        ret = inflate(&strm, Z_NO_FLUSH);
        size_t produced = buf.size() - static_cast<size_t>(strm.avail_out);
        if (produced > 0) {
            if (out.size() + produced > kMaxDecompressedBytes) {
                inflateEnd(&strm);
                err = "Decompressed data exceeded safety limit";
                return false;
            }
            out.insert(out.end(), buf.data(), buf.data() + produced);
        }

        if (ret == Z_STREAM_END) {
            break;
        }
        if (ret == Z_BUF_ERROR && inOffset >= size && produced == 0) {
            inflateEnd(&strm);
            err = "Truncated compressed stream";
            return false;
        }
        if (ret != Z_OK) {
            inflateEnd(&strm);
            err = "inflate failed (code " + std::to_string(ret) + ")";
            return false;
        }
    }

    inflateEnd(&strm);
    return true;
}

bool compressBytes(const uint8_t* data,
                   size_t size,
                   CompressionFormat fmt,
                   std::vector<uint8_t>& out,
                   std::string& err,
                   int level) {
    out.clear();
    if (!data && size > 0) {
        err = "Null input buffer";
        return false;
    }
    if (fmt == CompressionFormat::None) {
        out.assign(data, data + size);
        return true;
    }

    int windowBits = (fmt == CompressionFormat::Gzip) ? (15 + 16) : 15;
    int zlevel = (level < 0) ? Z_DEFAULT_COMPRESSION : std::clamp(level, 0, 9);

    z_stream strm{};
    int ret = deflateInit2(&strm, zlevel, Z_DEFLATED, windowBits, 8, Z_DEFAULT_STRATEGY);
    if (ret != Z_OK) {
        err = "deflateInit2 failed (code " + std::to_string(ret) + ")";
        return false;
    }

    const size_t kChunk = 64 * 1024;
    std::vector<uint8_t> buf(kChunk);

    size_t inOffset = 0;
    int flush = Z_NO_FLUSH;

    while (true) {
        if (strm.avail_in == 0) {
            if (inOffset < size) {
                size_t take = std::min(size - inOffset, static_cast<size_t>(std::numeric_limits<uInt>::max()));
                strm.next_in = const_cast<Bytef*>(reinterpret_cast<const Bytef*>(data + inOffset));
                strm.avail_in = static_cast<uInt>(take);
                inOffset += take;
            }
            if (inOffset >= size) {
                flush = Z_FINISH;
            }
        }

        strm.next_out = reinterpret_cast<Bytef*>(buf.data());
        strm.avail_out = static_cast<uInt>(buf.size());

        ret = deflate(&strm, flush);
        if (ret == Z_STREAM_ERROR) {
            deflateEnd(&strm);
            err = "deflate stream error";
            return false;
        }

        size_t produced = buf.size() - static_cast<size_t>(strm.avail_out);
        if (produced > 0) {
            out.insert(out.end(), buf.data(), buf.data() + produced);
        }

        if (ret == Z_STREAM_END) {
            break;
        }
    }

    deflateEnd(&strm);
    return true;
}

} // namespace ender
