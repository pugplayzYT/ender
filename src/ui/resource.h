#pragma once

// Application icon resource ID (Minecraft Ender Pearl)
#define IDI_APP_ICON 101

// Custom application messages for background worker updates
#define WM_APP_TWEAK_PROGRESS (WM_APP + 1)
#define WM_APP_TWEAK_LOG      (WM_APP + 2)
#define WM_APP_TWEAK_DONE     (WM_APP + 3)

// Top instance bar controls
#define IDC_EDIT_INSTANCE     1001
#define IDC_BTN_BROWSE        1002
#define IDC_BTN_REFRESH       1003
#define IDC_COMBO_DETECTED    1004
#define IDC_STATIC_WORLD_CNT  1005

// Left world list controls
#define IDC_LIST_WORLDS       1101
#define IDC_BTN_OPEN_WORLD    1102
#define IDC_BTN_BACKUP_WORLD  1103

// Right tab control & status bar
#define IDC_TAB_MAIN          1201
#define IDC_STATUSBAR         1202

// Tab 0: Replace Loaded Blocks & Items
#define IDC_COMBO_PRESET          2001
#define IDC_BTN_LOAD_PRESET       2002
#define IDC_CHK_REPLACE_BLOCKS    2003
#define IDC_EDIT_FIND_BLOCKS      2004
#define IDC_EDIT_REPLACE_BLOCK    2005
#define IDC_CHK_DIM_OVERWORLD     2006
#define IDC_CHK_DIM_NETHER        2007
#define IDC_CHK_DIM_END           2008
#define IDC_CHK_CLEAN_BE          2009
#define IDC_CHK_REPLACE_ITEMS     2010
#define IDC_EDIT_FIND_ITEMS       2011
#define IDC_EDIT_REPLACE_ITEM     2012
#define IDC_CHK_SCOPE_CONTAINERS  2013
#define IDC_CHK_SCOPE_ENTITIES    2014
#define IDC_CHK_SCOPE_PLAYERS     2015
#define IDC_CHK_BACKUP            2016
#define IDC_BTN_PREVIEW           2017
#define IDC_BTN_APPLY             2018
#define IDC_BTN_CANCEL            2019
#define IDC_PROGRESS              2020
#define IDC_EDIT_LOG              2021

// Tab 1: World NBT (level.dat)
#define IDC_LVL_NAME              3001
#define IDC_LVL_GAMEMODE          3002
#define IDC_LVL_DIFFICULTY        3003
#define IDC_LVL_CHEATS            3004
#define IDC_LVL_HARDCORE          3005
#define IDC_LVL_DIFF_LOCK         3006
#define IDC_LVL_RAIN              3007
#define IDC_LVL_THUNDER           3008
#define IDC_LVL_DAYTIME           3009
#define IDC_LVL_TIME_MORNING      3010
#define IDC_LVL_TIME_NOON         3011
#define IDC_LVL_TIME_MIDNIGHT     3012
#define IDC_LVL_SPAWN_X           3013
#define IDC_LVL_SPAWN_Y           3014
#define IDC_LVL_SPAWN_Z           3015
#define IDC_LVL_SEED              3016
#define IDC_LVL_PLR_X             3017
#define IDC_LVL_PLR_Y             3018
#define IDC_LVL_PLR_Z             3019
#define IDC_LVL_PLR_HEALTH        3020
#define IDC_LVL_PLR_FOOD          3021
#define IDC_LVL_PLR_XP            3022
#define IDC_LVL_PLR_MODE          3023
#define IDC_BTN_LVL_RELOAD        3024
#define IDC_BTN_LVL_SAVE          3025

// Tab 2: NBT Tree Explorer
#define IDC_COMBO_DAT_FILES       4001
#define IDC_BTN_DAT_LOAD          4002
#define IDC_BTN_DAT_BROWSE        4003
#define IDC_BTN_DAT_SAVE          4004
#define IDC_TREE_NBT              4005
#define IDC_STATIC_NBT_INFO       4006
#define IDC_EDIT_NBT_VAL          4007
#define IDC_BTN_NBT_UPDATE        4008
#define IDC_BTN_NBT_DELETE        4009
