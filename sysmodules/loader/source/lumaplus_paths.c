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

Result LumaPlus_OpenFile(IFile *file, FS_ArchiveID archiveId, const char *utf8Path, u32 flags)
{
    u16 utf16Path[256];
    ssize_t units = utf8_to_utf16(utf16Path, (const uint8_t *)utf8Path, sizeof(utf16Path) / sizeof(utf16Path[0]) - 1);
    if (units < 0 || units > (ssize_t)(sizeof(utf16Path) / sizeof(utf16Path[0]) - 1))
        return -1;
    utf16Path[units] = 0;

    return IFile_Open(file, archiveId, fsMakePath(PATH_EMPTY, ""), fsMakePath(PATH_UTF16, utf16Path), flags);
}

Result LumaPlus_OpenDirectory(Handle *out, FS_Archive archive, const char *utf8Path)
{
    u16 utf16Path[256];
    ssize_t units = utf8_to_utf16(utf16Path, (const uint8_t *)utf8Path, sizeof(utf16Path) / sizeof(utf16Path[0]) - 1);
    if (units < 0 || units > (ssize_t)(sizeof(utf16Path) / sizeof(utf16Path[0]) - 1))
        return -1;
    utf16Path[units] = 0;

    return FSUSER_OpenDirectory(out, archive, fsMakePath(PATH_UTF16, utf16Path));
}

bool LumaPlus_LegacyPath(const char *utf8Path, char *out, u32 outSize)
{
    static const struct { const char *jp; const char *legacy; } map[] = {
        { LUMAPLUS_TITLES_DIR "/",     LEGACY_TITLES_DIR "/" },
        { LUMAPLUS_SYSMODULES_DIR "/", LEGACY_SYSMODULES_DIR "/" },
        { "/Luma+/バージョン表示_",    "/luma/customversion_" },
        { "/Luma+/",                   "/luma/" },
    };

    for (u32 i = 0; i < sizeof(map) / sizeof(map[0]); i++)
    {
        u32 jpLen = strlen(map[i].jp);
        if (strncmp(utf8Path, map[i].jp, jpLen) == 0)
        {
            if (strlen(map[i].legacy) + strlen(utf8Path + jpLen) + 1 > outSize)
                return false;
            strcpy(out, map[i].legacy);
            strcat(out, utf8Path + jpLen);
            return true;
        }
    }
    return false;
}
