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

// Luma+ SD layout. Writes go to the Japanese paths only; reads fall back to
// the legacy /luma/ paths (see fs.c). CTRNAND keeps /rw/luma unchanged.
// arm9 FatFs is configured with UTF-8 API strings (FF_LFN_UNICODE=2), so
// these literals can be passed to FatFs as-is.

#define LUMAPLUS_DIR            "/Luma+"
#define LUMAPLUS_DIR_LEGACY     "/luma"

// Relative to LUMAPLUS_DIR (the arm9 working directory on SD)
#define LUMAPLUS_CONFIG_FILE    "設定.ini"
#define LUMAPLUS_PAYLOADS_DIR   "ペイロード"
#define LUMAPLUS_PLUGINS_DIR    "プラグイン"
#define LUMAPLUS_TITLES_DIR     "タイトル別"
#define LUMAPLUS_SYSMODULES_DIR "システムモジュール"
#define LUMAPLUS_SCREENSHOTS_DIR "スクリーンショット"
#define LUMAPLUS_DUMPS_DIR      "ダンプ"
#define LUMAPLUS_BACKUPS_DIR    "バックアップ"

// Legacy relative names (under /luma/)
#define LEGACY_CONFIG_FILE      "config.ini"
#define LEGACY_PAYLOADS_DIR     "payloads"
#define LEGACY_PLUGINS_DIR      "plugins"
#define LEGACY_TITLES_DIR       "titles"
#define LEGACY_SYSMODULES_DIR   "sysmodules"
#define LEGACY_SCREENSHOTS_DIR  "screenshots"
#define LEGACY_DUMPS_DIR        "dumps"
#define LEGACY_BACKUPS_DIR      "backups"
