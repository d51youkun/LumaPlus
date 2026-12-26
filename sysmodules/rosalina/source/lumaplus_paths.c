/*
*   This file is part of Luma3DS (Luma+ fork)
*   Copyright (C) 2026 Luma+ contributors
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
*/

#include <3ds.h>
#include <string.h>
#include "lumaplus_paths.h"

bool LumaPlus_MakePath(const char *utf8Path, u16 *storage, u32 storageUnits, FS_Path *out)
{
    ssize_t units = utf8_to_utf16(storage, (const uint8_t *)utf8Path, storageUnits - 1);
    if (units < 0 || units > (ssize_t)(storageUnits - 1))
        return false;
    storage[units] = 0;
    *out = fsMakePath(PATH_UTF16, storage);
    return true;
}

Result LumaPlus_OpenFile(IFile *file, FS_ArchiveID archiveId, const char *utf8Path, u32 flags)
{
    u16 storage[256];
    FS_Path path;
    if (!LumaPlus_MakePath(utf8Path, storage, sizeof(storage) / sizeof(storage[0]), &path))
        return -1;
    return IFile_Open(file, archiveId, fsMakePath(PATH_EMPTY, ""), path, flags);
}

Result LumaPlus_OpenDirectory(Handle *out, FS_Archive archive, const char *utf8Path)
{
    u16 storage[256];
    FS_Path path;
    if (!LumaPlus_MakePath(utf8Path, storage, sizeof(storage) / sizeof(storage[0]), &path))
        return -1;
    return FSUSER_OpenDirectory(out, archive, path);
}

Result LumaPlus_CreateDirectory(FS_Archive archive, const char *utf8Path)
{
    u16 storage[256];
    FS_Path path;
    if (!LumaPlus_MakePath(utf8Path, storage, sizeof(storage) / sizeof(storage[0]), &path))
        return -1;
    return FSUSER_CreateDirectory(archive, path, 0);
}

Result LumaPlus_DeleteFile(FS_Archive archive, const char *utf8Path)
{
    u16 storage[256];
    FS_Path path;
    if (!LumaPlus_MakePath(utf8Path, storage, sizeof(storage) / sizeof(storage[0]), &path))
        return -1;
    return FSUSER_DeleteFile(archive, path);
}

Result LumaPlus_RenameFile(FS_Archive archive, const char *srcUtf8, const char *dstUtf8)
{
    u16 srcStorage[256], dstStorage[256];
    FS_Path srcPath, dstPath;
    if (!LumaPlus_MakePath(srcUtf8, srcStorage, sizeof(srcStorage) / sizeof(srcStorage[0]), &srcPath) ||
        !LumaPlus_MakePath(dstUtf8, dstStorage, sizeof(dstStorage) / sizeof(dstStorage[0]), &dstPath))
        return -1;
    return FSUSER_RenameFile(archive, srcPath, archive, dstPath);
}

Result LumaPlus_EnsureParentDirs(FS_ArchiveID archiveId, const char *utf8Path)
{
    FS_Archive archive;
    Result res = FSUSER_OpenArchive(&archive, archiveId, fsMakePath(PATH_EMPTY, ""));
    if (R_FAILED(res))
        return res;

    char buf[256];
    if (strlen(utf8Path) + 1 > sizeof(buf))
    {
        FSUSER_CloseArchive(archive);
        return -1;
    }
    strcpy(buf, utf8Path);

    res = 0;
    for (u32 i = 1; buf[i] != 0; i++)
    {
        if (buf[i] == '/')
        {
            buf[i] = 0;
            Result r = LumaPlus_CreateDirectory(archive, buf);
            if (R_FAILED(r) && (u32)r != 0xC82044BE) // already exists
                res = r;
            buf[i] = '/';
        }
    }

    FSUSER_CloseArchive(archive);
    return res;
}

void LumaPlus_CreateDirs(void)
{
    static const char *dirs[] = {
        LUMAPLUS_DIR, LUMAPLUS_PLUGINS_DIR, LUMAPLUS_TITLES_DIR,
        LUMAPLUS_SCREENSHOTS_DIR, LUMAPLUS_DUMPS_DIR, LUMAPLUS_BACKUPS_DIR,
        LUMAPLUS_CHEATS_DIR,
        "/Luma+/ペイロード", "/Luma+/システムモジュール",
    };

    FS_Archive archive;
    if (R_FAILED(FSUSER_OpenArchive(&archive, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""))))
        return;
    for (u32 i = 0; i < sizeof(dirs) / sizeof(dirs[0]); i++)
        LumaPlus_CreateDirectory(archive, dirs[i]); // ignore exists/errors
    FSUSER_CloseArchive(archive);
}

bool LumaPlus_LegacyPath(const char *utf8Path, char *out, u32 outSize)
{
    static const struct { const char *jp; const char *legacy; } map[] = {
        { LUMAPLUS_CONFIG_FILE,       LEGACY_CONFIG_FILE },
        { LUMAPLUS_PLUGINS_DIR "/",   LEGACY_PLUGINS_DIR "/" },
        { LUMAPLUS_TITLES_DIR "/",    LEGACY_TITLES_DIR "/" },
        { LUMAPLUS_SCREENSHOTS_DIR "/", LEGACY_SCREENSHOTS_DIR "/" },
        { LUMAPLUS_DUMPS_DIR "/",     LEGACY_DUMPS_DIR "/" },
        { LUMAPLUS_CHEATS_DIR "/",    LEGACY_CHEATS_DIR "/" },
        { "/Luma+/",                  "/luma/" },
    };

    for (u32 i = 0; i < sizeof(map) / sizeof(map[0]); i++)
    {
        u32 jpLen = strlen(map[i].jp);
        if (strncmp(utf8Path, map[i].jp, jpLen) == 0)
        {
            bool isDir = map[i].jp[jpLen - 1] == '/';
            if (!isDir && utf8Path[jpLen] != 0) continue;
            if (strlen(map[i].legacy) + strlen(utf8Path + jpLen) + 1 > outSize)
                return false;
            strcpy(out, map[i].legacy);
            strcat(out, utf8Path + jpLen);
            return true;
        }
    }
    return false;
}

Result LumaPlus_OpenFileDual(IFile *file, bool isSdMode, const char *japanesePath, u32 flags)
{
    FS_ArchiveID archiveId = isSdMode ? ARCHIVE_SDMC : ARCHIVE_NAND_RW;
    char legacy[256];

    if (isSdMode)
    {
        Result res = LumaPlus_OpenFile(file, archiveId, japanesePath, flags);
        if (R_SUCCEEDED(res))
            return res;
    }
    if (LumaPlus_LegacyPath(japanesePath, legacy, sizeof(legacy)))
        return LumaPlus_OpenFile(file, archiveId, legacy, flags);
    return LumaPlus_OpenFile(file, archiveId, japanesePath, flags);
}
