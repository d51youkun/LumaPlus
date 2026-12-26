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

#pragma once

#include <3ds/types.h>
#include <3ds/services/fs.h>
#include "ifile.h"

// Luma+ Japanese SD folders. Writes go to the Japanese paths only; reads
// fall back to the legacy /luma/ paths. CTRNAND keeps /rw/luma (legacy
// names under ARCHIVE_NAND_RW). Non-ASCII paths must go through PATH_UTF16
// (PATH_ASCII mangles them), hence these UTF-8 -> UTF-16 helpers.

#define LUMAPLUS_DIR              "/Luma+"
#define LUMAPLUS_CONFIG_FILE      "/Luma+/設定.ini"
#define LUMAPLUS_PLUGINS_DIR      "/Luma+/プラグイン"
#define LUMAPLUS_TITLES_DIR       "/Luma+/タイトル別"
#define LUMAPLUS_SCREENSHOTS_DIR  "/Luma+/スクリーンショット"
#define LUMAPLUS_DUMPS_DIR        "/Luma+/ダンプ"
#define LUMAPLUS_BACKUPS_DIR      "/Luma+/バックアップ"
#define LUMAPLUS_CHEATS_DIR       "/チート"

#define LEGACY_CONFIG_FILE        "/luma/config.ini"
#define LEGACY_PLUGINS_DIR        "/luma/plugins"
#define LEGACY_TITLES_DIR         "/luma/titles"
#define LEGACY_SCREENSHOTS_DIR    "/luma/screenshots"
#define LEGACY_DUMPS_DIR          "/luma/dumps"
#define LEGACY_CHEATS_DIR         "/cheats"

// Build a PATH_UTF16 FS_Path for a UTF-8 path in caller-provided storage.
bool LumaPlus_MakePath(const char *utf8Path, u16 *storage, u32 storageUnits, FS_Path *out);

Result LumaPlus_OpenFile(IFile *file, FS_ArchiveID archiveId, const char *utf8Path, u32 flags);
Result LumaPlus_OpenDirectory(Handle *out, FS_Archive archive, const char *utf8Path);
Result LumaPlus_CreateDirectory(FS_Archive archive, const char *utf8Path);
Result LumaPlus_DeleteFile(FS_Archive archive, const char *utf8Path);
Result LumaPlus_RenameFile(FS_Archive archive, const char *srcUtf8, const char *dstUtf8);

// Create every parent directory of utf8Path (ignoring "already exists").
Result LumaPlus_EnsureParentDirs(FS_ArchiveID archiveId, const char *utf8Path);

// Create the Japanese folder tree on SD (best effort).
void LumaPlus_CreateDirs(void);

// Translate a Japanese path to its legacy equivalent. False if unknown.
bool LumaPlus_LegacyPath(const char *utf8Path, char *out, u32 outSize);

// Dual read: SD tries Japanese then legacy; CTRNAND only legacy.
Result LumaPlus_OpenFileDual(IFile *file, bool isSdMode, const char *japanesePath, u32 flags);
