/*
*   This file is part of Luma3DS
*   Copyright (C) 2023 Aurora Wright, TuxSH
*
*   This program is free software: you can redistribute it and/or modify
*   it under the terms of the GNU General Public License as published by
*   the Free Software Foundation, either version 3 of the License, or
*   (at your option) any later version.
*
*   This program is distributed in the hope that it will be useful,
*   but WITHOUT ANY WARRANTY; without even the implied warranty of
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
*   GNU General Public License for more details.
*
*   You should have received a copy of the GNU General Public License
*   along with this program.  If not, see <http://www.gnu.org/licenses/>.
*
*   Additional Terms 7.b and 7.c of GPLv3 apply to this file:
*       * Requiring preservation of specified reasonable legal notices or
*         author attributions in that material or in the Appropriate Legal
*         Notices displayed by works containing it.
*       * Prohibiting misrepresentation of the origin of that material,
*         or requiring that modified versions of such material be marked in
*         reasonable ways as different from the original version.
*/

#include <3ds.h>
#include "memory.h"
#include "fmt.h"
#include "luma_config.h"
#include "screen_filters.h"
#include "config_template_ini.h"
#include "ifile.h"
#include "menus/miscellaneous.h"
#include "menus/sysconfig.h"
#include "plugin/plgloader.h"
#include "lumaplus_paths.h"
#include <string.h>

typedef struct CfgData {
    u16 formatVersionMajor, formatVersionMinor;

    u32 config, multiConfig, bootConfig;
    u32 splashDurationMsec;

    u64 hbldr3dsxTitleId;
    u32 rosalinaMenuCombo;
    u32 pluginLoaderFlags;
    s16 ntpTzOffetMinutes;

    ScreenFilter topScreenFilter;
    ScreenFilter bottomScreenFilter;

    u64 autobootTwlTitleId;
    u8 autobootCtrAppmemtype;
    bool autobootCtrUseNs;
} CfgData;

bool saveSettingsRequest = false;
LumaMcuConfig lumaMcuConfig = {
    .volumeSliderOverride = PCT_OVERRIDE_UNSET,
    .ledMasterBrightnessOverride = PCT_OVERRIDE_UNSET,
};

// Offset of LumaMcuConfig within the 200-byte MCU free register area (8 last bytes, non-checksummed data first)
#define LUMA_MCU_CONFIG_FREE_REG_OFFSET (200 - 8)

void LumaConfig_LoadMcuConfig(void)
{
    // Initial values provided by the bootloader (which reads them from the MCU)
    s64 out = 0;
    svcGetSystemInfo(&out, 0x10000, 7);
    lumaMcuConfig.volumeSliderOverride = (u8)out;
    svcGetSystemInfo(&out, 0x10000, 8);
    lumaMcuConfig.volumeSliderOverrideStereoBalance = (s8)out;
    svcGetSystemInfo(&out, 0x10000, 9);
    lumaMcuConfig.ledMasterBrightnessOverride = (u8)out;
    svcGetSystemInfo(&out, 0x10000, 0xA);
    lumaMcuConfig.flags = (u8)out;
}

Result LumaConfig_SaveMcuConfig(void)
{
    // Select the free register index, then write the data, in a single I2C transaction (so that this
    // doesn't race with other users of the free register area). This works because the register address
    // is auto-incremented after the index is written (0x60 -> 0x61), but not past 0x61 (instead, the free
    // register index is incremented)
    u8 buf[1 + sizeof(LumaMcuConfig)];
    buf[0] = LUMA_MCU_CONFIG_FREE_REG_OFFSET;
    memcpy(buf + 1, &lumaMcuConfig, sizeof(LumaMcuConfig));

    Result res = mcuHwcInit();
    if (R_SUCCEEDED(res))
    {
        res = MCUHWC_WriteRegister(0x60, buf, sizeof(buf));
        mcuHwcExit();
    }

    return res;
}

void LumaConfig_SetMcuConfigFlags(u8 mask, u8 value)
{
    u8 newFlags = (lumaMcuConfig.flags & ~mask) | (value & mask);
    if (newFlags != lumaMcuConfig.flags)
    {
        lumaMcuConfig.flags = newFlags;
        LumaConfig_SaveMcuConfig();
    }
}

// English names: written to the ini file (arm9 parses these).
static const char *comboKeyNamesEn[] = {
    "A", "B", "Select", "Start", "Right", "Left", "Up", "Down", "R", "L", "X", "Y",
    "?", "?",
    "ZL", "ZR",
    "?", "?", "?", "?",
    "Touch",
    "?", "?", "?",
    "CStick Right", "CStick Left", "CStick Up", "CStick Down",
    "CPad Right", "CPad Left", "CPad Up", "CPad Down",
};

// Japanese names: display only.
static const char *comboKeyNamesJa[] = {
    "A", "B", "SELECT", "START", "右", "左", "上", "下", "R", "L", "X", "Y",
    "?", "?",
    "ZL", "ZR",
    "?", "?", "?", "?",
    "タッチ",
    "?", "?", "?",
    "Cスティック右", "Cスティック左", "Cスティック上", "Cスティック下",
    "十字キー右", "十字キー左", "十字キー上", "十字キー下",
};

static void convertComboToString(char *out, u32 combo, const char *const *keys)
{

    char *outOrig = out;
    out[0] = 0;
    for(s32 i = 31; i >= 0; i--)
    {
        if(combo & (1 << i))
        {
            strcpy(out, keys[i]);
            out += strlen(keys[i]);
            *out++ = '+';
        }
    }

    if (out != outOrig)
        out[-1] = 0;
}

void LumaConfig_ConvertComboToString(char *out, u32 combo)
{
    convertComboToString(out, combo, comboKeyNamesEn);
}

void LumaConfig_ConvertComboToStringJa(char *out, u32 combo)
{
    convertComboToString(out, combo, comboKeyNamesJa);
}

static size_t LumaConfig_SaveLumaIniConfigToStr(char *out, const CfgData *cfg)
{
    char lumaVerStr[64];
    char lumaRevSuffixStr[16];
    char rosalinaMenuComboStr[128];

    const char *splashPosStr;
    const char *n3dsCpuStr;
    const char *autobootModeStr;

    s64 outInfo;
    svcGetSystemInfo(&outInfo, 0x10000, 1);
    u32 commitHash = (u32)outInfo;

    svcGetSystemInfo(&outInfo, 0x10000, 0x200);
    bool isRelease = (bool)outInfo;

    switch (MULTICONFIG(SPLASH)) {
        default: case 0: splashPosStr = "off"; break;
        case 1: splashPosStr = "before payloads"; break;
        case 2: splashPosStr = "after payloads"; break;
    }

    switch (MULTICONFIG(NEWCPU)) {
        default: case 0: n3dsCpuStr = "off"; break;
        case 1: n3dsCpuStr = "clock"; break;
        case 2: n3dsCpuStr = "l2"; break;
        case 3: n3dsCpuStr = "clock+l2"; break;
    }

    switch (MULTICONFIG(AUTOBOOTMODE)) {
        default: case 0: autobootModeStr = "off"; break;
        case 1: autobootModeStr = "3ds"; break;
        case 2: autobootModeStr = "dsi"; break;
    }

    strcpy(lumaVerStr, "Luma+ " LUMAPLUS_VERSION);

    if (isRelease) {
        strcpy(lumaRevSuffixStr, "");
    } else {
        sprintf(lumaRevSuffixStr, "-%08lx", (u32)commitHash);
    }

    LumaConfig_ConvertComboToString(rosalinaMenuComboStr, cfg->rosalinaMenuCombo);

    static const int pinOptionToDigits[] = { 0, 4, 6, 8 };
    int pinNumDigits = pinOptionToDigits[MULTICONFIG(PIN)];

    char topScreenFilterGammaStrs[3][32];
    char topScreenFilterContrastStrs[3][32];
    char bottomScreenFilterGammaStrs[3][32];
    char bottomScreenFilterContrastStrs[3][32];
    for (u32 ch = 0; ch < 3; ch++)
    {
        floatToString(topScreenFilterGammaStrs[ch], cfg->topScreenFilter.gamma[ch], 6, false);
        floatToString(topScreenFilterContrastStrs[ch], cfg->topScreenFilter.contrast[ch], 6, false);
        floatToString(bottomScreenFilterGammaStrs[ch], cfg->bottomScreenFilter.gamma[ch], 6, false);
        floatToString(bottomScreenFilterContrastStrs[ch], cfg->bottomScreenFilter.contrast[ch], 6, false);
    }

    int n = sprintf(
        out, (const char *)config_template_ini,
        lumaVerStr, lumaRevSuffixStr,

        (int)cfg->formatVersionMajor, (int)cfg->formatVersionMinor,
        (int)CONFIG(AUTOBOOTEMU), (int)CONFIG(LOADEXTFIRMSANDMODULES),
        (int)CONFIG(PATCHGAMES), (int)CONFIG(REDIRECTAPPTHREADS),
        (int)CONFIG(PATCHVERSTRING), (int)CONFIG(SHOWGBABOOT),

        1 + (int)MULTICONFIG(DEFAULTEMU), 4 - (int)MULTICONFIG(BRIGHTNESS),
        splashPosStr, (unsigned int)cfg->splashDurationMsec,
        pinNumDigits, n3dsCpuStr,
        autobootModeStr,

        cfg->hbldr3dsxTitleId, rosalinaMenuComboStr, (int)(cfg->pluginLoaderFlags & 1),
        (int)cfg->ntpTzOffetMinutes,

        (int)cfg->topScreenFilter.cct, (int)cfg->bottomScreenFilter.cct,
        topScreenFilterGammaStrs[0], topScreenFilterGammaStrs[1], topScreenFilterGammaStrs[2],
        bottomScreenFilterGammaStrs[0], bottomScreenFilterGammaStrs[1], bottomScreenFilterGammaStrs[2],
        topScreenFilterContrastStrs[0], topScreenFilterContrastStrs[1], topScreenFilterContrastStrs[2],
        bottomScreenFilterContrastStrs[0], bottomScreenFilterContrastStrs[1], bottomScreenFilterContrastStrs[2],
        (int)cfg->topScreenFilter.invert, (int)cfg->bottomScreenFilter.invert,

        cfg->autobootTwlTitleId, (int)cfg->autobootCtrAppmemtype, (int)cfg->autobootCtrUseNs,

        (int)CONFIG(PATCHUNITINFO), (int)CONFIG(ENABLEDSIEXTFILTER),
        (int)CONFIG(DISABLEARM11EXCHANDLERS), (int)CONFIG(ENABLESAFEFIRMROSALINA),
        0, // hide_health_and_safety removed in 1.5.6
        (int)CONFIG(BLOCKUPDATENOTIFY),
        (int)CONFIG(ENABLECAPTURE), (int)CONFIG(ENABLESCREENFILTER)
    );

    return n < 0 ? 0 : (size_t)n;
}

void LumaConfig_RequestSaveSettings(void) {
    saveSettingsRequest = true;
}

// Luma+ SD protection: atomic settings save with 3-generation backups.
// tmp file -> flush -> rotate 設定.ini to バックアップ/設定-1.ini ->
// rename tmp into place. Power loss mid-save leaves either the old
// settings or a restorable backup. CTRNAND keeps the legacy single file.
static Result saveIni(bool isSdMode, const char *buf, size_t n)
{
    IFile file;
    u64 total = 0;

    if (!isSdMode)
    {
        Result res = LumaPlus_OpenFile(&file, ARCHIVE_NAND_RW, LEGACY_CONFIG_FILE, FS_OPEN_CREATE | FS_OPEN_WRITE);
        if (R_SUCCEEDED(res)) res = IFile_SetSize(&file, n);
        if (R_SUCCEEDED(res)) res = IFile_Write(&file, &total, buf, n, FS_WRITE_FLUSH);
        IFile_Close(&file);
        return res;
    }

    LumaPlus_CreateDirs();

    // Skip the write entirely when nothing changed (fewer SD writes).
    static char existing[0x2000 + 0x400];
    if (R_SUCCEEDED(LumaPlus_OpenFile(&file, ARCHIVE_SDMC, LUMAPLUS_CONFIG_FILE, FS_OPEN_READ)))
    {
        u64 size = 0;
        IFile_GetSize(&file, &size);
        Result r = (size == n && size < sizeof(existing))
            ? IFile_Read(&file, &total, existing, (u32)size) : -1;
        IFile_Close(&file);
        if (R_SUCCEEDED(r) && total == n && memcmp(existing, buf, n) == 0)
            return 0;
    }

    Result res = LumaPlus_OpenFile(&file, ARCHIVE_SDMC, LUMAPLUS_CONFIG_FILE ".tmp", FS_OPEN_CREATE | FS_OPEN_WRITE);
    if (R_SUCCEEDED(res)) res = IFile_SetSize(&file, n);
    if (R_SUCCEEDED(res)) res = IFile_Write(&file, &total, buf, n, FS_WRITE_FLUSH);
    IFile_Close(&file);
    if (R_FAILED(res))
        return res;

    FS_Archive archive;
    res = FSUSER_OpenArchive(&archive, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""));
    if (R_FAILED(res))
        return res;
    // Luma+ 1.5.5: clear each destination before renaming; leftovers
    // from an interrupted save used to block all later saves.
    LumaPlus_DeleteFile(archive, LUMAPLUS_BACKUPS_DIR "/設定-3.ini");
    LumaPlus_RenameFile(archive, LUMAPLUS_BACKUPS_DIR "/設定-2.ini", LUMAPLUS_BACKUPS_DIR "/設定-3.ini");
    LumaPlus_DeleteFile(archive, LUMAPLUS_BACKUPS_DIR "/設定-2.ini");
    LumaPlus_RenameFile(archive, LUMAPLUS_BACKUPS_DIR "/設定-1.ini", LUMAPLUS_BACKUPS_DIR "/設定-2.ini");
    LumaPlus_DeleteFile(archive, LUMAPLUS_BACKUPS_DIR "/設定-1.ini");
    LumaPlus_RenameFile(archive, LUMAPLUS_CONFIG_FILE, LUMAPLUS_BACKUPS_DIR "/設定-1.ini");
    res = LumaPlus_RenameFile(archive, LUMAPLUS_CONFIG_FILE ".tmp", LUMAPLUS_CONFIG_FILE);
    if (R_FAILED(res))
    {
        LumaPlus_DeleteFile(archive, LUMAPLUS_CONFIG_FILE);
        res = LumaPlus_RenameFile(archive, LUMAPLUS_CONFIG_FILE ".tmp", LUMAPLUS_CONFIG_FILE);
    }
    FSUSER_CloseArchive(archive);
    if (R_FAILED(res))
    {
        // Last resort: plain overwrite of the settings file.
        total = 0;
        res = LumaPlus_OpenFile(&file, ARCHIVE_SDMC, LUMAPLUS_CONFIG_FILE, FS_OPEN_CREATE | FS_OPEN_WRITE);
        if (R_SUCCEEDED(res)) res = IFile_SetSize(&file, n);
        if (R_SUCCEEDED(res)) res = IFile_Write(&file, &total, buf, n, FS_WRITE_FLUSH);
        IFile_Close(&file);
    }
    return res;
}

Result LumaConfig_SaveSettings(void)
{
    char inibuf[0x2000 + 0x400]; // eyeballed. TODO use #embed

    CfgData configData;

    u32 formatVersion;
    u32 config, multiConfig, bootConfig;
    u32 splashDurationMsec;

    u8 autobootCtrAppmemtype;
    bool autobootCtrUseNs;
    u64 autobootTwlTitleId;

    s64 out;
    bool isSdMode;

    svcGetSystemInfo(&out, 0x10000, 2);
    formatVersion = (u32)out;
    svcGetSystemInfo(&out, 0x10000, 3);
    config = (u32)out;
    svcGetSystemInfo(&out, 0x10000, 4);
    multiConfig = (u32)out;
    svcGetSystemInfo(&out, 0x10000, 5);
    bootConfig = (u32)out;
    svcGetSystemInfo(&out, 0x10000, 6);
    splashDurationMsec = (u32)out;

    svcGetSystemInfo(&out, 0x10000, 0x10);
    autobootTwlTitleId = (u64)out;
    svcGetSystemInfo(&out, 0x10000, 0x11);
    autobootCtrAppmemtype = (u8)out;
    svcGetSystemInfo(&out, 0x10000, 0x12);
    autobootCtrUseNs = (bool)out;

    svcGetSystemInfo(&out, 0x10000, 0x203);
    isSdMode = (bool)out;

    configData.formatVersionMajor = (u16)(formatVersion >> 16);
    configData.formatVersionMinor = (u16)formatVersion;
    configData.config = config;
    configData.multiConfig = multiConfig;
    configData.bootConfig = bootConfig;
    configData.splashDurationMsec = splashDurationMsec;
    configData.hbldr3dsxTitleId = Luma_SharedConfig->selected_hbldr_3dsx_tid;
    configData.rosalinaMenuCombo = menuCombo;
    configData.pluginLoaderFlags = PluginLoader__IsEnabled();
    configData.ntpTzOffetMinutes = (s16)lastNtpTzOffset;
    configData.topScreenFilter = topScreenFilter;
    configData.bottomScreenFilter = bottomScreenFilter;
    configData.autobootTwlTitleId = autobootTwlTitleId;
    configData.autobootCtrAppmemtype = autobootCtrAppmemtype;
    configData.autobootCtrUseNs = autobootCtrUseNs;

    size_t n = LumaConfig_SaveLumaIniConfigToStr(inibuf, &configData);

    // FIXME: this is UB we should port snprintf sometime (as well as fix other tech debt in Rosalina)
    if (n + 1 >= sizeof(inibuf)) {
        __builtin_trap();
    }

    return n > 0 ? saveIni(isSdMode, inibuf, n) : -1;
}
