#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <windows.h>
#include <commctrl.h>

#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "core/nbt.h"
#include "core/tweaker.h"
#include "core/world.h"

namespace ender {

struct NbtTreeNodeRef {
    NbtPtr      tag;
    NbtPtr      parent;
    std::string key;
    size_t      listIndex        = 0;
    bool        isListElement    = false;
    bool        childrenExpanded = false;
};

class MainWindow {
public:
    MainWindow();
    ~MainWindow();

    bool create(HINSTANCE hInst, int nCmdShow);
    HWND handle() const { return hwnd_; }

private:
    static LRESULT CALLBACK staticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK tabPageWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT wndProc(UINT msg, WPARAM wp, LPARAM lp);

    int  S(int px) const;
    void createFonts();
    void createControls();
    void createTab0Controls();
    void createTab1Controls();
    void createTab2Controls();
    void layoutControls(int clientW, int clientH);
    void applyFont(HWND hCtrl, bool mono = false);
    void setStatus(const std::wstring& text);

    // Instance & world management
    void populateDetectedInstances();
    void setInstanceFolder(const std::filesystem::path& path);
    void refreshWorlds();
    void onWorldSelected(int index);
    const WorldInfo* currentWorld() const;
    bool browseForFolder(std::filesystem::path& outPath);

    // Tab 0: Replace Loaded Blocks & Items
    void applyPresetSelection(int presetIdx);
    void updateReplacerEnableState();
    void startTweakOperation(bool dryRun);
    void cancelTweakOperation();
    void appendLogLine(const std::wstring& line);
    void setBusyUi(bool busy);

    // Tab 1: World NBT (level.dat)
    void loadLevelDatIntoUi();
    void saveLevelDatFromUi();

    // Tab 2: NBT Tree Explorer
    void populateDatFileCombo();
    void loadDatFileIntoTree(const std::filesystem::path& path);
    void populateTreeChildren(HTREEITEM hParent, NbtTreeNodeRef* parentRef);
    void onTreeSelectionChanged(HTREEITEM hItem);
    void updateSelectedNbtTag();
    void deleteSelectedNbtTag();
    void saveCurrentDatFile();
    bool browseForDatFile(std::filesystem::path& outPath);

    // Helpers
    std::wstring getControlText(HWND hCtrl) const;
    void setControlText(HWND hCtrl, const std::wstring& text);
    bool isChecked(HWND hCtrl) const;
    void setChecked(HWND hCtrl, bool checked);

    HINSTANCE hInst_     = nullptr;
    HWND      hwnd_      = nullptr;
    HICON     hIconBig_  = nullptr;
    HICON     hIconSm_   = nullptr;
    HFONT     hFontUi_   = nullptr;
    HFONT     hFontBold_ = nullptr;
    HFONT     hFontMono_ = nullptr;
    HBRUSH    hBrushTab_ = nullptr;
    int       dpi_       = 96;

    // Top bar
    HWND hLblInstance_   = nullptr;
    HWND hEditInstance_  = nullptr;
    HWND hBtnBrowse_     = nullptr;
    HWND hBtnRefresh_    = nullptr;
    HWND hLblDetected_   = nullptr;
    HWND hComboDetected_ = nullptr;
    HWND hLblWorldCount_ = nullptr;

    // Left pane: worlds
    HWND hLblWorlds_     = nullptr;
    HWND hListWorlds_    = nullptr;
    HWND hBtnOpenWorld_  = nullptr;
    HWND hBtnBackup_     = nullptr;

    // Right pane: tabs + status bar
    HWND hTab_           = nullptr;
    HWND hStatus_        = nullptr;
    HWND hPage0_         = nullptr;
    HWND hPage1_         = nullptr;
    HWND hPage2_         = nullptr;
    int  activeTab_      = 0;

    // Tab 0 controls
    HWND hT0Banner_        = nullptr;
    HWND hT0LblPreset_     = nullptr;
    HWND hT0ComboPreset_   = nullptr;
    HWND hT0BtnPreset_     = nullptr;
    HWND hT0GrpBlocks_     = nullptr;
    HWND hT0ChkBlocks_     = nullptr;
    HWND hT0LblFindBlk_    = nullptr;
    HWND hT0EditFindBlk_   = nullptr;
    HWND hT0LblReplBlk_    = nullptr;
    HWND hT0EditReplBlk_   = nullptr;
    HWND hT0ChkOverworld_  = nullptr;
    HWND hT0ChkNether_     = nullptr;
    HWND hT0ChkEnd_        = nullptr;
    HWND hT0ChkCleanBE_    = nullptr;
    HWND hT0GrpItems_      = nullptr;
    HWND hT0ChkItems_      = nullptr;
    HWND hT0LblFindItm_    = nullptr;
    HWND hT0EditFindItm_   = nullptr;
    HWND hT0LblReplItm_    = nullptr;
    HWND hT0EditReplItm_   = nullptr;
    HWND hT0ChkContainers_ = nullptr;
    HWND hT0ChkEntities_   = nullptr;
    HWND hT0ChkPlayers_    = nullptr;
    HWND hT0ChkBackup_     = nullptr;
    HWND hT0BtnPreview_    = nullptr;
    HWND hT0BtnApply_      = nullptr;
    HWND hT0BtnCancel_     = nullptr;
    HWND hT0Progress_      = nullptr;
    HWND hT0Log_           = nullptr;

    // Tab 1 controls (level.dat)
    HWND hT1GrpWorld_      = nullptr;
    HWND hT1LblName_       = nullptr;
    HWND hT1EditName_      = nullptr;
    HWND hT1LblMode_       = nullptr;
    HWND hT1ComboMode_     = nullptr;
    HWND hT1LblDiff_       = nullptr;
    HWND hT1ComboDiff_     = nullptr;
    HWND hT1ChkCheats_     = nullptr;
    HWND hT1ChkHardcore_   = nullptr;
    HWND hT1ChkDiffLock_   = nullptr;
    HWND hT1ChkRain_       = nullptr;
    HWND hT1ChkThunder_    = nullptr;
    HWND hT1LblDayTime_    = nullptr;
    HWND hT1EditDayTime_   = nullptr;
    HWND hT1BtnMorning_    = nullptr;
    HWND hT1BtnNoon_       = nullptr;
    HWND hT1BtnMidnight_   = nullptr;
    HWND hT1LblSpawn_      = nullptr;
    HWND hT1EditSpawnX_    = nullptr;
    HWND hT1EditSpawnY_    = nullptr;
    HWND hT1EditSpawnZ_    = nullptr;
    HWND hT1LblSeed_       = nullptr;
    HWND hT1EditSeed_      = nullptr;
    HWND hT1GrpPlayer_     = nullptr;
    HWND hT1LblPlrPos_     = nullptr;
    HWND hT1EditPlrX_      = nullptr;
    HWND hT1EditPlrY_      = nullptr;
    HWND hT1EditPlrZ_      = nullptr;
    HWND hT1LblHealth_     = nullptr;
    HWND hT1EditHealth_    = nullptr;
    HWND hT1LblFood_       = nullptr;
    HWND hT1EditFood_      = nullptr;
    HWND hT1LblXp_         = nullptr;
    HWND hT1EditXp_        = nullptr;
    HWND hT1LblPlrMode_    = nullptr;
    HWND hT1ComboPlrMode_  = nullptr;
    HWND hT1BtnReload_     = nullptr;
    HWND hT1BtnSave_       = nullptr;

    // Tab 2 controls (NBT Tree Explorer)
    HWND hT2LblFile_       = nullptr;
    HWND hT2ComboFile_     = nullptr;
    HWND hT2BtnLoad_       = nullptr;
    HWND hT2BtnBrowse_     = nullptr;
    HWND hT2BtnSave_       = nullptr;
    HWND hT2Tree_          = nullptr;
    HWND hT2LblInfo_       = nullptr;
    HWND hT2EditVal_       = nullptr;
    HWND hT2BtnUpdate_     = nullptr;
    HWND hT2BtnDelete_     = nullptr;

    // Application state
    std::vector<DetectedInstance> detectedInstances_;
    std::filesystem::path         instancePath_;
    std::filesystem::path         resolvedSavesDir_;
    std::vector<WorldInfo>        worlds_;
    int                           selectedWorldIdx_ = -1;
    WorldLevelData                loadedLevelData_;
    bool                          hasLoadedLevelData_ = false;

    // NBT Explorer state
    std::vector<std::filesystem::path>             worldDatFiles_;
    std::filesystem::path                          openDatPath_;
    std::string                                    openDatRootName_;
    NbtPtr                                         openDatRoot_;
    CompressionFormat                              openDatFmt_ = CompressionFormat::Gzip;
    bool                                           openDatDirty_ = false;
    std::vector<std::unique_ptr<NbtTreeNodeRef>>   treeNodePool_;
    HTREEITEM                                      selectedTreeItem_ = nullptr;

    // Background worker state
    std::thread       workerThread_;
    std::atomic<bool> workerBusy_{false};
    std::atomic<bool> workerCancel_{false};
};

} // namespace ender
