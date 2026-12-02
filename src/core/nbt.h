#pragma once

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

#include "core/compression.h"

namespace ender {

enum class TagType : uint8_t {
    End       = 0,
    Byte      = 1,
    Short     = 2,
    Int       = 3,
    Long      = 4,
    Float     = 5,
    Double    = 6,
    ByteArray = 7,
    String    = 8,
    List      = 9,
    Compound  = 10,
    IntArray  = 11,
    LongArray = 12
};

const char* tagTypeName(TagType t);

struct NbtTag;
using NbtPtr = std::shared_ptr<NbtTag>;

struct CompoundEntry {
    std::string key;
    NbtPtr value;
};

struct NbtTag {
    TagType type = TagType::End;

    // Scalar payloads
    int8_t  vByte   = 0;
    int16_t vShort  = 0;
    int32_t vInt    = 0;
    int64_t vLong   = 0;
    float   vFloat  = 0.0f;
    double  vDouble = 0.0;

    // String & array payloads
    std::string          vString;
    std::vector<int8_t>  vByteArray;
    std::vector<int32_t> vIntArray;
    std::vector<int64_t> vLongArray;

    // List payload
    TagType             listType = TagType::End;
    std::vector<NbtPtr> vList;

    // Compound payload (preserves insertion order)
    std::vector<CompoundEntry> vCompound;

    // Factory helpers
    static NbtPtr makeByte(int8_t v);
    static NbtPtr makeShort(int16_t v);
    static NbtPtr makeInt(int32_t v);
    static NbtPtr makeLong(int64_t v);
    static NbtPtr makeFloat(float v);
    static NbtPtr makeDouble(double v);
    static NbtPtr makeByteArray(std::vector<int8_t> v = {});
    static NbtPtr makeString(std::string v);
    static NbtPtr makeList(TagType elemType = TagType::End);
    static NbtPtr makeCompound();
    static NbtPtr makeIntArray(std::vector<int32_t> v = {});
    static NbtPtr makeLongArray(std::vector<int64_t> v = {});

    // Compound accessors
    NbtPtr find(const std::string& key) const;
    NbtTag* findRaw(const std::string& key) const;
    void set(const std::string& key, NbtPtr val);
    bool remove(const std::string& key);

    // Typed getters with fallback
    std::string getString(const std::string& key, const std::string& fallback = "") const;
    int8_t  getByte(const std::string& key, int8_t fallback = 0) const;
    int16_t getShort(const std::string& key, int16_t fallback = 0) const;
    int32_t getInt(const std::string& key, int32_t fallback = 0) const;
    int64_t getLong(const std::string& key, int64_t fallback = 0) const;
    float   getFloat(const std::string& key, float fallback = 0.0f) const;
    double  getDouble(const std::string& key, double fallback = 0.0) const;

    // Numeric getter accepting Byte/Short/Int/Long
    bool getInteger(const std::string& key, int64_t& out) const;

    // Human-readable display & editing for UI
    std::string formatSummary() const;
    std::string formatEditableValue() const;
    bool isEditableScalar() const;
    bool setFromEditableString(const std::string& text, std::string& err);
};

// Deep clone and deep structural equality (for Compound keys, order-independent equality option)
NbtPtr cloneTag(const NbtPtr& tag);
bool tagsEqual(const NbtPtr& a, const NbtPtr& b);

// Parse uncompressed NBT bytes (expects root named tag, typically TAG_Compound).
bool parseNbt(const uint8_t* data,
              size_t size,
              std::string& rootName,
              NbtPtr& rootTag,
              std::string& err);

// Serialize named root NBT tag into uncompressed bytes.
bool writeNbt(const std::string& rootName,
              const NbtPtr& rootTag,
              std::vector<uint8_t>& out,
              std::string& err);

// Read an NBT file from disk (auto-detects GZip, Zlib, or uncompressed).
bool loadNbtFile(const std::filesystem::path& path,
                 std::string& rootName,
                 NbtPtr& rootTag,
                 CompressionFormat& detectedFmt,
                 std::string& err);

// Write an NBT file atomically to disk with the requested compression format.
bool saveNbtFile(const std::filesystem::path& path,
                 const std::string& rootName,
                 const NbtPtr& rootTag,
                 CompressionFormat fmt,
                 std::string& err);

} // namespace ender
