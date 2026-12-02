#pragma once

#include <atomic>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

#include "core/nbt.h"

namespace ender {

struct TweakOptions {
    std::filesystem::path worldDir;
    bool dryRun                   = false;
    bool createBackup             = true;

    // Loaded-chunk block replacement (.mca)
    bool        replaceBlocks            = true;
    std::string findBlocksRaw            = "minecraft:diamond_ore, minecraft:deepslate_diamond_ore, minecraft:diamond_block";
    std::string replaceBlockWith         = "minecraft:dirt";
    bool        includeOverworld         = true;
    bool        includeNether            = true;
    bool        includeEnd               = true;
    bool        removeStaleBlockEntities = true;

    // Loaded-world item replacement (containers, entities, players)
    bool        replaceItems      = true;
    std::string findItemsRaw      = "minecraft:diamond";
    std::string replaceItemWith   = "minecraft:dirt";
    bool        includeContainers = true; // Chunk block_entities (chests, barrels, shulkers, hoppers, etc.)
    bool        includeEntities   = true; // entities/*.mca + legacy Level.Entities (dropped items, item frames, etc.)
    bool        includePlayers    = true; // level.dat Data.Player + playerdata/*.dat
};

struct TweakStats {
    bool        success                  = false;
    bool        cancelled                = false;
    bool        dryRun                   = false;
    size_t      regionsScanned           = 0;
    size_t      regionsModified          = 0;
    size_t      chunksScanned            = 0;
    size_t      chunksModified           = 0;
    size_t      chunksSkippedUnsupported = 0;
    uint64_t    blocksReplaced           = 0;
    uint64_t    blockEntitiesRemoved     = 0;
    uint64_t    itemStacksReplaced       = 0;
    uint64_t    itemsTotalReplaced       = 0;
    size_t      playerFilesModified      = 0;
    bool        levelDatModified         = false;
    std::filesystem::path backupPath;
    std::string errorMessage;
};

struct TweakCallbacks {
    std::function<void(int percent, const std::string& status)> onProgress;
    std::function<void(const std::string& message)>             onLog;
    std::atomic<bool>*                                          cancelFlag = nullptr;
};

struct TweakPreset {
    const char* name;
    bool        replaceBlocks;
    const char* findBlocks;
    const char* replaceBlockWith;
    bool        replaceItems;
    const char* findItems;
    const char* replaceItemWith;
};

// Built-in presets for the UI dropdown
const std::vector<TweakPreset>& getBuiltInPresets();

// Normalize a Minecraft resource ID (trims, lowercases, prefixes "minecraft:" if missing namespace).
std::string normalizeMinecraftId(const std::string& raw);

// Parse comma/semicolon/newline-separated Minecraft ID patterns (supports '*' wildcards).
std::vector<std::string> parseIdPatterns(const std::string& raw);

// Wildcard-capable case-insensitive match of a Minecraft ID against normalized patterns.
bool matchesAnyPattern(const std::string& id, const std::vector<std::string>& patterns);

// Execute block/item replacement on loaded world files (region/*.mca, entities/*.mca, playerdata, level.dat).
TweakStats runWorldTweak(const TweakOptions& opts, const TweakCallbacks& cb = {});

// Lower-level helpers exposed for unit testing:
uint64_t replaceBlocksInChunkNbt(const NbtPtr& chunkRoot,
                                 const std::vector<std::string>& findPatterns,
                                 const std::string& targetBlockSpec,
                                 bool removeStaleBlockEntities,
                                 bool dryRun,
                                 uint64_t& removedBlockEntitiesOut);

void replaceItemsInChunkNbt(const NbtPtr& chunkRoot,
                            const std::vector<std::string>& findPatterns,
                            const std::string& targetItemId,
                            bool includeContainers,
                            bool includeLegacyEntities,
                            bool dryRun,
                            uint64_t& stacksReplacedOut,
                            uint64_t& totalItemsOut);

void replaceItemsInEntityChunkNbt(const NbtPtr& entityChunkRoot,
                                  const std::vector<std::string>& findPatterns,
                                  const std::string& targetItemId,
                                  bool dryRun,
                                  uint64_t& stacksReplacedOut,
                                  uint64_t& totalItemsOut);

void replaceItemsInPlayerNbt(const NbtPtr& playerCompound,
                             const std::vector<std::string>& findPatterns,
                             const std::string& targetItemId,
                             bool dryRun,
                             uint64_t& stacksReplacedOut,
                             uint64_t& totalItemsOut);

} // namespace ender
