#include "core/tweaker.h"
#include "core/anvil.h"
#include "core/world.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <set>
#include <sstream>
#include <tuple>
#include <unordered_map>

namespace ender {

namespace fs = std::filesystem;

namespace {

std::string trimCopy(const std::string& s) {
    size_t start = 0;
    while (start < s.size() && std::isspace(static_cast<unsigned char>(s[start]))) ++start;
    size_t end = s.size();
    while (end > start && std::isspace(static_cast<unsigned char>(s[end - 1]))) --end;
    return s.substr(start, end - start);
}

std::string toLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool wildcardMatch(const std::string& pattern, const std::string& text) {
    size_t p = 0, t = 0;
    size_t starIdx = std::string::npos;
    size_t matchIdx = 0;
    while (t < text.size()) {
        if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t])) {
            ++p;
            ++t;
        } else if (p < pattern.size() && pattern[p] == '*') {
            starIdx = p++;
            matchIdx = t;
        } else if (starIdx != std::string::npos) {
            p = starIdx + 1;
            t = ++matchIdx;
        } else {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*') ++p;
    return p == pattern.size();
}

// Parse target block spec such as "minecraft:dirt" or "oak_stairs[facing=north,half=top]"
NbtPtr buildTargetPaletteEntry(const std::string& rawSpec) {
    std::string spec = trimCopy(rawSpec);
    std::string blockPart = spec;
    std::string propsPart;

    auto lb = spec.find('[');
    if (lb != std::string::npos && spec.back() == ']') {
        blockPart = spec.substr(0, lb);
        propsPart = spec.substr(lb + 1, spec.size() - lb - 2);
    }

    auto entry = NbtTag::makeCompound();
    entry->set("Name", NbtTag::makeString(normalizeMinecraftId(blockPart)));

    if (!propsPart.empty()) {
        auto props = NbtTag::makeCompound();
        std::istringstream iss(propsPart);
        std::string pairStr;
        while (std::getline(iss, pairStr, ',')) {
            auto eq = pairStr.find('=');
            if (eq == std::string::npos) continue;
            std::string k = trimCopy(pairStr.substr(0, eq));
            std::string v = trimCopy(pairStr.substr(eq + 1));
            if (!k.empty()) {
                props->set(k, NbtTag::makeString(v));
            }
        }
        if (!props->vCompound.empty()) {
            entry->set("Properties", std::move(props));
        }
    }

    return entry;
}

int bitsPerBlockForPalette(size_t paletteSize) {
    int bits = 4;
    while ((static_cast<size_t>(1) << bits) < paletteSize) {
        ++bits;
    }
    return bits;
}

size_t expectedLongCountPadded(int bits) {
    size_t entriesPerLong = 64u / static_cast<size_t>(bits);
    return (4096u + entriesPerLong - 1u) / entriesPerLong;
}

size_t expectedLongCountSpanning(int bits) {
    return (4096u * static_cast<size_t>(bits) + 63u) / 64u;
}

void unpackBlockStates(const std::vector<int64_t>& data,
                       int bits,
                       bool padded,
                       std::array<uint16_t, 4096>& outBlocks) {
    const uint64_t mask = (static_cast<uint64_t>(1) << bits) - 1u;
    if (padded) {
        const size_t entriesPerLong = 64u / static_cast<size_t>(bits);
        for (size_t i = 0; i < 4096; ++i) {
            size_t longIdx = i / entriesPerLong;
            size_t bitOff  = (i % entriesPerLong) * static_cast<size_t>(bits);
            uint64_t word  = static_cast<uint64_t>(data[longIdx]);
            outBlocks[i]   = static_cast<uint16_t>((word >> bitOff) & mask);
        }
    } else {
        for (size_t i = 0; i < 4096; ++i) {
            size_t bitPos  = i * static_cast<size_t>(bits);
            size_t longIdx = bitPos / 64u;
            size_t bitOff  = bitPos % 64u;
            uint64_t word  = static_cast<uint64_t>(data[longIdx]);
            uint64_t val   = (word >> bitOff);
            if (bitOff + static_cast<size_t>(bits) > 64u) {
                uint64_t nextWord = static_cast<uint64_t>(data[longIdx + 1]);
                val |= (nextWord << (64u - bitOff));
            }
            outBlocks[i] = static_cast<uint16_t>(val & mask);
        }
    }
}

void packBlockStates(const std::array<uint16_t, 4096>& blocks,
                     int bits,
                     bool padded,
                     std::vector<int64_t>& outData) {
    const uint64_t mask = (static_cast<uint64_t>(1) << bits) - 1u;
    if (padded) {
        const size_t entriesPerLong = 64u / static_cast<size_t>(bits);
        const size_t longCount      = expectedLongCountPadded(bits);
        outData.assign(longCount, 0);
        for (size_t i = 0; i < 4096; ++i) {
            size_t longIdx = i / entriesPerLong;
            size_t bitOff  = (i % entriesPerLong) * static_cast<size_t>(bits);
            uint64_t word  = static_cast<uint64_t>(outData[longIdx]);
            word |= (static_cast<uint64_t>(blocks[i]) & mask) << bitOff;
            outData[longIdx] = static_cast<int64_t>(word);
        }
    } else {
        const size_t longCount = expectedLongCountSpanning(bits);
        outData.assign(longCount, 0);
        for (size_t i = 0; i < 4096; ++i) {
            size_t bitPos  = i * static_cast<size_t>(bits);
            size_t longIdx = bitPos / 64u;
            size_t bitOff  = bitPos % 64u;
            uint64_t val   = static_cast<uint64_t>(blocks[i]) & mask;
            uint64_t w0    = static_cast<uint64_t>(outData[longIdx]);
            w0 |= (val << bitOff);
            outData[longIdx] = static_cast<int64_t>(w0);
            if (bitOff + static_cast<size_t>(bits) > 64u) {
                uint64_t w1 = static_cast<uint64_t>(outData[longIdx + 1]);
                w1 |= (val >> (64u - bitOff));
                outData[longIdx + 1] = static_cast<int64_t>(w1);
            }
        }
    }
}

// Legacy pre-1.13 numeric block ID lookup for common Minecraft blocks
const std::unordered_map<std::string, uint16_t>& legacyBlockIdMap() {
    static const std::unordered_map<std::string, uint16_t> kMap = {
        {"minecraft:air", 0},
        {"minecraft:stone", 1},
        {"minecraft:grass_block", 2},
        {"minecraft:dirt", 3},
        {"minecraft:cobblestone", 4},
        {"minecraft:oak_planks", 5},
        {"minecraft:bedrock", 7},
        {"minecraft:water", 9},
        {"minecraft:lava", 11},
        {"minecraft:sand", 12},
        {"minecraft:gravel", 13},
        {"minecraft:gold_ore", 14},
        {"minecraft:iron_ore", 15},
        {"minecraft:coal_ore", 16},
        {"minecraft:lapis_ore", 21},
        {"minecraft:lapis_block", 22},
        {"minecraft:sandstone", 24},
        {"minecraft:gold_block", 41},
        {"minecraft:iron_block", 42},
        {"minecraft:tnt", 46},
        {"minecraft:obsidian", 49},
        {"minecraft:diamond_ore", 56},
        {"minecraft:diamond_block", 57},
        {"minecraft:redstone_ore", 73},
        {"minecraft:netherrack", 87},
        {"minecraft:soul_sand", 88},
        {"minecraft:glowstone", 89},
        {"minecraft:end_stone", 121},
        {"minecraft:emerald_ore", 129},
        {"minecraft:emerald_block", 133},
        {"minecraft:redstone_block", 152},
        {"minecraft:nether_quartz_ore", 153},
        {"minecraft:coal_block", 173},
    };
    return kMap;
}

uint8_t getNibble(const std::vector<int8_t>& arr, size_t index) {
    size_t byteIdx = index >> 1;
    if (byteIdx >= arr.size()) return 0;
    uint8_t b = static_cast<uint8_t>(arr[byteIdx]);
    return (index & 1) ? ((b >> 4) & 0x0F) : (b & 0x0F);
}

void setNibble(std::vector<int8_t>& arr, size_t index, uint8_t value) {
    size_t byteIdx = index >> 1;
    if (byteIdx >= arr.size()) return;
    uint8_t b = static_cast<uint8_t>(arr[byteIdx]);
    if (index & 1) {
        b = static_cast<uint8_t>((b & 0x0F) | ((value & 0x0F) << 4));
    } else {
        b = static_cast<uint8_t>((b & 0xF0) | (value & 0x0F));
    }
    arr[byteIdx] = static_cast<int8_t>(b);
}

// Forward declaration for mutually recursive item/container walkers
void walkContainerFields(const NbtPtr& containerCompound,
                         const std::vector<std::string>& findPatterns,
                         const std::string& targetItemId,
                         bool dryRun,
                         uint64_t& stacksReplaced,
                         uint64_t& totalItems,
                         int depth);

void processItemStack(const NbtPtr& itemStack,
                      const std::vector<std::string>& findPatterns,
                      const std::string& targetItemId,
                      bool dryRun,
                      uint64_t& stacksReplaced,
                      uint64_t& totalItems,
                      int depth) {
    if (!itemStack || itemStack->type != TagType::Compound || depth > 64) {
        return;
    }

    auto idTag = itemStack->find("id");
    if (idTag && idTag->type == TagType::String && !idTag->vString.empty()) {
        if (matchesAnyPattern(idTag->vString, findPatterns)) {
            int64_t count = 1;
            if (!itemStack->getInteger("count", count)) {
                if (!itemStack->getInteger("Count", count)) {
                    count = 1;
                }
            }
            if (count <= 0) count = 1;
            ++stacksReplaced;
            totalItems += static_cast<uint64_t>(count);
            if (!dryRun) {
                idTag->vString = targetItemId;
            }
        }
    }

    // Recurse into nested item containers inside ItemStack (Shulker Boxes, Bundles, etc.)
    // 1.20.5+ Data Components: components."minecraft:container" and components."minecraft:bundle_contents"
    if (auto comps = itemStack->find("components"); comps && comps->type == TagType::Compound) {
        if (auto mcContainer = comps->find("minecraft:container"); mcContainer && mcContainer->type == TagType::List) {
            for (const auto& slotEntry : mcContainer->vList) {
                if (slotEntry && slotEntry->type == TagType::Compound) {
                    if (auto innerItem = slotEntry->find("item")) {
                        processItemStack(innerItem, findPatterns, targetItemId, dryRun,
                                         stacksReplaced, totalItems, depth + 1);
                    }
                }
            }
        }
        if (auto bundle = comps->find("minecraft:bundle_contents"); bundle && bundle->type == TagType::List) {
            for (const auto& innerItem : bundle->vList) {
                processItemStack(innerItem, findPatterns, targetItemId, dryRun,
                                 stacksReplaced, totalItems, depth + 1);
            }
        }
        if (auto charged = comps->find("minecraft:charged_projectiles"); charged && charged->type == TagType::List) {
            for (const auto& innerItem : charged->vList) {
                processItemStack(innerItem, findPatterns, targetItemId, dryRun,
                                 stacksReplaced, totalItems, depth + 1);
            }
        }
    }

    // Pre-1.20.5 NBT tag: tag.BlockEntityTag (shulker boxes) and tag.Items (bundles)
    if (auto tag = itemStack->find("tag"); tag && tag->type == TagType::Compound) {
        if (auto bet = tag->find("BlockEntityTag"); bet && bet->type == TagType::Compound) {
            walkContainerFields(bet, findPatterns, targetItemId, dryRun,
                                stacksReplaced, totalItems, depth + 1);
        }
        if (auto bundleItems = tag->find("Items"); bundleItems && bundleItems->type == TagType::List) {
            for (const auto& innerItem : bundleItems->vList) {
                processItemStack(innerItem, findPatterns, targetItemId, dryRun,
                                 stacksReplaced, totalItems, depth + 1);
            }
        }
    }
}

void walkContainerFields(const NbtPtr& containerCompound,
                         const std::vector<std::string>& findPatterns,
                         const std::string& targetItemId,
                         bool dryRun,
                         uint64_t& stacksReplaced,
                         uint64_t& totalItems,
                         int depth) {
    if (!containerCompound || containerCompound->type != TagType::Compound || depth > 64) {
        return;
    }

    static const std::array<const char*, 5> kItemListKeys = {
        "Items", "Inventory", "EnderItems", "ArmorItems", "HandItems"
    };
    for (const char* key : kItemListKeys) {
        if (auto list = containerCompound->find(key); list && list->type == TagType::List) {
            for (const auto& elem : list->vList) {
                processItemStack(elem, findPatterns, targetItemId, dryRun,
                                 stacksReplaced, totalItems, depth + 1);
            }
        }
    }

    static const std::array<const char*, 8> kSingleItemKeys = {
        "Item", "item", "SelectedItem", "RecordItem", "Book",
        "SaddleItem", "ArmorItem", "body_armor_item"
    };
    for (const char* key : kSingleItemKeys) {
        if (auto elem = containerCompound->find(key); elem && elem->type == TagType::Compound) {
            processItemStack(elem, findPatterns, targetItemId, dryRun,
                             stacksReplaced, totalItems, depth + 1);
        }
    }

    // 1.21.5+ equipment compound {mainhand, offhand, head, chest, legs, feet, body, saddle}
    if (auto equip = containerCompound->find("equipment"); equip && equip->type == TagType::Compound) {
        for (const auto& entry : equip->vCompound) {
            if (entry.value && entry.value->type == TagType::Compound) {
                processItemStack(entry.value, findPatterns, targetItemId, dryRun,
                                 stacksReplaced, totalItems, depth + 1);
            }
        }
    }

    // Recurse into Passengers (e.g., entity riding vehicle) and RootVehicle.Entity (player riding horse/boat)
    if (auto passengers = containerCompound->find("Passengers"); passengers && passengers->type == TagType::List) {
        for (const auto& p : passengers->vList) {
            walkContainerFields(p, findPatterns, targetItemId, dryRun,
                                stacksReplaced, totalItems, depth + 1);
        }
    }
    if (auto rootVeh = containerCompound->find("RootVehicle"); rootVeh && rootVeh->type == TagType::Compound) {
        if (auto ent = rootVeh->find("Entity"); ent && ent->type == TagType::Compound) {
            walkContainerFields(ent, findPatterns, targetItemId, dryRun,
                                stacksReplaced, totalItems, depth + 1);
        }
    }
}

struct WorkFile {
    fs::path path;
    std::string label;
    bool isEntityRegion = false;
};

void collectMcaFiles(const fs::path& dir,
                     const std::string& labelPrefix,
                     bool isEntityRegion,
                     std::vector<WorkFile>& out) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return;
    std::vector<fs::path> paths;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (!entry.is_regular_file(ec)) continue;
        std::string ext = toLowerCopy(entry.path().extension().u8string());
        if (ext == ".mca") {
            paths.push_back(entry.path());
        }
    }
    std::sort(paths.begin(), paths.end());
    for (const auto& p : paths) {
        out.push_back({p, labelPrefix + "/" + p.filename().u8string(), isEntityRegion});
    }
}

} // namespace

const std::vector<TweakPreset>& getBuiltInPresets() {
    static const std::vector<TweakPreset> kPresets = {
        {
            "Diamonds -> Dirt (Ores, Blocks & Items)",
            true,
            "minecraft:diamond_ore, minecraft:deepslate_diamond_ore, minecraft:diamond_block",
            "minecraft:dirt",
            true,
            "minecraft:diamond",
            "minecraft:dirt"
        },
        {
            "Diamond Ores & Blocks -> Dirt (Blocks Only)",
            true,
            "minecraft:diamond_ore, minecraft:deepslate_diamond_ore, minecraft:diamond_block",
            "minecraft:dirt",
            false,
            "",
            ""
        },
        {
            "Diamond Items -> Dirt (Chests, Entities & Players)",
            false,
            "",
            "",
            true,
            "minecraft:diamond",
            "minecraft:dirt"
        },
        {
            "All Ores -> Stone (Overworld + Deepslate)",
            true,
            "minecraft:*_ore",
            "minecraft:stone",
            false,
            "",
            ""
        },
        {
            "Lava -> Water (Loaded Chunks)",
            true,
            "minecraft:lava",
            "minecraft:water",
            false,
            "",
            ""
        },
        {
            "Drain Water -> Air (Loaded Chunks)",
            true,
            "minecraft:water",
            "minecraft:air",
            false,
            "",
            ""
        },
        {
            "Bedrock -> Deepslate (Loaded Chunks)",
            true,
            "minecraft:bedrock",
            "minecraft:deepslate",
            false,
            "",
            ""
        },
        {
            "Ancient Debris -> Netherrack",
            true,
            "minecraft:ancient_debris",
            "minecraft:netherrack",
            true,
            "minecraft:ancient_debris, minecraft:netherite_scrap",
            "minecraft:netherrack"
        }
    };
    return kPresets;
}

std::string normalizeMinecraftId(const std::string& raw) {
    std::string s = toLowerCopy(trimCopy(raw));
    if (s.empty()) return "";
    if (s.find(':') == std::string::npos) {
        return "minecraft:" + s;
    }
    return s;
}

std::vector<std::string> parseIdPatterns(const std::string& raw) {
    std::vector<std::string> patterns;
    std::string token;
    for (size_t i = 0; i <= raw.size(); ++i) {
        char c = (i < raw.size()) ? raw[i] : ',';
        if (c == ',' || c == ';' || c == '\n' || c == '\r') {
            std::string norm = normalizeMinecraftId(token);
            if (!norm.empty()) {
                patterns.push_back(std::move(norm));
            }
            token.clear();
        } else {
            token.push_back(c);
        }
    }
    return patterns;
}

bool matchesAnyPattern(const std::string& id, const std::vector<std::string>& patterns) {
    if (patterns.empty()) return false;
    std::string normId = normalizeMinecraftId(id);
    for (const auto& pat : patterns) {
        if (wildcardMatch(pat, normId)) {
            return true;
        }
    }
    return false;
}

uint64_t replaceBlocksInChunkNbt(const NbtPtr& chunkRoot,
                                 const std::vector<std::string>& findPatterns,
                                 const std::string& targetBlockSpec,
                                 bool removeStaleBlockEntities,
                                 bool dryRun,
                                 uint64_t& removedBlockEntitiesOut) {
    removedBlockEntitiesOut = 0;
    if (!chunkRoot || chunkRoot->type != TagType::Compound || findPatterns.empty()) {
        return 0;
    }

    int32_t dataVersion = chunkRoot->getInt("DataVersion", 0);
    NbtPtr sections;
    NbtPtr blockEntities;
    bool isModern118 = false;
    int32_t chunkX = 0;
    int32_t chunkZ = 0;

    if (auto modernSec = chunkRoot->find("sections"); modernSec && modernSec->type == TagType::List) {
        isModern118   = true;
        sections      = modernSec;
        blockEntities = chunkRoot->find("block_entities");
        chunkX        = chunkRoot->getInt("xPos", 0);
        chunkZ        = chunkRoot->getInt("zPos", 0);
    } else if (auto level = chunkRoot->find("Level"); level && level->type == TagType::Compound) {
        isModern118   = false;
        sections      = level->find("Sections");
        blockEntities = level->find("TileEntities");
        chunkX        = level->getInt("xPos", 0);
        chunkZ        = level->getInt("zPos", 0);
    } else {
        return 0;
    }

    if (!sections || sections->type != TagType::List || sections->vList.empty()) {
        return 0;
    }

    NbtPtr targetEntry = buildTargetPaletteEntry(targetBlockSpec);
    std::string targetName = targetEntry->getString("Name");
    bool trackPositions = removeStaleBlockEntities && !dryRun &&
                          blockEntities && blockEntities->type == TagType::List &&
                          !blockEntities->vList.empty();

    std::set<std::tuple<int32_t, int32_t, int32_t>> replacedCoords;
    std::set<int32_t> fullyReplacedSectionYs;
    uint64_t totalReplaced = 0;

    for (auto& sec : sections->vList) {
        if (!sec || sec->type != TagType::Compound) continue;

        int64_t secY64 = 0;
        sec->getInteger("Y", secY64);
        int32_t sectionY = static_cast<int32_t>(secY64);

        // Locate palette & data tags for 1.18+ or 1.13-1.17
        NbtPtr blockStatesHolder;
        NbtPtr palette;
        NbtPtr dataTag;
        const char* dataKeyName = isModern118 ? "data" : "BlockStates";

        if (isModern118) {
            blockStatesHolder = sec->find("block_states");
            if (blockStatesHolder && blockStatesHolder->type == TagType::Compound) {
                palette = blockStatesHolder->find("palette");
                dataTag = blockStatesHolder->find("data");
            }
        } else {
            blockStatesHolder = sec;
            palette = sec->find("Palette");
            dataTag = sec->find("BlockStates");
        }

        if (palette && palette->type == TagType::List && !palette->vList.empty()) {
            // Determine which palette entries match findPatterns
            std::vector<bool> matched(palette->vList.size(), false);
            bool anyMatch = false;
            for (size_t p = 0; p < palette->vList.size(); ++p) {
                const auto& entry = palette->vList[p];
                if (entry && entry->type == TagType::Compound) {
                    if (matchesAnyPattern(entry->getString("Name"), findPatterns)) {
                        matched[p] = true;
                        anyMatch = true;
                    }
                }
            }
            if (!anyMatch) continue;

            // Single-entry palette (uniform section of 4096 identical blocks)
            if (palette->vList.size() == 1) {
                totalReplaced += 4096;
                if (!dryRun) {
                    palette->vList[0] = cloneTag(targetEntry);
                    if (trackPositions) {
                        fullyReplacedSectionYs.insert(sectionY);
                    }
                }
                continue;
            }

            // Multi-entry palette requires LongArray data
            if (!dataTag || dataTag->type != TagType::LongArray || dataTag->vLongArray.empty()) {
                continue;
            }

            int oldBits = bitsPerBlockForPalette(palette->vList.size());
            bool padded = (dataVersion >= 2529) || isModern118;
            size_t expPadded   = expectedLongCountPadded(oldBits);
            size_t expSpanning = expectedLongCountSpanning(oldBits);

            if (padded && dataTag->vLongArray.size() != expPadded) {
                if (dataTag->vLongArray.size() == expSpanning) {
                    padded = false;
                } else {
                    continue; // Unexpected bit layout; skip safely
                }
            } else if (!padded && dataTag->vLongArray.size() != expSpanning) {
                if (dataTag->vLongArray.size() == expPadded) {
                    padded = true;
                } else {
                    continue;
                }
            }

            std::array<uint16_t, 4096> blocks{};
            unpackBlockStates(dataTag->vLongArray, oldBits, padded, blocks);

            uint64_t replacedHere = 0;
            for (size_t i = 0; i < 4096; ++i) {
                uint16_t idx = blocks[i];
                if (idx < matched.size() && matched[idx]) {
                    ++replacedHere;
                    if (trackPositions) {
                        int32_t bx = chunkX * 16 + static_cast<int32_t>(i & 15u);
                        int32_t bz = chunkZ * 16 + static_cast<int32_t>((i >> 4) & 15u);
                        int32_t by = sectionY * 16 + static_cast<int32_t>((i >> 8) & 15u);
                        replacedCoords.emplace(bx, by, bz);
                    }
                }
            }

            if (replacedHere == 0) continue;
            totalReplaced += replacedHere;

            if (!dryRun) {
                // Build deduplicated new palette + remap table
                std::vector<NbtPtr> newPalette;
                std::vector<uint16_t> oldToNew(palette->vList.size(), 0);

                for (size_t p = 0; p < palette->vList.size(); ++p) {
                    NbtPtr desired = matched[p] ? targetEntry : palette->vList[p];
                    size_t existingIdx = std::string::npos;
                    for (size_t q = 0; q < newPalette.size(); ++q) {
                        if (tagsEqual(newPalette[q], desired)) {
                            existingIdx = q;
                            break;
                        }
                    }
                    if (existingIdx != std::string::npos) {
                        oldToNew[p] = static_cast<uint16_t>(existingIdx);
                    } else {
                        oldToNew[p] = static_cast<uint16_t>(newPalette.size());
                        newPalette.push_back(cloneTag(desired));
                    }
                }

                for (size_t i = 0; i < 4096; ++i) {
                    uint16_t oldIdx = blocks[i];
                    if (oldIdx < oldToNew.size()) {
                        blocks[i] = oldToNew[oldIdx];
                    }
                }

                palette->vList = std::move(newPalette);

                if (isModern118 && palette->vList.size() == 1) {
                    // In 1.18+, single-entry palettes omit 'data'
                    blockStatesHolder->remove(dataKeyName);
                } else {
                    int newBits = bitsPerBlockForPalette(palette->vList.size());
                    packBlockStates(blocks, newBits, padded, dataTag->vLongArray);
                }
            }
        } else {
            // Legacy pre-1.13 section: Blocks (ByteArray[4096]), optional Add (ByteArray[2048]), Data (ByteArray[2048])
            auto legacyBlocks = sec->find("Blocks");
            if (!legacyBlocks || legacyBlocks->type != TagType::ByteArray || legacyBlocks->vByteArray.size() != 4096) {
                continue;
            }
            const auto& idMap = legacyBlockIdMap();
            auto tgtIt = idMap.find(targetName);
            if (tgtIt == idMap.end()) continue;
            uint16_t targetLegacyId = tgtIt->second;

            std::set<uint16_t> sourceLegacyIds;
            for (const auto& kv : idMap) {
                if (matchesAnyPattern(kv.first, findPatterns)) {
                    sourceLegacyIds.insert(kv.second);
                }
            }
            if (sourceLegacyIds.empty()) continue;

            auto legacyAdd  = sec->find("Add");
            auto legacyData = sec->find("Data");
            bool hasAdd  = (legacyAdd && legacyAdd->type == TagType::ByteArray && legacyAdd->vByteArray.size() == 2048);
            bool hasData = (legacyData && legacyData->type == TagType::ByteArray && legacyData->vByteArray.size() == 2048);

            for (size_t i = 0; i < 4096; ++i) {
                uint16_t id = static_cast<uint8_t>(legacyBlocks->vByteArray[i]);
                if (hasAdd) {
                    id |= static_cast<uint16_t>(getNibble(legacyAdd->vByteArray, i)) << 8;
                }
                if (sourceLegacyIds.count(id)) {
                    ++totalReplaced;
                    if (!dryRun) {
                        legacyBlocks->vByteArray[i] = static_cast<int8_t>(targetLegacyId & 0xFF);
                        if (hasAdd) {
                            setNibble(legacyAdd->vByteArray, i, static_cast<uint8_t>((targetLegacyId >> 8) & 0x0F));
                        }
                        if (hasData) {
                            setNibble(legacyData->vByteArray, i, 0);
                        }
                        if (trackPositions) {
                            int32_t bx = chunkX * 16 + static_cast<int32_t>(i & 15u);
                            int32_t bz = chunkZ * 16 + static_cast<int32_t>((i >> 4) & 15u);
                            int32_t by = sectionY * 16 + static_cast<int32_t>((i >> 8) & 15u);
                            replacedCoords.emplace(bx, by, bz);
                        }
                    }
                }
            }
        }
    }

    // Remove stale block entities whose block at (x, y, z) was replaced
    if (trackPositions && (!replacedCoords.empty() || !fullyReplacedSectionYs.empty())) {
        auto& list = blockEntities->vList;
        size_t before = list.size();
        list.erase(std::remove_if(list.begin(), list.end(), [&](const NbtPtr& be) {
            if (!be || be->type != TagType::Compound) return false;
            int32_t x = be->getInt("x", 0);
            int32_t y = be->getInt("y", 0);
            int32_t z = be->getInt("z", 0);
            int32_t secY = (y >= 0) ? (y / 16) : ((y - 15) / 16);
            if (fullyReplacedSectionYs.count(secY) > 0) return true;
            return replacedCoords.count(std::make_tuple(x, y, z)) > 0;
        }), list.end());
        removedBlockEntitiesOut = static_cast<uint64_t>(before - list.size());
    }

    return totalReplaced;
}

void replaceItemsInChunkNbt(const NbtPtr& chunkRoot,
                            const std::vector<std::string>& findPatterns,
                            const std::string& targetItemId,
                            bool includeContainers,
                            bool includeLegacyEntities,
                            bool dryRun,
                            uint64_t& stacksReplacedOut,
                            uint64_t& totalItemsOut) {
    stacksReplacedOut = 0;
    totalItemsOut     = 0;
    if (!chunkRoot || chunkRoot->type != TagType::Compound || findPatterns.empty()) {
        return;
    }

    std::string normTarget = normalizeMinecraftId(targetItemId);
    NbtPtr blockEntities;
    NbtPtr entities;

    if (auto modernBE = chunkRoot->find("block_entities"); modernBE && modernBE->type == TagType::List) {
        blockEntities = modernBE;
    } else if (auto level = chunkRoot->find("Level"); level && level->type == TagType::Compound) {
        blockEntities = level->find("TileEntities");
        entities      = level->find("Entities");
    }

    if (includeContainers && blockEntities && blockEntities->type == TagType::List) {
        for (const auto& be : blockEntities->vList) {
            walkContainerFields(be, findPatterns, normTarget, dryRun, stacksReplacedOut, totalItemsOut, 0);
        }
    }

    if (includeLegacyEntities && entities && entities->type == TagType::List) {
        for (const auto& ent : entities->vList) {
            walkContainerFields(ent, findPatterns, normTarget, dryRun, stacksReplacedOut, totalItemsOut, 0);
        }
    }
}

void replaceItemsInEntityChunkNbt(const NbtPtr& entityChunkRoot,
                                  const std::vector<std::string>& findPatterns,
                                  const std::string& targetItemId,
                                  bool dryRun,
                                  uint64_t& stacksReplacedOut,
                                  uint64_t& totalItemsOut) {
    stacksReplacedOut = 0;
    totalItemsOut     = 0;
    if (!entityChunkRoot || entityChunkRoot->type != TagType::Compound || findPatterns.empty()) {
        return;
    }
    std::string normTarget = normalizeMinecraftId(targetItemId);
    if (auto entities = entityChunkRoot->find("Entities"); entities && entities->type == TagType::List) {
        for (const auto& ent : entities->vList) {
            walkContainerFields(ent, findPatterns, normTarget, dryRun, stacksReplacedOut, totalItemsOut, 0);
        }
    }
}

void replaceItemsInPlayerNbt(const NbtPtr& playerCompound,
                             const std::vector<std::string>& findPatterns,
                             const std::string& targetItemId,
                             bool dryRun,
                             uint64_t& stacksReplacedOut,
                             uint64_t& totalItemsOut) {
    stacksReplacedOut = 0;
    totalItemsOut     = 0;
    if (!playerCompound || playerCompound->type != TagType::Compound || findPatterns.empty()) {
        return;
    }
    std::string normTarget = normalizeMinecraftId(targetItemId);
    walkContainerFields(playerCompound, findPatterns, normTarget, dryRun, stacksReplacedOut, totalItemsOut, 0);
}

TweakStats runWorldTweak(const TweakOptions& opts, const TweakCallbacks& cb) {
    TweakStats stats;
    stats.dryRun = opts.dryRun;

    auto log = [&](const std::string& msg) {
        if (cb.onLog) cb.onLog(msg);
    };
    auto progress = [&](int pct, const std::string& status) {
        if (cb.onProgress) cb.onProgress(std::clamp(pct, 0, 100), status);
    };
    auto isCancelled = [&]() -> bool {
        return cb.cancelFlag && cb.cancelFlag->load();
    };

    std::error_code ec;
    if (opts.worldDir.empty() || !fs::is_directory(opts.worldDir, ec)) {
        stats.errorMessage = "Selected world directory does not exist.";
        return stats;
    }

    auto blockPatterns = opts.replaceBlocks ? parseIdPatterns(opts.findBlocksRaw) : std::vector<std::string>{};
    auto itemPatterns  = opts.replaceItems  ? parseIdPatterns(opts.findItemsRaw)  : std::vector<std::string>{};
    std::string targetBlock = trimCopy(opts.replaceBlockWith);
    std::string targetItem  = normalizeMinecraftId(opts.replaceItemWith);

    if (opts.replaceBlocks && (blockPatterns.empty() || targetBlock.empty())) {
        stats.errorMessage = "Block replacement enabled, but Find Block ID(s) or Replace With is empty.";
        return stats;
    }
    if (opts.replaceItems && (itemPatterns.empty() || targetItem.empty())) {
        stats.errorMessage = "Item replacement enabled, but Find Item ID(s) or Replace With is empty.";
        return stats;
    }
    if (!opts.replaceBlocks && !opts.replaceItems) {
        stats.errorMessage = "Enable at least one of Block Replacement or Item Replacement.";
        return stats;
    }

    log(opts.dryRun ? "=== DRY RUN (Preview Only - No files will be modified) ==="
                    : "=== APPLYING NBT TWEAKS TO LOADED WORLD DATA ===");
    log("World: " + opts.worldDir.u8string());
    if (opts.replaceBlocks) {
        log("Blocks: [" + opts.findBlocksRaw + "] -> " + normalizeMinecraftId(targetBlock));
    }
    if (opts.replaceItems) {
        log("Items:  [" + opts.findItemsRaw + "] -> " + targetItem);
    }

    // Optional backup before any write
    if (!opts.dryRun && opts.createBackup) {
        progress(2, "Creating world backup...");
        std::string bErr;
        if (!backupWorld(opts.worldDir, stats.backupPath, bErr, cb.onLog)) {
            stats.errorMessage = "Backup failed: " + bErr;
            return stats;
        }
    }

    // Gather all loaded region files to process
    std::vector<WorkFile> workFiles;
    const bool needChunkRegions = opts.replaceBlocks || (opts.replaceItems && (opts.includeContainers || opts.includeEntities));
    const bool needEntityRegions = opts.replaceItems && opts.includeEntities;

    if (needChunkRegions) {
        if (opts.includeOverworld) collectMcaFiles(opts.worldDir / "region", "Overworld/region", false, workFiles);
        if (opts.includeNether)    collectMcaFiles(opts.worldDir / "DIM-1" / "region", "Nether/region", false, workFiles);
        if (opts.includeEnd)       collectMcaFiles(opts.worldDir / "DIM1" / "region", "End/region", false, workFiles);
    }
    if (needEntityRegions) {
        if (opts.includeOverworld) collectMcaFiles(opts.worldDir / "entities", "Overworld/entities", true, workFiles);
        if (opts.includeNether)    collectMcaFiles(opts.worldDir / "DIM-1" / "entities", "Nether/entities", true, workFiles);
        if (opts.includeEnd)       collectMcaFiles(opts.worldDir / "DIM1" / "entities", "End/entities", true, workFiles);
    }

    // Gather playerdata/*.dat files
    std::vector<fs::path> playerFiles;
    if (opts.replaceItems && opts.includePlayers) {
        fs::path pdDir = opts.worldDir / "playerdata";
        if (fs::is_directory(pdDir, ec)) {
            for (const auto& entry : fs::directory_iterator(pdDir, ec)) {
                if (entry.is_regular_file(ec) && toLowerCopy(entry.path().extension().u8string()) == ".dat") {
                    playerFiles.push_back(entry.path());
                }
            }
        }
    }

    const size_t totalSteps = std::max<size_t>(1, workFiles.size() + playerFiles.size() + 1);
    size_t completedSteps = 0;

    // 1. Process loaded .mca region files (blocks, containers, and loaded entities)
    for (const auto& wf : workFiles) {
        if (isCancelled()) {
            stats.cancelled = true;
            log("Operation cancelled by user.");
            return stats;
        }

        int pct = 5 + static_cast<int>((completedSteps * 85) / totalSteps);
        progress(pct, "Scanning " + wf.label + "...");

        RegionFile region;
        std::string rErr;
        if (!region.load(wf.path, rErr)) {
            log("Warning: failed to load " + wf.label + ": " + rErr);
            ++completedSteps;
            continue;
        }

        ++stats.regionsScanned;
        bool regionDirty = false;
        uint64_t regionBlocks = 0;
        uint64_t regionItems  = 0;

        for (size_t idx = 0; idx < kRegionChunkCount; ++idx) {
            if (isCancelled()) {
                stats.cancelled = true;
                log("Operation cancelled by user.");
                return stats;
            }
            if (!region.hasChunk(idx)) continue;

            if (!region.canDecodeChunk(idx)) {
                ++stats.chunksSkippedUnsupported;
                continue;
            }

            std::string rootName;
            NbtPtr chunkRoot;
            std::string cErr;
            if (!region.decodeChunk(idx, rootName, chunkRoot, cErr)) {
                ++stats.chunksSkippedUnsupported;
                continue;
            }

            ++stats.chunksScanned;
            bool chunkDirty = false;

            if (!wf.isEntityRegion) {
                if (opts.replaceBlocks) {
                    uint64_t removedBE = 0;
                    uint64_t replaced = replaceBlocksInChunkNbt(
                        chunkRoot, blockPatterns, targetBlock,
                        opts.removeStaleBlockEntities, opts.dryRun, removedBE);
                    if (replaced > 0) {
                        stats.blocksReplaced       += replaced;
                        stats.blockEntitiesRemoved += removedBE;
                        regionBlocks               += replaced;
                        chunkDirty                  = true;
                    }
                }
                if (opts.replaceItems && (opts.includeContainers || opts.includeEntities)) {
                    uint64_t stacks = 0, items = 0;
                    replaceItemsInChunkNbt(chunkRoot, itemPatterns, targetItem,
                                           opts.includeContainers, opts.includeEntities,
                                           opts.dryRun, stacks, items);
                    if (stacks > 0) {
                        stats.itemStacksReplaced += stacks;
                        stats.itemsTotalReplaced += items;
                        regionItems              += items;
                        chunkDirty                = true;
                    }
                }
            } else {
                // 1.17+ entities/*.mca
                if (opts.replaceItems && opts.includeEntities) {
                    uint64_t stacks = 0, items = 0;
                    replaceItemsInEntityChunkNbt(chunkRoot, itemPatterns, targetItem,
                                                 opts.dryRun, stacks, items);
                    if (stacks > 0) {
                        stats.itemStacksReplaced += stacks;
                        stats.itemsTotalReplaced += items;
                        regionItems              += items;
                        chunkDirty                = true;
                    }
                }
            }

            if (chunkDirty) {
                ++stats.chunksModified;
                regionDirty = true;
                if (!opts.dryRun) {
                    uint8_t origComp = region.slot(idx).compressionType;
                    std::string encErr;
                    if (!region.encodeChunk(idx, rootName, chunkRoot, encErr, origComp)) {
                        log("Warning: failed to re-encode chunk #" + std::to_string(idx) +
                            " in " + wf.label + ": " + encErr);
                    }
                }
            }
        }

        if (regionDirty) {
            ++stats.regionsModified;
            if (!opts.dryRun) {
                std::string saveErr;
                if (!region.save(wf.path, saveErr)) {
                    stats.errorMessage = "Failed saving " + wf.label + ": " + saveErr;
                    return stats;
                }
            }
            std::ostringstream oss;
            oss << (opts.dryRun ? "[Preview] " : "[Updated] ") << wf.label << ": ";
            if (regionBlocks > 0) oss << regionBlocks << " blocks ";
            if (regionItems > 0)  oss << regionItems << " items ";
            log(oss.str());
        }

        ++completedSteps;
    }

    // 2. Process playerdata/*.dat and level.dat Data.Player
    if (opts.replaceItems && opts.includePlayers && !isCancelled()) {
        for (const auto& pf : playerFiles) {
            if (isCancelled()) {
                stats.cancelled = true;
                log("Operation cancelled by user.");
                return stats;
            }
            int pct = 5 + static_cast<int>((completedSteps * 85) / totalSteps);
            progress(pct, "Scanning player " + pf.filename().u8string() + "...");

            std::string rootName;
            NbtPtr root;
            CompressionFormat fmt = CompressionFormat::Gzip;
            std::string pErr;
            if (loadNbtFile(pf, rootName, root, fmt, pErr) && root) {
                uint64_t stacks = 0, items = 0;
                replaceItemsInPlayerNbt(root, itemPatterns, targetItem, opts.dryRun, stacks, items);
                if (stacks > 0) {
                    stats.itemStacksReplaced += stacks;
                    stats.itemsTotalReplaced += items;
                    ++stats.playerFilesModified;
                    if (!opts.dryRun) {
                        CompressionFormat outFmt = (fmt == CompressionFormat::None) ? CompressionFormat::None : CompressionFormat::Gzip;
                        if (!saveNbtFile(pf, rootName, root, outFmt, pErr)) {
                            log("Warning: failed saving " + pf.filename().u8string() + ": " + pErr);
                        }
                    }
                    log((opts.dryRun ? "[Preview] " : "[Updated] ") +
                        std::string("playerdata/") + pf.filename().u8string() +
                        ": " + std::to_string(items) + " items (" + std::to_string(stacks) + " stacks)");
                }
            }
            ++completedSteps;
        }

        // Singleplayer Data.Player inside level.dat
        fs::path levelDat = opts.worldDir / "level.dat";
        if (fs::is_regular_file(levelDat, ec)) {
            progress(95, "Scanning level.dat Data.Player...");
            std::string rootName;
            NbtPtr root;
            CompressionFormat fmt = CompressionFormat::Gzip;
            std::string lErr;
            if (loadNbtFile(levelDat, rootName, root, fmt, lErr) && root && root->type == TagType::Compound) {
                auto data = root->find("Data");
                auto player = (data && data->type == TagType::Compound) ? data->find("Player") : nullptr;
                if (player && player->type == TagType::Compound) {
                    uint64_t stacks = 0, items = 0;
                    replaceItemsInPlayerNbt(player, itemPatterns, targetItem, opts.dryRun, stacks, items);
                    if (stacks > 0) {
                        stats.itemStacksReplaced += stacks;
                        stats.itemsTotalReplaced += items;
                        stats.levelDatModified = true;
                        if (!opts.dryRun) {
                            fs::copy_file(levelDat, opts.worldDir / "level.dat_old",
                                          fs::copy_options::overwrite_existing, ec);
                            CompressionFormat outFmt = (fmt == CompressionFormat::None) ? CompressionFormat::None : CompressionFormat::Gzip;
                            if (!saveNbtFile(levelDat, rootName, root, outFmt, lErr)) {
                                stats.errorMessage = "Failed saving level.dat: " + lErr;
                                return stats;
                            }
                        }
                        log((opts.dryRun ? "[Preview] " : "[Updated] ") +
                            std::string("level.dat (Singleplayer Inventory): ") +
                            std::to_string(items) + " items (" + std::to_string(stacks) + " stacks)");
                    }
                }
            }
        }
    }

    progress(100, opts.dryRun ? "Preview scan complete." : "Tweaks applied successfully.");

    std::ostringstream summary;
    summary << "=== Summary (" << (opts.dryRun ? "Dry Run" : "Applied") << ") ===\n"
            << "Loaded regions scanned: " << stats.regionsScanned
            << " (" << stats.regionsModified << (opts.dryRun ? " would change" : " modified") << ")\n"
            << "Loaded chunks scanned:  " << stats.chunksScanned
            << " (" << stats.chunksModified << (opts.dryRun ? " would change" : " modified") << ")";
    if (stats.chunksSkippedUnsupported > 0) {
        summary << ", " << stats.chunksSkippedUnsupported << " skipped (LZ4/external)";
    }
    summary << "\nBlocks " << (opts.dryRun ? "matched: " : "replaced: ") << stats.blocksReplaced;
    if (stats.blockEntitiesRemoved > 0) {
        summary << " (cleaned " << stats.blockEntitiesRemoved << " stale block entities)";
    }
    summary << "\nItems  " << (opts.dryRun ? "matched: " : "replaced: ") << stats.itemsTotalReplaced
            << " across " << stats.itemStacksReplaced << " stacks";
    if (stats.playerFilesModified > 0 || stats.levelDatModified) {
        summary << " (players updated: " << stats.playerFilesModified
                << (stats.levelDatModified ? " + level.dat" : "") << ")";
    }
    log(summary.str());

    stats.success = true;
    return stats;
}

} // namespace ender
