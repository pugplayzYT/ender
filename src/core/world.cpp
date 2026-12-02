#include "core/world.h"
#include "core/nbt.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <sstream>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shlobj.h>
#endif

namespace ender {

namespace fs = std::filesystem;

namespace {

size_t countFilesWithExt(const fs::path& dir, const std::string& extLower) {
    std::error_code ec;
    if (!fs::exists(dir, ec) || !fs::is_directory(dir, ec)) {
        return 0;
    }
    size_t count = 0;
    for (const auto& entry : fs::directory_iterator(dir, ec)) {
        if (entry.is_regular_file(ec)) {
            std::string ext = entry.path().extension().u8string();
            std::transform(ext.begin(), ext.end(), ext.begin(),
                           [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (ext == extLower) {
                ++count;
            }
        }
    }
    return count;
}

bool readWorldInfoFromDir(const fs::path& worldDir, WorldInfo& info) {
    std::error_code ec;
    fs::path levelDat = worldDir / "level.dat";
    if (!fs::is_regular_file(levelDat, ec)) {
        return false;
    }

    info = WorldInfo{};
    info.worldDir   = worldDir;
    info.folderName = worldDir.filename().u8string();
    info.levelName  = info.folderName;

    std::string rootName;
    NbtPtr root;
    CompressionFormat fmt = CompressionFormat::Auto;
    std::string err;
    if (loadNbtFile(levelDat, rootName, root, fmt, err) && root && root->type == TagType::Compound) {
        auto data = root->find("Data");
        if (data && data->type == TagType::Compound) {
            info.levelName     = data->getString("LevelName", info.folderName);
            info.dataVersion   = data->getInt("DataVersion", 0);
            info.gameType      = data->getInt("GameType", 0);
            info.hardcore      = data->getByte("hardcore", 0) != 0;
            info.difficulty    = static_cast<int32_t>(data->getByte("Difficulty", 2));
            info.allowCommands = data->getByte("allowCommands", 0) != 0;
            info.lastPlayed    = data->getLong("LastPlayed", 0);

            auto ver = data->find("Version");
            if (ver && ver->type == TagType::Compound) {
                info.mcVersion = ver->getString("Name", "");
            }
        }
    }

    if (info.mcVersion.empty()) {
        info.mcVersion = (info.dataVersion > 0) ? ("DV " + std::to_string(info.dataVersion)) : "Unknown";
    }

    info.overworldRegions = countFilesWithExt(worldDir / "region", ".mca");
    info.netherRegions    = countFilesWithExt(worldDir / "DIM-1" / "region", ".mca");
    info.endRegions       = countFilesWithExt(worldDir / "DIM1" / "region", ".mca");
    info.entityRegions    = countFilesWithExt(worldDir / "entities", ".mca")
                          + countFilesWithExt(worldDir / "DIM-1" / "entities", ".mca")
                          + countFilesWithExt(worldDir / "DIM1" / "entities", ".mca");
    info.playerDataFiles  = countFilesWithExt(worldDir / "playerdata", ".dat");
    return true;
}

std::string timestampSuffix() {
    std::time_t now = std::time(nullptr);
    std::tm tmBuf{};
#ifdef _WIN32
    localtime_s(&tmBuf, &now);
#else
    localtime_r(&now, &tmBuf);
#endif
    std::ostringstream oss;
    oss << std::put_time(&tmBuf, "%Y%m%d_%H%M%S");
    return oss.str();
}

void addInstancesUnder(const fs::path& parentDir,
                       const std::string& launcherName,
                       std::vector<DetectedInstance>& out) {
    std::error_code ec;
    if (!fs::is_directory(parentDir, ec)) return;
    for (const auto& entry : fs::directory_iterator(parentDir, ec)) {
        if (!entry.is_directory(ec)) continue;
        fs::path p = entry.path();
        if (fs::is_directory(p / "saves", ec) ||
            fs::is_directory(p / ".minecraft" / "saves", ec) ||
            fs::is_directory(p / "minecraft" / "saves", ec)) {
            out.push_back({launcherName + ": " + p.filename().u8string(), p});
        }
    }
}

} // namespace

const char* gameTypeName(int32_t gameType, bool hardcore) {
    if (hardcore && gameType == 0) return "Hardcore";
    switch (gameType) {
        case 0: return "Survival";
        case 1: return "Creative";
        case 2: return "Adventure";
        case 3: return "Spectator";
        default: return "Unknown";
    }
}

const char* difficultyName(int32_t difficulty) {
    switch (difficulty) {
        case 0: return "Peaceful";
        case 1: return "Easy";
        case 2: return "Normal";
        case 3: return "Hard";
        default: return "Normal";
    }
}

std::vector<DetectedInstance> detectMinecraftInstances() {
    std::vector<DetectedInstance> result;
    std::error_code ec;

#ifdef _WIN32
    auto getEnvPath = [](const wchar_t* var) -> fs::path {
        const wchar_t* v = _wgetenv(var);
        return v ? fs::path(v) : fs::path();
    };

    fs::path appData     = getEnvPath(L"APPDATA");
    fs::path userProfile = getEnvPath(L"USERPROFILE");

    if (!appData.empty()) {
        fs::path vanilla = appData / L".minecraft";
        if (fs::is_directory(vanilla, ec)) {
            result.push_back({"Default (.minecraft)", vanilla});
        }
        addInstancesUnder(appData / L"PrismLauncher" / L"instances", "Prism", result);
        addInstancesUnder(appData / L"MultiMC" / L"instances", "MultiMC", result);
        addInstancesUnder(appData / L"ModrinthApp" / L"profiles", "Modrinth", result);
        addInstancesUnder(appData / L"com.modrinth.theseus" / L"profiles", "Modrinth", result);
        addInstancesUnder(appData / L"ATLauncher" / L"instances", "ATLauncher", result);
    }

    if (!userProfile.empty()) {
        addInstancesUnder(userProfile / L"curseforge" / L"minecraft" / L"Instances", "CurseForge", result);
    }
#else
    const char* home = std::getenv("HOME");
    if (home) {
        fs::path homePath(home);
        fs::path vanilla = homePath / ".minecraft";
        if (fs::is_directory(vanilla, ec)) {
            result.push_back({"Default (.minecraft)", vanilla});
        }
        addInstancesUnder(homePath / ".local" / "share" / "PrismLauncher" / "instances", "Prism", result);
        addInstancesUnder(homePath / ".local" / "share" / "ModrinthApp" / "profiles", "Modrinth", result);
    }
#endif

    return result;
}

std::vector<WorldInfo> scanWorlds(const fs::path& instanceOrSavesPath,
                                  fs::path& resolvedSavesDir) {
    std::vector<WorldInfo> worlds;
    resolvedSavesDir.clear();
    std::error_code ec;

    if (instanceOrSavesPath.empty() || !fs::exists(instanceOrSavesPath, ec)) {
        return worlds;
    }

    // Case 1: User directly selected a single world directory containing level.dat
    if (fs::is_regular_file(instanceOrSavesPath / "level.dat", ec)) {
        WorldInfo info;
        if (readWorldInfoFromDir(instanceOrSavesPath, info)) {
            resolvedSavesDir = instanceOrSavesPath.parent_path();
            worlds.push_back(std::move(info));
        }
        return worlds;
    }

    // Case 2: Resolve standard instance layouts -> saves/
    std::vector<fs::path> candidates = {
        instanceOrSavesPath / "saves",
        instanceOrSavesPath / ".minecraft" / "saves",
        instanceOrSavesPath / "minecraft" / "saves",
        instanceOrSavesPath
    };

    for (const auto& cand : candidates) {
        if (!fs::is_directory(cand, ec)) continue;
        std::vector<WorldInfo> found;
        for (const auto& entry : fs::directory_iterator(cand, ec)) {
            if (!entry.is_directory(ec)) continue;
            // Skip our own backup folder
            std::string name = entry.path().filename().u8string();
            if (name == ".ender_backups") continue;
            WorldInfo info;
            if (readWorldInfoFromDir(entry.path(), info)) {
                found.push_back(std::move(info));
            }
        }
        if (!found.empty() || cand.filename() == "saves") {
            resolvedSavesDir = cand;
            worlds = std::move(found);
            break;
        }
    }

    // Sort by most recently played first
    std::sort(worlds.begin(), worlds.end(), [](const WorldInfo& a, const WorldInfo& b) {
        if (a.lastPlayed != b.lastPlayed) return a.lastPlayed > b.lastPlayed;
        return a.levelName < b.levelName;
    });

    return worlds;
}

bool loadWorldLevelData(const fs::path& worldDir, WorldLevelData& out, std::string& err) {
    out = WorldLevelData{};
    std::string rootName;
    NbtPtr root;
    CompressionFormat fmt = CompressionFormat::Auto;
    if (!loadNbtFile(worldDir / "level.dat", rootName, root, fmt, err)) {
        return false;
    }
    if (!root || root->type != TagType::Compound) {
        err = "Invalid level.dat root tag";
        return false;
    }
    auto data = root->find("Data");
    if (!data || data->type != TagType::Compound) {
        err = "level.dat is missing 'Data' compound";
        return false;
    }

    out.levelName        = data->getString("LevelName", worldDir.filename().u8string());
    out.gameType         = data->getInt("GameType", 0);
    out.hardcore         = data->getByte("hardcore", 0) != 0;
    out.difficulty       = static_cast<int32_t>(data->getByte("Difficulty", 2));
    out.difficultyLocked = data->getByte("DifficultyLocked", 0) != 0;
    out.allowCommands    = data->getByte("allowCommands", 0) != 0;
    out.dayTime          = data->getLong("DayTime", 0);
    out.worldTime        = data->getLong("Time", 0);
    out.raining          = data->getByte("raining", 0) != 0;
    out.thundering       = data->getByte("thundering", 0) != 0;
    out.dataVersion      = data->getInt("DataVersion", 0);

    // Spawn coordinates (classic SpawnX/Y/Z or 1.21.9+ spawn.pos IntArray)
    if (auto spawnObj = data->find("spawn"); spawnObj && spawnObj->type == TagType::Compound) {
        auto pos = spawnObj->find("pos");
        if (pos && pos->type == TagType::IntArray && pos->vIntArray.size() >= 3) {
            out.spawnX = pos->vIntArray[0];
            out.spawnY = pos->vIntArray[1];
            out.spawnZ = pos->vIntArray[2];
        }
    } else {
        out.spawnX = data->getInt("SpawnX", 0);
        out.spawnY = data->getInt("SpawnY", 64);
        out.spawnZ = data->getInt("SpawnZ", 0);
    }

    // Seed: WorldGenSettings.seed (1.16+) or RandomSeed (pre-1.16)
    if (auto wgs = data->find("WorldGenSettings"); wgs && wgs->type == TagType::Compound) {
        if (auto s = wgs->find("seed"); s && s->type == TagType::Long) {
            out.hasSeed = true;
            out.seed = s->vLong;
        }
    }
    if (!out.hasSeed) {
        if (auto s = data->find("RandomSeed"); s && s->type == TagType::Long) {
            out.hasSeed = true;
            out.seed = s->vLong;
        }
    }

    if (auto ver = data->find("Version"); ver && ver->type == TagType::Compound) {
        out.mcVersion = ver->getString("Name", "");
    }

    // Singleplayer Data.Player
    if (auto player = data->find("Player"); player && player->type == TagType::Compound) {
        out.hasPlayer = true;
        if (auto pos = player->find("Pos"); pos && pos->type == TagType::List && pos->vList.size() >= 3) {
            if (pos->vList[0] && pos->vList[0]->type == TagType::Double) out.playerX = pos->vList[0]->vDouble;
            if (pos->vList[1] && pos->vList[1]->type == TagType::Double) out.playerY = pos->vList[1]->vDouble;
            if (pos->vList[2] && pos->vList[2]->type == TagType::Double) out.playerZ = pos->vList[2]->vDouble;
        }
        out.playerHealth   = player->getFloat("Health", 20.0f);
        out.playerFood     = player->getInt("foodLevel", 20);
        out.playerXpLevel  = player->getInt("XpLevel", 0);
        out.playerGameType = player->getInt("playerGameType", out.gameType);
    }

    return true;
}

bool saveWorldLevelData(const fs::path& worldDir, const WorldLevelData& in, std::string& err) {
    fs::path levelDat = worldDir / "level.dat";
    std::string rootName;
    NbtPtr root;
    CompressionFormat fmt = CompressionFormat::Gzip;
    if (!loadNbtFile(levelDat, rootName, root, fmt, err)) {
        return false;
    }
    if (!root || root->type != TagType::Compound) {
        err = "Invalid level.dat root tag";
        return false;
    }
    auto data = root->find("Data");
    if (!data || data->type != TagType::Compound) {
        err = "level.dat is missing 'Data' compound";
        return false;
    }

    // Preserve level.dat_old just like Minecraft does
    std::error_code ec;
    fs::copy_file(levelDat, worldDir / "level.dat_old", fs::copy_options::overwrite_existing, ec);

    data->set("LevelName", NbtTag::makeString(in.levelName));
    data->set("GameType", NbtTag::makeInt(in.gameType));
    data->set("hardcore", NbtTag::makeByte(in.hardcore ? 1 : 0));
    data->set("Difficulty", NbtTag::makeByte(static_cast<int8_t>(in.difficulty)));
    data->set("DifficultyLocked", NbtTag::makeByte(in.difficultyLocked ? 1 : 0));
    data->set("allowCommands", NbtTag::makeByte(in.allowCommands ? 1 : 0));
    data->set("DayTime", NbtTag::makeLong(in.dayTime));
    data->set("Time", NbtTag::makeLong(in.worldTime));
    data->set("raining", NbtTag::makeByte(in.raining ? 1 : 0));
    data->set("thundering", NbtTag::makeByte(in.thundering ? 1 : 0));
    if (!in.raining && !in.thundering) {
        data->set("rainTime", NbtTag::makeInt(0));
        data->set("thunderTime", NbtTag::makeInt(0));
        data->set("clearWeatherTime", NbtTag::makeInt(120000));
    }

    if (auto spawnObj = data->find("spawn"); spawnObj && spawnObj->type == TagType::Compound) {
        spawnObj->set("pos", NbtTag::makeIntArray({in.spawnX, in.spawnY, in.spawnZ}));
    } else {
        data->set("SpawnX", NbtTag::makeInt(in.spawnX));
        data->set("SpawnY", NbtTag::makeInt(in.spawnY));
        data->set("SpawnZ", NbtTag::makeInt(in.spawnZ));
    }

    if (in.hasSeed) {
        if (auto wgs = data->find("WorldGenSettings"); wgs && wgs->type == TagType::Compound) {
            wgs->set("seed", NbtTag::makeLong(in.seed));
        }
        if (data->find("RandomSeed")) {
            data->set("RandomSeed", NbtTag::makeLong(in.seed));
        }
    }

    if (in.hasPlayer) {
        if (auto player = data->find("Player"); player && player->type == TagType::Compound) {
            auto pos = NbtTag::makeList(TagType::Double);
            pos->vList.push_back(NbtTag::makeDouble(in.playerX));
            pos->vList.push_back(NbtTag::makeDouble(in.playerY));
            pos->vList.push_back(NbtTag::makeDouble(in.playerZ));
            player->set("Pos", std::move(pos));
            player->set("Health", NbtTag::makeFloat(in.playerHealth));
            player->set("foodLevel", NbtTag::makeInt(in.playerFood));
            player->set("XpLevel", NbtTag::makeInt(in.playerXpLevel));
            player->set("playerGameType", NbtTag::makeInt(in.playerGameType));
        }
    }

    CompressionFormat outFmt = (fmt == CompressionFormat::None) ? CompressionFormat::None : CompressionFormat::Gzip;
    return saveNbtFile(levelDat, rootName, root, outFmt, err);
}

bool backupWorld(const fs::path& worldDir,
                 fs::path& backupDestOut,
                 std::string& err,
                 const std::function<void(const std::string&)>& logCb) {
    std::error_code ec;
    if (!fs::is_directory(worldDir, ec)) {
        err = "World directory does not exist";
        return false;
    }

    fs::path backupRoot = worldDir.parent_path() / ".ender_backups";
    fs::create_directories(backupRoot, ec);
    if (ec) {
        err = "Failed to create backup directory: " + ec.message();
        return false;
    }

    std::string folderName = worldDir.filename().u8string();
    fs::path dest = backupRoot / (folderName + "_" + timestampSuffix());
    fs::create_directories(dest, ec);
    if (ec) {
        err = "Failed to create backup folder: " + ec.message();
        return false;
    }

    if (logCb) {
        logCb("Backing up world to: " + dest.u8string());
    }

    size_t copiedFiles = 0;
    for (fs::recursive_directory_iterator it(worldDir, ec), end; it != end && !ec; it.increment(ec)) {
        const fs::path& srcPath = it->path();
        fs::path rel = fs::relative(srcPath, worldDir, ec);
        if (ec) continue;

        // Skip session.lock (often locked on Windows if Minecraft has the world open)
        if (srcPath.filename() == "session.lock") continue;

        fs::path dstPath = dest / rel;
        if (it->is_directory(ec)) {
            fs::create_directories(dstPath, ec);
        } else if (it->is_regular_file(ec)) {
            fs::create_directories(dstPath.parent_path(), ec);
            fs::copy_file(srcPath, dstPath, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                err = "Backup failed copying " + rel.u8string() + ": " + ec.message();
                return false;
            }
            ++copiedFiles;
        }
    }

    backupDestOut = dest;
    if (logCb) {
        logCb("Backup complete (" + std::to_string(copiedFiles) + " files copied).");
    }
    return true;
}

std::vector<fs::path> listWorldDatFiles(const fs::path& worldDir) {
    std::vector<fs::path> files;
    std::error_code ec;

    auto addIfExists = [&](const fs::path& p) {
        if (fs::is_regular_file(p, ec)) files.push_back(p);
    };

    addIfExists(worldDir / "level.dat");

    auto scanDir = [&](const fs::path& dir) {
        if (!fs::is_directory(dir, ec)) return;
        for (const auto& entry : fs::directory_iterator(dir, ec)) {
            if (entry.is_regular_file(ec) && entry.path().extension() == ".dat") {
                files.push_back(entry.path());
            }
        }
    };

    scanDir(worldDir / "playerdata");
    scanDir(worldDir / "data");
    return files;
}

} // namespace ender
