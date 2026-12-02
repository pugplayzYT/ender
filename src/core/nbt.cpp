#include "core/nbt.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <limits>
#include <sstream>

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

constexpr int kMaxRecursionDepth = 512;

class ByteReader {
public:
    ByteReader(const uint8_t* data, size_t size) : data_(data), size_(size) {}

    bool canRead(size_t n) const { return pos_ <= size_ && n <= size_ - pos_; }

    bool readU8(uint8_t& out) {
        if (!canRead(1)) return false;
        out = data_[pos_++];
        return true;
    }

    bool readI8(int8_t& out) {
        uint8_t u = 0;
        if (!readU8(u)) return false;
        out = static_cast<int8_t>(u);
        return true;
    }

    bool readU16BE(uint16_t& out) {
        if (!canRead(2)) return false;
        out = static_cast<uint16_t>((static_cast<uint16_t>(data_[pos_]) << 8) |
                                    static_cast<uint16_t>(data_[pos_ + 1]));
        pos_ += 2;
        return true;
    }

    bool readI16BE(int16_t& out) {
        uint16_t u = 0;
        if (!readU16BE(u)) return false;
        out = static_cast<int16_t>(u);
        return true;
    }

    bool readU32BE(uint32_t& out) {
        if (!canRead(4)) return false;
        out = (static_cast<uint32_t>(data_[pos_]) << 24) |
              (static_cast<uint32_t>(data_[pos_ + 1]) << 16) |
              (static_cast<uint32_t>(data_[pos_ + 2]) << 8) |
              static_cast<uint32_t>(data_[pos_ + 3]);
        pos_ += 4;
        return true;
    }

    bool readI32BE(int32_t& out) {
        uint32_t u = 0;
        if (!readU32BE(u)) return false;
        out = static_cast<int32_t>(u);
        return true;
    }

    bool readU64BE(uint64_t& out) {
        if (!canRead(8)) return false;
        out = (static_cast<uint64_t>(data_[pos_]) << 56) |
              (static_cast<uint64_t>(data_[pos_ + 1]) << 48) |
              (static_cast<uint64_t>(data_[pos_ + 2]) << 40) |
              (static_cast<uint64_t>(data_[pos_ + 3]) << 32) |
              (static_cast<uint64_t>(data_[pos_ + 4]) << 24) |
              (static_cast<uint64_t>(data_[pos_ + 5]) << 16) |
              (static_cast<uint64_t>(data_[pos_ + 6]) << 8) |
              static_cast<uint64_t>(data_[pos_ + 7]);
        pos_ += 8;
        return true;
    }

    bool readI64BE(int64_t& out) {
        uint64_t u = 0;
        if (!readU64BE(u)) return false;
        out = static_cast<int64_t>(u);
        return true;
    }

    bool readFloatBE(float& out) {
        uint32_t u = 0;
        if (!readU32BE(u)) return false;
        std::memcpy(&out, &u, sizeof(float));
        return true;
    }

    bool readDoubleBE(double& out) {
        uint64_t u = 0;
        if (!readU64BE(u)) return false;
        std::memcpy(&out, &u, sizeof(double));
        return true;
    }

    bool readString(std::string& out) {
        uint16_t len = 0;
        if (!readU16BE(len)) return false;
        if (!canRead(len)) return false;
        out.assign(reinterpret_cast<const char*>(data_ + pos_), len);
        pos_ += len;
        return true;
    }

    bool readBytes(void* dst, size_t n) {
        if (!canRead(n)) return false;
        if (n > 0) {
            std::memcpy(dst, data_ + pos_, n);
            pos_ += n;
        }
        return true;
    }

private:
    const uint8_t* data_;
    size_t size_;
    size_t pos_ = 0;
};

class ByteWriter {
public:
    explicit ByteWriter(std::vector<uint8_t>& out) : out_(out) {}

    void writeU8(uint8_t v) { out_.push_back(v); }
    void writeI8(int8_t v) { out_.push_back(static_cast<uint8_t>(v)); }

    void writeU16BE(uint16_t v) {
        out_.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        out_.push_back(static_cast<uint8_t>(v & 0xFF));
    }

    void writeI16BE(int16_t v) { writeU16BE(static_cast<uint16_t>(v)); }

    void writeU32BE(uint32_t v) {
        out_.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
        out_.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        out_.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        out_.push_back(static_cast<uint8_t>(v & 0xFF));
    }

    void writeI32BE(int32_t v) { writeU32BE(static_cast<uint32_t>(v)); }

    void writeU64BE(uint64_t v) {
        out_.push_back(static_cast<uint8_t>((v >> 56) & 0xFF));
        out_.push_back(static_cast<uint8_t>((v >> 48) & 0xFF));
        out_.push_back(static_cast<uint8_t>((v >> 40) & 0xFF));
        out_.push_back(static_cast<uint8_t>((v >> 32) & 0xFF));
        out_.push_back(static_cast<uint8_t>((v >> 24) & 0xFF));
        out_.push_back(static_cast<uint8_t>((v >> 16) & 0xFF));
        out_.push_back(static_cast<uint8_t>((v >> 8) & 0xFF));
        out_.push_back(static_cast<uint8_t>(v & 0xFF));
    }

    void writeI64BE(int64_t v) { writeU64BE(static_cast<uint64_t>(v)); }

    void writeFloatBE(float v) {
        uint32_t u = 0;
        std::memcpy(&u, &v, sizeof(float));
        writeU32BE(u);
    }

    void writeDoubleBE(double v) {
        uint64_t u = 0;
        std::memcpy(&u, &v, sizeof(double));
        writeU64BE(u);
    }

    bool writeString(const std::string& s, std::string& err) {
        if (s.size() > std::numeric_limits<uint16_t>::max()) {
            err = "NBT string exceeds 65535 bytes";
            return false;
        }
        writeU16BE(static_cast<uint16_t>(s.size()));
        if (!s.empty()) {
            const auto* p = reinterpret_cast<const uint8_t*>(s.data());
            out_.insert(out_.end(), p, p + s.size());
        }
        return true;
    }

    void writeBytes(const void* src, size_t n) {
        if (n > 0) {
            const auto* p = reinterpret_cast<const uint8_t*>(src);
            out_.insert(out_.end(), p, p + n);
        }
    }

private:
    std::vector<uint8_t>& out_;
};

bool readPayload(ByteReader& r, TagType type, NbtPtr& out, int depth, std::string& err) {
    if (depth > kMaxRecursionDepth) {
        err = "NBT nesting depth exceeded";
        return false;
    }

    auto tag = std::make_shared<NbtTag>();
    tag->type = type;

    switch (type) {
        case TagType::End:
            break;
        case TagType::Byte:
            if (!r.readI8(tag->vByte)) { err = "Unexpected EOF in TAG_Byte"; return false; }
            break;
        case TagType::Short:
            if (!r.readI16BE(tag->vShort)) { err = "Unexpected EOF in TAG_Short"; return false; }
            break;
        case TagType::Int:
            if (!r.readI32BE(tag->vInt)) { err = "Unexpected EOF in TAG_Int"; return false; }
            break;
        case TagType::Long:
            if (!r.readI64BE(tag->vLong)) { err = "Unexpected EOF in TAG_Long"; return false; }
            break;
        case TagType::Float:
            if (!r.readFloatBE(tag->vFloat)) { err = "Unexpected EOF in TAG_Float"; return false; }
            break;
        case TagType::Double:
            if (!r.readDoubleBE(tag->vDouble)) { err = "Unexpected EOF in TAG_Double"; return false; }
            break;
        case TagType::ByteArray: {
            int32_t len = 0;
            if (!r.readI32BE(len) || len < 0 || !r.canRead(static_cast<size_t>(len))) {
                err = "Invalid TAG_Byte_Array length";
                return false;
            }
            tag->vByteArray.resize(static_cast<size_t>(len));
            if (len > 0 && !r.readBytes(tag->vByteArray.data(), static_cast<size_t>(len))) {
                err = "Unexpected EOF in TAG_Byte_Array";
                return false;
            }
            break;
        }
        case TagType::String:
            if (!r.readString(tag->vString)) { err = "Unexpected EOF in TAG_String"; return false; }
            break;
        case TagType::List: {
            uint8_t elemTypeByte = 0;
            int32_t len = 0;
            if (!r.readU8(elemTypeByte) || !r.readI32BE(len)) {
                err = "Unexpected EOF in TAG_List header";
                return false;
            }
            if (elemTypeByte > static_cast<uint8_t>(TagType::LongArray)) {
                err = "Unknown TAG_List element type " + std::to_string(elemTypeByte);
                return false;
            }
            tag->listType = static_cast<TagType>(elemTypeByte);
            if (len > 0) {
                if (tag->listType == TagType::End) {
                    err = "Non-empty TAG_List with TAG_End element type";
                    return false;
                }
                if (static_cast<size_t>(len) > 64u * 1024u * 1024u) {
                    err = "Unreasonable TAG_List length";
                    return false;
                }
                tag->vList.reserve(static_cast<size_t>(len));
                for (int32_t i = 0; i < len; ++i) {
                    NbtPtr elem;
                    if (!readPayload(r, tag->listType, elem, depth + 1, err)) {
                        return false;
                    }
                    tag->vList.push_back(std::move(elem));
                }
            }
            break;
        }
        case TagType::Compound: {
            while (true) {
                uint8_t childTypeByte = 0;
                if (!r.readU8(childTypeByte)) {
                    err = "Unexpected EOF in TAG_Compound";
                    return false;
                }
                if (childTypeByte == static_cast<uint8_t>(TagType::End)) {
                    break;
                }
                if (childTypeByte > static_cast<uint8_t>(TagType::LongArray)) {
                    err = "Unknown tag type " + std::to_string(childTypeByte) + " in TAG_Compound";
                    return false;
                }
                std::string key;
                if (!r.readString(key)) {
                    err = "Unexpected EOF reading TAG_Compound key";
                    return false;
                }
                NbtPtr child;
                if (!readPayload(r, static_cast<TagType>(childTypeByte), child, depth + 1, err)) {
                    return false;
                }
                tag->vCompound.push_back({std::move(key), std::move(child)});
            }
            break;
        }
        case TagType::IntArray: {
            int32_t len = 0;
            if (!r.readI32BE(len) || len < 0 || !r.canRead(static_cast<size_t>(len) * 4u)) {
                err = "Invalid TAG_Int_Array length";
                return false;
            }
            tag->vIntArray.resize(static_cast<size_t>(len));
            for (int32_t i = 0; i < len; ++i) {
                if (!r.readI32BE(tag->vIntArray[static_cast<size_t>(i)])) {
                    err = "Unexpected EOF in TAG_Int_Array";
                    return false;
                }
            }
            break;
        }
        case TagType::LongArray: {
            int32_t len = 0;
            if (!r.readI32BE(len) || len < 0 || !r.canRead(static_cast<size_t>(len) * 8u)) {
                err = "Invalid TAG_Long_Array length";
                return false;
            }
            tag->vLongArray.resize(static_cast<size_t>(len));
            for (int32_t i = 0; i < len; ++i) {
                if (!r.readI64BE(tag->vLongArray[static_cast<size_t>(i)])) {
                    err = "Unexpected EOF in TAG_Long_Array";
                    return false;
                }
            }
            break;
        }
        default:
            err = "Unsupported NBT tag type";
            return false;
    }

    out = std::move(tag);
    return true;
}

bool writePayload(ByteWriter& w, const NbtPtr& tag, int depth, std::string& err) {
    if (!tag) {
        err = "Null NBT tag";
        return false;
    }
    if (depth > kMaxRecursionDepth) {
        err = "NBT nesting depth exceeded on write";
        return false;
    }

    switch (tag->type) {
        case TagType::End:
            break;
        case TagType::Byte:
            w.writeI8(tag->vByte);
            break;
        case TagType::Short:
            w.writeI16BE(tag->vShort);
            break;
        case TagType::Int:
            w.writeI32BE(tag->vInt);
            break;
        case TagType::Long:
            w.writeI64BE(tag->vLong);
            break;
        case TagType::Float:
            w.writeFloatBE(tag->vFloat);
            break;
        case TagType::Double:
            w.writeDoubleBE(tag->vDouble);
            break;
        case TagType::ByteArray:
            if (tag->vByteArray.size() > static_cast<size_t>(std::numeric_limits<int32_t>::max())) {
                err = "ByteArray too large";
                return false;
            }
            w.writeI32BE(static_cast<int32_t>(tag->vByteArray.size()));
            if (!tag->vByteArray.empty()) {
                w.writeBytes(tag->vByteArray.data(), tag->vByteArray.size());
            }
            break;
        case TagType::String:
            if (!w.writeString(tag->vString, err)) return false;
            break;
        case TagType::List: {
            if (tag->vList.size() > static_cast<size_t>(std::numeric_limits<int32_t>::max())) {
                err = "List too large";
                return false;
            }
            TagType elemType = tag->listType;
            if (!tag->vList.empty() && elemType == TagType::End && tag->vList[0]) {
                elemType = tag->vList[0]->type;
            }
            w.writeU8(static_cast<uint8_t>(elemType));
            w.writeI32BE(static_cast<int32_t>(tag->vList.size()));
            for (const auto& elem : tag->vList) {
                if (!elem || elem->type != elemType) {
                    err = "Mismatched element type inside TAG_List";
                    return false;
                }
                if (!writePayload(w, elem, depth + 1, err)) return false;
            }
            break;
        }
        case TagType::Compound:
            for (const auto& entry : tag->vCompound) {
                if (!entry.value || entry.value->type == TagType::End) {
                    continue;
                }
                w.writeU8(static_cast<uint8_t>(entry.value->type));
                if (!w.writeString(entry.key, err)) return false;
                if (!writePayload(w, entry.value, depth + 1, err)) return false;
            }
            w.writeU8(static_cast<uint8_t>(TagType::End));
            break;
        case TagType::IntArray:
            if (tag->vIntArray.size() > static_cast<size_t>(std::numeric_limits<int32_t>::max())) {
                err = "IntArray too large";
                return false;
            }
            w.writeI32BE(static_cast<int32_t>(tag->vIntArray.size()));
            for (int32_t v : tag->vIntArray) {
                w.writeI32BE(v);
            }
            break;
        case TagType::LongArray:
            if (tag->vLongArray.size() > static_cast<size_t>(std::numeric_limits<int32_t>::max())) {
                err = "LongArray too large";
                return false;
            }
            w.writeI32BE(static_cast<int32_t>(tag->vLongArray.size()));
            for (int64_t v : tag->vLongArray) {
                w.writeI64BE(v);
            }
            break;
        default:
            err = "Unsupported NBT tag type on write";
            return false;
    }

    return true;
}

bool atomicReplace(const std::filesystem::path& tmpPath,
                   const std::filesystem::path& dstPath,
                   std::string& err) {
#ifdef _WIN32
    if (!MoveFileExW(tmpPath.c_str(), dstPath.c_str(),
                     MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD code = GetLastError();
        err = "Failed to replace file (Win32 error " + std::to_string(code) + ")";
        std::error_code ec;
        std::filesystem::remove(tmpPath, ec);
        return false;
    }
    return true;
#else
    std::error_code ec;
    std::filesystem::rename(tmpPath, dstPath, ec);
    if (ec) {
        err = "Failed to replace file: " + ec.message();
        std::filesystem::remove(tmpPath, ec);
        return false;
    }
    return true;
#endif
}

} // namespace

const char* tagTypeName(TagType t) {
    switch (t) {
        case TagType::End:       return "End";
        case TagType::Byte:      return "Byte";
        case TagType::Short:     return "Short";
        case TagType::Int:       return "Int";
        case TagType::Long:      return "Long";
        case TagType::Float:     return "Float";
        case TagType::Double:    return "Double";
        case TagType::ByteArray: return "Byte[]";
        case TagType::String:    return "String";
        case TagType::List:      return "List";
        case TagType::Compound:  return "Compound";
        case TagType::IntArray:  return "Int[]";
        case TagType::LongArray: return "Long[]";
    }
    return "Unknown";
}

NbtPtr NbtTag::makeByte(int8_t v) { auto t = std::make_shared<NbtTag>(); t->type = TagType::Byte; t->vByte = v; return t; }
NbtPtr NbtTag::makeShort(int16_t v) { auto t = std::make_shared<NbtTag>(); t->type = TagType::Short; t->vShort = v; return t; }
NbtPtr NbtTag::makeInt(int32_t v) { auto t = std::make_shared<NbtTag>(); t->type = TagType::Int; t->vInt = v; return t; }
NbtPtr NbtTag::makeLong(int64_t v) { auto t = std::make_shared<NbtTag>(); t->type = TagType::Long; t->vLong = v; return t; }
NbtPtr NbtTag::makeFloat(float v) { auto t = std::make_shared<NbtTag>(); t->type = TagType::Float; t->vFloat = v; return t; }
NbtPtr NbtTag::makeDouble(double v) { auto t = std::make_shared<NbtTag>(); t->type = TagType::Double; t->vDouble = v; return t; }
NbtPtr NbtTag::makeByteArray(std::vector<int8_t> v) { auto t = std::make_shared<NbtTag>(); t->type = TagType::ByteArray; t->vByteArray = std::move(v); return t; }
NbtPtr NbtTag::makeString(std::string v) { auto t = std::make_shared<NbtTag>(); t->type = TagType::String; t->vString = std::move(v); return t; }
NbtPtr NbtTag::makeList(TagType elemType) { auto t = std::make_shared<NbtTag>(); t->type = TagType::List; t->listType = elemType; return t; }
NbtPtr NbtTag::makeCompound() { auto t = std::make_shared<NbtTag>(); t->type = TagType::Compound; return t; }
NbtPtr NbtTag::makeIntArray(std::vector<int32_t> v) { auto t = std::make_shared<NbtTag>(); t->type = TagType::IntArray; t->vIntArray = std::move(v); return t; }
NbtPtr NbtTag::makeLongArray(std::vector<int64_t> v) { auto t = std::make_shared<NbtTag>(); t->type = TagType::LongArray; t->vLongArray = std::move(v); return t; }

NbtPtr NbtTag::find(const std::string& key) const {
    if (type != TagType::Compound) return nullptr;
    for (const auto& entry : vCompound) {
        if (entry.key == key) return entry.value;
    }
    return nullptr;
}

NbtTag* NbtTag::findRaw(const std::string& key) const {
    auto p = find(key);
    return p ? p.get() : nullptr;
}

void NbtTag::set(const std::string& key, NbtPtr val) {
    if (type != TagType::Compound) return;
    for (auto& entry : vCompound) {
        if (entry.key == key) {
            entry.value = std::move(val);
            return;
        }
    }
    vCompound.push_back({key, std::move(val)});
}

bool NbtTag::remove(const std::string& key) {
    if (type != TagType::Compound) return false;
    auto it = std::remove_if(vCompound.begin(), vCompound.end(),
                             [&](const CompoundEntry& e) { return e.key == key; });
    if (it == vCompound.end()) return false;
    vCompound.erase(it, vCompound.end());
    return true;
}

std::string NbtTag::getString(const std::string& key, const std::string& fallback) const {
    auto p = find(key);
    return (p && p->type == TagType::String) ? p->vString : fallback;
}

int8_t NbtTag::getByte(const std::string& key, int8_t fallback) const {
    auto p = find(key);
    return (p && p->type == TagType::Byte) ? p->vByte : fallback;
}

int16_t NbtTag::getShort(const std::string& key, int16_t fallback) const {
    auto p = find(key);
    return (p && p->type == TagType::Short) ? p->vShort : fallback;
}

int32_t NbtTag::getInt(const std::string& key, int32_t fallback) const {
    auto p = find(key);
    return (p && p->type == TagType::Int) ? p->vInt : fallback;
}

int64_t NbtTag::getLong(const std::string& key, int64_t fallback) const {
    auto p = find(key);
    return (p && p->type == TagType::Long) ? p->vLong : fallback;
}

float NbtTag::getFloat(const std::string& key, float fallback) const {
    auto p = find(key);
    return (p && p->type == TagType::Float) ? p->vFloat : fallback;
}

double NbtTag::getDouble(const std::string& key, double fallback) const {
    auto p = find(key);
    return (p && p->type == TagType::Double) ? p->vDouble : fallback;
}

bool NbtTag::getInteger(const std::string& key, int64_t& out) const {
    auto p = find(key);
    if (!p) return false;
    switch (p->type) {
        case TagType::Byte:  out = p->vByte;  return true;
        case TagType::Short: out = p->vShort; return true;
        case TagType::Int:   out = p->vInt;   return true;
        case TagType::Long:  out = p->vLong;  return true;
        default: return false;
    }
}

std::string NbtTag::formatSummary() const {
    std::ostringstream oss;
    switch (type) {
        case TagType::End:       return "(end)";
        case TagType::Byte:      return std::to_string(static_cast<int>(vByte)) + "b";
        case TagType::Short:     return std::to_string(vShort) + "s";
        case TagType::Int:       return std::to_string(vInt);
        case TagType::Long:      return std::to_string(vLong) + "L";
        case TagType::Float:
            oss << std::setprecision(7) << vFloat << "f";
            return oss.str();
        case TagType::Double:
            oss << std::setprecision(12) << vDouble << "d";
            return oss.str();
        case TagType::String:    return "\"" + vString + "\"";
        case TagType::ByteArray: return "[" + std::to_string(vByteArray.size()) + " bytes]";
        case TagType::IntArray:  return "[" + std::to_string(vIntArray.size()) + " ints]";
        case TagType::LongArray: return "[" + std::to_string(vLongArray.size()) + " longs]";
        case TagType::List:
            return std::to_string(vList.size()) + " " + tagTypeName(listType) + (vList.size() == 1 ? " item" : " items");
        case TagType::Compound:
            return std::to_string(vCompound.size()) + (vCompound.size() == 1 ? " entry" : " entries");
    }
    return "";
}

std::string NbtTag::formatEditableValue() const {
    std::ostringstream oss;
    switch (type) {
        case TagType::Byte:   return std::to_string(static_cast<int>(vByte));
        case TagType::Short:  return std::to_string(vShort);
        case TagType::Int:    return std::to_string(vInt);
        case TagType::Long:   return std::to_string(vLong);
        case TagType::Float:
            oss << std::setprecision(9) << vFloat;
            return oss.str();
        case TagType::Double:
            oss << std::setprecision(15) << vDouble;
            return oss.str();
        case TagType::String: return vString;
        default:              return formatSummary();
    }
}

bool NbtTag::isEditableScalar() const {
    switch (type) {
        case TagType::Byte:
        case TagType::Short:
        case TagType::Int:
        case TagType::Long:
        case TagType::Float:
        case TagType::Double:
        case TagType::String:
            return true;
        default:
            return false;
    }
}

bool NbtTag::setFromEditableString(const std::string& text, std::string& err) {
    try {
        switch (type) {
            case TagType::Byte: {
                long long v = std::stoll(text);
                if (v < -128 || v > 127) { err = "Byte must be between -128 and 127"; return false; }
                vByte = static_cast<int8_t>(v);
                return true;
            }
            case TagType::Short: {
                long long v = std::stoll(text);
                if (v < -32768 || v > 32767) { err = "Short must be between -32768 and 32767"; return false; }
                vShort = static_cast<int16_t>(v);
                return true;
            }
            case TagType::Int: {
                long long v = std::stoll(text);
                if (v < std::numeric_limits<int32_t>::min() || v > std::numeric_limits<int32_t>::max()) {
                    err = "Int out of 32-bit signed range";
                    return false;
                }
                vInt = static_cast<int32_t>(v);
                return true;
            }
            case TagType::Long: {
                vLong = static_cast<int64_t>(std::stoll(text));
                return true;
            }
            case TagType::Float: {
                vFloat = std::stof(text);
                return true;
            }
            case TagType::Double: {
                vDouble = std::stod(text);
                return true;
            }
            case TagType::String: {
                vString = text;
                return true;
            }
            default:
                err = "Only scalar tags can be edited inline";
                return false;
        }
    } catch (const std::exception& ex) {
        err = std::string("Invalid value: ") + ex.what();
        return false;
    }
}

NbtPtr cloneTag(const NbtPtr& tag) {
    if (!tag) return nullptr;
    auto copy = std::make_shared<NbtTag>();
    copy->type = tag->type;
    copy->vByte = tag->vByte;
    copy->vShort = tag->vShort;
    copy->vInt = tag->vInt;
    copy->vLong = tag->vLong;
    copy->vFloat = tag->vFloat;
    copy->vDouble = tag->vDouble;
    copy->vString = tag->vString;
    copy->vByteArray = tag->vByteArray;
    copy->vIntArray = tag->vIntArray;
    copy->vLongArray = tag->vLongArray;
    copy->listType = tag->listType;
    copy->vList.reserve(tag->vList.size());
    for (const auto& elem : tag->vList) {
        copy->vList.push_back(cloneTag(elem));
    }
    copy->vCompound.reserve(tag->vCompound.size());
    for (const auto& entry : tag->vCompound) {
        copy->vCompound.push_back({entry.key, cloneTag(entry.value)});
    }
    return copy;
}

bool tagsEqual(const NbtPtr& a, const NbtPtr& b) {
    if (a == b) return true;
    if (!a || !b) return false;
    if (a->type != b->type) return false;
    switch (a->type) {
        case TagType::End:       return true;
        case TagType::Byte:      return a->vByte == b->vByte;
        case TagType::Short:     return a->vShort == b->vShort;
        case TagType::Int:       return a->vInt == b->vInt;
        case TagType::Long:      return a->vLong == b->vLong;
        case TagType::Float:     return std::memcmp(&a->vFloat, &b->vFloat, sizeof(float)) == 0;
        case TagType::Double:    return std::memcmp(&a->vDouble, &b->vDouble, sizeof(double)) == 0;
        case TagType::ByteArray: return a->vByteArray == b->vByteArray;
        case TagType::String:    return a->vString == b->vString;
        case TagType::IntArray:  return a->vIntArray == b->vIntArray;
        case TagType::LongArray: return a->vLongArray == b->vLongArray;
        case TagType::List:
            if (a->listType != b->listType || a->vList.size() != b->vList.size()) return false;
            for (size_t i = 0; i < a->vList.size(); ++i) {
                if (!tagsEqual(a->vList[i], b->vList[i])) return false;
            }
            return true;
        case TagType::Compound:
            if (a->vCompound.size() != b->vCompound.size()) return false;
            for (const auto& entry : a->vCompound) {
                auto other = b->find(entry.key);
                if (!other || !tagsEqual(entry.value, other)) return false;
            }
            return true;
    }
    return false;
}

bool parseNbt(const uint8_t* data,
              size_t size,
              std::string& rootName,
              NbtPtr& rootTag,
              std::string& err) {
    ByteReader r(data, size);
    uint8_t rootTypeByte = 0;
    if (!r.readU8(rootTypeByte)) {
        err = "Empty NBT stream";
        return false;
    }
    if (rootTypeByte == static_cast<uint8_t>(TagType::End)) {
        rootName.clear();
        rootTag = std::make_shared<NbtTag>();
        rootTag->type = TagType::End;
        return true;
    }
    if (rootTypeByte > static_cast<uint8_t>(TagType::LongArray)) {
        err = "Invalid root NBT tag type " + std::to_string(rootTypeByte);
        return false;
    }
    if (!r.readString(rootName)) {
        err = "Unexpected EOF reading root NBT name";
        return false;
    }
    return readPayload(r, static_cast<TagType>(rootTypeByte), rootTag, 0, err);
}

bool writeNbt(const std::string& rootName,
              const NbtPtr& rootTag,
              std::vector<uint8_t>& out,
              std::string& err) {
    out.clear();
    if (!rootTag) {
        err = "Null root NBT tag";
        return false;
    }
    ByteWriter w(out);
    w.writeU8(static_cast<uint8_t>(rootTag->type));
    if (rootTag->type == TagType::End) {
        return true;
    }
    if (!w.writeString(rootName, err)) {
        return false;
    }
    return writePayload(w, rootTag, 0, err);
}

bool loadNbtFile(const std::filesystem::path& path,
                 std::string& rootName,
                 NbtPtr& rootTag,
                 CompressionFormat& detectedFmt,
                 std::string& err) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) {
        err = "Unable to open file for reading: " + path.u8string();
        return false;
    }
    auto endPos = ifs.tellg();
    if (endPos < 0) {
        err = "Failed to determine file size";
        return false;
    }
    size_t fileSize = static_cast<size_t>(endPos);
    ifs.seekg(0, std::ios::beg);

    std::vector<uint8_t> raw(fileSize);
    if (fileSize > 0 && !ifs.read(reinterpret_cast<char*>(raw.data()), static_cast<std::streamsize>(fileSize))) {
        err = "Failed to read file contents";
        return false;
    }

    detectedFmt = detectCompression(raw.data(), raw.size());
    std::vector<uint8_t> uncompressed;
    if (detectedFmt != CompressionFormat::None) {
        if (!decompressBytes(raw.data(), raw.size(), detectedFmt, uncompressed, err)) {
            return false;
        }
        return parseNbt(uncompressed.data(), uncompressed.size(), rootName, rootTag, err);
    }

    return parseNbt(raw.data(), raw.size(), rootName, rootTag, err);
}

bool saveNbtFile(const std::filesystem::path& path,
                 const std::string& rootName,
                 const NbtPtr& rootTag,
                 CompressionFormat fmt,
                 std::string& err) {
    std::vector<uint8_t> uncompressed;
    if (!writeNbt(rootName, rootTag, uncompressed, err)) {
        return false;
    }

    std::vector<uint8_t> outBytes;
    if (fmt == CompressionFormat::Auto) {
        fmt = CompressionFormat::Gzip;
    }
    if (fmt == CompressionFormat::None) {
        outBytes = std::move(uncompressed);
    } else {
        if (!compressBytes(uncompressed.data(), uncompressed.size(), fmt, outBytes, err)) {
            return false;
        }
    }

    std::filesystem::path tmpPath = path;
    tmpPath += ".ender.tmp";

    {
        std::ofstream ofs(tmpPath, std::ios::binary | std::ios::trunc);
        if (!ofs) {
            err = "Unable to open temporary file for writing";
            return false;
        }
        if (!outBytes.empty()) {
            ofs.write(reinterpret_cast<const char*>(outBytes.data()), static_cast<std::streamsize>(outBytes.size()));
        }
        ofs.flush();
        if (!ofs.good()) {
            err = "Failed writing NBT data to disk";
            return false;
        }
    }

    return atomicReplace(tmpPath, path, err);
}

} // namespace ender
