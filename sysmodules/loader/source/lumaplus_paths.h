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

// Luma+ Japanese SD folders. FS paths with non-ASCII names must go through
// PATH_UTF16 (PATH_ASCII mangles them), so every Japanese path is converted
// from UTF-8 with utf8_to_utf16() by the helpers in lumaplus_paths.c.

#define LUMAPLUS_TITLES_DIR      "/Luma+/タイトル別"
#define LUMAPLUS_SYSMODULES_DIR  "/Luma+/システムモジュール"
#define LEGACY_TITLES_DIR        "/luma/titles"
#define LEGACY_SYSMODULES_DIR    "/luma/sysmodules"

// Open a UTF-8 path (Japanese or ASCII) read-only etc. on the given archive.
Result LumaPlus_OpenFile(IFile *file, FS_ArchiveID archiveId, const char *utf8Path, u32 flags);

Result LumaPlus_OpenDirectory(Handle *out, FS_Archive archive, const char *utf8Path);

// Translate a Japanese /Luma+/... path to its legacy /luma/... equivalent.
// Returns false when the path is not a known Japanese path.
bool LumaPlus_LegacyPath(const char *utf8Path, char *out, u32 outSize);
