# Ender — Minecraft World NBT Tweaker

A fast, portable native Windows (**Win32 API**) desktop app for selecting your Minecraft instance folder and tweaking world NBT data — including replacing blocks and items across **already-loaded** chunks, containers, entities, and player inventories (for example, turning all loaded diamonds into dirt).

> **Note:** Block and item replacement operates on **already-loaded / generated world data on disk** (`region/*.mca`, `DIM-1/region/*.mca`, `DIM1/region/*.mca`, `entities/*.mca`, `playerdata/*.dat`, and `level.dat`). Newly generated chunks created after running Ender will follow normal Minecraft world generation.

## Features

- **Native Win32 API UI** — Single standalone `Ender.exe` with zero runtime dependencies, Windows visual styles (Common Controls v6), HiDPI awareness, and an embedded Minecraft **Ender Pearl** application icon (`assets/ender.ico`).
- **Minecraft Instance & World Selector** — Browse any `.minecraft`, Prism Launcher, MultiMC, Modrinth App, CurseForge, `saves/`, or individual world folder, or pick from auto-detected instances.
- **Loaded Block & Item Replacer**
  - Built-in presets including **Diamonds → Dirt (Ores, Blocks & Items)**, **All Ores → Stone**, **Lava → Water**, **Drain Water → Air**, **Bedrock → Deepslate**, and **Ancient Debris → Netherrack**.
  - Custom comma-separated block/item IDs with `*` wildcard support and optional blockstate properties (e.g. `minecraft:oak_stairs[facing=north,half=top]`).
  - Supports **1.18–1.21+** (`sections[].block_states`), **1.16–1.17** (`Level.Sections` non-spanning), **1.13–1.15** (`Level.Sections` spanning), and **pre-1.13** legacy numeric block arrays, with lossless palette deduplication and stale block entity cleanup.
  - Recursively replaces items in loaded chests/containers (including nested shulker boxes & bundles in both 1.20.5+ Data Components and pre-1.20.5 NBT), loaded entities (`entities/*.mca`), `playerdata/*.dat`, and singleplayer `level.dat` (`Data.Player`).
  - **Dry Run / Preview Scan**, automatic **World Backup** before modifying, and responsive cancellation.
- **World NBT Quick Tweaker (`level.dat`)** — Edit World Name, Game Mode, Difficulty, Cheats (`allowCommands`), Hardcore, Weather, DayTime, Spawn coordinates, World Seed, and Singleplayer Player position/health/food/XP while preserving all unrelated/modded NBT tags.
- **NBT Tree Explorer** — Inspect, edit, delete, and save tags in `level.dat`, `playerdata/*.dat`, `data/*.dat`, or any `.dat`/`.nbt` file.

## Downloading a Pre-built Binary

Every push to `main` builds a portable Windows x64 `Ender.exe` via GitHub Actions (`.github/workflows/build.yml`).
Open the **Actions** tab → latest **Build Ender (Windows x64)** run → download the **`Ender-Windows-x64`** artifact.

## Building from Source

### Windows (Visual Studio / MSVC)

```powershell
# (Optional) Re-download Minecraft Ender Pearl texture and rebuild assets/ender.ico
python scripts/make_icon.py --download

cmake -B build -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

The standalone binary is produced at `build/Release/Ender.exe`.

### Cross-Compiling on Linux (MinGW-w64)

```bash
cmake -B build-win64 -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build-win64 -j
```

### Running Core Unit Tests on Linux

```bash
cmake -B build-linux -DCMAKE_BUILD_TYPE=Release
cmake --build build-linux -j
ctest --test-dir build-linux --output-on-failure
```
