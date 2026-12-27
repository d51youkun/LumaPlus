#pragma once

#include <3ds/types.h>

#define CONFIG(a)        (((config >> (a)) & 1) != 0)
#define MULTICONFIG(a)   ((multiConfig >> (2 * (a))) & 3)
#define BOOTCONFIG(a, b) ((bootConfig >> (a)) & (b))

#define BOOTCFG_NAND         BOOTCONFIG(0, 1)
#define BOOTCFG_EMUINDEX     BOOTCONFIG(1, 3)
#define BOOTCFG_NOFORCEFLAG  BOOTCONFIG(3, 1)
#define BOOTCFG_NTRCARDBOOT  BOOTCONFIG(4, 1)

enum multiOptions
{
    DEFAULTEMU = 0,
    BRIGHTNESS,
    SPLASH,
    PIN,
    NEWCPU,
    AUTOBOOTMODE,
};

enum singleOptions
{
    AUTOBOOTEMU = 0,
    LOADEXTFIRMSANDMODULES,
    PATCHGAMES,
    REDIRECTAPPTHREADS,
    PATCHVERSTRING,
    SHOWGBABOOT,
    PATCHUNITINFO,
    ENABLEDSIEXTFILTER,
    DISABLEARM11EXCHANDLERS,
    ENABLESAFEFIRMROSALINA,
    DISABLEESHOP, // Luma+: bit 10
    HIDEHEALTHANDSAFETY, // Luma+: bit 11
    AUTODELETEUPDATE, // Luma+: bit 12
    BLOCKUPDATENOTIFY, // Luma+: bit 13
    ENABLECAPTURE, // Luma+: bit 14
    ENABLESCREENFILTER, // Luma+: bit 15, default OFF
};

extern u32 config, multiConfig, bootConfig;

void readLumaConfig(void);
bool hasKExt(void);
u32 getKExtSize(void);
u32 getStolenSystemMemRegionSize(void);
bool isTitleLaunchPrevented(u64 titleId);
bool isEShopLaunchPrevented(u64 titleId); // Luma+
bool isUpdateNotifyLaunchPrevented(u64 titleId); // Luma+
void syncHomeIconVisibility(u64 menuTitleId); // Luma+

void injectLumaReservedFirmlaunchParams(void *params);
