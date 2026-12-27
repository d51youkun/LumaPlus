/*
*   This file is part of Luma3DS
*   Copyright (C) 2016-2021 Aurora Wright, TuxSH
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

#include "fs.h"
#include "memory.h"
#include "fmt.h"
#include "crypto.h"
#include "cache.h"
#include "screen.h"
#include "draw.h"
#include "utils.h"
#include "fatfs/ff.h"
#include "buttons.h"
#include "firm.h"
#include "crypto.h"
#include "strings.h"
#include "alignedseqmemcpy.h"
#include "i2c.h"
#include "lumaplus_paths.h"

static FATFS sdFs,
             nandFs;

// Luma+ SD protection: set when the boot-time SD check finds an inconsistent
// filesystem. While set, every SD write through this file is refused (reads
// and CTRNAND writes continue), so a damaged card is not made worse.
static bool sdWriteBlocked = false;
static const char *sdBlockReason = "";

bool sdWritesBlocked(void)
{
    return sdWriteBlocked;
}

const char *sdWriteBlockReason(void)
{
    return sdBlockReason;
}

// Is this path on the SD card? Relative paths resolve against the current
// drive, which is SD whenever isSdMode is set.
static bool pathIsOnSd(const char *path)
{
    if (strncmp(path, "sdmc:", 5) == 0) return true;
    if (strncmp(path, "nand:", 5) == 0) return false;
    return isSdMode;
}

static bool sdWriteAllowed(const char *path)
{
    return !sdWriteBlocked || !pathIsOnSd(path);
}

// Boot-time SD sanity check. Deliberately conservative: a fresh card with
// no Luma+/Nintendo 3DS folders yet is fine (first install), only a
// filesystem that contradicts itself blocks writes.
static void checkSdCard(void)
{
    // Luma+ 1.3.0 boot speed: do NOT call f_getfree() here. When the
    // FSINFO free-cluster count is invalid (common after the card was
    // used in a PC), FatFs scans the entire FAT to count free
    // clusters, which can take seconds on a large card and delays
    // every boot. The geometry f_mount already parsed is enough for
    // the sanity check: a filesystem that contradicts itself still
    // blocks writes, a healthy one boots immediately.
    if (sdFs.fs_type == 0 || sdFs.csize == 0 || sdFs.n_fatent < 3 ||
        sdFs.database <= sdFs.fatbase || sdFs.fsize == 0)
    {
        sdWriteBlocked = true;
        sdBlockReason = "SDの容量情報が壊れています";
        return;
    }
}

static bool switchToMainDir(bool isSd)
{
    // SD: Japanese folder is the working directory (writes go there).
    // CTRNAND: /rw/luma is kept as-is.
    const char *mainDir = isSd ? LUMAPLUS_DIR : "/rw/luma";

    switch(f_chdir(mainDir))
    {
        case FR_OK:
            return true;
        case FR_NO_PATH:
        {
            if (isSd && sdWriteBlocked)
            {
                // Read-only fallback so legacy /luma files can still be read.
                return f_chdir(LUMAPLUS_DIR_LEGACY) == FR_OK || f_chdir("/") == FR_OK;
            }
            if (f_mkdir(mainDir) != FR_OK)
            {
                error("Luma+フォルダを作成できませんでした。");
                return false;
            }
            return switchToMainDir(isSd);
        }
        default:
            return false;
    }
}

bool mountSdCardPartition(bool switchMainDir)
{
    static bool sdInitialized = false;
    if (!sdInitialized)
    {
        sdInitialized = f_mount(&sdFs, "sdmc:", 1) == FR_OK;
        if (sdInitialized)
            checkSdCard();
    }

    if (sdInitialized && switchMainDir)
        return f_chdrive("sdmc:") == FR_OK && switchToMainDir(true);
    return sdInitialized;
}

void createLumaPlusDirs(void)
{
    if (!isSdMode || sdWriteBlocked) return;

    static const char *dirs[] = {
        LUMAPLUS_PAYLOADS_DIR, LUMAPLUS_PLUGINS_DIR, LUMAPLUS_TITLES_DIR,
        LUMAPLUS_SYSMODULES_DIR, LUMAPLUS_SCREENSHOTS_DIR, LUMAPLUS_DUMPS_DIR,
        LUMAPLUS_BACKUPS_DIR,
    };
    for (u32 i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++)
        f_mkdir(dirs[i]); // ignore FR_EXIST etc.
}

bool remountCtrNandPartition(bool switchMainDir)
{
    static bool nandInitialized = false;
    int res = FR_OK;

    if (!nandInitialized)
    {
        res = f_mount(&nandFs, "nand:", 1);
        nandInitialized = res == FR_OK;
    }

    if (nandInitialized && switchMainDir)
        return f_chdrive("nand:") == FR_OK && switchToMainDir(false);
    return nandInitialized;
}

void unmountPartitions(void)
{
    f_unmount("nand:");
    f_unmount("sdmc:");
}

// Translate a Japanese relative path (relative to /Luma+/) to its legacy
// /luma/ equivalent. Returns false when there is no legacy equivalent.
static bool legacyPathFor(const char *path, char *out, u32 outSize)
{
    static const struct { const char *jp; const char *legacy; } map[] = {
        { LUMAPLUS_CONFIG_FILE,    LEGACY_CONFIG_FILE },
        { LUMAPLUS_PAYLOADS_DIR "/",    LEGACY_PAYLOADS_DIR "/" },
        { LUMAPLUS_PLUGINS_DIR "/",     LEGACY_PLUGINS_DIR "/" },
        { LUMAPLUS_TITLES_DIR "/",      LEGACY_TITLES_DIR "/" },
        { LUMAPLUS_SYSMODULES_DIR "/",  LEGACY_SYSMODULES_DIR "/" },
        { LUMAPLUS_SCREENSHOTS_DIR "/", LEGACY_SCREENSHOTS_DIR "/" },
        { LUMAPLUS_DUMPS_DIR "/",       LEGACY_DUMPS_DIR "/" },
        { LUMAPLUS_BACKUPS_DIR "/",     LEGACY_BACKUPS_DIR "/" },
        { "起動画面.bin",        "splash.bin" },
        { "起動画面_下.bin",     "splashbottom.bin" },
        { "起動画面_PIN.bin",    "splashpin.bin" },
        { "PINメッセージ.txt",   "pinmessage.txt" },
    };

    for (u32 i = 0; i < sizeof(map) / sizeof(map[0]); i++)
    {
        u32 jpLen = strlen(map[i].jp);
        if (strncmp(path, map[i].jp, jpLen) == 0)
        {
            // Exact match required for plain files, prefix for directories.
            bool isDir = map[i].jp[jpLen - 1] == '/';
            if (!isDir && path[jpLen] != 0) continue;
            if (strlen(LUMAPLUS_DIR_LEGACY) + 1 + strlen(map[i].legacy) + strlen(path + jpLen) + 1 > outSize)
                return false;
            strcpy(out, LUMAPLUS_DIR_LEGACY "/"); strcat(out, map[i].legacy); strcat(out, path + jpLen);
            return true;
        }
    }

    // Anything else relative to /Luma+/ may exist under /luma/ with the
    // same name (pin.bin, native.firm, twl_upscaling_filter.bin, ...).
    if (strlen(LUMAPLUS_DIR_LEGACY) + 1 + strlen(path) + 1 > outSize)
        return false;
    strcpy(out, LUMAPLUS_DIR_LEGACY "/"); strcat(out, path);
    return true;
}

static u32 fileReadImpl(void *dest, const char *path, u32 maxSize)
{
    FIL file;
    FRESULT result = FR_OK;
    u32 ret = 0;

    if(f_open(&file, path, FA_READ) != FR_OK) return ret;

    u32 size = f_size(&file);
    if(dest == NULL) ret = size;
    else if(size <= maxSize)
        result = f_read(&file, dest, size, (unsigned int *)&ret);
    result |= f_close(&file);

    return result == FR_OK ? ret : 0;
}

u32 fileRead(void *dest, const char *path, u32 maxSize)
{
    u32 ret = fileReadImpl(dest, path, maxSize);
    if (ret != 0) return ret;

    // Luma+ dual read: relative SD paths fall back to legacy /luma/.
    // (A zero-length file also falls through; it then reads as missing,
    // which matches how every caller already treats empty files.)
    if (isSdMode && path[0] != '/' && strchr(path, ':') == NULL)
    {
        char legacy[256];
        if (legacyPathFor(path, legacy, sizeof(legacy)))
            ret = fileReadImpl(dest, legacy, maxSize);
    }
    return ret;
}

bool fileExists(const char *path)
{
    return f_stat(path, NULL) == FR_OK;
}

u32 getFileSize(const char *path)
{
    return fileRead(NULL, path, 0);
}

static bool createParentDirs(const char *path)
{
    bool ok = true;
    for(u32 i = 1; path[i] != 0; i++)
        if(path[i] == '/')
        {
            char folder[i + 1];
            memcpy(folder, path, i);
            folder[i] = 0;
            FRESULT res = f_mkdir(folder);
            if (res != FR_OK && res != FR_EXIST) ok = false;
        }
    return ok;
}

bool fileWrite(const void *buffer, const char *path, u32 size)
{
    if (!sdWriteAllowed(path)) return false;

    FIL file;
    FRESULT result = FR_OK;

    switch(f_open(&file, path, FA_WRITE | FA_OPEN_ALWAYS))
    {
        case FR_OK:
        {
            unsigned int written = 0;
            result = f_write(&file, buffer, size, &written);
            if(result == FR_OK) result = f_truncate(&file);
            if(result == FR_OK) result = f_sync(&file);
            result |= f_close(&file);

            return result == FR_OK && (u32)written == size;
        }
        case FR_NO_PATH:
            return createParentDirs(path) && fileWrite(buffer, path, size);
        default:
            return false;
    }
}

// Luma+: atomic replace via "<path>.tmp" in the same directory:
// write -> f_sync -> close -> rename. f_rename cannot overwrite, so the
// caller rotates the current file away first (see rotateConfigBackups);
// if the destination still exists this fails without touching it.
bool fileWriteAtomic(const void *buffer, const char *path, u32 size)
{
    if (!sdWriteAllowed(path)) return false;

    char tmpPath[256];
    if (strlen(path) + 5 > sizeof(tmpPath))
        return false;
    sprintf(tmpPath, "%s.tmp", path);

    FIL file;
    if (f_open(&file, tmpPath, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK)
    {
        if (!createParentDirs(tmpPath)) return false;
        if (f_open(&file, tmpPath, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return false;
    }

    unsigned int written = 0;
    FRESULT result = f_write(&file, buffer, size, &written);
    if (result == FR_OK) result = f_sync(&file);
    result |= f_close(&file);
    if (result != FR_OK || (u32)written != size)
        return false; // tmp file is left behind; it is never read

    if (f_rename(tmpPath, path) == FR_OK)
        return true;
    // Luma+ 1.5.5: destination may still exist (rotation failed or a
    // previous save was interrupted). Remove it and retry once.
    f_unlink(path);
    return f_rename(tmpPath, path) == FR_OK;
}

// Luma+: rotate 設定.ini generations into バックアップ/ (3 generations).
// Current file becomes 設定-1.ini, older ones shift up, 設定-3.ini is
// dropped. After this, 設定.ini does not exist, so fileWriteAtomic can
// rename the new file into place. If power is lost in between, the boot
// code recovers from 設定-1.ini.
bool rotateConfigBackups(void)
{
    if (!isSdMode) return true; // CTRNAND keeps the legacy single file
    if (sdWriteBlocked) return false;

    createParentDirs(LUMAPLUS_BACKUPS_DIR "/x");

    char oldest[128], older[128], newer[128];
    sprintf(oldest, "%s/設定-3.ini", LUMAPLUS_BACKUPS_DIR);
    sprintf(older, "%s/設定-2.ini", LUMAPLUS_BACKUPS_DIR);
    sprintf(newer, "%s/設定-1.ini", LUMAPLUS_BACKUPS_DIR);

    // Luma+ 1.5.5: clear each destination first; a leftover file from
    // an interrupted save used to make every later rename fail, so
    // settings could never be saved again.
    f_unlink(oldest);
    if (fileExists(older)) f_rename(older, oldest);
    f_unlink(older);
    if (fileExists(newer)) f_rename(newer, older);
    f_unlink(newer);
    if (fileExists(LUMAPLUS_CONFIG_FILE))
        return f_rename(LUMAPLUS_CONFIG_FILE, newer) == FR_OK;
    return true;
}

bool fileDelete(const char *path)
{
    if (!sdWriteAllowed(path)) return false;
    return f_unlink(path) == FR_OK;
}

bool fileCopy(const char *pathSrc, const char *pathDst, bool replace, void *tmpBuffer, size_t bufferSize)
{
    if (!sdWriteAllowed(pathDst)) return false;

    FIL fileSrc, fileDst;
    FRESULT res;

    res = f_open(&fileSrc, pathSrc, FA_READ);
    if (res != FR_OK)
        return true; // Succeed if the source file doesn't exist

    size_t szSrc = f_size(&fileSrc), rem = szSrc;

    res = f_open(&fileDst, pathDst, FA_WRITE | (replace ? FA_CREATE_ALWAYS : FA_CREATE_NEW));

    if (res == FR_EXIST)
    {
        // We did not fail
        f_close(&fileSrc);
        return true;
    }
    else if (res == FR_NO_PATH)
    {
        // Only create the last dir in the hierarchy
        const char *c;
        for (c = pathDst + strlen(pathDst); *c != '/' && c >= pathDst; --c);
        if (c >= pathDst && c - pathDst <= FF_MAX_LFN && *c != '\0')
        {
            char path[FF_MAX_LFN + 1];
            strncpy(path, pathDst, c - pathDst);
            path[c - pathDst] = '\0';
            res = f_mkdir(path);
        }

        if (res == FR_OK)
            res = f_open(&fileDst, pathDst, FA_WRITE | (replace ? FA_CREATE_ALWAYS : FA_CREATE_NEW));
    }

    if (res != FR_OK)
    {
        f_close(&fileSrc);
        return false;
    }

    while (rem > 0)
    {
        size_t sz = rem >= bufferSize ? bufferSize : rem;
        UINT n = 0;

        res = f_read(&fileSrc, tmpBuffer, sz, &n);
        if (n != sz)
            res = FR_INT_ERR; // should not happen

        if (res == FR_OK)
        {
            res = f_write(&fileDst, tmpBuffer, sz, &n);
            if (n != sz)
                res = FR_DENIED; // disk full
        }

        if (res != FR_OK)
        {
            f_close(&fileSrc);
            f_close(&fileDst);
            f_unlink(pathDst); // oops, failed
            return false;
        }
        rem -= sz;
    }

    f_sync(&fileDst);
    f_close(&fileSrc);
    f_close(&fileDst);

    return true;
}

bool createDir(const char *path)
{
    if (!sdWriteAllowed(path)) return false;
    FRESULT res = f_mkdir(path);
    return res == FR_OK || res == FR_EXIST;
}

bool findPayload(char *path, u32 pressed)
{
    const char *pattern;

    if(pressed & BUTTON_LEFT) pattern = PATTERN("left");
    else if(pressed & BUTTON_RIGHT) pattern = PATTERN("right");
    else if(pressed & BUTTON_UP) pattern = PATTERN("up");
    else if(pressed & BUTTON_DOWN) pattern = PATTERN("down");
    else if(pressed & BUTTON_START) pattern = PATTERN("start");
    else if(pressed & BUTTON_B) pattern = PATTERN("b");
    else if(pressed & BUTTON_X) pattern = PATTERN("x");
    else if(pressed & BUTTON_Y) pattern = PATTERN("y");
    else if(pressed & BUTTON_R1) pattern = PATTERN("r");
    else if(pressed & BUTTON_A) pattern = PATTERN("a");
    else pattern = PATTERN("select");

    // Luma+: Japanese payload folder first, legacy /luma/payloads second.
    // On CTRNAND the working directory is /rw/luma, so only the legacy
    // relative name applies there.
    static const char *dirsSd[] = { LUMAPLUS_PAYLOADS_DIR, LUMAPLUS_DIR_LEGACY "/" LEGACY_PAYLOADS_DIR };
    static const char *dirsNand[] = { LEGACY_PAYLOADS_DIR };
    const char **dirs = isSdMode ? dirsSd : dirsNand;
    u32 numDirs = isSdMode ? 2 : 1;

    for (u32 i = 0; i < numDirs; i++)
    {
        DIR dir;
        FILINFO info;

        if(f_findfirst(&dir, &info, dirs[i], pattern) != FR_OK) continue;

        f_closedir(&dir);

        if(!info.fname[0]) continue;

        sprintf(path, "%s/%s", dirs[i], info.fname);
        return true;
    }

    return false;
}

bool payloadMenu(char *path, bool *hasDisplayedMenu)
{
    DIR dir;

    *hasDisplayedMenu = false;

    // Luma+: merge Japanese and legacy payload folders (Japanese wins on
    // duplicate names). CTRNAND only has the legacy folder.
    static const char *dirsSd[] = { LUMAPLUS_PAYLOADS_DIR, LUMAPLUS_DIR_LEGACY "/" LEGACY_PAYLOADS_DIR };
    static const char *dirsNand[] = { LEGACY_PAYLOADS_DIR };
    const char **dirs = isSdMode ? dirsSd : dirsNand;
    u32 numDirs = isSdMode ? 2 : 1;

    FILINFO info;
    u32 payloadNum = 0;
    char payloadList[20][49];
    const char *payloadDir[20];

    for (u32 d = 0; d < numDirs && payloadNum < 20; d++)
    {
        if(f_opendir(&dir, dirs[d]) != FR_OK) continue;

        while(f_readdir(&dir, &info) == FR_OK && info.fname[0] != 0 && payloadNum < 20)
        {
            if(info.fname[0] == '.') continue;

            u32 nameLength = strlen(info.fname);

            if(nameLength < 6 || nameLength > 52) continue;

            nameLength -= 5;

            if(memcmp(info.fname + nameLength, ".firm", 5) != 0) continue;

            bool duplicate = false;
            for (u32 i = 0; i < payloadNum; i++)
                if (strlen(payloadList[i]) == nameLength && memcmp(payloadList[i], info.fname, nameLength) == 0)
                    duplicate = true;
            if (duplicate) continue;

            memcpy(payloadList[payloadNum], info.fname, nameLength);
            payloadList[payloadNum][nameLength] = 0;
            payloadDir[payloadNum] = dirs[d];
            payloadNum++;
        }

        f_closedir(&dir);
    }

    if(!payloadNum) return false;

    u32 pressed = 0,
        selectedPayload = 0;

    if(payloadNum != 1)
    {
        initScreens();
        *hasDisplayedMenu = true;

        drawString(true, 10, 10, COLOR_TITLE, "Luma+ チェインローダー");
        drawString(true, 10, 10 + SPACING_Y, COLOR_TITLE, "Aで選択、STARTで終了");

        for(u32 i = 0, posY = 10 + 3 * SPACING_Y, color = COLOR_RED; i < payloadNum; i++, posY += SPACING_Y)
        {
            drawString(true, 10, posY, color, payloadList[i]);
            if(color == COLOR_RED) color = COLOR_WHITE;
        }

        while(pressed != BUTTON_A && pressed != BUTTON_START)
        {
            do
            {
                pressed = waitInput(true) & MENU_BUTTONS;
            }
            while(!pressed);

            u32 oldSelectedPayload = selectedPayload;

            switch(pressed)
            {
                case BUTTON_UP:
                    selectedPayload = !selectedPayload ? payloadNum - 1 : selectedPayload - 1;
                    break;
                case BUTTON_DOWN:
                    selectedPayload = selectedPayload == payloadNum - 1 ? 0 : selectedPayload + 1;
                    break;
                case BUTTON_LEFT:
                    selectedPayload = 0;
                    break;
                case BUTTON_RIGHT:
                    selectedPayload = payloadNum - 1;
                    break;
                default:
                    continue;
            }

            if(oldSelectedPayload == selectedPayload) continue;

            drawString(true, 10, 10 + (3 + oldSelectedPayload) * SPACING_Y, COLOR_WHITE, payloadList[oldSelectedPayload]);
            drawString(true, 10, 10 + (3 + selectedPayload) * SPACING_Y, COLOR_RED, payloadList[selectedPayload]);
        }
    }

    if(pressed != BUTTON_START)
    {
        sprintf(path, "%s/%s.firm", payloadDir[selectedPayload], payloadList[selectedPayload]);

        return true;
    }

    while(HID_PAD & MENU_BUTTONS);
    wait(200ULL); // Luma+: was 2s

    return false;
}

u32 firmRead(void *dest, u32 firmType)
{
    static const char *firmFolders[][2] = {{"00000002", "20000002"},
                                           {"00000102", "20000102"},
                                           {"00000202", "20000202"},
                                           {"00000003", "20000003"},
                                           {"00000001", "20000001"}};

    char folderPath[64],
         path[128];

    sprintf(folderPath, "nand:/title/00040138/%s/content", firmFolders[firmType][ISN3DS ? 1 : 0]);

    DIR dir;
    u32 firmVersion = 0xFFFFFFFF;

    if(f_opendir(&dir, folderPath) != FR_OK) goto exit;

    FILINFO info;

    //Parse the target directory
    while(f_readdir(&dir, &info) == FR_OK && info.fname[0] != 0)
    {
        //Not a cxi
        if(info.fname[9] != 'a' || strlen(info.fname) != 12) continue;

        u32 tempVersion = hexAtoi(info.altname, 8);

        //Found an older cxi
        if(tempVersion < firmVersion) firmVersion = tempVersion;
    }

    if(f_closedir(&dir) != FR_OK || firmVersion == 0xFFFFFFFF) goto exit;

    //Complete the string with the .app name
    sprintf(path, "%s/%08lx.app", folderPath, firmVersion);

    if(fileRead(dest, path, 0x400000 + sizeof(Cxi) + 0x200) <= sizeof(Cxi) + 0x400) firmVersion = 0xFFFFFFFF;

exit:
    return firmVersion;
}

void findDumpFile(const char *folderPath, char *fileName)
{
    DIR dir;
    FRESULT result;

    for(u32 n = 0; n <= 99999999; n++)
    {
        FILINFO info;

        sprintf(fileName, "crash_dump_%08lu.dmp", n);
        result = f_findfirst(&dir, &info, folderPath, fileName);

        if(result != FR_OK || !info.fname[0]) break;
    }

    if(result == FR_OK) f_closedir(&dir);
}

static u8 fileCopyBuffer[0x10000];

static const u8 boot9Sha256[32] = {
    0x2F, 0x88, 0x74, 0x4F, 0xEE, 0xD7, 0x17, 0x85, 0x63, 0x86, 0x40, 0x0A, 0x44, 0xBB, 0xA4, 0xB9,
    0xCA, 0x62, 0xE7, 0x6A, 0x32, 0xC7, 0x15, 0xD4, 0xF3, 0x09, 0xC3, 0x99, 0xBF, 0x28, 0x16, 0x6F
};

static const u8 boot11Sha256[32] = {
    0x74, 0xDA, 0xAC, 0xE1, 0xF8, 0x06, 0x7B, 0x66, 0xCC, 0x81, 0xFC, 0x30, 0x7A, 0x3F, 0xDB, 0x50,
    0x9C, 0xBE, 0xDC, 0x32, 0xF9, 0x03, 0xAE, 0xBE, 0x90, 0x61, 0x44, 0xDE, 0xA7, 0xA0, 0x75, 0x12
};

static bool backupEssentialFiles(void)
{
    size_t sz = sizeof(fileCopyBuffer);

    u32 deviceID = *(vu32*)0x01FFB804;
    char pathStart[0x30];
    // SD: /Luma+/バックアップ/<ID>/, CTRNAND: /rw/luma/backups/<ID>/ (legacy)
    sprintf(pathStart, "%s/%08lX/", isSdMode ? LUMAPLUS_BACKUPS_DIR : LEGACY_BACKUPS_DIR, deviceID);
    char fullPath[0x80];

    f_mkdir(isSdMode ? LUMAPLUS_BACKUPS_DIR : LEGACY_BACKUPS_DIR);
    f_mkdir(pathStart);

    bool ok = true;
    sprintf(fullPath, "%sHWCAL0.dat", pathStart);
    ok = ok && fileCopy("nand:/ro/sys/HWCAL0.dat", fullPath, false, fileCopyBuffer, sz);
    sprintf(fullPath, "%sHWCAL1.dat", pathStart);
    ok = ok && fileCopy("nand:/ro/sys/HWCAL1.dat", fullPath, false, fileCopyBuffer, sz);

    sprintf(fullPath, "%sLocalFriendCodeSeed_A", pathStart);
    ok = ok && fileCopy("nand:/rw/sys/LocalFriendCodeSeed_A", fullPath, false, fileCopyBuffer, sz); // often doesn't exist
    sprintf(fullPath, "%sLocalFriendCodeSeed_B", pathStart);
    ok = ok && fileCopy("nand:/rw/sys/LocalFriendCodeSeed_B", fullPath, false, fileCopyBuffer, sz);

    sprintf(fullPath, "%sSecureInfo_A", pathStart);
    ok = ok && fileCopy("nand:/rw/sys/SecureInfo_A", fullPath, false, fileCopyBuffer, sz);
    sprintf(fullPath, "%sSecureInfo_B", pathStart);
    ok = ok && fileCopy("nand:/rw/sys/SecureInfo_B", fullPath, false, fileCopyBuffer, sz); // often doesn't exist

    if (!ok) return false;

    alignedseqmemcpy(fileCopyBuffer, (const void *)0x10012000, 0x100);
    sprintf(fullPath, "%sotp.bin", pathStart);
    if (getFileSize(fullPath) != 0x100)
        ok = ok && fileWrite(fileCopyBuffer, fullPath, 0x100);

    if (!ok) return false;

    // On dev boards, but not O3DS IS_DEBUGGER, hwcal is on an EEPROM chip accessed via I2C
    u8 c = mcuConsoleInfo[0];
    if (c == 2 || c == 4 || (ISN3DS && c == 5) || c == 6)
    {
        sprintf(fullPath, "%sHWCAL_01_EEPROM.dat", pathStart);
        I2C_readRegBuf(I2C_DEV_EEPROM, 0, fileCopyBuffer, 0x1000); // Up to two instances of hwcal, with the second one @0x800
        if (getFileSize(fullPath) != 0x1000)
            ok = ok && fileWrite(fileCopyBuffer, fullPath, 0x1000);
    }

    // B9S bootrom backups
    u32 hash[32/4];
    sha(hash, (const void *)0x08080000, 0x10000, SHA_256_MODE);
    sprintf(fullPath, "%sboot9.bin", pathStart);
    if (memcmp(hash, boot9Sha256, 32) == 0 && getFileSize(fullPath) != 0x10000)
        ok = ok && fileWrite((const void *)0x08080000, fullPath, 0x10000);
    sha(hash, (const void *)0x08090000, 0x10000, SHA_256_MODE);
    sprintf(fullPath, "%sboot11.bin", pathStart);
    if (memcmp(hash, boot11Sha256, 32) == 0 && getFileSize(fullPath) != 0x10000)
        ok = ok && fileWrite((const void *)0x08090000, fullPath, 0x10000);

    return ok;
}

bool doLumaUpgradeProcess(void)
{
    bool ok = true, ok2 = true;

    // Ensure CTRNAND is mounted
    remountCtrNandPartition(false);

    // Users can opt out of all CTRNAND writes done here. The SD card isn't necessarily mounted
    // when booting from CTRNAND, so ensure it is
    bool noNandWrites = mountSdCardPartition(false) &&
        (f_stat("sdmc:/Luma+/.i_am_fine_with_outdated_luma_on_nand", NULL) == FR_OK ||
         f_stat("sdmc:/luma/.i_am_fine_with_outdated_luma_on_nand", NULL) == FR_OK);

    // Try to boot.firm to CTRNAND, when applicable
#ifndef BUILD_FOR_EXPLOIT_DEV
    if (!noNandWrites && isSdMode && memcmp(launchedPathForFatfs, "sdmc:", 5) == 0)
        ok = fileCopy(launchedPathForFatfs, "nand:/boot.firm", true, fileCopyBuffer, sizeof(fileCopyBuffer));
#endif

    // Try to backup essential files (to the current drive, which is CTRNAND when not in SD mode)
    if (!noNandWrites || isSdMode)
        ok2 = backupEssentialFiles();

    // Clean up some of the old files
    fileDelete("sdmc:/luma/config.bin");
    if (!noNandWrites) fileDelete("nand:/rw/luma/config.bin");

    if (isSdMode)
        createLumaPlusDirs();
    if (!noNandWrites) createDir("nand:/rw/luma/payloads");

    return ok && ok2;
}
