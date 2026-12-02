#include "ui/main_window.h"
#include "ui/resource.h"

#include <commdlg.h>
#include <objbase.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <iomanip>
#include <sstream>

namespace ender {

namespace fs = std::filesystem;

namespace {

constexpr wchar_t kMainWindowClass[] = L"EnderMainWindowClass";
constexpr wchar_t kTabPageClass[]    = L"EnderTabPageClass";

struct ProgressPayload {
    int          percent;
    std::wstring status;
};

std::wstring toWide(const std::string& utf8) {
    if (utf8.empty()) return {};
    int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    if (needed <= 0) return {};
    std::wstring out(static_cast<size_t>(needed), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), &out[0], needed);
    return out;
}

std::string toUtf8(const std::wstring& wide) {
    if (wide.empty()) return {};
    int needed = WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), nullptr, 0, nullptr, nullptr);
    if (needed <= 0) return {};
    std::string out(static_cast<size_t>(needed), '\0');
    WideCharToMultiByte(CP_UTF8, 0, wide.data(), static_cast<int>(wide.size()), &out[0], needed, nullptr, nullptr);
    return out;
}

std::wstring normalizeCrlf(const std::wstring& s) {
    std::wstring out;
    out.reserve(s.size() + 16);
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == L'\n' && (i == 0 || s[i - 1] != L'\r')) {
            out.push_back(L'\r');
        }
        out.push_back(s[i]);
    }
    return out;
}

int queryWindowDpi(HWND hwnd) {
    using GetDpiForWindowFn = UINT(WINAPI*)(HWND);
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
        auto fn = reinterpret_cast<GetDpiForWindowFn>(
            reinterpret_cast<void*>(GetProcAddress(user32, "GetDpiForWindow")));
        if (fn && hwnd) {
            UINT d = fn(hwnd);
            if (d >= 72) return static_cast<int>(d);
        }
    }
    HDC hdc = GetDC(hwnd);
    int dpi = hdc ? GetDeviceCaps(hdc, LOGPIXELSY) : 96;
    if (hdc) ReleaseDC(hwnd, hdc);
    return dpi > 0 ? dpi : 96;
}

std::wstring formatTreeNodeLabel(const std::string& label, const NbtPtr& tag) {
    if (!tag) return toWide(label);
    std::ostringstream oss;
    oss << "[" << tagTypeName(tag->type) << "] ";
    if (!label.empty()) {
        oss << label << ": ";
    }
    oss << tag->formatSummary();
    return toWide(oss.str());
}

} // namespace

MainWindow::MainWindow() = default;

MainWindow::~MainWindow() {
    workerCancel_.store(true);
    if (workerThread_.joinable()) {
        workerThread_.join();
    }
    if (hFontUi_)   DeleteObject(hFontUi_);
    if (hFontBold_) DeleteObject(hFontBold_);
    if (hFontMono_) DeleteObject(hFontMono_);
    if (hIconBig_)  DestroyIcon(hIconBig_);
    if (hIconSm_)   DestroyIcon(hIconSm_);
}

int MainWindow::S(int px) const {
    return MulDiv(px, dpi_, 96);
}

bool MainWindow::create(HINSTANCE hInst, int nCmdShow) {
    hInst_ = hInst;
    hBrushTab_ = GetSysColorBrush(COLOR_WINDOW);

    // Load Minecraft Ender Pearl icon at large & small system metrics sizes
    hIconBig_ = static_cast<HICON>(LoadImageW(
        hInst_, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    hIconSm_ = static_cast<HICON>(LoadImageW(
        hInst_, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));

    WNDCLASSEXW wc{};
    wc.cbSize        = sizeof(wc);
    wc.style         = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc   = &MainWindow::staticWndProc;
    wc.hInstance     = hInst_;
    wc.hIcon         = hIconBig_;
    wc.hIconSm       = hIconSm_;
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = kMainWindowClass;
    if (!RegisterClassExW(&wc)) {
        return false;
    }

    WNDCLASSEXW tc{};
    tc.cbSize        = sizeof(tc);
    tc.style         = CS_HREDRAW | CS_VREDRAW;
    tc.lpfnWndProc   = &MainWindow::tabPageWndProc;
    tc.hInstance     = hInst_;
    tc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    tc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_WINDOW + 1);
    tc.lpszClassName = kTabPageClass;
    RegisterClassExW(&tc);

    dpi_ = queryWindowDpi(nullptr);
    int winW = S(1040);
    int winH = S(720);

    hwnd_ = CreateWindowExW(
        0,
        kMainWindowClass,
        L"Ender \u2014 Minecraft World NBT Tweaker",
        WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
        CW_USEDEFAULT, CW_USEDEFAULT,
        winW, winH,
        nullptr, nullptr, hInst_, this);

    if (!hwnd_) {
        return false;
    }

    if (hIconBig_) SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hIconBig_));
    if (hIconSm_)  SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hIconSm_));

    ShowWindow(hwnd_, nCmdShow);
    UpdateWindow(hwnd_);
    return true;
}

LRESULT CALLBACK MainWindow::staticWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    MainWindow* self = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        self = static_cast<MainWindow*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        self->hwnd_ = hwnd;
    } else {
        self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }

    if (self) {
        return self->wndProc(msg, wp, lp);
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT CALLBACK MainWindow::tabPageWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_COMMAND:
        case WM_NOTIFY:
            return SendMessageW(GetParent(hwnd), msg, wp, lp);
        case WM_CTLCOLORSTATIC:
        case WM_CTLCOLORBTN: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetBkMode(hdc, OPAQUE);
            SetBkColor(hdc, GetSysColor(COLOR_WINDOW));
            SetTextColor(hdc, GetSysColor(COLOR_WINDOWTEXT));
            return reinterpret_cast<LRESULT>(GetSysColorBrush(COLOR_WINDOW));
        }
        default:
            return DefWindowProcW(hwnd, msg, wp, lp);
    }
}

void MainWindow::createFonts() {
    if (hFontUi_)   { DeleteObject(hFontUi_);   hFontUi_ = nullptr; }
    if (hFontBold_) { DeleteObject(hFontBold_); hFontBold_ = nullptr; }
    if (hFontMono_) { DeleteObject(hFontMono_); hFontMono_ = nullptr; }

    NONCLIENTMETRICSW ncm{};
    ncm.cbSize = sizeof(ncm);
    LOGFONTW lf{};
    if (SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        lf = ncm.lfMessageFont;
    } else {
        wcscpy_s(lf.lfFaceName, L"Segoe UI");
    }
    lf.lfHeight = -MulDiv(9, dpi_, 72);
    lf.lfWeight = FW_NORMAL;
    hFontUi_ = CreateFontIndirectW(&lf);

    LOGFONTW lfBold = lf;
    lfBold.lfWeight = FW_SEMIBOLD;
    hFontBold_ = CreateFontIndirectW(&lfBold);

    LOGFONTW lfMono{};
    lfMono.lfHeight = -MulDiv(9, dpi_, 72);
    lfMono.lfWeight = FW_NORMAL;
    lfMono.lfPitchAndFamily = FIXED_PITCH | FF_MODERN;
    wcscpy_s(lfMono.lfFaceName, L"Consolas");
    hFontMono_ = CreateFontIndirectW(&lfMono);
}

void MainWindow::applyFont(HWND hCtrl, bool mono) {
    if (hCtrl) {
        SendMessageW(hCtrl, WM_SETFONT,
                     reinterpret_cast<WPARAM>(mono ? hFontMono_ : hFontUi_), TRUE);
    }
}

void MainWindow::createControls() {
    dpi_ = queryWindowDpi(hwnd_);
    createFonts();

    auto cid = [](int id) -> HMENU { return reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)); };

    // Top bar: Instance folder & Auto-detected launchers
    hLblInstance_ = CreateWindowExW(0, L"STATIC", L"MC Instance:",
        WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE, 0, 0, 0, 0, hwnd_, nullptr, hInst_, nullptr);
    hEditInstance_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | ES_AUTOHSCROLL,
        0, 0, 0, 0, hwnd_, cid(IDC_EDIT_INSTANCE), hInst_, nullptr);
    hBtnBrowse_ = CreateWindowExW(0, L"BUTTON", L"Browse...",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 0, 0, hwnd_, cid(IDC_BTN_BROWSE), hInst_, nullptr);
    hBtnRefresh_ = CreateWindowExW(0, L"BUTTON", L"Refresh",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 0, 0, hwnd_, cid(IDC_BTN_REFRESH), hInst_, nullptr);

    hLblDetected_ = CreateWindowExW(0, L"STATIC", L"Detected:",
        WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE, 0, 0, 0, 0, hwnd_, nullptr, hInst_, nullptr);
    hComboDetected_ = CreateWindowExW(0, L"COMBOBOX", L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL,
        0, 0, 0, 0, hwnd_, cid(IDC_COMBO_DETECTED), hInst_, nullptr);
    hLblWorldCount_ = CreateWindowExW(0, L"STATIC", L"Select a Minecraft instance folder to list worlds.",
        WS_CHILD | WS_VISIBLE | SS_CENTERIMAGE,
        0, 0, 0, 0, hwnd_, cid(IDC_STATIC_WORLD_CNT), hInst_, nullptr);

    // Left pane: Worlds list
    hLblWorlds_ = CreateWindowExW(0, L"STATIC", L"Worlds in Instance",
        WS_CHILD | WS_VISIBLE, 0, 0, 0, 0, hwnd_, nullptr, hInst_, nullptr);
    hListWorlds_ = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS,
        0, 0, 0, 0, hwnd_, cid(IDC_LIST_WORLDS), hInst_, nullptr);
    ListView_SetExtendedListViewStyle(hListWorlds_,
        LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER);

    auto addCol = [&](int idx, const wchar_t* title, int width) {
        LVCOLUMNW col{};
        col.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
        col.pszText = const_cast<wchar_t*>(title);
        col.cx = S(width);
        col.iSubItem = idx;
        ListView_InsertColumn(hListWorlds_, idx, &col);
    };
    addCol(0, L"World",   135);
    addCol(1, L"Version", 72);
    addCol(2, L"Mode",    68);
    addCol(3, L"Regions", 56);

    hBtnOpenWorld_ = CreateWindowExW(0, L"BUTTON", L"Open Folder",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 0, 0, hwnd_, cid(IDC_BTN_OPEN_WORLD), hInst_, nullptr);
    hBtnBackup_ = CreateWindowExW(0, L"BUTTON", L"Backup World",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON,
        0, 0, 0, 0, hwnd_, cid(IDC_BTN_BACKUP_WORLD), hInst_, nullptr);

    // Right pane: Tab Control + 3 tab pages
    hTab_ = CreateWindowExW(0, WC_TABCONTROLW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | WS_CLIPSIBLINGS,
        0, 0, 0, 0, hwnd_, cid(IDC_TAB_MAIN), hInst_, nullptr);

    auto addTab = [&](int idx, const wchar_t* title) {
        TCITEMW item{};
        item.mask = TCIF_TEXT;
        item.pszText = const_cast<wchar_t*>(title);
        TabCtrl_InsertItem(hTab_, idx, &item);
    };
    addTab(0, L"Replace Loaded Blocks / Items");
    addTab(1, L"World NBT (level.dat)");
    addTab(2, L"NBT Tree Explorer");

    hPage0_ = CreateWindowExW(WS_EX_CONTROLPARENT, kTabPageClass, L"",
        WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, 0, 0, hwnd_, nullptr, hInst_, nullptr);
    hPage1_ = CreateWindowExW(WS_EX_CONTROLPARENT, kTabPageClass, L"",
        WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, hwnd_, nullptr, hInst_, nullptr);
    hPage2_ = CreateWindowExW(WS_EX_CONTROLPARENT, kTabPageClass, L"",
        WS_CHILD | WS_CLIPCHILDREN, 0, 0, 0, 0, hwnd_, nullptr, hInst_, nullptr);

    // Status bar
    hStatus_ = CreateWindowExW(0, STATUSCLASSNAMEW, L"Ready",
        WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
        0, 0, 0, 0, hwnd_, cid(IDC_STATUSBAR), hInst_, nullptr);

    for (HWND h : {hLblInstance_, hEditInstance_, hBtnBrowse_, hBtnRefresh_,
                   hLblDetected_, hComboDetected_, hLblWorldCount_,
                   hListWorlds_, hBtnOpenWorld_, hBtnBackup_, hTab_, hStatus_}) {
        applyFont(h);
    }
    SendMessageW(hLblWorlds_, WM_SETFONT, reinterpret_cast<WPARAM>(hFontBold_), TRUE);

    createTab0Controls();
    createTab1Controls();
    createTab2Controls();

    // Initialize default preset (Diamonds -> Dirt)
    SendMessageW(hT0ComboPreset_, CB_SETCURSEL, 0, 0);
    applyPresetSelection(0);
    updateReplacerEnableState();

    // Auto-detect Minecraft installations
    populateDetectedInstances();
}

void MainWindow::createTab0Controls() {
    auto mk = [&](DWORD exStyle, const wchar_t* cls, const wchar_t* text, DWORD style, int id) -> HWND {
        HWND h = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style,
                                 0, 0, 0, 0, hPage0_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst_, nullptr);
        applyFont(h);
        return h;
    };

    hT0Banner_ = mk(0, L"STATIC",
        L"Loaded-data tweaker: only affects already-loaded/generated chunks, containers, entities, and saved players on disk.",
        SS_LEFT, 0);
    SendMessageW(hT0Banner_, WM_SETFONT, reinterpret_cast<WPARAM>(hFontBold_), TRUE);

    hT0LblPreset_   = mk(0, L"STATIC", L"Quick Preset:", SS_CENTERIMAGE, 0);
    hT0ComboPreset_ = mk(0, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, IDC_COMBO_PRESET);
    hT0BtnPreset_   = mk(0, L"BUTTON", L"Load Preset", WS_TABSTOP | BS_PUSHBUTTON, IDC_BTN_LOAD_PRESET);

    for (const auto& preset : getBuiltInPresets()) {
        std::wstring name = toWide(preset.name);
        SendMessageW(hT0ComboPreset_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
    }

    // Group 1: Blocks in Loaded Chunks
    hT0GrpBlocks_    = mk(0, L"BUTTON", L"Block Replacement (Loaded Chunks in region/*.mca)", BS_GROUPBOX, 0);
    hT0ChkBlocks_    = mk(0, L"BUTTON", L"Replace blocks in loaded chunks", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_CHK_REPLACE_BLOCKS);
    hT0LblFindBlk_   = mk(0, L"STATIC", L"Find Block ID(s):", SS_CENTERIMAGE, 0);
    hT0EditFindBlk_  = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_EDIT_FIND_BLOCKS);
    hT0LblReplBlk_   = mk(0, L"STATIC", L"Replace With:", SS_CENTERIMAGE, 0);
    hT0EditReplBlk_  = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_EDIT_REPLACE_BLOCK);
    hT0ChkOverworld_ = mk(0, L"BUTTON", L"Overworld", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_CHK_DIM_OVERWORLD);
    hT0ChkNether_    = mk(0, L"BUTTON", L"Nether (DIM-1)", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_CHK_DIM_NETHER);
    hT0ChkEnd_       = mk(0, L"BUTTON", L"The End (DIM1)", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_CHK_DIM_END);
    hT0ChkCleanBE_   = mk(0, L"BUTTON", L"Clean stale block entities", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_CHK_CLEAN_BE);

    setChecked(hT0ChkOverworld_, true);
    setChecked(hT0ChkNether_, true);
    setChecked(hT0ChkEnd_, true);
    setChecked(hT0ChkCleanBE_, true);

    // Group 2: Items in Loaded Containers, Entities & Players
    hT0GrpItems_     = mk(0, L"BUTTON", L"Item Replacement (Loaded Chests, Dropped Entities & Saved Players)", BS_GROUPBOX, 0);
    hT0ChkItems_     = mk(0, L"BUTTON", L"Replace items in loaded inventories & entities", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_CHK_REPLACE_ITEMS);
    hT0LblFindItm_   = mk(0, L"STATIC", L"Find Item ID(s):", SS_CENTERIMAGE, 0);
    hT0EditFindItm_  = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_EDIT_FIND_ITEMS);
    hT0LblReplItm_   = mk(0, L"STATIC", L"Replace With:", SS_CENTERIMAGE, 0);
    hT0EditReplItm_  = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_EDIT_REPLACE_ITEM);
    hT0ChkContainers_= mk(0, L"BUTTON", L"Chests / Containers", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_CHK_SCOPE_CONTAINERS);
    hT0ChkEntities_  = mk(0, L"BUTTON", L"Loaded Entities (.mca)", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_CHK_SCOPE_ENTITIES);
    hT0ChkPlayers_   = mk(0, L"BUTTON", L"Players (level.dat & playerdata)", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_CHK_SCOPE_PLAYERS);

    setChecked(hT0ChkContainers_, true);
    setChecked(hT0ChkEntities_, true);
    setChecked(hT0ChkPlayers_, true);

    // Safety & execution controls
    hT0ChkBackup_  = mk(0, L"BUTTON", L"Create backup before applying", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_CHK_BACKUP);
    setChecked(hT0ChkBackup_, true);

    hT0BtnPreview_ = mk(0, L"BUTTON", L"Preview / Scan (Dry Run)", WS_TABSTOP | BS_PUSHBUTTON, IDC_BTN_PREVIEW);
    hT0BtnApply_   = mk(0, L"BUTTON", L"Apply Changes", WS_TABSTOP | BS_DEFPUSHBUTTON, IDC_BTN_APPLY);
    hT0BtnCancel_  = mk(0, L"BUTTON", L"Cancel", WS_TABSTOP | BS_PUSHBUTTON | WS_DISABLED, IDC_BTN_CANCEL);

    hT0Progress_ = CreateWindowExW(0, PROGRESS_CLASSW, L"",
        WS_CHILD | WS_VISIBLE | PBS_SMOOTH, 0, 0, 0, 0, hPage0_,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_PROGRESS)), hInst_, nullptr);
    SendMessageW(hT0Progress_, PBM_SETRANGE, 0, MAKELPARAM(0, 100));

    hT0Log_ = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT",
        L"Select a world on the left, pick a preset or enter block/item IDs (comma-separated, * wildcards supported),\r\n"
        L"then click 'Preview / Scan (Dry Run)' or 'Apply Changes'.\r\n",
        WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_HSCROLL | ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL,
        0, 0, 0, 0, hPage0_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_EDIT_LOG)), hInst_, nullptr);
    applyFont(hT0Log_, true);
}

void MainWindow::createTab1Controls() {
    auto mk = [&](DWORD exStyle, const wchar_t* cls, const wchar_t* text, DWORD style, int id) -> HWND {
        HWND h = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style,
                                 0, 0, 0, 0, hPage1_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst_, nullptr);
        applyFont(h);
        return h;
    };

    hT1GrpWorld_    = mk(0, L"BUTTON", L"World Properties (level.dat -> Data)", BS_GROUPBOX, 0);
    hT1LblName_     = mk(0, L"STATIC", L"World Name:", SS_CENTERIMAGE, 0);
    hT1EditName_    = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_LVL_NAME);
    hT1LblMode_     = mk(0, L"STATIC", L"Game Mode:", SS_CENTERIMAGE, 0);
    hT1ComboMode_   = mk(0, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, IDC_LVL_GAMEMODE);
    hT1LblDiff_     = mk(0, L"STATIC", L"Difficulty:", SS_CENTERIMAGE, 0);
    hT1ComboDiff_   = mk(0, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, IDC_LVL_DIFFICULTY);

    for (const wchar_t* m : {L"Survival (0)", L"Creative (1)", L"Adventure (2)", L"Spectator (3)"}) {
        SendMessageW(hT1ComboMode_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m));
    }
    for (const wchar_t* d : {L"Peaceful (0)", L"Easy (1)", L"Normal (2)", L"Hard (3)"}) {
        SendMessageW(hT1ComboDiff_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(d));
    }

    hT1ChkCheats_   = mk(0, L"BUTTON", L"Allow Commands (Cheats)", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_LVL_CHEATS);
    hT1ChkHardcore_ = mk(0, L"BUTTON", L"Hardcore", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_LVL_HARDCORE);
    hT1ChkDiffLock_ = mk(0, L"BUTTON", L"Lock Difficulty", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_LVL_DIFF_LOCK);
    hT1ChkRain_     = mk(0, L"BUTTON", L"Raining", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_LVL_RAIN);
    hT1ChkThunder_  = mk(0, L"BUTTON", L"Thundering", WS_TABSTOP | BS_AUTOCHECKBOX, IDC_LVL_THUNDER);

    hT1LblDayTime_  = mk(0, L"STATIC", L"Day Time:", SS_CENTERIMAGE, 0);
    hT1EditDayTime_ = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_LVL_DAYTIME);
    hT1BtnMorning_  = mk(0, L"BUTTON", L"Morning", WS_TABSTOP | BS_PUSHBUTTON, IDC_LVL_TIME_MORNING);
    hT1BtnNoon_     = mk(0, L"BUTTON", L"Noon", WS_TABSTOP | BS_PUSHBUTTON, IDC_LVL_TIME_NOON);
    hT1BtnMidnight_ = mk(0, L"BUTTON", L"Midnight", WS_TABSTOP | BS_PUSHBUTTON, IDC_LVL_TIME_MIDNIGHT);

    hT1LblSpawn_    = mk(0, L"STATIC", L"Spawn X / Y / Z:", SS_CENTERIMAGE, 0);
    hT1EditSpawnX_  = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_LVL_SPAWN_X);
    hT1EditSpawnY_  = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_LVL_SPAWN_Y);
    hT1EditSpawnZ_  = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_LVL_SPAWN_Z);

    hT1LblSeed_     = mk(0, L"STATIC", L"World Seed:", SS_CENTERIMAGE, 0);
    hT1EditSeed_    = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_LVL_SEED);

    // Group 2: Singleplayer Data.Player
    hT1GrpPlayer_   = mk(0, L"BUTTON", L"Singleplayer Player (level.dat -> Data.Player)", BS_GROUPBOX, 0);
    hT1LblPlrPos_   = mk(0, L"STATIC", L"Pos X / Y / Z:", SS_CENTERIMAGE, 0);
    hT1EditPlrX_    = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_LVL_PLR_X);
    hT1EditPlrY_    = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_LVL_PLR_Y);
    hT1EditPlrZ_    = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_LVL_PLR_Z);

    hT1LblHealth_   = mk(0, L"STATIC", L"Health:", SS_CENTERIMAGE, 0);
    hT1EditHealth_  = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_LVL_PLR_HEALTH);
    hT1LblFood_     = mk(0, L"STATIC", L"Food:", SS_CENTERIMAGE, 0);
    hT1EditFood_    = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_LVL_PLR_FOOD);
    hT1LblXp_       = mk(0, L"STATIC", L"XP Level:", SS_CENTERIMAGE, 0);
    hT1EditXp_      = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_LVL_PLR_XP);
    hT1LblPlrMode_  = mk(0, L"STATIC", L"Player Mode:", SS_CENTERIMAGE, 0);
    hT1ComboPlrMode_= mk(0, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, IDC_LVL_PLR_MODE);
    for (const wchar_t* m : {L"Survival (0)", L"Creative (1)", L"Adventure (2)", L"Spectator (3)"}) {
        SendMessageW(hT1ComboPlrMode_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(m));
    }

    hT1BtnReload_ = mk(0, L"BUTTON", L"Reload level.dat", WS_TABSTOP | BS_PUSHBUTTON, IDC_BTN_LVL_RELOAD);
    hT1BtnSave_   = mk(0, L"BUTTON", L"Save level.dat", WS_TABSTOP | BS_PUSHBUTTON, IDC_BTN_LVL_SAVE);
}

void MainWindow::createTab2Controls() {
    auto mk = [&](DWORD exStyle, const wchar_t* cls, const wchar_t* text, DWORD style, int id) -> HWND {
        HWND h = CreateWindowExW(exStyle, cls, text, WS_CHILD | WS_VISIBLE | style,
                                 0, 0, 0, 0, hPage2_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), hInst_, nullptr);
        applyFont(h);
        return h;
    };

    hT2LblFile_   = mk(0, L"STATIC", L"NBT File:", SS_CENTERIMAGE, 0);
    hT2ComboFile_ = mk(0, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, IDC_COMBO_DAT_FILES);
    hT2BtnLoad_   = mk(0, L"BUTTON", L"Load", WS_TABSTOP | BS_PUSHBUTTON, IDC_BTN_DAT_LOAD);
    hT2BtnBrowse_ = mk(0, L"BUTTON", L"Open .dat...", WS_TABSTOP | BS_PUSHBUTTON, IDC_BTN_DAT_BROWSE);
    hT2BtnSave_   = mk(0, L"BUTTON", L"Save File", WS_TABSTOP | BS_PUSHBUTTON, IDC_BTN_DAT_SAVE);

    hT2Tree_ = CreateWindowExW(WS_EX_CLIENTEDGE, WC_TREEVIEWW, L"",
        WS_CHILD | WS_VISIBLE | WS_TABSTOP | TVS_HASBUTTONS | TVS_HASLINES | TVS_LINESATROOT | TVS_SHOWSELALWAYS,
        0, 0, 0, 0, hPage2_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TREE_NBT)), hInst_, nullptr);
    applyFont(hT2Tree_, true);

    hT2LblInfo_   = mk(0, L"STATIC", L"Select a tag to inspect or edit its value.", SS_CENTERIMAGE, IDC_STATIC_NBT_INFO);
    hT2EditVal_   = mk(WS_EX_CLIENTEDGE, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, IDC_EDIT_NBT_VAL);
    applyFont(hT2EditVal_, true);
    hT2BtnUpdate_ = mk(0, L"BUTTON", L"Update Tag", WS_TABSTOP | BS_PUSHBUTTON | WS_DISABLED, IDC_BTN_NBT_UPDATE);
    hT2BtnDelete_ = mk(0, L"BUTTON", L"Delete Tag", WS_TABSTOP | BS_PUSHBUTTON | WS_DISABLED, IDC_BTN_NBT_DELETE);
}

void MainWindow::layoutControls(int clientW, int clientH) {
    if (clientW <= 0 || clientH <= 0) return;

    // Status bar auto-sizes to bottom
    SendMessageW(hStatus_, WM_SIZE, 0, 0);
    RECT stRc{};
    GetWindowRect(hStatus_, &stRc);
    int statusH = stRc.bottom - stRc.top;

    const int pad = S(10);
    const int rowH = S(24);

    // Top bar row 1
    int y = S(8);
    int lblW = S(78);
    int btnBrowseW = S(84);
    int btnRefreshW = S(74);
    int editInstW = std::max(S(120), clientW - pad * 2 - lblW - btnBrowseW - btnRefreshW - S(16));

    MoveWindow(hLblInstance_,  pad, y, lblW, rowH, TRUE);
    MoveWindow(hEditInstance_, pad + lblW + S(4), y, editInstW, rowH, TRUE);
    MoveWindow(hBtnBrowse_,    pad + lblW + S(4) + editInstW + S(6), y, btnBrowseW, rowH, TRUE);
    MoveWindow(hBtnRefresh_,   pad + lblW + S(4) + editInstW + S(6) + btnBrowseW + S(6), y, btnRefreshW, rowH, TRUE);

    // Top bar row 2
    y += rowH + S(6);
    int comboDetW = std::clamp(clientW * 35 / 100, S(220), S(380));
    MoveWindow(hLblDetected_,   pad, y, lblW, rowH, TRUE);
    MoveWindow(hComboDetected_, pad + lblW + S(4), y, comboDetW, S(240), TRUE);
    int hintX = pad + lblW + S(4) + comboDetW + S(12);
    MoveWindow(hLblWorldCount_, hintX, y, std::max(S(100), clientW - hintX - pad), rowH, TRUE);

    // Main split area
    int bodyY = y + rowH + S(10);
    int bodyH = std::max(S(200), clientH - bodyY - statusH - S(8));

    int leftW = std::clamp(clientW * 33 / 100, S(260), S(370));
    int btnBottomH = S(28);
    int worldsHdrH = S(20);
    int listH = std::max(S(100), bodyH - worldsHdrH - btnBottomH - S(10));

    MoveWindow(hLblWorlds_,  pad, bodyY, leftW, worldsHdrH, TRUE);
    MoveWindow(hListWorlds_, pad, bodyY + worldsHdrH + S(2), leftW, listH, TRUE);

    int halfBtnW = (leftW - S(6)) / 2;
    int btnBottomY = bodyY + worldsHdrH + S(2) + listH + S(6);
    MoveWindow(hBtnOpenWorld_, pad, btnBottomY, halfBtnW, btnBottomH, TRUE);
    MoveWindow(hBtnBackup_,    pad + halfBtnW + S(6), btnBottomY, leftW - halfBtnW - S(6), btnBottomH, TRUE);

    // Right pane: Tab control
    int rightX = pad + leftW + S(10);
    int rightW = std::max(S(300), clientW - rightX - pad);
    MoveWindow(hTab_, rightX, bodyY, rightW, bodyH, TRUE);

    RECT tabRc{rightX, bodyY, rightX + rightW, bodyY + bodyH};
    TabCtrl_AdjustRect(hTab_, FALSE, &tabRc);
    int pX = tabRc.left + S(2);
    int pY = tabRc.top + S(2);
    int pW = std::max(S(200), static_cast<int>(tabRc.right - tabRc.left) - S(4));
    int pH = std::max(S(160), static_cast<int>(tabRc.bottom - tabRc.top) - S(4));

    MoveWindow(hPage0_, pX, pY, pW, pH, TRUE);
    MoveWindow(hPage1_, pX, pY, pW, pH, TRUE);
    MoveWindow(hPage2_, pX, pY, pW, pH, TRUE);

    // --- Layout Tab 0: Replace Loaded Blocks / Items ---
    {
        const int ip = S(10);
        const int cw = pW - ip * 2;
        int cy = S(8);

        MoveWindow(hT0Banner_, ip, cy, cw, S(30), TRUE);
        cy += S(32);

        int pLblW = S(82), pBtnW = S(92);
        int pCmbW = std::max(S(120), cw - pLblW - pBtnW - S(12));
        MoveWindow(hT0LblPreset_,   ip, cy, pLblW, rowH, TRUE);
        MoveWindow(hT0ComboPreset_, ip + pLblW + S(4), cy, pCmbW, S(240), TRUE);
        MoveWindow(hT0BtnPreset_,   ip + pLblW + S(4) + pCmbW + S(8), cy, pBtnW, rowH, TRUE);
        cy += rowH + S(8);

        // Group 1: Block replacement
        int g1H = S(128);
        MoveWindow(hT0GrpBlocks_, ip, cy, cw, g1H, TRUE);
        int gx = ip + S(12);
        int gw = cw - S(24);
        int gy = cy + S(20);
        MoveWindow(hT0ChkBlocks_, gx, gy, S(260), S(20), TRUE);
        gy += S(24);

        int flW = S(96);
        MoveWindow(hT0LblFindBlk_,  gx, gy, flW, rowH, TRUE);
        MoveWindow(hT0EditFindBlk_, gx + flW + S(4), gy, gw - flW - S(4), rowH, TRUE);
        gy += rowH + S(6);

        MoveWindow(hT0LblReplBlk_,  gx, gy, flW, rowH, TRUE);
        MoveWindow(hT0EditReplBlk_, gx + flW + S(4), gy, gw - flW - S(4), rowH, TRUE);
        gy += rowH + S(6);

        int dimW1 = S(92), dimW2 = S(112), dimW3 = S(112);
        MoveWindow(hT0ChkOverworld_, gx, gy, dimW1, S(20), TRUE);
        MoveWindow(hT0ChkNether_,    gx + dimW1, gy, dimW2, S(20), TRUE);
        MoveWindow(hT0ChkEnd_,       gx + dimW1 + dimW2, gy, dimW3, S(20), TRUE);
        MoveWindow(hT0ChkCleanBE_,   gx + dimW1 + dimW2 + dimW3, gy, std::max(S(100), gw - dimW1 - dimW2 - dimW3), S(20), TRUE);
        cy += g1H + S(8);

        // Group 2: Item replacement
        int g2H = S(128);
        MoveWindow(hT0GrpItems_, ip, cy, cw, g2H, TRUE);
        gy = cy + S(20);
        MoveWindow(hT0ChkItems_, gx, gy, S(320), S(20), TRUE);
        gy += S(24);

        MoveWindow(hT0LblFindItm_,  gx, gy, flW, rowH, TRUE);
        MoveWindow(hT0EditFindItm_, gx + flW + S(4), gy, gw - flW - S(4), rowH, TRUE);
        gy += rowH + S(6);

        MoveWindow(hT0LblReplItm_,  gx, gy, flW, rowH, TRUE);
        MoveWindow(hT0EditReplItm_, gx + flW + S(4), gy, gw - flW - S(4), rowH, TRUE);
        gy += rowH + S(6);

        int sc1 = S(136), sc2 = S(146);
        MoveWindow(hT0ChkContainers_, gx, gy, sc1, S(20), TRUE);
        MoveWindow(hT0ChkEntities_,   gx + sc1, gy, sc2, S(20), TRUE);
        MoveWindow(hT0ChkPlayers_,    gx + sc1 + sc2, gy, std::max(S(140), gw - sc1 - sc2), S(20), TRUE);
        cy += g2H + S(8);

        // Execution row
        int bCanW = S(72), bAppW = S(118), bPreW = S(162);
        int chkBkW = std::max(S(150), cw - bPreW - bAppW - bCanW - S(18));
        MoveWindow(hT0ChkBackup_,  ip, cy + S(3), chkBkW, S(22), TRUE);
        int bx = ip + cw - bCanW;
        MoveWindow(hT0BtnCancel_,  bx, cy, bCanW, S(28), TRUE);
        bx -= (bAppW + S(6));
        MoveWindow(hT0BtnApply_,   bx, cy, bAppW, S(28), TRUE);
        bx -= (bPreW + S(6));
        MoveWindow(hT0BtnPreview_, bx, cy, bPreW, S(28), TRUE);
        cy += S(34);

        MoveWindow(hT0Progress_, ip, cy, cw, S(16), TRUE);
        cy += S(22);

        int logH = std::max(S(60), pH - cy - S(8));
        MoveWindow(hT0Log_, ip, cy, cw, logH, TRUE);
    }

    // --- Layout Tab 1: World NBT (level.dat) ---
    {
        const int ip = S(10);
        const int cw = pW - ip * 2;
        int cy = S(10);

        int g1H = S(228);
        MoveWindow(hT1GrpWorld_, ip, cy, cw, g1H, TRUE);
        int gx = ip + S(12), gw = cw - S(24), gy = cy + S(22);
        int lw = S(96);

        MoveWindow(hT1LblName_,  gx, gy, lw, rowH, TRUE);
        MoveWindow(hT1EditName_, gx + lw + S(4), gy, gw - lw - S(4), rowH, TRUE);
        gy += rowH + S(8);

        int half = (gw - S(12)) / 2;
        MoveWindow(hT1LblMode_,   gx, gy, lw, rowH, TRUE);
        MoveWindow(hT1ComboMode_, gx + lw + S(4), gy, half - lw - S(4), S(160), TRUE);
        MoveWindow(hT1LblDiff_,   gx + half + S(12), gy, S(64), rowH, TRUE);
        MoveWindow(hT1ComboDiff_, gx + half + S(80), gy, gw - (half + S(80)), S(160), TRUE);
        gy += rowH + S(8);

        int c1 = S(165), c2 = S(85), c3 = S(112), c4 = S(75);
        MoveWindow(hT1ChkCheats_,   gx, gy, c1, S(20), TRUE);
        MoveWindow(hT1ChkHardcore_, gx + c1, gy, c2, S(20), TRUE);
        MoveWindow(hT1ChkDiffLock_, gx + c1 + c2, gy, c3, S(20), TRUE);
        MoveWindow(hT1ChkRain_,     gx + c1 + c2 + c3, gy, c4, S(20), TRUE);
        MoveWindow(hT1ChkThunder_,  gx + c1 + c2 + c3 + c4, gy, std::max(S(80), gw - c1 - c2 - c3 - c4), S(20), TRUE);
        gy += S(28);

        int tBtnW = S(68);
        int dtW = std::max(S(90), gw - lw - S(4) - tBtnW * 3 - S(18));
        MoveWindow(hT1LblDayTime_,  gx, gy, lw, rowH, TRUE);
        MoveWindow(hT1EditDayTime_, gx + lw + S(4), gy, dtW, rowH, TRUE);
        int tx = gx + lw + S(4) + dtW + S(6);
        MoveWindow(hT1BtnMorning_,  tx, gy, tBtnW, rowH, TRUE); tx += tBtnW + S(6);
        MoveWindow(hT1BtnNoon_,     tx, gy, tBtnW, rowH, TRUE); tx += tBtnW + S(6);
        MoveWindow(hT1BtnMidnight_, tx, gy, tBtnW, rowH, TRUE);
        gy += rowH + S(8);

        int spW = (gw - lw - S(16)) / 3;
        MoveWindow(hT1LblSpawn_,   gx, gy, lw, rowH, TRUE);
        MoveWindow(hT1EditSpawnX_, gx + lw + S(4), gy, spW, rowH, TRUE);
        MoveWindow(hT1EditSpawnY_, gx + lw + S(4) + spW + S(6), gy, spW, rowH, TRUE);
        MoveWindow(hT1EditSpawnZ_, gx + lw + S(4) + (spW + S(6)) * 2, gy, spW, rowH, TRUE);
        gy += rowH + S(8);

        MoveWindow(hT1LblSeed_,  gx, gy, lw, rowH, TRUE);
        MoveWindow(hT1EditSeed_, gx + lw + S(4), gy, gw - lw - S(4), rowH, TRUE);

        cy += g1H + S(12);

        // Group 2: Singleplayer Player
        int g2H = S(132);
        MoveWindow(hT1GrpPlayer_, ip, cy, cw, g2H, TRUE);
        gy = cy + S(22);

        MoveWindow(hT1LblPlrPos_, gx, gy, lw, rowH, TRUE);
        MoveWindow(hT1EditPlrX_,  gx + lw + S(4), gy, spW, rowH, TRUE);
        MoveWindow(hT1EditPlrY_,  gx + lw + S(4) + spW + S(6), gy, spW, rowH, TRUE);
        MoveWindow(hT1EditPlrZ_,  gx + lw + S(4) + (spW + S(6)) * 2, gy, spW, rowH, TRUE);
        gy += rowH + S(8);

        int third = (gw - S(12)) / 3;
        MoveWindow(hT1LblHealth_,  gx, gy, S(54), rowH, TRUE);
        MoveWindow(hT1EditHealth_, gx + S(56), gy, third - S(60), rowH, TRUE);
        MoveWindow(hT1LblFood_,    gx + third + S(6), gy, S(44), rowH, TRUE);
        MoveWindow(hT1EditFood_,   gx + third + S(52), gy, third - S(56), rowH, TRUE);
        MoveWindow(hT1LblXp_,      gx + third * 2 + S(12), gy, S(62), rowH, TRUE);
        MoveWindow(hT1EditXp_,     gx + third * 2 + S(76), gy, gw - (third * 2 + S(76)), rowH, TRUE);
        gy += rowH + S(8);

        MoveWindow(hT1LblPlrMode_,   gx, gy, lw, rowH, TRUE);
        MoveWindow(hT1ComboPlrMode_, gx + lw + S(4), gy, S(180), S(160), TRUE);

        cy += g2H + S(14);

        MoveWindow(hT1BtnReload_, ip, cy, S(130), S(28), TRUE);
        MoveWindow(hT1BtnSave_,   ip + S(138), cy, S(130), S(28), TRUE);
    }

    // --- Layout Tab 2: NBT Tree Explorer ---
    {
        const int ip = S(10);
        const int cw = pW - ip * 2;
        int cy = S(10);

        int fLblW = S(64), bLdW = S(60), bBrW = S(90), bSvW = S(84);
        int cmbW = std::max(S(100), cw - fLblW - bLdW - bBrW - bSvW - S(24));

        MoveWindow(hT2LblFile_,   ip, cy, fLblW, rowH, TRUE);
        int fx = ip + fLblW + S(4);
        MoveWindow(hT2ComboFile_, fx, cy, cmbW, S(240), TRUE); fx += cmbW + S(6);
        MoveWindow(hT2BtnLoad_,   fx, cy, bLdW, rowH, TRUE);   fx += bLdW + S(6);
        MoveWindow(hT2BtnBrowse_, fx, cy, bBrW, rowH, TRUE);   fx += bBrW + S(6);
        MoveWindow(hT2BtnSave_,   fx, cy, bSvW, rowH, TRUE);
        cy += rowH + S(8);

        int bottomAreaH = S(58);
        int treeH = std::max(S(120), pH - cy - bottomAreaH - S(8));
        MoveWindow(hT2Tree_, ip, cy, cw, treeH, TRUE);
        cy += treeH + S(8);

        MoveWindow(hT2LblInfo_, ip, cy, cw, S(20), TRUE);
        cy += S(22);

        int bUpdW = S(96), bDelW = S(90);
        int valW = std::max(S(120), cw - bUpdW - bDelW - S(12));
        MoveWindow(hT2EditVal_,   ip, cy, valW, rowH, TRUE);
        MoveWindow(hT2BtnUpdate_, ip + valW + S(6), cy, bUpdW, rowH, TRUE);
        MoveWindow(hT2BtnDelete_, ip + valW + S(6) + bUpdW + S(6), cy, bDelW, rowH, TRUE);
    }
}

void MainWindow::setStatus(const std::wstring& text) {
    if (hStatus_) {
        SendMessageW(hStatus_, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(text.c_str()));
    }
}

std::wstring MainWindow::getControlText(HWND hCtrl) const {
    if (!hCtrl) return {};
    int len = GetWindowTextLengthW(hCtrl);
    if (len <= 0) return {};
    std::wstring buf(static_cast<size_t>(len), L'\0');
    GetWindowTextW(hCtrl, &buf[0], len + 1);
    return buf;
}

void MainWindow::setControlText(HWND hCtrl, const std::wstring& text) {
    if (hCtrl) SetWindowTextW(hCtrl, text.c_str());
}

bool MainWindow::isChecked(HWND hCtrl) const {
    return hCtrl && (SendMessageW(hCtrl, BM_GETCHECK, 0, 0) == BST_CHECKED);
}

void MainWindow::setChecked(HWND hCtrl, bool checked) {
    if (hCtrl) SendMessageW(hCtrl, BM_SETCHECK, checked ? BST_CHECKED : BST_UNCHECKED, 0);
}

void MainWindow::populateDetectedInstances() {
    detectedInstances_ = detectMinecraftInstances();
    SendMessageW(hComboDetected_, CB_RESETCONTENT, 0, 0);

    if (detectedInstances_.empty()) {
        SendMessageW(hComboDetected_, CB_ADDSTRING, 0,
                     reinterpret_cast<LPARAM>(L"(None detected \u2014 click Browse...)"));
        SendMessageW(hComboDetected_, CB_SETCURSEL, 0, 0);
        setStatus(L"No default Minecraft instance found. Click Browse... to select your instance folder.");
        return;
    }

    for (const auto& inst : detectedInstances_) {
        std::wstring label = toWide(inst.label);
        SendMessageW(hComboDetected_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
    }
    SendMessageW(hComboDetected_, CB_SETCURSEL, 0, 0);
    setInstanceFolder(detectedInstances_[0].path);
}

void MainWindow::setInstanceFolder(const fs::path& path) {
    instancePath_ = path;
    setControlText(hEditInstance_, path.wstring());
    refreshWorlds();
}

void MainWindow::refreshWorlds() {
    // Sync path from edit box in case user typed/pasted it
    std::wstring edited = getControlText(hEditInstance_);
    if (!edited.empty()) {
        instancePath_ = fs::path(edited);
    }

    worlds_ = scanWorlds(instancePath_, resolvedSavesDir_);
    selectedWorldIdx_ = -1;
    hasLoadedLevelData_ = false;

    ListView_DeleteAllItems(hListWorlds_);

    for (size_t i = 0; i < worlds_.size(); ++i) {
        const auto& w = worlds_[i];
        std::wstring name = toWide(w.levelName);
        std::wstring ver  = toWide(w.mcVersion);
        std::wstring mode = toWide(gameTypeName(w.gameType, w.hardcore));
        std::wstring regs = std::to_wstring(w.totalRegionFiles());

        LVITEMW item{};
        item.mask = LVIF_TEXT;
        item.iItem = static_cast<int>(i);
        item.iSubItem = 0;
        item.pszText = const_cast<wchar_t*>(name.c_str());
        ListView_InsertItem(hListWorlds_, &item);

        ListView_SetItemText(hListWorlds_, static_cast<int>(i), 1, const_cast<wchar_t*>(ver.c_str()));
        ListView_SetItemText(hListWorlds_, static_cast<int>(i), 2, const_cast<wchar_t*>(mode.c_str()));
        ListView_SetItemText(hListWorlds_, static_cast<int>(i), 3, const_cast<wchar_t*>(regs.c_str()));
    }

    std::wostringstream cnt;
    cnt << worlds_.size() << (worlds_.size() == 1 ? L" world found" : L" worlds found");
    if (!resolvedSavesDir_.empty()) {
        cnt << L" (" << resolvedSavesDir_.filename().wstring() << L")";
    }
    setControlText(hLblWorldCount_, cnt.str());

    if (!worlds_.empty()) {
        ListView_SetItemState(hListWorlds_, 0, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        onWorldSelected(0);
    } else {
        setStatus(L"No Minecraft worlds (level.dat) found in the selected folder.");
        SendMessageW(hT2ComboFile_, CB_RESETCONTENT, 0, 0);
        TreeView_DeleteAllItems(hT2Tree_);
        treeNodePool_.clear();
        openDatRoot_.reset();
    }
}

const WorldInfo* MainWindow::currentWorld() const {
    if (selectedWorldIdx_ < 0 || static_cast<size_t>(selectedWorldIdx_) >= worlds_.size()) {
        return nullptr;
    }
    return &worlds_[static_cast<size_t>(selectedWorldIdx_)];
}

void MainWindow::onWorldSelected(int index) {
    if (index < 0 || static_cast<size_t>(index) >= worlds_.size()) {
        selectedWorldIdx_ = -1;
        return;
    }
    selectedWorldIdx_ = index;
    const auto& w = worlds_[static_cast<size_t>(index)];

    std::wostringstream st;
    st << L"Selected: " << toWide(w.levelName)
       << L"  |  " << toWide(w.mcVersion)
       << L"  |  Loaded regions: OW=" << w.overworldRegions
       << L", Nether=" << w.netherRegions
       << L", End=" << w.endRegions
       << L", Entities=" << w.entityRegions
       << L", Players=" << w.playerDataFiles;
    setStatus(st.str());

    loadLevelDatIntoUi();
    populateDatFileCombo();
}

bool MainWindow::browseForFolder(fs::path& outPath) {
    IFileOpenDialog* dlg = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&dlg));
    if (SUCCEEDED(hr) && dlg) {
        DWORD options = 0;
        if (SUCCEEDED(dlg->GetOptions(&options))) {
            dlg->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        }
        dlg->SetTitle(L"Select Minecraft Instance, saves, or World Folder");

        if (!instancePath_.empty()) {
            IShellItem* initItem = nullptr;
            if (SUCCEEDED(SHCreateItemFromParsingName(instancePath_.c_str(), nullptr, IID_PPV_ARGS(&initItem)))) {
                dlg->SetFolder(initItem);
                initItem->Release();
            }
        }

        hr = dlg->Show(hwnd_);
        if (SUCCEEDED(hr)) {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item)) && item) {
                PWSTR folderPath = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &folderPath)) && folderPath) {
                    outPath = fs::path(folderPath);
                    CoTaskMemFree(folderPath);
                    item->Release();
                    dlg->Release();
                    return true;
                }
                item->Release();
            }
        }
        dlg->Release();
        return false;
    }

    // Fallback to SHBrowseForFolderW if COM dialog is unavailable
    BROWSEINFOW bi{};
    bi.hwndOwner = hwnd_;
    bi.lpszTitle = L"Select Minecraft Instance or saves Folder";
    bi.ulFlags   = BIF_RETURNONLYFSDIRS | BIF_NEWDIALOGSTYLE;
    PIDLIST_ABSOLUTE pidl = SHBrowseForFolderW(&bi);
    if (pidl) {
        wchar_t buf[MAX_PATH]{};
        bool ok = SHGetPathFromIDListW(pidl, buf) != FALSE;
        CoTaskMemFree(pidl);
        if (ok) {
            outPath = fs::path(buf);
            return true;
        }
    }
    return false;
}

void MainWindow::applyPresetSelection(int presetIdx) {
    const auto& presets = getBuiltInPresets();
    if (presetIdx < 0 || static_cast<size_t>(presetIdx) >= presets.size()) return;
    const auto& p = presets[static_cast<size_t>(presetIdx)];

    setChecked(hT0ChkBlocks_, p.replaceBlocks);
    setControlText(hT0EditFindBlk_, toWide(p.findBlocks));
    setControlText(hT0EditReplBlk_, toWide(p.replaceBlockWith));

    setChecked(hT0ChkItems_, p.replaceItems);
    setControlText(hT0EditFindItm_, toWide(p.findItems));
    setControlText(hT0EditReplItm_, toWide(p.replaceItemWith));

    updateReplacerEnableState();
}

void MainWindow::updateReplacerEnableState() {
    bool busy = workerBusy_.load();
    bool blkOn = !busy && isChecked(hT0ChkBlocks_);
    bool itmOn = !busy && isChecked(hT0ChkItems_);

    for (HWND h : {hT0EditFindBlk_, hT0EditReplBlk_, hT0ChkOverworld_, hT0ChkNether_, hT0ChkEnd_, hT0ChkCleanBE_}) {
        EnableWindow(h, blkOn ? TRUE : FALSE);
    }
    for (HWND h : {hT0EditFindItm_, hT0EditReplItm_, hT0ChkContainers_, hT0ChkEntities_, hT0ChkPlayers_}) {
        EnableWindow(h, itmOn ? TRUE : FALSE);
    }
}

void MainWindow::setBusyUi(bool busy) {
    workerBusy_.store(busy);
    for (HWND h : {hBtnBrowse_, hBtnRefresh_, hComboDetected_, hListWorlds_,
                   hBtnBackup_, hT0ComboPreset_, hT0BtnPreset_,
                   hT0ChkBlocks_, hT0ChkItems_, hT0ChkBackup_,
                   hT0BtnPreview_, hT0BtnApply_, hT1BtnSave_, hT2BtnSave_}) {
        EnableWindow(h, busy ? FALSE : TRUE);
    }
    EnableWindow(hT0BtnCancel_, busy ? TRUE : FALSE);
    updateReplacerEnableState();
}

void MainWindow::appendLogLine(const std::wstring& line) {
    if (!hT0Log_) return;
    std::wstring text = normalizeCrlf(line) + L"\r\n";
    int len = GetWindowTextLengthW(hT0Log_);
    SendMessageW(hT0Log_, EM_SETSEL, static_cast<WPARAM>(len), static_cast<LPARAM>(len));
    SendMessageW(hT0Log_, EM_REPLACESEL, FALSE, reinterpret_cast<LPARAM>(text.c_str()));
    SendMessageW(hT0Log_, EM_SCROLLCARET, 0, 0);
}

void MainWindow::startTweakOperation(bool dryRun) {
    if (workerBusy_.load()) return;

    const WorldInfo* w = currentWorld();
    if (!w) {
        MessageBoxW(hwnd_, L"Please select a Minecraft world from the list first.",
                    L"Ender", MB_OK | MB_ICONINFORMATION);
        return;
    }

    TweakOptions opts;
    opts.worldDir                 = w->worldDir;
    opts.dryRun                   = dryRun;
    opts.createBackup             = isChecked(hT0ChkBackup_);
    opts.replaceBlocks            = isChecked(hT0ChkBlocks_);
    opts.findBlocksRaw            = toUtf8(getControlText(hT0EditFindBlk_));
    opts.replaceBlockWith         = toUtf8(getControlText(hT0EditReplBlk_));
    opts.includeOverworld         = isChecked(hT0ChkOverworld_);
    opts.includeNether            = isChecked(hT0ChkNether_);
    opts.includeEnd               = isChecked(hT0ChkEnd_);
    opts.removeStaleBlockEntities = isChecked(hT0ChkCleanBE_);
    opts.replaceItems             = isChecked(hT0ChkItems_);
    opts.findItemsRaw             = toUtf8(getControlText(hT0EditFindItm_));
    opts.replaceItemWith          = toUtf8(getControlText(hT0EditReplItm_));
    opts.includeContainers        = isChecked(hT0ChkContainers_);
    opts.includeEntities          = isChecked(hT0ChkEntities_);
    opts.includePlayers           = isChecked(hT0ChkPlayers_);

    if (!opts.replaceBlocks && !opts.replaceItems) {
        MessageBoxW(hwnd_, L"Enable Block Replacement, Item Replacement, or both.",
                    L"Ender", MB_OK | MB_ICONWARNING);
        return;
    }

    if (!dryRun) {
        std::wostringstream prompt;
        prompt << L"Apply NBT replacements to world \"" << toWide(w->levelName) << L"\"?\n\n"
               << L"Note: Only already-loaded chunks, containers, entities, and saved player data on disk will be modified.\n"
               << L"Make sure Minecraft does not currently have this world open.\n\n"
               << (opts.createBackup ? L"A backup will be created automatically before modifying any files."
                                     : L"WARNING: Backup is disabled!");
        if (MessageBoxW(hwnd_, prompt.str().c_str(), L"Confirm World NBT Tweak",
                        MB_YESNO | MB_ICONQUESTION) != IDYES) {
            return;
        }
    }

    if (workerThread_.joinable()) {
        workerThread_.join();
    }

    setControlText(hT0Log_, L"");
    SendMessageW(hT0Progress_, PBM_SETPOS, 0, 0);
    workerCancel_.store(false);
    setBusyUi(true);
    setStatus(dryRun ? L"Running dry-run preview scan..." : L"Applying loaded-world NBT tweaks...");

    HWND targetHwnd = hwnd_;
    workerThread_ = std::thread([this, opts, targetHwnd]() {
        TweakCallbacks cb;
        cb.cancelFlag = &workerCancel_;
        cb.onProgress = [targetHwnd](int pct, const std::string& st) {
            auto* payload = new ProgressPayload{pct, toWide(st)};
            if (!PostMessageW(targetHwnd, WM_APP_TWEAK_PROGRESS, 0, reinterpret_cast<LPARAM>(payload))) {
                delete payload;
            }
        };
        cb.onLog = [targetHwnd](const std::string& line) {
            auto* msg = new std::wstring(toWide(line));
            if (!PostMessageW(targetHwnd, WM_APP_TWEAK_LOG, 0, reinterpret_cast<LPARAM>(msg))) {
                delete msg;
            }
        };

        auto* stats = new TweakStats(runWorldTweak(opts, cb));
        if (!PostMessageW(targetHwnd, WM_APP_TWEAK_DONE, 0, reinterpret_cast<LPARAM>(stats))) {
            delete stats;
        }
    });
}

void MainWindow::cancelTweakOperation() {
    if (workerBusy_.load()) {
        workerCancel_.store(true);
        setStatus(L"Cancelling operation...");
        EnableWindow(hT0BtnCancel_, FALSE);
    }
}

void MainWindow::loadLevelDatIntoUi() {
    const WorldInfo* w = currentWorld();
    if (!w) return;

    std::string err;
    hasLoadedLevelData_ = loadWorldLevelData(w->worldDir, loadedLevelData_, err);
    if (!hasLoadedLevelData_) {
        setStatus(L"Failed reading level.dat: " + toWide(err));
        return;
    }

    const auto& d = loadedLevelData_;
    setControlText(hT1EditName_, toWide(d.levelName));
    SendMessageW(hT1ComboMode_, CB_SETCURSEL, std::clamp(d.gameType, 0, 3), 0);
    SendMessageW(hT1ComboDiff_, CB_SETCURSEL, std::clamp(d.difficulty, 0, 3), 0);

    setChecked(hT1ChkCheats_, d.allowCommands);
    setChecked(hT1ChkHardcore_, d.hardcore);
    setChecked(hT1ChkDiffLock_, d.difficultyLocked);
    setChecked(hT1ChkRain_, d.raining);
    setChecked(hT1ChkThunder_, d.thundering);

    setControlText(hT1EditDayTime_, std::to_wstring(d.dayTime));
    setControlText(hT1EditSpawnX_, std::to_wstring(d.spawnX));
    setControlText(hT1EditSpawnY_, std::to_wstring(d.spawnY));
    setControlText(hT1EditSpawnZ_, std::to_wstring(d.spawnZ));
    setControlText(hT1EditSeed_, d.hasSeed ? std::to_wstring(d.seed) : L"");
    EnableWindow(hT1EditSeed_, d.hasSeed ? TRUE : FALSE);

    auto fmtDouble = [](double v) {
        std::wostringstream oss;
        oss << std::fixed << std::setprecision(2) << v;
        return oss.str();
    };
    auto fmtFloat = [](float v) {
        std::wostringstream oss;
        oss << std::fixed << std::setprecision(1) << v;
        return oss.str();
    };

    for (HWND h : {hT1EditPlrX_, hT1EditPlrY_, hT1EditPlrZ_, hT1EditHealth_,
                   hT1EditFood_, hT1EditXp_, hT1ComboPlrMode_}) {
        EnableWindow(h, d.hasPlayer ? TRUE : FALSE);
    }

    if (d.hasPlayer) {
        setControlText(hT1EditPlrX_, fmtDouble(d.playerX));
        setControlText(hT1EditPlrY_, fmtDouble(d.playerY));
        setControlText(hT1EditPlrZ_, fmtDouble(d.playerZ));
        setControlText(hT1EditHealth_, fmtFloat(d.playerHealth));
        setControlText(hT1EditFood_, std::to_wstring(d.playerFood));
        setControlText(hT1EditXp_, std::to_wstring(d.playerXpLevel));
        SendMessageW(hT1ComboPlrMode_, CB_SETCURSEL, std::clamp(d.playerGameType, 0, 3), 0);
    } else {
        for (HWND h : {hT1EditPlrX_, hT1EditPlrY_, hT1EditPlrZ_, hT1EditHealth_, hT1EditFood_, hT1EditXp_}) {
            setControlText(h, L"");
        }
        SendMessageW(hT1ComboPlrMode_, CB_SETCURSEL, -1, 0);
    }
}

void MainWindow::saveLevelDatFromUi() {
    const WorldInfo* w = currentWorld();
    if (!w || !hasLoadedLevelData_) {
        MessageBoxW(hwnd_, L"Select a world first.", L"Ender", MB_OK | MB_ICONINFORMATION);
        return;
    }

    WorldLevelData updated = loadedLevelData_;
    try {
        updated.levelName        = toUtf8(getControlText(hT1EditName_));
        updated.gameType         = std::max(0, static_cast<int>(SendMessageW(hT1ComboMode_, CB_GETCURSEL, 0, 0)));
        updated.difficulty       = std::max(0, static_cast<int>(SendMessageW(hT1ComboDiff_, CB_GETCURSEL, 0, 0)));
        updated.allowCommands    = isChecked(hT1ChkCheats_);
        updated.hardcore         = isChecked(hT1ChkHardcore_);
        updated.difficultyLocked = isChecked(hT1ChkDiffLock_);
        updated.raining          = isChecked(hT1ChkRain_);
        updated.thundering       = isChecked(hT1ChkThunder_);
        updated.dayTime          = std::stoll(toUtf8(getControlText(hT1EditDayTime_)));
        updated.spawnX           = std::stoi(toUtf8(getControlText(hT1EditSpawnX_)));
        updated.spawnY           = std::stoi(toUtf8(getControlText(hT1EditSpawnY_)));
        updated.spawnZ           = std::stoi(toUtf8(getControlText(hT1EditSpawnZ_)));

        if (updated.hasSeed) {
            std::string seedTxt = toUtf8(getControlText(hT1EditSeed_));
            if (!seedTxt.empty()) updated.seed = std::stoll(seedTxt);
        }

        if (updated.hasPlayer) {
            updated.playerX        = std::stod(toUtf8(getControlText(hT1EditPlrX_)));
            updated.playerY        = std::stod(toUtf8(getControlText(hT1EditPlrY_)));
            updated.playerZ        = std::stod(toUtf8(getControlText(hT1EditPlrZ_)));
            updated.playerHealth   = std::stof(toUtf8(getControlText(hT1EditHealth_)));
            updated.playerFood     = std::stoi(toUtf8(getControlText(hT1EditFood_)));
            updated.playerXpLevel  = std::stoi(toUtf8(getControlText(hT1EditXp_)));
            updated.playerGameType = std::max(0, static_cast<int>(SendMessageW(hT1ComboPlrMode_, CB_GETCURSEL, 0, 0)));
        }
    } catch (const std::exception& ex) {
        MessageBoxW(hwnd_, (L"Invalid number in field: " + toWide(ex.what())).c_str(),
                    L"Ender", MB_OK | MB_ICONWARNING);
        return;
    }

    std::string err;
    if (!saveWorldLevelData(w->worldDir, updated, err)) {
        MessageBoxW(hwnd_, (L"Failed to save level.dat:\n" + toWide(err)).c_str(),
                    L"Ender", MB_OK | MB_ICONERROR);
        return;
    }

    loadedLevelData_ = updated;
    setStatus(L"Saved level.dat (previous copy backed up to level.dat_old).");
    MessageBoxW(hwnd_, L"Saved level.dat successfully!\nPrevious version backed up to level.dat_old.",
                L"Ender", MB_OK | MB_ICONINFORMATION);

    int savedIdx = selectedWorldIdx_;
    refreshWorlds();
    if (savedIdx >= 0 && static_cast<size_t>(savedIdx) < worlds_.size()) {
        ListView_SetItemState(hListWorlds_, savedIdx, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        onWorldSelected(savedIdx);
    }
}

void MainWindow::populateDatFileCombo() {
    SendMessageW(hT2ComboFile_, CB_RESETCONTENT, 0, 0);
    worldDatFiles_.clear();

    const WorldInfo* w = currentWorld();
    if (!w) return;

    worldDatFiles_ = listWorldDatFiles(w->worldDir);
    for (const auto& p : worldDatFiles_) {
        std::error_code ec;
        fs::path rel = fs::relative(p, w->worldDir, ec);
        std::wstring label = ec ? p.filename().wstring() : rel.wstring();
        SendMessageW(hT2ComboFile_, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
    }

    if (!worldDatFiles_.empty()) {
        SendMessageW(hT2ComboFile_, CB_SETCURSEL, 0, 0);
        loadDatFileIntoTree(worldDatFiles_[0]);
    }
}

void MainWindow::loadDatFileIntoTree(const fs::path& path) {
    TreeView_DeleteAllItems(hT2Tree_);
    treeNodePool_.clear();
    selectedTreeItem_ = nullptr;
    openDatRoot_.reset();
    openDatDirty_ = false;
    EnableWindow(hT2BtnUpdate_, FALSE);
    EnableWindow(hT2BtnDelete_, FALSE);
    setControlText(hT2EditVal_, L"");

    std::string err;
    if (!loadNbtFile(path, openDatRootName_, openDatRoot_, openDatFmt_, err) || !openDatRoot_) {
        setControlText(hT2LblInfo_, L"Failed to load NBT: " + toWide(err));
        return;
    }
    openDatPath_ = path;

    auto rootRef = std::make_unique<NbtTreeNodeRef>();
    rootRef->tag = openDatRoot_;
    rootRef->key = openDatRootName_.empty() ? "(root)" : openDatRootName_;
    NbtTreeNodeRef* rawRootRef = rootRef.get();
    treeNodePool_.push_back(std::move(rootRef));

    std::wstring label = formatTreeNodeLabel(rawRootRef->key, openDatRoot_);
    bool hasChildren = (openDatRoot_->type == TagType::Compound && !openDatRoot_->vCompound.empty()) ||
                       (openDatRoot_->type == TagType::List && !openDatRoot_->vList.empty());

    TVINSERTSTRUCTW ins{};
    ins.hParent        = TVI_ROOT;
    ins.hInsertAfter   = TVI_LAST;
    ins.item.mask      = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN;
    ins.item.pszText   = const_cast<wchar_t*>(label.c_str());
    ins.item.lParam    = reinterpret_cast<LPARAM>(rawRootRef);
    ins.item.cChildren = hasChildren ? 1 : 0;

    HTREEITEM hRoot = TreeView_InsertItem(hT2Tree_, &ins);
    if (hRoot && hasChildren) {
        populateTreeChildren(hRoot, rawRootRef);
        TreeView_Expand(hT2Tree_, hRoot, TVE_EXPAND);
    }
    setControlText(hT2LblInfo_, L"Loaded: " + path.filename().wstring());
}

void MainWindow::populateTreeChildren(HTREEITEM hParent, NbtTreeNodeRef* parentRef) {
    if (!parentRef || !parentRef->tag || parentRef->childrenExpanded) return;
    parentRef->childrenExpanded = true;

    const auto& tag = parentRef->tag;
    if (tag->type == TagType::Compound) {
        for (const auto& entry : tag->vCompound) {
            auto ref = std::make_unique<NbtTreeNodeRef>();
            ref->tag    = entry.value;
            ref->parent = tag;
            ref->key    = entry.key;
            NbtTreeNodeRef* rawRef = ref.get();
            treeNodePool_.push_back(std::move(ref));

            std::wstring label = formatTreeNodeLabel(entry.key, entry.value);
            bool hasKids = entry.value &&
                           ((entry.value->type == TagType::Compound && !entry.value->vCompound.empty()) ||
                            (entry.value->type == TagType::List && !entry.value->vList.empty()));

            TVINSERTSTRUCTW ins{};
            ins.hParent        = hParent;
            ins.hInsertAfter   = TVI_LAST;
            ins.item.mask      = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN;
            ins.item.pszText   = const_cast<wchar_t*>(label.c_str());
            ins.item.lParam    = reinterpret_cast<LPARAM>(rawRef);
            ins.item.cChildren = hasKids ? 1 : 0;
            TreeView_InsertItem(hT2Tree_, &ins);
        }
    } else if (tag->type == TagType::List) {
        for (size_t i = 0; i < tag->vList.size(); ++i) {
            const auto& elem = tag->vList[i];
            auto ref = std::make_unique<NbtTreeNodeRef>();
            ref->tag           = elem;
            ref->parent        = tag;
            ref->isListElement = true;
            ref->listIndex     = i;
            ref->key           = "[" + std::to_string(i) + "]";
            NbtTreeNodeRef* rawRef = ref.get();
            treeNodePool_.push_back(std::move(ref));

            std::wstring label = formatTreeNodeLabel(rawRef->key, elem);
            bool hasKids = elem &&
                           ((elem->type == TagType::Compound && !elem->vCompound.empty()) ||
                            (elem->type == TagType::List && !elem->vList.empty()));

            TVINSERTSTRUCTW ins{};
            ins.hParent        = hParent;
            ins.hInsertAfter   = TVI_LAST;
            ins.item.mask      = TVIF_TEXT | TVIF_PARAM | TVIF_CHILDREN;
            ins.item.pszText   = const_cast<wchar_t*>(label.c_str());
            ins.item.lParam    = reinterpret_cast<LPARAM>(rawRef);
            ins.item.cChildren = hasKids ? 1 : 0;
            TreeView_InsertItem(hT2Tree_, &ins);
        }
    }
}

void MainWindow::onTreeSelectionChanged(HTREEITEM hItem) {
    selectedTreeItem_ = hItem;
    if (!hItem) {
        EnableWindow(hT2BtnUpdate_, FALSE);
        EnableWindow(hT2BtnDelete_, FALSE);
        return;
    }

    TVITEMW item{};
    item.mask  = TVIF_PARAM;
    item.hItem = hItem;
    if (!TreeView_GetItem(hT2Tree_, &item)) return;

    auto* ref = reinterpret_cast<NbtTreeNodeRef*>(item.lParam);
    if (!ref || !ref->tag) return;

    std::wostringstream info;
    info << L"Tag: " << toWide(ref->key)
         << L"  (" << toWide(tagTypeName(ref->tag->type)) << L")"
         << (openDatDirty_ ? L"  [Unsaved changes]" : L"");
    setControlText(hT2LblInfo_, info.str());
    setControlText(hT2EditVal_, toWide(ref->tag->formatEditableValue()));

    bool editable = ref->tag->isEditableScalar();
    EnableWindow(hT2EditVal_, editable ? TRUE : FALSE);
    EnableWindow(hT2BtnUpdate_, editable ? TRUE : FALSE);
    EnableWindow(hT2BtnDelete_, ref->parent ? TRUE : FALSE);
}

void MainWindow::updateSelectedNbtTag() {
    if (!selectedTreeItem_) return;
    TVITEMW item{};
    item.mask  = TVIF_PARAM;
    item.hItem = selectedTreeItem_;
    if (!TreeView_GetItem(hT2Tree_, &item)) return;

    auto* ref = reinterpret_cast<NbtTreeNodeRef*>(item.lParam);
    if (!ref || !ref->tag || !ref->tag->isEditableScalar()) return;

    std::string valStr = toUtf8(getControlText(hT2EditVal_));
    std::string err;
    if (!ref->tag->setFromEditableString(valStr, err)) {
        MessageBoxW(hwnd_, toWide(err).c_str(), L"Invalid NBT Value", MB_OK | MB_ICONWARNING);
        return;
    }

    openDatDirty_ = true;
    std::wstring newLabel = formatTreeNodeLabel(ref->key, ref->tag);
    TVITEMW upd{};
    upd.mask    = TVIF_TEXT;
    upd.hItem   = selectedTreeItem_;
    upd.pszText = const_cast<wchar_t*>(newLabel.c_str());
    TreeView_SetItem(hT2Tree_, &upd);
    onTreeSelectionChanged(selectedTreeItem_);
    setStatus(L"Updated NBT tag in memory. Click 'Save File' to write changes to disk.");
}

void MainWindow::deleteSelectedNbtTag() {
    if (!selectedTreeItem_) return;
    TVITEMW item{};
    item.mask  = TVIF_PARAM;
    item.hItem = selectedTreeItem_;
    if (!TreeView_GetItem(hT2Tree_, &item)) return;

    auto* ref = reinterpret_cast<NbtTreeNodeRef*>(item.lParam);
    if (!ref || !ref->parent) return;

    if (ref->isListElement && ref->parent->type == TagType::List) {
        if (ref->listIndex < ref->parent->vList.size()) {
            ref->parent->vList.erase(ref->parent->vList.begin() + static_cast<ptrdiff_t>(ref->listIndex));
        }
        // Reload tree cleanly to re-index list elements
        HTREEITEM hParent = TreeView_GetParent(hT2Tree_, selectedTreeItem_);
        TreeView_DeleteItem(hT2Tree_, selectedTreeItem_);
        if (hParent) {
            TVITEMW pItem{};
            pItem.mask  = TVIF_PARAM;
            pItem.hItem = hParent;
            if (TreeView_GetItem(hT2Tree_, &pItem)) {
                auto* pRef = reinterpret_cast<NbtTreeNodeRef*>(pItem.lParam);
                if (pRef) {
                    // Remove remaining child items and repopulate with updated indices
                    while (HTREEITEM hChild = TreeView_GetChild(hT2Tree_, hParent)) {
                        TreeView_DeleteItem(hT2Tree_, hChild);
                    }
                    pRef->childrenExpanded = false;
                    populateTreeChildren(hParent, pRef);
                    std::wstring pLabel = formatTreeNodeLabel(pRef->key, pRef->tag);
                    TVITEMW upd{};
                    upd.mask = TVIF_TEXT;
                    upd.hItem = hParent;
                    upd.pszText = const_cast<wchar_t*>(pLabel.c_str());
                    TreeView_SetItem(hT2Tree_, &upd);
                }
            }
        }
    } else if (ref->parent->type == TagType::Compound) {
        ref->parent->remove(ref->key);
        HTREEITEM hParent = TreeView_GetParent(hT2Tree_, selectedTreeItem_);
        TreeView_DeleteItem(hT2Tree_, selectedTreeItem_);
        if (hParent) {
            TVITEMW pItem{};
            pItem.mask  = TVIF_PARAM;
            pItem.hItem = hParent;
            if (TreeView_GetItem(hT2Tree_, &pItem)) {
                auto* pRef = reinterpret_cast<NbtTreeNodeRef*>(pItem.lParam);
                if (pRef) {
                    std::wstring pLabel = formatTreeNodeLabel(pRef->key, pRef->tag);
                    TVITEMW upd{};
                    upd.mask = TVIF_TEXT;
                    upd.hItem = hParent;
                    upd.pszText = const_cast<wchar_t*>(pLabel.c_str());
                    TreeView_SetItem(hT2Tree_, &upd);
                }
            }
        }
    }

    openDatDirty_ = true;
    selectedTreeItem_ = nullptr;
    EnableWindow(hT2BtnUpdate_, FALSE);
    EnableWindow(hT2BtnDelete_, FALSE);
    setStatus(L"Deleted NBT tag in memory. Click 'Save File' to write changes to disk.");
}

void MainWindow::saveCurrentDatFile() {
    if (!openDatRoot_ || openDatPath_.empty()) {
        MessageBoxW(hwnd_, L"No NBT file is currently loaded.", L"Ender", MB_OK | MB_ICONINFORMATION);
        return;
    }

    if (openDatPath_.filename() == L"level.dat") {
        std::error_code ec;
        fs::copy_file(openDatPath_, openDatPath_.parent_path() / L"level.dat_old",
                      fs::copy_options::overwrite_existing, ec);
    }

    CompressionFormat outFmt = (openDatFmt_ == CompressionFormat::None) ? CompressionFormat::None : openDatFmt_;
    std::string err;
    if (!saveNbtFile(openDatPath_, openDatRootName_, openDatRoot_, outFmt, err)) {
        MessageBoxW(hwnd_, (L"Failed saving NBT file:\n" + toWide(err)).c_str(),
                    L"Ender", MB_OK | MB_ICONERROR);
        return;
    }

    openDatDirty_ = false;
    setStatus(L"Saved NBT file: " + openDatPath_.wstring());
    MessageBoxW(hwnd_, (L"Saved " + openDatPath_.filename().wstring() + L" successfully!").c_str(),
                L"Ender", MB_OK | MB_ICONINFORMATION);

    if (openDatPath_.filename() == L"level.dat") {
        loadLevelDatIntoUi();
    }
}

bool MainWindow::browseForDatFile(fs::path& outPath) {
    wchar_t fileBuf[MAX_PATH]{};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = hwnd_;
    ofn.lpstrFilter = L"Minecraft NBT Files (*.dat;*.nbt)\0*.dat;*.nbt\0All Files (*.*)\0*.*\0";
    ofn.lpstrFile   = fileBuf;
    ofn.nMaxFile    = MAX_PATH;
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY;

    std::wstring initDir;
    if (const WorldInfo* w = currentWorld()) {
        initDir = w->worldDir.wstring();
        ofn.lpstrInitialDir = initDir.c_str();
    }

    if (GetOpenFileNameW(&ofn)) {
        outPath = fs::path(fileBuf);
        return true;
    }
    return false;
}

LRESULT MainWindow::wndProc(UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_CREATE:
            createControls();
            return 0;

        case WM_SIZE:
            layoutControls(LOWORD(lp), HIWORD(lp));
            return 0;

        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = S(900);
            mmi->ptMinTrackSize.y = S(620);
            return 0;
        }

        case WM_COMMAND: {
            const int id   = LOWORD(wp);
            const int code = HIWORD(wp);

            switch (id) {
                case IDC_BTN_BROWSE: {
                    fs::path chosen;
                    if (browseForFolder(chosen)) {
                        setInstanceFolder(chosen);
                    }
                    return 0;
                }
                case IDC_BTN_REFRESH:
                    refreshWorlds();
                    return 0;

                case IDC_COMBO_DETECTED:
                    if (code == CBN_SELCHANGE) {
                        int sel = static_cast<int>(SendMessageW(hComboDetected_, CB_GETCURSEL, 0, 0));
                        if (sel >= 0 && static_cast<size_t>(sel) < detectedInstances_.size()) {
                            setInstanceFolder(detectedInstances_[static_cast<size_t>(sel)].path);
                        }
                    }
                    return 0;

                case IDC_BTN_OPEN_WORLD:
                    if (const WorldInfo* w = currentWorld()) {
                        ShellExecuteW(hwnd_, L"open", w->worldDir.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    }
                    return 0;

                case IDC_BTN_BACKUP_WORLD:
                    if (const WorldInfo* w = currentWorld()) {
                        fs::path dest;
                        std::string err;
                        setStatus(L"Creating backup...");
                        if (backupWorld(w->worldDir, dest, err)) {
                            setStatus(L"Backup saved to: " + dest.wstring());
                            MessageBoxW(hwnd_, (L"World backed up successfully to:\n" + dest.wstring()).c_str(),
                                        L"Backup Complete", MB_OK | MB_ICONINFORMATION);
                        } else {
                            MessageBoxW(hwnd_, (L"Backup failed:\n" + toWide(err)).c_str(),
                                        L"Backup Error", MB_OK | MB_ICONERROR);
                        }
                    }
                    return 0;

                case IDC_COMBO_PRESET:
                    if (code == CBN_SELCHANGE) {
                        int sel = static_cast<int>(SendMessageW(hT0ComboPreset_, CB_GETCURSEL, 0, 0));
                        applyPresetSelection(sel);
                    }
                    return 0;

                case IDC_BTN_LOAD_PRESET: {
                    int sel = static_cast<int>(SendMessageW(hT0ComboPreset_, CB_GETCURSEL, 0, 0));
                    applyPresetSelection(sel);
                    return 0;
                }

                case IDC_CHK_REPLACE_BLOCKS:
                case IDC_CHK_REPLACE_ITEMS:
                    updateReplacerEnableState();
                    return 0;

                case IDC_BTN_PREVIEW:
                    startTweakOperation(true);
                    return 0;

                case IDC_BTN_APPLY:
                    startTweakOperation(false);
                    return 0;

                case IDC_BTN_CANCEL:
                    cancelTweakOperation();
                    return 0;

                case IDC_LVL_TIME_MORNING:
                    setControlText(hT1EditDayTime_, L"1000");
                    return 0;
                case IDC_LVL_TIME_NOON:
                    setControlText(hT1EditDayTime_, L"6000");
                    return 0;
                case IDC_LVL_TIME_MIDNIGHT:
                    setControlText(hT1EditDayTime_, L"18000");
                    return 0;

                case IDC_BTN_LVL_RELOAD:
                    loadLevelDatIntoUi();
                    setStatus(L"Reloaded level.dat from disk.");
                    return 0;

                case IDC_BTN_LVL_SAVE:
                    saveLevelDatFromUi();
                    return 0;

                case IDC_COMBO_DAT_FILES:
                    if (code == CBN_SELCHANGE) {
                        int sel = static_cast<int>(SendMessageW(hT2ComboFile_, CB_GETCURSEL, 0, 0));
                        if (sel >= 0 && static_cast<size_t>(sel) < worldDatFiles_.size()) {
                            loadDatFileIntoTree(worldDatFiles_[static_cast<size_t>(sel)]);
                        }
                    }
                    return 0;

                case IDC_BTN_DAT_LOAD: {
                    int sel = static_cast<int>(SendMessageW(hT2ComboFile_, CB_GETCURSEL, 0, 0));
                    if (sel >= 0 && static_cast<size_t>(sel) < worldDatFiles_.size()) {
                        loadDatFileIntoTree(worldDatFiles_[static_cast<size_t>(sel)]);
                    }
                    return 0;
                }

                case IDC_BTN_DAT_BROWSE: {
                    fs::path chosen;
                    if (browseForDatFile(chosen)) {
                        loadDatFileIntoTree(chosen);
                    }
                    return 0;
                }

                case IDC_BTN_DAT_SAVE:
                    saveCurrentDatFile();
                    return 0;

                case IDC_BTN_NBT_UPDATE:
                    updateSelectedNbtTag();
                    return 0;

                case IDC_BTN_NBT_DELETE:
                    deleteSelectedNbtTag();
                    return 0;

                default:
                    break;
            }
            break;
        }

        case WM_NOTIFY: {
            auto* nmh = reinterpret_cast<NMHDR*>(lp);
            if (!nmh) break;

            if (nmh->idFrom == IDC_TAB_MAIN && nmh->code == TCN_SELCHANGE) {
                activeTab_ = TabCtrl_GetCurSel(hTab_);
                ShowWindow(hPage0_, activeTab_ == 0 ? SW_SHOW : SW_HIDE);
                ShowWindow(hPage1_, activeTab_ == 1 ? SW_SHOW : SW_HIDE);
                ShowWindow(hPage2_, activeTab_ == 2 ? SW_SHOW : SW_HIDE);
                return 0;
            }

            if (nmh->idFrom == IDC_LIST_WORLDS && nmh->code == LVN_ITEMCHANGED) {
                auto* nmlv = reinterpret_cast<NMLISTVIEW*>(lp);
                if ((nmlv->uChanged & LVIF_STATE) && (nmlv->uNewState & LVIS_SELECTED)) {
                    onWorldSelected(nmlv->iItem);
                }
                return 0;
            }

            if (nmh->idFrom == IDC_TREE_NBT) {
                if (nmh->code == TVN_ITEMEXPANDINGW) {
                    auto* pnmtv = reinterpret_cast<NMTREEVIEWW*>(lp);
                    if (pnmtv->action == TVE_EXPAND) {
                        auto* ref = reinterpret_cast<NbtTreeNodeRef*>(pnmtv->itemNew.lParam);
                        populateTreeChildren(pnmtv->itemNew.hItem, ref);
                    }
                    return 0;
                }
                if (nmh->code == TVN_SELCHANGEDW) {
                    auto* pnmtv = reinterpret_cast<NMTREEVIEWW*>(lp);
                    onTreeSelectionChanged(pnmtv->itemNew.hItem);
                    return 0;
                }
            }
            break;
        }

        case WM_APP_TWEAK_PROGRESS: {
            std::unique_ptr<ProgressPayload> payload(reinterpret_cast<ProgressPayload*>(lp));
            if (payload) {
                SendMessageW(hT0Progress_, PBM_SETPOS, static_cast<WPARAM>(payload->percent), 0);
                setStatus(payload->status);
            }
            return 0;
        }

        case WM_APP_TWEAK_LOG: {
            std::unique_ptr<std::wstring> msg(reinterpret_cast<std::wstring*>(lp));
            if (msg) {
                appendLogLine(*msg);
            }
            return 0;
        }

        case WM_APP_TWEAK_DONE: {
            std::unique_ptr<TweakStats> stats(reinterpret_cast<TweakStats*>(lp));
            if (workerThread_.joinable()) {
                workerThread_.join();
            }
            setBusyUi(false);

            if (stats) {
                if (stats->cancelled) {
                    setStatus(L"Operation cancelled.");
                } else if (!stats->success) {
                    setStatus(L"Operation failed.");
                    appendLogLine(L"ERROR: " + toWide(stats->errorMessage));
                    MessageBoxW(hwnd_, toWide(stats->errorMessage).c_str(), L"Ender Error", MB_OK | MB_ICONERROR);
                } else {
                    SendMessageW(hT0Progress_, PBM_SETPOS, 100, 0);
                    std::wostringstream st;
                    st << (stats->dryRun ? L"Preview complete: " : L"Done: ")
                       << stats->blocksReplaced << L" blocks, "
                       << stats->itemsTotalReplaced << L" items across "
                       << stats->chunksModified << L" chunks.";
                    setStatus(st.str());

                    if (!stats->dryRun && stats->levelDatModified) {
                        loadLevelDatIntoUi();
                        populateDatFileCombo();
                    }
                }
            }
            return 0;
        }

        case WM_CLOSE:
            if (workerBusy_.load()) {
                if (MessageBoxW(hwnd_,
                        L"A world NBT tweak operation is currently running.\n"
                        L"Stop the operation and exit?",
                        L"Ender", MB_YESNO | MB_ICONWARNING) != IDYES) {
                    return 0;
                }
                workerCancel_.store(true);
                if (workerThread_.joinable()) {
                    workerThread_.join();
                }
            }
            DestroyWindow(hwnd_);
            return 0;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;

        default:
            break;
    }

    return DefWindowProcW(hwnd_, msg, wp, lp);
}

} // namespace ender
