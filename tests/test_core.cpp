#include "core/anvil.h"
#include "core/compression.h"
#include "core/nbt.h"
#include "core/tweaker.h"
#include "core/world.h"

#include <array>
#include <cassert>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace ender;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        if (!(cond)) {                                                                   \
            std::cerr << "FAIL at line " << __LINE__ << ": " << #cond << std::endl;      \
            return 1;                                                                    \
        }                                                                                \
    } while (0)

namespace {

// Helper to pack 4096 block palette indices in padded (1.16+) or spanning (1.13-1.15) format
std::vector<int64_t> makePackedData(const std::array<uint16_t, 4096>& blocks, int bits, bool padded) {
    uint64_t mask = (1ULL << bits) - 1ULL;
    if (padded) {
        size_t perLong = 64u / static_cast<size_t>(bits);
        size_t count = (4096u + perLong - 1u) / perLong;
        std::vector<int64_t> data(count, 0);
        for (size_t i = 0; i < 4096; ++i) {
            size_t li = i / perLong;
            size_t bo = (i % perLong) * static_cast<size_t>(bits);
            uint64_t w = static_cast<uint64_t>(data[li]);
            w |= (static_cast<uint64_t>(blocks[i]) & mask) << bo;
            data[li] = static_cast<int64_t>(w);
        }
        return data;
    } else {
        size_t count = (4096u * static_cast<size_t>(bits) + 63u) / 64u;
        std::vector<int64_t> data(count, 0);
        for (size_t i = 0; i < 4096; ++i) {
            size_t bp = i * static_cast<size_t>(bits);
            size_t li = bp / 64u;
            size_t bo = bp % 64u;
            uint64_t v = static_cast<uint64_t>(blocks[i]) & mask;
            uint64_t w0 = static_cast<uint64_t>(data[li]);
            w0 |= (v << bo);
            data[li] = static_cast<int64_t>(w0);
            if (bo + static_cast<size_t>(bits) > 64u) {
                uint64_t w1 = static_cast<uint64_t>(data[li + 1]);
                w1 |= (v >> (64u - bo));
                data[li + 1] = static_cast<int64_t>(w1);
            }
        }
        return data;
    }
}

std::array<uint16_t, 4096> readPackedData(const std::vector<int64_t>& data, int bits, bool padded) {
    std::array<uint16_t, 4096> blocks{};
    uint64_t mask = (1ULL << bits) - 1ULL;
    if (padded) {
        size_t perLong = 64u / static_cast<size_t>(bits);
        for (size_t i = 0; i < 4096; ++i) {
            size_t li = i / perLong;
            size_t bo = (i % perLong) * static_cast<size_t>(bits);
            blocks[i] = static_cast<uint16_t>((static_cast<uint64_t>(data[li]) >> bo) & mask);
        }
    } else {
        for (size_t i = 0; i < 4096; ++i) {
            size_t bp = i * static_cast<size_t>(bits);
            size_t li = bp / 64u;
            size_t bo = bp % 64u;
            uint64_t val = static_cast<uint64_t>(data[li]) >> bo;
            if (bo + static_cast<size_t>(bits) > 64u) {
                val |= static_cast<uint64_t>(data[li + 1]) << (64u - bo);
            }
            blocks[i] = static_cast<uint16_t>(val & mask);
        }
    }
    return blocks;
}

NbtPtr makePaletteEntry(const std::string& name) {
    auto c = NbtTag::makeCompound();
    c->set("Name", NbtTag::makeString(name));
    return c;
}

int testCompression() {
    const std::string sample = "Hello Minecraft NBT Anvil Region Compression! "
                               "minecraft:diamond_ore -> minecraft:dirt repeated repeated repeated.";
    std::vector<uint8_t> raw(sample.begin(), sample.end());
    std::string err;

    for (auto fmt : {CompressionFormat::Zlib, CompressionFormat::Gzip}) {
        std::vector<uint8_t> comp, decomp;
        CHECK(compressBytes(raw.data(), raw.size(), fmt, comp, err));
        CHECK(detectCompression(comp.data(), comp.size()) == fmt);
        CHECK(decompressBytes(comp.data(), comp.size(), CompressionFormat::Auto, decomp, err));
        CHECK(decomp == raw);
    }
    return 0;
}

int testNbtRoundTrip() {
    auto root = NbtTag::makeCompound();
    root->set("b", NbtTag::makeByte(-42));
    root->set("s", NbtTag::makeShort(-12345));
    root->set("i", NbtTag::makeInt(0x12345678));
    root->set("l", NbtTag::makeLong(-987654321012345LL));
    root->set("f", NbtTag::makeFloat(3.5f));
    root->set("d", NbtTag::makeDouble(-123.4567890123));
    root->set("ba", NbtTag::makeByteArray({1, -2, 3, -128, 127}));
    root->set("str", NbtTag::makeString("minecraft:ender_pearl"));
    root->set("ia", NbtTag::makeIntArray({-1, 0, 42, 999999}));
    root->set("la", NbtTag::makeLongArray({-99999999999LL, 0, 123456789012345678LL}));

    auto list = NbtTag::makeList(TagType::Compound);
    auto item = NbtTag::makeCompound();
    item->set("id", NbtTag::makeString("minecraft:diamond"));
    item->set("count", NbtTag::makeInt(64));
    list->vList.push_back(item);
    root->set("Items", list);

    std::vector<uint8_t> bytes;
    std::string err;
    CHECK(writeNbt("RootTest", root, bytes, err));

    std::string outName;
    NbtPtr parsed;
    CHECK(parseNbt(bytes.data(), bytes.size(), outName, parsed, err));
    CHECK(outName == "RootTest");
    CHECK(tagsEqual(root, parsed));
    return 0;
}

int testModernBlockReplacementAndDedup() {
    // Construct a 1.21 chunk with 18 palette entries (5 bits/block, padded) where
    // diamond_ore, deepslate_diamond_ore, diamond_block get merged into existing minecraft:dirt,
    // reducing palette size from 18 to 15 (shrinking bitsPerBlock from 5 -> 4!).
    auto chunk = NbtTag::makeCompound();
    chunk->set("DataVersion", NbtTag::makeInt(3955));
    chunk->set("xPos", NbtTag::makeInt(2));
    chunk->set("zPos", NbtTag::makeInt(-1));

    auto sections = NbtTag::makeList(TagType::Compound);

    // Section 0: multi-entry palette (18 entries -> 5 bits padded)
    auto sec0 = NbtTag::makeCompound();
    sec0->set("Y", NbtTag::makeByte(-2));
    auto bs0 = NbtTag::makeCompound();
    auto pal0 = NbtTag::makeList(TagType::Compound);
    pal0->vList.push_back(makePaletteEntry("minecraft:stone"));                // 0
    pal0->vList.push_back(makePaletteEntry("minecraft:dirt"));                 // 1
    pal0->vList.push_back(makePaletteEntry("minecraft:diamond_ore"));          // 2
    pal0->vList.push_back(makePaletteEntry("minecraft:deepslate_diamond_ore"));// 3
    pal0->vList.push_back(makePaletteEntry("minecraft:diamond_block"));        // 4
    for (int k = 0; k < 13; ++k) {
        pal0->vList.push_back(makePaletteEntry("minecraft:wool_" + std::to_string(k)));
    }
    CHECK(pal0->vList.size() == 18);

    std::array<uint16_t, 4096> blocks{};
    blocks.fill(0); // stone
    blocks[10] = 1; // existing dirt
    blocks[20] = 2; // diamond_ore
    blocks[21] = 2; // diamond_ore
    blocks[30] = 3; // deepslate_diamond_ore
    blocks[40] = 4; // diamond_block
    blocks[50] = 17; // last wool entry (tests bit-width shrink remap!)

    bs0->set("palette", pal0);
    bs0->set("data", NbtTag::makeLongArray(makePackedData(blocks, 5, true)));
    sec0->set("block_states", bs0);
    sections->vList.push_back(sec0);

    // Section 1: 2-entry palette (dirt + diamond_block) -> collapses to 1-entry palette (removes 'data'!)
    auto sec1 = NbtTag::makeCompound();
    sec1->set("Y", NbtTag::makeByte(0));
    auto bs1 = NbtTag::makeCompound();
    auto pal1 = NbtTag::makeList(TagType::Compound);
    pal1->vList.push_back(makePaletteEntry("minecraft:dirt"));
    pal1->vList.push_back(makePaletteEntry("minecraft:diamond_block"));
    std::array<uint16_t, 4096> blocks1{};
    blocks1.fill(0);
    blocks1[100] = 1;
    blocks1[200] = 1;
    bs1->set("palette", pal1);
    bs1->set("data", NbtTag::makeLongArray(makePackedData(blocks1, 4, true)));
    sec1->set("block_states", bs1);
    sections->vList.push_back(sec1);

    // Section 2: single-entry palette (4096 diamond_blocks, no data array)
    auto sec2 = NbtTag::makeCompound();
    sec2->set("Y", NbtTag::makeByte(1));
    auto bs2 = NbtTag::makeCompound();
    auto pal2 = NbtTag::makeList(TagType::Compound);
    pal2->vList.push_back(makePaletteEntry("minecraft:diamond_block"));
    bs2->set("palette", pal2);
    sec2->set("block_states", bs2);
    sections->vList.push_back(sec2);

    chunk->set("sections", sections);

    auto patterns = parseIdPatterns("diamond_ore, deepslate_diamond_ore, diamond_block");
    uint64_t removedBE = 0;

    // Dry run must count exact 4 + 2 + 4096 = 4102 blocks without modifying chunk!
    NbtPtr beforeClone = cloneTag(chunk);
    uint64_t dryCount = replaceBlocksInChunkNbt(chunk, patterns, "dirt", true, true, removedBE);
    CHECK(dryCount == 4102);
    CHECK(tagsEqual(chunk, beforeClone));

    // Apply mode
    uint64_t appliedCount = replaceBlocksInChunkNbt(chunk, patterns, "minecraft:dirt", true, false, removedBE);
    CHECK(appliedCount == 4102);

    // Verify section 0 shrunk from 18 -> 15 palette entries (4 bits -> 256 longs!)
    CHECK(pal0->vList.size() == 15);
    auto data0 = bs0->find("data");
    CHECK(data0 && data0->vLongArray.size() == 256);
    auto decoded0 = readPackedData(data0->vLongArray, 4, true);
    CHECK(pal0->vList[decoded0[0]]->getString("Name") == "minecraft:stone");
    CHECK(pal0->vList[decoded0[10]]->getString("Name") == "minecraft:dirt");
    CHECK(pal0->vList[decoded0[20]]->getString("Name") == "minecraft:dirt");
    CHECK(pal0->vList[decoded0[21]]->getString("Name") == "minecraft:dirt");
    CHECK(pal0->vList[decoded0[30]]->getString("Name") == "minecraft:dirt");
    CHECK(pal0->vList[decoded0[40]]->getString("Name") == "minecraft:dirt");
    CHECK(pal0->vList[decoded0[50]]->getString("Name") == "minecraft:wool_12");

    // Verify section 1 collapsed to 1-entry dirt palette and removed 'data'
    CHECK(pal1->vList.size() == 1);
    CHECK(pal1->vList[0]->getString("Name") == "minecraft:dirt");
    CHECK(bs1->find("data") == nullptr);

    // Verify section 2 replaced its single entry with dirt
    CHECK(pal2->vList.size() == 1);
    CHECK(pal2->vList[0]->getString("Name") == "minecraft:dirt");

    // Running again should find 0 matches!
    CHECK(replaceBlocksInChunkNbt(chunk, patterns, "minecraft:dirt", true, true, removedBE) == 0);
    return 0;
}

int testSpanning114BlockReplacement() {
    // 1.15.2 chunk (DataVersion=2230 -> spanning bit packing, Level.Sections.Palette + BlockStates)
    auto chunk = NbtTag::makeCompound();
    chunk->set("DataVersion", NbtTag::makeInt(2230));
    auto level = NbtTag::makeCompound();
    level->set("xPos", NbtTag::makeInt(0));
    level->set("zPos", NbtTag::makeInt(0));

    auto sections = NbtTag::makeList(TagType::Compound);
    auto sec = NbtTag::makeCompound();
    sec->set("Y", NbtTag::makeByte(1));
    auto pal = NbtTag::makeList(TagType::Compound);
    for (int k = 0; k < 17; ++k) {
        pal->vList.push_back(makePaletteEntry(k == 16 ? "minecraft:diamond_ore" : ("minecraft:block_" + std::to_string(k))));
    }
    std::array<uint16_t, 4096> blocks{};
    blocks.fill(0);
    // Indices 12 & 13 span across the 64-bit word boundary when bits == 5 (12*5 = 60..64)!
    blocks[12] = 16;
    blocks[13] = 15;
    blocks[14] = 16;

    sec->set("Palette", pal);
    sec->set("BlockStates", NbtTag::makeLongArray(makePackedData(blocks, 5, false)));
    sections->vList.push_back(sec);
    level->set("Sections", sections);
    chunk->set("Level", level);

    uint64_t removedBE = 0;
    uint64_t cnt = replaceBlocksInChunkNbt(chunk, parseIdPatterns("diamond_ore"), "dirt", true, false, removedBE);
    CHECK(cnt == 2);

    auto bs = sec->find("BlockStates");
    CHECK(bs && bs->vLongArray.size() == 320); // 4096 * 5 / 64 = 320 (still 17 entries since dirt wasn't already present)
    auto decoded = readPackedData(bs->vLongArray, 5, false);
    CHECK(pal->vList[decoded[12]]->getString("Name") == "minecraft:dirt");
    CHECK(pal->vList[decoded[13]]->getString("Name") == "minecraft:block_15");
    CHECK(pal->vList[decoded[14]]->getString("Name") == "minecraft:dirt");
    return 0;
}

int testLegacyPre113BlockReplacement() {
    auto chunk = NbtTag::makeCompound();
    chunk->set("DataVersion", NbtTag::makeInt(1343)); // 1.12.2
    auto level = NbtTag::makeCompound();
    auto sections = NbtTag::makeList(TagType::Compound);
    auto sec = NbtTag::makeCompound();
    sec->set("Y", NbtTag::makeByte(0));
    std::vector<int8_t> blocks(4096, 1); // stone
    blocks[5] = 56; // diamond_ore
    blocks[6] = 57; // diamond_block
    sec->set("Blocks", NbtTag::makeByteArray(blocks));
    sec->set("Data", NbtTag::makeByteArray(std::vector<int8_t>(2048, 0)));
    sections->vList.push_back(sec);
    level->set("Sections", sections);
    chunk->set("Level", level);

    uint64_t removedBE = 0;
    uint64_t cnt = replaceBlocksInChunkNbt(chunk, parseIdPatterns("diamond_ore, diamond_block"), "dirt", false, false, removedBE);
    CHECK(cnt == 2);
    auto bArr = sec->find("Blocks");
    CHECK(bArr->vByteArray[5] == 3);
    CHECK(bArr->vByteArray[6] == 3);
    CHECK(bArr->vByteArray[0] == 1);
    return 0;
}

int testEndToEndWorldTweak() {
    fs::path tmpRoot = fs::temp_directory_path() / "ender_unit_test_mc";
    std::error_code ec;
    fs::remove_all(tmpRoot, ec);

    fs::path worldDir = tmpRoot / ".minecraft" / "saves" / "SurvivalTest";
    fs::create_directories(worldDir / "region");
    fs::create_directories(worldDir / "entities");
    fs::create_directories(worldDir / "playerdata");

    // 1. Create level.dat with singleplayer Data.Player holding diamonds
    {
        auto root = NbtTag::makeCompound();
        auto data = NbtTag::makeCompound();
        data->set("LevelName", NbtTag::makeString("My Survival World"));
        data->set("DataVersion", NbtTag::makeInt(3955));
        data->set("GameType", NbtTag::makeInt(0));
        data->set("hardcore", NbtTag::makeByte(0));
        data->set("Difficulty", NbtTag::makeByte(2));
        data->set("allowCommands", NbtTag::makeByte(0));
        data->set("DayTime", NbtTag::makeLong(1234));
        data->set("SpawnX", NbtTag::makeInt(10));
        data->set("SpawnY", NbtTag::makeInt(64));
        data->set("SpawnZ", NbtTag::makeInt(-20));
        data->set("CustomModTag", NbtTag::makeString("preserve_me"));

        auto ver = NbtTag::makeCompound();
        ver->set("Name", NbtTag::makeString("1.21.4"));
        data->set("Version", ver);

        auto wgs = NbtTag::makeCompound();
        wgs->set("seed", NbtTag::makeLong(4242424242LL));
        data->set("WorldGenSettings", wgs);

        auto player = NbtTag::makeCompound();
        auto inv = NbtTag::makeList(TagType::Compound);
        auto stack = NbtTag::makeCompound();
        stack->set("id", NbtTag::makeString("minecraft:diamond"));
        stack->set("count", NbtTag::makeInt(16));
        inv->vList.push_back(stack);
        player->set("Inventory", inv);
        auto pos = NbtTag::makeList(TagType::Double);
        pos->vList.push_back(NbtTag::makeDouble(1.5));
        pos->vList.push_back(NbtTag::makeDouble(70.0));
        pos->vList.push_back(NbtTag::makeDouble(-3.5));
        player->set("Pos", pos);
        player->set("Health", NbtTag::makeFloat(20.0f));
        player->set("foodLevel", NbtTag::makeInt(20));
        player->set("XpLevel", NbtTag::makeInt(7));
        data->set("Player", player);

        root->set("Data", data);
        std::string err;
        CHECK(saveNbtFile(worldDir / "level.dat", "", root, CompressionFormat::Gzip, err));
    }

    // 2. Create region/r.0.0.mca with diamond blocks + chest containing diamonds + nested 1.20.5 shulker box!
    {
        auto chunk = NbtTag::makeCompound();
        chunk->set("DataVersion", NbtTag::makeInt(3955));
        chunk->set("xPos", NbtTag::makeInt(0));
        chunk->set("zPos", NbtTag::makeInt(0));

        auto sections = NbtTag::makeList(TagType::Compound);
        auto sec = NbtTag::makeCompound();
        sec->set("Y", NbtTag::makeByte(-3));
        auto bs = NbtTag::makeCompound();
        auto pal = NbtTag::makeList(TagType::Compound);
        pal->vList.push_back(makePaletteEntry("minecraft:deepslate"));
        pal->vList.push_back(makePaletteEntry("minecraft:deepslate_diamond_ore"));
        std::array<uint16_t, 4096> blocks{};
        blocks.fill(0);
        blocks[0] = 1;
        blocks[1] = 1;
        blocks[2] = 1;
        bs->set("palette", pal);
        bs->set("data", NbtTag::makeLongArray(makePackedData(blocks, 4, true)));
        sec->set("block_states", bs);
        sections->vList.push_back(sec);
        chunk->set("sections", sections);

        // Chest block entity with direct diamonds AND a shulker box containing diamonds (1.20.5 components)
        auto blockEntities = NbtTag::makeList(TagType::Compound);
        auto chest = NbtTag::makeCompound();
        chest->set("id", NbtTag::makeString("minecraft:chest"));
        chest->set("x", NbtTag::makeInt(5));
        chest->set("y", NbtTag::makeInt(64));
        chest->set("z", NbtTag::makeInt(5));
        auto chestItems = NbtTag::makeList(TagType::Compound);

        auto diaStack = NbtTag::makeCompound();
        diaStack->set("id", NbtTag::makeString("minecraft:diamond"));
        diaStack->set("count", NbtTag::makeInt(12));
        chestItems->vList.push_back(diaStack);

        auto shulker = NbtTag::makeCompound();
        shulker->set("id", NbtTag::makeString("minecraft:purple_shulker_box"));
        shulker->set("count", NbtTag::makeInt(1));
        auto comps = NbtTag::makeCompound();
        auto cont = NbtTag::makeList(TagType::Compound);
        auto slot0 = NbtTag::makeCompound();
        slot0->set("slot", NbtTag::makeInt(0));
        auto nestedDia = NbtTag::makeCompound();
        nestedDia->set("id", NbtTag::makeString("minecraft:diamond"));
        nestedDia->set("count", NbtTag::makeInt(64));
        slot0->set("item", nestedDia);
        cont->vList.push_back(slot0);
        comps->set("minecraft:container", cont);
        shulker->set("components", comps);
        chestItems->vList.push_back(shulker);

        chest->set("Items", chestItems);
        blockEntities->vList.push_back(chest);
        chunk->set("block_entities", blockEntities);

        RegionFile reg;
        std::string err;
        CHECK(reg.encodeChunk(0, "", chunk, err));
        CHECK(reg.save(worldDir / "region" / "r.0.0.mca", err));
    }

    // 3. Create entities/r.0.0.mca with a dropped diamond item entity
    {
        auto entChunk = NbtTag::makeCompound();
        auto entities = NbtTag::makeList(TagType::Compound);
        auto dropped = NbtTag::makeCompound();
        dropped->set("id", NbtTag::makeString("minecraft:item"));
        auto item = NbtTag::makeCompound();
        item->set("id", NbtTag::makeString("minecraft:diamond"));
        item->set("count", NbtTag::makeInt(5));
        dropped->set("Item", item);
        entities->vList.push_back(dropped);
        entChunk->set("Entities", entities);

        RegionFile reg;
        std::string err;
        CHECK(reg.encodeChunk(0, "", entChunk, err));
        CHECK(reg.save(worldDir / "entities" / "r.0.0.mca", err));
    }

    // 4. Create playerdata/uuid.dat with ender chest diamonds
    {
        auto pRoot = NbtTag::makeCompound();
        auto ender = NbtTag::makeList(TagType::Compound);
        auto st = NbtTag::makeCompound();
        st->set("id", NbtTag::makeString("minecraft:diamond"));
        st->set("Count", NbtTag::makeByte(3));
        ender->vList.push_back(st);
        pRoot->set("EnderItems", ender);

        std::string err;
        CHECK(saveNbtFile(worldDir / "playerdata" / "test-uuid.dat", "", pRoot, CompressionFormat::Gzip, err));
    }

    // Verify instance world discovery from parent instance root
    fs::path resolvedSaves;
    auto worlds = scanWorlds(tmpRoot, resolvedSaves);
    CHECK(worlds.size() == 1);
    CHECK(worlds[0].levelName == "My Survival World");
    CHECK(worlds[0].mcVersion == "1.21.4");
    CHECK(worlds[0].overworldRegions == 1);
    CHECK(worlds[0].entityRegions == 1);
    CHECK(worlds[0].playerDataFiles == 1);

    // Dry run
    TweakOptions opts;
    opts.worldDir         = worldDir;
    opts.dryRun           = true;
    opts.createBackup     = true;
    opts.replaceBlocks    = true;
    opts.findBlocksRaw    = "minecraft:diamond_ore, minecraft:deepslate_diamond_ore, minecraft:diamond_block";
    opts.replaceBlockWith = "minecraft:dirt";
    opts.replaceItems     = true;
    opts.findItemsRaw     = "minecraft:diamond";
    opts.replaceItemWith  = "minecraft:dirt";

    TweakStats dry = runWorldTweak(opts);
    CHECK(dry.success);
    CHECK(dry.blocksReplaced == 3);
    // Items: 12 (chest) + 64 (shulker) + 5 (dropped entity) + 3 (playerdata) + 16 (level.dat Player) = 100 across 5 stacks!
    CHECK(dry.itemStacksReplaced == 5);
    CHECK(dry.itemsTotalReplaced == 100);

    // Apply for real with backup
    opts.dryRun = false;
    TweakStats applied = runWorldTweak(opts);
    CHECK(applied.success);
    CHECK(applied.blocksReplaced == 3);
    CHECK(applied.itemsTotalReplaced == 100);
    CHECK(!applied.backupPath.empty() && fs::is_directory(applied.backupPath));

    // Re-running dry run should now report 0 blocks and 0 items remaining!
    opts.dryRun = true;
    TweakStats after = runWorldTweak(opts);
    CHECK(after.success);
    CHECK(after.blocksReplaced == 0);
    CHECK(after.itemsTotalReplaced == 0);

    // Verify chest & dropped item entity IDs were NOT corrupted!
    {
        RegionFile reg;
        std::string err, rn;
        NbtPtr cRoot;
        CHECK(reg.load(worldDir / "region" / "r.0.0.mca", err));
        CHECK(reg.decodeChunk(0, rn, cRoot, err));
        auto be = cRoot->find("block_entities")->vList[0];
        CHECK(be->getString("id") == "minecraft:chest");
        CHECK(be->find("Items")->vList[0]->getString("id") == "minecraft:dirt");
        CHECK(be->find("Items")->vList[1]->getString("id") == "minecraft:purple_shulker_box");
        auto shulkerItem = be->find("Items")->vList[1]->find("components")->find("minecraft:container")->vList[0]->find("item");
        CHECK(shulkerItem->getString("id") == "minecraft:dirt");
    }

    // Verify level.dat quick editor preserves custom tags
    {
        WorldLevelData lvl;
        std::string err;
        CHECK(loadWorldLevelData(worldDir, lvl, err));
        CHECK(lvl.levelName == "My Survival World");
        CHECK(lvl.hasSeed && lvl.seed == 4242424242LL);
        CHECK(lvl.hasPlayer && lvl.playerXpLevel == 7);

        lvl.allowCommands = true;
        lvl.gameType = 1;
        lvl.playerXpLevel = 99;
        CHECK(saveWorldLevelData(worldDir, lvl, err));

        std::string rn;
        NbtPtr rawRoot;
        CompressionFormat fmt = CompressionFormat::Auto;
        CHECK(loadNbtFile(worldDir / "level.dat", rn, rawRoot, fmt, err));
        auto data = rawRoot->find("Data");
        CHECK(data->getByte("allowCommands", 0) == 1);
        CHECK(data->getInt("GameType", 0) == 1);
        CHECK(data->getString("CustomModTag") == "preserve_me");
        CHECK(data->find("Player")->getInt("XpLevel", 0) == 99);
    }

    fs::remove_all(tmpRoot, ec);
    return 0;
}

} // namespace

int main() {
    if (testCompression() != 0) return 1;
    std::cout << "[PASS] Compression (Zlib + GZip)\n";

    if (testNbtRoundTrip() != 0) return 1;
    std::cout << "[PASS] NBT 13-tag round-trip\n";

    if (testModernBlockReplacementAndDedup() != 0) return 1;
    std::cout << "[PASS] Modern 1.18+ padded block replacement, palette dedup & collapse\n";

    if (testSpanning114BlockReplacement() != 0) return 1;
    std::cout << "[PASS] 1.13-1.15 spanning bit-packed block replacement\n";

    if (testLegacyPre113BlockReplacement() != 0) return 1;
    std::cout << "[PASS] Legacy pre-1.13 block replacement\n";

    if (testEndToEndWorldTweak() != 0) return 1;
    std::cout << "[PASS] End-to-end world discovery, block/item tweak, backup & level.dat editor\n";

    std::cout << "ALL CORE TESTS PASSED!\n";
    return 0;
}
