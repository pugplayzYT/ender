#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <vector>

namespace ender {

struct WorldInfo {
    std::filesystem::path worldDir;
    std::string           folderName;
    std::string           levelName;
    std::string           mcVersion;
    int32_t               dataVersion       = 0;
    int32_t               gameType          = 0; // 0=Survival, 1=Creative, 2=Adventure, 3=Spectator
    bool                  hardcore          = false;
    int32_t               difficulty        = 2;
    bool                  allowCommands     = false;
    int64_t               lastPlayed        = 0;
    size_t                overworldRegions  = 0;
    size_t                netherRegions     = 0;
    size_t                endRegions        = 0;
    size_t                entityRegions     = 0;
    size_t                playerDataFiles   = 0;

    size_t totalRegionFiles() const { return overworldRegions + netherRegions + endRegions; }
};

struct WorldLevelData {
    std::string levelName;
    int32_t     gameType         = 0;
    bool        hardcore         = false;
    int32_t     difficulty       = 2;
    bool        difficultyLocked = false;
    bool        allowCommands    = false;
    int64_t     dayTime          = 0;
    int64_t     worldTime        = 0;
    bool        raining          = false;
    bool        thundering       = false;
    int32_t     spawnX           = 0;
    int32_t     spawnY           = 64;
    int32_t     spawnZ           = 0;
    bool        hasSeed          = false;
    int64_t     seed             = 0;
    std::string mcVersion;
    int32_t     dataVersion      = 0;

    // Singleplayer Data.Player quick tweaks
    bool        hasPlayer        = false;
    double      playerX          = 0.0;
    double      playerY          = 64.0;
    double      playerZ          = 0.0;
    float       playerHealth     = 20.0f;
    int32_t     playerFood       = 20;
    int32_t     playerXpLevel    = 0;
    int32_t     playerGameType   = 0;
};

struct DetectedInstance {
    std::string           label;
    std::filesystem::path path;
};

const char* gameTypeName(int32_t gameType, bool hardcore = false);
const char* difficultyName(int32_t difficulty);

// Scan common Windows / Linux Minecraft launcher directories for instances.
std::vector<DetectedInstance> detectMinecraftInstances();

// Discover Minecraft worlds inside an instance folder, saves folder, or direct world folder.
std::vector<WorldInfo> scanWorlds(const std::filesystem::path& instanceOrSavesPath,
                                  std::filesystem::path& resolvedSavesDir);

// Read editable level.dat metadata & player fields.
bool loadWorldLevelData(const std::filesystem::path& worldDir,
                        WorldLevelData& out,
                        std::string& err);

// Apply updated fields back to level.dat (preserving all other NBT tags; backs up to level.dat_old).
bool saveWorldLevelData(const std::filesystem::path& worldDir,
                        const WorldLevelData& data,
                        std::string& err);

// Create a timestamped backup of a world directory inside <parent>/.ender_backups/.
bool backupWorld(const std::filesystem::path& worldDir,
                 std::filesystem::path& backupDestOut,
                 std::string& err,
                 const std::function<void(const std::string&)>& logCb = nullptr);

// List all .dat files in a world (level.dat, playerdata/*.dat, data/*.dat).
std::vector<std::filesystem::path> listWorldDatFiles(const std::filesystem::path& worldDir);

} // namespace ender
