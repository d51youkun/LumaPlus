/*
*   This file is part of Luma3DS
*   Copyright (C) 2016-2020 Aurora Wright, TuxSH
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

#define _GNU_SOURCE // for strchrnul

#include <assert.h>
#include <stddef.h>
#include <strings.h>
#include "config.h"
#include "memory.h"
#include "fs.h"
#include "utils.h"
#include "screen.h"
#include "draw.h"
#include "emunand.h"
#include "buttons.h"
#include "pin.h"
#include "i2c.h"
#include "ini.h"
#include "firm.h"
#include "lumaplus_paths.h"

#include "config_template_ini.h" // note that it has an extra NUL byte inserted

#define MAKE_LUMA_VERSION_MCU(major, minor, build) (u16)(((major) & 0xFF) << 8 | ((minor) & 0x1F) << 5 | ((build) & 7))

#define FLOAT_CONV_MULT 100000000ll
#define FLOAT_CONV_PRECISION 8u

CfgData configData;
ConfigurationStatus needConfig;
static CfgData oldConfig;

static CfgDataMcu configDataMcu;
// Must not overlap with other data stored in the 200-byte MCU free register area (e.g. at offset 188, u32)
static_assert(sizeof(CfgDataMcu) == 8, "wrong data size");

// INI parsing
// ===========================================================

static const char *singleOptionIniNamesBoot[] = {
    "autoboot_emunand",
    "enable_external_firm_and_modules",
    "enable_game_patching",
    "app_syscore_threads_on_core_2",
    "show_system_settings_string",
    "show_gba_boot_screen",
};

static const char *singleOptionIniNamesMisc[] = {
    "use_dev_unitinfo",
    "enable_dsi_external_filter",
    "disable_arm11_exception_handlers",
    "enable_safe_firm_rosalina",
    "disable_eshop",
    "hide_health_and_safety",
    "auto_delete_system_update",
    "block_update_notification",
    "enable_screen_capture",
    "enable_screen_filter",
};

// Luma+: whether the two update-blocking keys were present in the ini.
// Absent (old config) means default ON, see parseIniBuffer().
static bool seenAutoDeleteUpdateKey, seenBlockUpdateNotifyKey, seenCaptureKey;

static const char *keyNames[] = {
    "A", "B", "Select", "Start", "Right", "Left", "Up", "Down", "R", "L", "X", "Y",
    "?", "?",
    "ZL", "ZR",
    "?", "?", "?", "?",
    "Touch",
    "?", "?", "?",
    "CStick Right", "CStick Left", "CStick Up", "CStick Down",
    "CPad Right", "CPad Left", "CPad Up", "CPad Down",
};

static int parseBoolOption(bool *out, const char *val)
{
    *out = false;
    if (strlen(val) != 1) {
        return -1;
    }

    if (val[0] == '0') {
        return 0;
    } else if (val[0] == '1') {
        *out = true;
        return 0;
    } else {
        return -1;
    }
}

static int parseDecIntOptionImpl(s64 *out, const char *val, size_t numDigits, s64 minval, s64 maxval)
{
    *out = 0;
    s64 res = 0;
    size_t i = 0;

    s64 sign = 1;
    if (numDigits >= 2) {
        if (val[0] == '+') {
            ++i;
        } else if (val[0] == '-') {
            sign = -1;
            ++i;
        }
    }

    for (; i < numDigits; i++) {
        u64 n = (u64)(val[i] - '0');
        if (n > 9) {
            return -1;
        }

        res = 10*res + n;
    }

    res *= sign;
    if (res <= maxval && res >= minval) {
        *out = res;
        return 0;
    } else {
        return -1;
    }
}

static int parseDecIntOption(s64 *out, const char *val, s64 minval, s64 maxval)
{
    return parseDecIntOptionImpl(out, val, strlen(val), minval, maxval);
}

static int parseDecFloatOption(s64 *out, const char *val, s64 minval, s64 maxval)
{
    s64 sign = 1;// intPart < 0 ? -1 : 1;

    switch (val[0]) {
        case '\0':
            return -1;
        case '+':
            ++val;
            break;
        case '-':
            sign = -1;
            ++val;
            break;
        default:
            break;
    }

    // Reject "-" and "+"
    if (val[0] == '\0') {
        return -1;
    }

    char *point = strchrnul(val, '.');

    // Parse integer part, then fractional part
    s64 intPart = 0;
    s64 fracPart = 0;
    int rc = 0;

    if (point == val) {
        // e.g. -.5
        if (val[1] == '\0')
            return -1;
    }
    else {
        rc = parseDecIntOptionImpl(&intPart, val, point - val, INT64_MIN, INT64_MAX);
    }

    if (rc != 0) {
        return -1;
    }

    s64 intPartAbs = sign == -1 ? -intPart : intPart;
    s64 res = 0;
    bool of = __builtin_mul_overflow(intPartAbs, FLOAT_CONV_MULT, &res);

    if (of) {
        return -1;
    }

    s64 mul = FLOAT_CONV_MULT / 10;

    // Check if there's a fractional part
    if (point[0] != '\0' && point[1] != '\0') {
        for (char *pos = point + 1; *pos != '\0' && mul > 0; pos++) {
            if (*pos < '0' || *pos > '9') {
                return -1;
            }

            res += (*pos - '0') * mul;
            mul /= 10;
        }
    }


    res = sign * (res + fracPart);

    if (res <= maxval && res >= minval && !of) {
        *out = res;
        return 0;
    } else {
        return -1;
    }
}

static int parseHexIntOption(u64 *out, const char *val, u64 minval, u64 maxval)
{
    *out = 0;
    size_t numDigits = strlen(val);
    u64 res = 0;

    for (size_t i = 0; i < numDigits; i++) {
        char c = val[i];
        if ((u64)(c - '0') <= 9) {
            res = 16*res + (u64)(c - '0');
        } else if ((u64)(c - 'a') <= 5) {
            res = 16*res + (u64)(c - 'a' + 10);
        } else if ((u64)(c - 'A') <= 5) {
            res = 16*res + (u64)(c - 'A' + 10);
        } else {
            return -1;
        }
    }

    if (res <= maxval && res >= minval) {
        *out = res;
        return 0;
    } else {
        return -1;
    }
}

static int parseKeyComboOption(u32 *out, const char *val)
{
    const char *startpos = val;
    const char *endpos;

    *out = 0;
    u32 keyCombo = 0;
    do {
        // Copy the button name (note that 16 chars is longer than any of the key names)
        char name[17];
        endpos = strchr(startpos, '+');
        size_t n = endpos == NULL ? 16 : endpos - startpos;
        n = n > 16 ? 16 : n;
        strncpy(name, startpos, n);
        name[n] = '\0';

        if (strcmp(name, "?") == 0) {
            // Lol no, bail out
            return -1;
        }

        bool found = false;
        for (size_t i = 0; i < sizeof(keyNames)/sizeof(keyNames[0]); i++) {
            if (strcasecmp(keyNames[i], name) == 0) {
                found = true;
                keyCombo |= 1u << i;
            }
        }

        if (!found) {
            return -1;
        }

        if (endpos != NULL) {
            startpos = endpos + 1;
        }
    } while(endpos != NULL && *startpos != '\0');

    if (*startpos == '\0') {
        // Trailing '+'
        return -1;
    } else {
        *out = keyCombo;
        return 0;
    }
}

static void menuComboToString(char *out, u32 combo)
{
    char *outOrig = out;
    out[0] = 0;
    for(int i = 31; i >= 0; i--)
    {
        if(combo & (1 << i))
        {
            strcpy(out, keyNames[i]);
            out += strlen(keyNames[i]);
            *out++ = '+';
        }
    }

    if (out != outOrig)
        out[-1] = 0;
}

static int encodedFloatToString(char *out, s64 val)
{
    s64 sign = val >= 0 ? 1 : -1;

    s64 intPart = (sign * val) / FLOAT_CONV_MULT;
    s64 fracPart = (sign * val) % FLOAT_CONV_MULT;

    while (fracPart % 10 != 0) {
        // Remove trailing zeroes
        fracPart /= 10;
    }

    int n = sprintf(out, "%lld", sign * intPart);
    if (fracPart != 0) {
        n += sprintf(out + n, ".%0*lld", (int)FLOAT_CONV_PRECISION, fracPart);

        // Remove trailing zeroes
        int n2 = n - 1;
        while (out[n2] == '0') {
            out[n2--] = '\0';
        }

        n = n2;
    }

    return n;
}

// e.g. "screen_filters_top_gamma_g" with prefix "screen_filters_top_gamma_" -> 1
static int getScreenFilterChannelFromOptionName(const char *name, const char *prefix)
{
    size_t n = strlen(prefix);
    if (strncmp(name, prefix, n) != 0 || name[n] == '\0' || name[n + 1] != '\0') {
        return -1;
    }

    switch (name[n]) {
        case 'r': return 0;
        case 'g': return 1;
        case 'b': return 2;
        default: return -1;
    }
}

static bool hasIniParseError = false;
static int iniParseErrorLine = 0;

#define CHECK_PARSE_OPTION(res) do { if((res) < 0) { hasIniParseError = true; iniParseErrorLine = lineno; return 0; } } while(false)

static int configIniHandler(void* user, const char* section, const char* name, const char* value, int lineno)
{
    CfgData *cfg = (CfgData *)user;
    if (strcmp(section, "meta") == 0) {
        if (strcmp(name, "config_version_major") == 0) {
            s64 opt;
            CHECK_PARSE_OPTION(parseDecIntOption(&opt, value, 0, 0xFFFF));
            cfg->formatVersionMajor = (u16)opt;
            return 1;
        } else if (strcmp(name, "config_version_minor") == 0) {
            s64 opt;
            CHECK_PARSE_OPTION(parseDecIntOption(&opt, value, 0, 0xFFFF));
            cfg->formatVersionMinor = (u16)opt;
            return 1;
        } else {
            CHECK_PARSE_OPTION(-1);
        }
    } else if (strcmp(section, "boot") == 0) {
        // Simple options displayed on the Luma3DS boot screen
        for (size_t i = 0; i < sizeof(singleOptionIniNamesBoot)/sizeof(singleOptionIniNamesBoot[0]); i++) {
            if (strcmp(name, singleOptionIniNamesBoot[i]) == 0) {
                bool opt;
                CHECK_PARSE_OPTION(parseBoolOption(&opt, value));
                cfg->config |= (u32)opt << i;
                return 1;
            }
        }

        // Multi-choice options displayed on the Luma3DS boot screen

        if (strcmp(name, "default_emunand_number") == 0) {
            s64 opt;
            CHECK_PARSE_OPTION(parseDecIntOption(&opt, value, 1, 4));
            cfg->multiConfig |= (opt - 1) << (2 * (u32)DEFAULTEMU);
            return 1;
        } else if (strcmp(name, "brightness_level") == 0) {
            s64 opt;
            CHECK_PARSE_OPTION(parseDecIntOption(&opt, value, 1, 4));
            cfg->multiConfig |= (4 - opt) << (2 * (u32)BRIGHTNESS);
            return 1;
        } else if (strcmp(name, "splash_position") == 0) {
            if (strcasecmp(value, "off") == 0) {
                cfg->multiConfig |= 0 << (2 * (u32)SPLASH);
                return 1;
            } else if (strcasecmp(value, "before payloads") == 0) {
                cfg->multiConfig |= 1 << (2 * (u32)SPLASH);
                return 1;
            } else if (strcasecmp(value, "after payloads") == 0) {
                cfg->multiConfig |= 2 << (2 * (u32)SPLASH);
                return 1;
            } else {
                CHECK_PARSE_OPTION(-1);
            }
        } else if (strcmp(name, "splash_duration_ms") == 0) {
            // Not displayed in the menu anymore, but more configurable
            s64 opt;
            CHECK_PARSE_OPTION(parseDecIntOption(&opt, value, 0, 0xFFFFFFFFu));
            cfg->splashDurationMsec = (u32)opt;
            return 1;
        }
        else if (strcmp(name, "pin_lock_num_digits") == 0) {
            s64 opt;
            u32 encodedOpt;
            CHECK_PARSE_OPTION(parseDecIntOption(&opt, value, 0, 8));
            // Only allow for 0 (off), 4, 6 or 8 'digits'
            switch (opt) {
                case 0: encodedOpt = 0; break;
                case 4: encodedOpt = 1; break;
                case 6: encodedOpt = 2; break;
                case 8: encodedOpt = 3; break;
                default: {
                    CHECK_PARSE_OPTION(-1);
                }
            }
            cfg->multiConfig |= encodedOpt << (2 * (u32)PIN);
            return 1;
        } else if (strcmp(name, "app_launch_new_3ds_cpu") == 0) {
            if (strcasecmp(value, "off") == 0) {
                cfg->multiConfig |= 0 << (2 * (u32)NEWCPU);
                return 1;
            } else if (strcasecmp(value, "clock") == 0) {
                cfg->multiConfig |= 1 << (2 * (u32)NEWCPU);
                return 1;
            } else if (strcasecmp(value, "l2") == 0) {
                cfg->multiConfig |= 2 << (2 * (u32)NEWCPU);
                return 1;
            } else if (strcasecmp(value, "clock+l2") == 0) {
                cfg->multiConfig |= 3 << (2 * (u32)NEWCPU);
                return 1;
            } else {
                CHECK_PARSE_OPTION(-1);
            }
        } else if (strcmp(name, "autoboot_mode") == 0) {
            if (strcasecmp(value, "off") == 0) {
                cfg->multiConfig |= 0 << (2 * (u32)AUTOBOOTMODE);
                return 1;
            } else if (strcasecmp(value, "3ds") == 0) {
                cfg->multiConfig |= 1 << (2 * (u32)AUTOBOOTMODE);
                return 1;
            } else if (strcasecmp(value, "dsi") == 0) {
                cfg->multiConfig |= 2 << (2 * (u32)AUTOBOOTMODE);
                return 1;
            } else {
                CHECK_PARSE_OPTION(-1);
            }
        } else {
            CHECK_PARSE_OPTION(-1);
        }
    } else if (strcmp(section, "rosalina") == 0) {
        // Rosalina options
        if (strcmp(name, "hbldr_3dsx_titleid") == 0) {
            u64 opt;
            CHECK_PARSE_OPTION(parseHexIntOption(&opt, value, 0, 0xFFFFFFFFFFFFFFFFull));
            cfg->hbldr3dsxTitleId = opt;
            return 1;
        } else if (strcmp(name, "rosalina_menu_combo") == 0) {
            u32 opt;
            CHECK_PARSE_OPTION(parseKeyComboOption(&opt, value));
            cfg->rosalinaMenuCombo = opt;
            return 1;
        } else if (strcmp(name, "plugin_loader_enabled") == 0) {
            bool opt;
            CHECK_PARSE_OPTION(parseBoolOption(&opt, value));
            cfg->pluginLoaderFlags = opt ? cfg->pluginLoaderFlags | 1 : cfg->pluginLoaderFlags & ~1;
            return 1;
        } else if (strcmp(name, "ntp_tz_offset_min") == 0) {
            s64 opt;
            CHECK_PARSE_OPTION(parseDecIntOption(&opt, value, -779, 899));
            cfg->ntpTzOffetMinutes = (s16)opt;
            return 1;
        } else {
            CHECK_PARSE_OPTION(-1);
        }
    } else if (strcmp(section, "screen_filters") == 0) {
        int ch;
        if (strcmp(name, "screen_filters_top_cct") == 0) {
            s64 opt;
            CHECK_PARSE_OPTION(parseDecIntOption(&opt, value, 1000, 25100));
            cfg->topScreenFilter.cct = (u32)opt;
            return 1;
        } else if ((ch = getScreenFilterChannelFromOptionName(name, "screen_filters_top_gamma_")) >= 0) {
            s64 opt;
            CHECK_PARSE_OPTION(parseDecFloatOption(&opt, value, 0, 4 * FLOAT_CONV_MULT));
            cfg->topScreenFilter.gammaEnc[ch] = opt;
            return 1;
        } else if ((ch = getScreenFilterChannelFromOptionName(name, "screen_filters_top_contrast_")) >= 0) {
            s64 opt;
            CHECK_PARSE_OPTION(parseDecFloatOption(&opt, value, 0, 8 * FLOAT_CONV_MULT));
            cfg->topScreenFilter.contrastEnc[ch] = opt;
            return 1;
        } else if (strcmp(name, "screen_filters_top_invert") == 0) {
            bool opt;
            CHECK_PARSE_OPTION(parseBoolOption(&opt, value));
            cfg->topScreenFilter.invert = opt;
            return 1;
        } else if (strcmp(name, "screen_filters_bot_cct") == 0) {
            s64 opt;
            CHECK_PARSE_OPTION(parseDecIntOption(&opt, value, 1000, 25100));
            cfg->bottomScreenFilter.cct = (u32)opt;
            return 1;
        } else if ((ch = getScreenFilterChannelFromOptionName(name, "screen_filters_bot_gamma_")) >= 0) {
            s64 opt;
            CHECK_PARSE_OPTION(parseDecFloatOption(&opt, value, 0, 4 * FLOAT_CONV_MULT));
            cfg->bottomScreenFilter.gammaEnc[ch] = opt;
            return 1;
        } else if ((ch = getScreenFilterChannelFromOptionName(name, "screen_filters_bot_contrast_")) >= 0) {
            s64 opt;
            CHECK_PARSE_OPTION(parseDecFloatOption(&opt, value, 0, 8 * FLOAT_CONV_MULT));
            cfg->bottomScreenFilter.contrastEnc[ch] = opt;
            return 1;
        } else if (strcmp(name, "screen_filters_bot_invert") == 0) {
            bool opt;
            CHECK_PARSE_OPTION(parseBoolOption(&opt, value));
            cfg->bottomScreenFilter.invert = opt;
            return 1;
        } else {
            CHECK_PARSE_OPTION(-1);
        }
    } else if (strcmp(section, "autoboot") == 0) {
        if (strcmp(name, "autoboot_dsi_titleid") == 0) {
            u64 opt;
            CHECK_PARSE_OPTION(parseHexIntOption(&opt, value, 0, 0xFFFFFFFFFFFFFFFFull));
            cfg->autobootTwlTitleId = opt;
            return 1;
        } else if (strcmp(name, "autoboot_3ds_app_mem_type") == 0) {
            s64 opt;
            CHECK_PARSE_OPTION(parseDecIntOption(&opt, value, 0, 4));
            cfg->autobootCtrAppmemtype = (u8)opt;
            return 1;
        } else if (strcmp(name, "autoboot_3ds_use_ns") == 0) {
            bool opt;
            CHECK_PARSE_OPTION(parseBoolOption(&opt, value));
            cfg->autobootCtrUseNs = opt;
            return 1;
        } else {
            CHECK_PARSE_OPTION(-1);
        }
    } else if (strcmp(section, "misc") == 0) {
        for (size_t i = 0; i < sizeof(singleOptionIniNamesMisc)/sizeof(singleOptionIniNamesMisc[0]); i++) {
            if (strcmp(name, singleOptionIniNamesMisc[i]) == 0) {
                bool opt;
                CHECK_PARSE_OPTION(parseBoolOption(&opt, value));
                cfg->config |= (u32)opt << (i + (u32)PATCHUNITINFO);
                if (i + (u32)PATCHUNITINFO == (u32)AUTODELETEUPDATE) seenAutoDeleteUpdateKey = true;
                if (i + (u32)PATCHUNITINFO == (u32)BLOCKUPDATENOTIFY) seenBlockUpdateNotifyKey = true;
                if (i + (u32)PATCHUNITINFO == (u32)ENABLECAPTURE) seenCaptureKey = true;
                return 1;
            }
        }

        CHECK_PARSE_OPTION(-1);
    } else {
        CHECK_PARSE_OPTION(-1);
    }
}

static size_t saveLumaIniConfigToStr(char *out)
{
    const CfgData *cfg = &configData;

    char lumaVerStr[64];
    char lumaRevSuffixStr[16];
    char rosalinaMenuComboStr[128];

    const char *splashPosStr;
    const char *n3dsCpuStr;
    const char *autobootModeStr;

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

    if (ISRELEASE) {
        strcpy(lumaRevSuffixStr, "");
    } else {
        sprintf(lumaRevSuffixStr, "-%08lx", (u32)COMMIT_HASH);
    }

    menuComboToString(rosalinaMenuComboStr, cfg->rosalinaMenuCombo);

    static const int pinOptionToDigits[] = { 0, 4, 6, 8 };
    int pinNumDigits = pinOptionToDigits[MULTICONFIG(PIN)];

    char topScreenFilterGammaStrs[3][32];
    char topScreenFilterContrastStrs[3][32];
    char bottomScreenFilterGammaStrs[3][32];
    char bottomScreenFilterContrastStrs[3][32];
    for (u32 ch = 0; ch < 3; ch++) {
        encodedFloatToString(topScreenFilterGammaStrs[ch], cfg->topScreenFilter.gammaEnc[ch]);
        encodedFloatToString(topScreenFilterContrastStrs[ch], cfg->topScreenFilter.contrastEnc[ch]);
        encodedFloatToString(bottomScreenFilterGammaStrs[ch], cfg->bottomScreenFilter.gammaEnc[ch]);
        encodedFloatToString(bottomScreenFilterContrastStrs[ch], cfg->bottomScreenFilter.contrastEnc[ch]);
    }

    int n = sprintf(
        out, (const char *)config_template_ini,
        lumaVerStr, lumaRevSuffixStr,

        (int)CONFIG_VERSIONMAJOR, (int)CONFIG_VERSIONMINOR,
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
        (int)CONFIG(DISABLEESHOP), (int)CONFIG(HIDEHEALTHANDSAFETY),
        (int)CONFIG(AUTODELETEUPDATE), (int)CONFIG(BLOCKUPDATENOTIFY),
        (int)CONFIG(ENABLECAPTURE), (int)CONFIG(ENABLESCREENFILTER)
    );

    return n < 0 ? 0 : (size_t)n;
}

static char tmpIniBuffer[0x2000 + 0x400]; // eyeballed. TODO use #embed

bool configRecoveredFromBackup = false;

static bool parseIniBuffer(void)
{
    // ini handler ORs bits into configData, so start from a clean slate
    // for every attempt (main file, legacy file, backups).
    memset(&configData, 0, sizeof(CfgData));
    seenAutoDeleteUpdateKey = seenBlockUpdateNotifyKey = seenCaptureKey = false;
    hasIniParseError = false;
    iniParseErrorLine = 0;
    bool ok = ini_parse_string(tmpIniBuffer, &configIniHandler, &configData) >= 0 && !hasIniParseError &&
           configData.formatVersionMajor == CONFIG_VERSIONMAJOR &&
           configData.formatVersionMinor == CONFIG_VERSIONMINOR;
    if (ok) {
        // Luma+ 1.3.0: update blocking defaults to ON when the keys are
        // absent (config written by an older version). An explicit 0 in
        // the ini is respected.
        if (!seenAutoDeleteUpdateKey) configData.config |= 1u << AUTODELETEUPDATE;
        if (!seenBlockUpdateNotifyKey) configData.config |= 1u << BLOCKUPDATENOTIFY;
        if (!seenCaptureKey) configData.config |= 1u << ENABLECAPTURE;
        // Luma+ 1.5.2: ini written by an older version has no screen
        // filter keys, leaving gamma/contrast at 0. Gamma 0 makes the
        // whole LUT white (washed-out HOME) and forces a filter restore
        // at boot. Treat 0 / out-of-range as the neutral 1.0 default;
        // explicit in-range values are kept as-is.
        ScreenFiltersCfgData *filters[2] = { &configData.topScreenFilter, &configData.bottomScreenFilter };
        for (u32 f = 0; f < 2; f++) {
            if (filters[f]->cct < 1000 || filters[f]->cct > 25100)
                filters[f]->cct = 6500;
            for (u32 ch = 0; ch < 3; ch++) {
                if (filters[f]->gammaEnc[ch] == 0 || filters[f]->gammaEnc[ch] > 4 * FLOAT_CONV_MULT)
                    filters[f]->gammaEnc[ch] = FLOAT_CONV_MULT;
                if (filters[f]->contrastEnc[ch] == 0 || filters[f]->contrastEnc[ch] > 8 * FLOAT_CONV_MULT)
                    filters[f]->contrastEnc[ch] = FLOAT_CONV_MULT;
            }
        }
    }
    return ok;
}

static bool readLumaIniConfig(void)
{
    // Luma+ read order: 設定.ini -> legacy config.ini (via fileRead
    // fallback) -> generation backups 設定-1..3.ini.
    u32 rd = fileRead(tmpIniBuffer, LUMAPLUS_CONFIG_FILE, sizeof(tmpIniBuffer) - 1);
    if (rd != 0)
    {
        tmpIniBuffer[rd] = '\0';
        if (parseIniBuffer()) return true;
    }

    if (isSdMode)
    {
        // Japanese file missing/corrupt: try the legacy file explicitly
        // (fileRead fallback only triggers when the Japanese file is absent).
        rd = fileRead(tmpIniBuffer, LUMAPLUS_DIR_LEGACY "/" LEGACY_CONFIG_FILE, sizeof(tmpIniBuffer) - 1);
        if (rd != 0)
        {
            tmpIniBuffer[rd] = '\0';
            if (parseIniBuffer()) return true;
        }

        for (u32 gen = 1; gen <= 3; gen++)
        {
            char path[128];
            sprintf(path, "%s/設定-%lu.ini", LUMAPLUS_BACKUPS_DIR, gen);
            rd = fileRead(tmpIniBuffer, path, sizeof(tmpIniBuffer) - 1);
            if (rd == 0) continue;
            tmpIniBuffer[rd] = '\0';
            if (parseIniBuffer())
            {
                configRecoveredFromBackup = true;
                return true;
            }
        }
    }

    return false;
}

static bool writeLumaIniConfig(void)
{
    size_t n = saveLumaIniConfigToStr(tmpIniBuffer);

    // FIXME: this is UB we should port snprintf sometime (as well as fix other tech debt)
    if (n + 1 >= sizeof(tmpIniBuffer)) {
        error("設定データのバッファが溢れました。報告してください");
        __builtin_unreachable();
    }
    if (n == 0) return false;

    if (!isSdMode)
    {
        // CTRNAND keeps /rw/luma/config.ini (legacy name, plain write).
        return fileWrite(tmpIniBuffer, LEGACY_CONFIG_FILE, n);
    }

    if (sdWritesBlocked()) return false;

    createLumaPlusDirs();

    // Atomic save: rotate current 設定.ini into the generation backups,
    // then rename 設定.ini.tmp into place. See fs.c.
    if (!rotateConfigBackups()) return false;
    return fileWriteAtomic(tmpIniBuffer, LUMAPLUS_CONFIG_FILE, n);
}

// ===========================================================

static u8 computeConfigMcuChecksum(const u8 *data)
{
    // Only the fields from lumaVersion onwards are checksummed
    u8 checksum = 0;
    for (u32 i = offsetof(CfgDataMcu, lumaVersion); i < sizeof(CfgDataMcu) - 1; i++)
        checksum += data[i];
    return ~checksum;
}

static void resetConfigMcu(void)
{
    memset(&configDataMcu, 0, sizeof(CfgDataMcu));
    configDataMcu.volumeSliderOverride = MCUCFG_UNSET_PERCENTAGE_OVERRIDE;
    configDataMcu.ledMasterBrightnessOverride = MCUCFG_UNSET_PERCENTAGE_OVERRIDE;
}

static void writeConfigMcu(void)
{
    u8 data[sizeof(CfgDataMcu)];

    // Set Luma version
    configDataMcu.lumaVersion = MAKE_LUMA_VERSION_MCU(VERSION_MAJOR, VERSION_MINOR, VERSION_BUILD);

    // Set bootconfig from CfgData
    configDataMcu.bootCfg = configData.bootConfig;

    memcpy(data, &configDataMcu, sizeof(CfgDataMcu));

    // Fix checksum
    u8 checksum = computeConfigMcuChecksum(data);
    data[sizeof(CfgDataMcu) - 1] = checksum;
    configDataMcu.checksum = checksum;

    I2C_writeReg(I2C_DEV_MCU, 0x60, 200 - sizeof(CfgDataMcu));
    I2C_writeRegBuf(I2C_DEV_MCU, 0x61, data, sizeof(CfgDataMcu));
}

static bool readConfigMcu(void)
{
    u8 data[sizeof(CfgDataMcu)];
    u16 curVer = MAKE_LUMA_VERSION_MCU(VERSION_MAJOR, VERSION_MINOR, VERSION_BUILD);

    // Select free reg id, then access the data regs
    I2C_writeReg(I2C_DEV_MCU, 0x60, 200 - sizeof(CfgDataMcu));
    I2C_readRegBuf(I2C_DEV_MCU, 0x61, data, sizeof(CfgDataMcu));
    memcpy(&configDataMcu, data, sizeof(CfgDataMcu));

    u8 checksum = computeConfigMcuChecksum(data);

    // Note: data written with the previous 6-byte layout (lumaVersion, bootCfg, reserved[2], checksum)
    // is always rejected here, as lumaVersion now overlaps with the old bootCfg and reserved[0] fields
    // (thus is < 0x100)
    if (checksum != configDataMcu.checksum || configDataMcu.lumaVersion < MAKE_LUMA_VERSION_MCU(10, 3, 0))
    {
        // Invalid data stored in MCU...
        resetConfigMcu();
        configData.bootConfig = 0;
        // Perform upgrade process (ignoring failures)
        doLumaUpgradeProcess();
        writeConfigMcu();

        return false;
    }

    // Sanitize non-checksummed fields
    if ((configDataMcu.flags & MCUCFG_FLAGS_AUDIO_ROUTING_MASK) == MCUCFG_FLAGS_AUDIO_ROUTING_MASK)
        configDataMcu.flags &= ~MCUCFG_FLAGS_AUDIO_ROUTING_MASK;
    if (configDataMcu.volumeSliderOverrideStereoBalance < -100 || configDataMcu.volumeSliderOverrideStereoBalance > 100)
        configDataMcu.volumeSliderOverrideStereoBalance = 0;

    if (configDataMcu.lumaVersion < curVer)
    {
        // Perform upgrade process (ignoring failures)
        doLumaUpgradeProcess();
        writeConfigMcu();
    }

    return true;
}

static void applyLedMasterBrightnessOverride(void)
{
    // We deliberately leave the POWER LED setting as "auto" instead of "off" so that the red POWER LED appears
    // regardless of setting. Note that the red POWER LED is not dimmable.

    u8 override = configDataMcu.ledMasterBrightnessOverride;
    u8 pct = override & 0x7F;

    // Only touch the MCU if the override is enabled, set, and not the default (100%)
    if ((override & 0x80) != 0 || pct >= 100)
        return;

    // Round to nearest integer, same as Rosalina
    I2C_writeReg(I2C_DEV_MCU, 0x28, (255 * pct + 50) / 100);
}

bool readConfig(void)
{
    bool retMcu, ret;

    retMcu = readConfigMcu();
    applyLedMasterBrightnessOverride();
    ret = readLumaIniConfig();
    if(!retMcu || !ret ||
       configData.formatVersionMajor != CONFIG_VERSIONMAJOR ||
       configData.formatVersionMinor != CONFIG_VERSIONMINOR)
    {
        memset(&configData, 0, sizeof(CfgData));
        configData.formatVersionMajor = CONFIG_VERSIONMAJOR;
        configData.formatVersionMinor = CONFIG_VERSIONMINOR;
        configData.config |= 1u << PATCHVERSTRING;
        configData.config |= (1u << AUTODELETEUPDATE) | (1u << BLOCKUPDATENOTIFY) | (1u << ENABLECAPTURE) | (1u << PATCHGAMES); // Luma+: default ON (game patching is fail-safe)
        configData.multiConfig |= 3u << (2 * NEWCPU); // Luma+: New 3DS clock+L2 default ON
        configData.pluginLoaderFlags |= 1u; // Luma+: plugin loader default ON (CTGP-7)
        configData.splashDurationMsec = 0; // Luma+: fast boot, no splash wait
        configData.hbldr3dsxTitleId = HBLDR_DEFAULT_3DSX_TID;
        configData.rosalinaMenuCombo = 1u << 9 | 1u << 7 | 1u << 2; // L+Start+Select
        configData.topScreenFilter.cct = 6500; // default temp, no-op
        for (u32 ch = 0; ch < 3; ch++) {
            configData.topScreenFilter.gammaEnc[ch] = FLOAT_CONV_MULT; // Luma+ 1.5.3: neutral, filter off by default
            configData.topScreenFilter.contrastEnc[ch] = FLOAT_CONV_MULT;
        }
        configData.bottomScreenFilter = configData.topScreenFilter;
        configData.autobootTwlTitleId = AUTOBOOT_DEFAULT_TWL_TID;
        ret = false;
    }
    else
        ret = true;

    configData.bootConfig = configDataMcu.bootCfg;
    configData.mcuConfigFlags = configDataMcu.flags;
    configData.volumeSliderOverride = configDataMcu.volumeSliderOverride;
    configData.volumeSliderOverrideStereoBalance = configDataMcu.volumeSliderOverrideStereoBalance;
    configData.ledMasterBrightnessOverride = configDataMcu.ledMasterBrightnessOverride;
    oldConfig = configData;

    return ret;
}

void writeConfig(bool isConfigOptions)
{
    bool updateMcu, updateIni;

    if (needConfig == CREATE_CONFIGURATION)
    {
        updateMcu = !isConfigOptions; // We've already committed it once (if it wasn't initialized)
        updateIni = isConfigOptions;
        needConfig = MODIFY_CONFIGURATION;
    }
    else
    {
        updateMcu = !isConfigOptions && configData.bootConfig != oldConfig.bootConfig;
        updateIni = isConfigOptions && (configData.config != oldConfig.config || configData.multiConfig != oldConfig.multiConfig);
    }

    if (updateMcu)
        writeConfigMcu();

    if(updateIni && !writeLumaIniConfig())
    {
        // SD protection: when writes are blocked, warn and continue
        // instead of the power-off error screen.
        if (isSdMode && sdWritesBlocked())
        {
            initScreens();
            drawString(true, 10, 10, COLOR_YELLOW, "Luma+ 警告");
            drawString(true, 10, 10 + 2 * SPACING_Y, COLOR_WHITE,
                "SDカードの問題のため、設定を\n"
                "保存できませんでした。\n"
                "SDへの書き込みは止めています。\n\n"
                "どれかボタンを押してください");
            waitInput(false);
        }
        else
            error("設定ファイルを書き込めませんでした");
    }
}

void configMenu(bool oldPinStatus, u32 oldPinMode)
{
    static const char *multiOptionsText[]  = { "既定のEmuNAND: 1( ) 2( ) 3( ) 4( )",
                                               "画面の明るさ: 4( ) 3( ) 2( ) 1( )",
                                               "起動画面: オフ( ) 前( ) 後( )",
                                               "PINロック: オフ( ) 4( ) 6( ) 8( ) 桁",
                                               "New 3DS CPU: オフ( ) クロック( ) L2( ) 両方( )",
                                               "自動起動: オフ( ) 3DS( ) DSi( )",
                                             };

    static const char *singleOptionsText[] = { "( ) EmuNANDを自動起動",
                                               "( ) 外部FIRMとモジュールを読み込む",
                                               "( ) ゲームパッチを有効化",
                                               "( ) アプリのスレッドをコア2へ振り分け",
                                               "( ) 本体設定にNAND名を表示",
                                               "( ) GBA起動画面を表示",
                                               "( ) eショップを無効化 (eShop / mint)",
                                               "( ) 「安全に使用するために」を非表示",
                                               "( ) 本体更新の待機データを自動で消す",
                                               "( ) ソフト更新のおしらせを受け取らない",
                                               "( ) 画面録画を有効化",
                                               "( ) 画面フィルターを有効化",

                                               // Should always be the last 2 entries
                                               "チェインローダーを起動",
                                               "保存して終了"
                                             };

    static const char *optionsDescription[]  = { "既定のEmuNANDを選びます。\n\n"
                                                 "十字キーを押さずに起動した\n"
                                                 "ときに使われます。\n"
                                                 "(上/右/下/左 = 1/2/3/4)",

                                                 "画面の明るさを選びます。",

                                                 "起動画面の表示を有効に\n"
                                                 "します。\n\n"
                                                 "「前」はペイロード起動前に、\n"
                                                 "「後」はその後に表示します。\n\n"
                                                 "表示時間は設定ファイルで\n"
                                                 "変更できます(既定3秒)。",

                                                 "PINロックを有効にします。\n\n"
                                                 "起動のたびにPIN入力が\n"
                                                 "必要になります。\n"
                                                 "桁数は4・6・8から選べます。\n"
                                                 "ABXYと十字キーが使えます。",

                                                 "New 3DSのCPUモードを\n"
                                                 "選びます。\n\n"
                                                 "New 3DS専用・対応ゲームには\n"
                                                 "適用されません。\n"
                                                 "「両方」(クロック+L2)は一部\n"
                                                 "のゲームで不具合が出る\n"
                                                 "ことがあります。",

                                                 "ホームブリュー メニューを\n"
                                                 "自動起動します。\n"
                                                 "3DSモードかDSiモードを\n"
                                                 "選べます。\n\n"
                                                 "ゲームカードの自動起動は\n"
                                                 "できません。詳しくは設定\n"
                                                 "ファイルのautoboot項目を\n"
                                                 "見てください。",

                                                 "有効にすると起動時に\n"
                                                 "EmuNANDを起動します。\n"
                                                 "無効ならSysNANDです。\n\n"
                                                 "Lボタンを押しながら起動で\n"
                                                 "切り替えられます。十字キー\n"
                                                 "で別のEmuNANDも選べます\n"
                                                 "(上/右/下/左 = 1/2/3/4)。",

                                                 "外部のFIRMとシステム\n"
                                                 "モジュールの読み込みを\n"
                                                 "有効にします。\n\n"
                                                 "通常は必要ありません。",

                                                 "リージョンと言語の上書き、\n"
                                                 "コード・exHeader・IPSパッチ、\n"
                                                 "LayeredFSを有効にします。\n\n"
                                                 "他リージョン向けDLCが\n"
                                                 "動くこともあります。",

                                                 "アプリのスレッドをコア1から\n"
                                                 "コア2へ振り分けます。\n\n"
                                                 "重いゲームが約10%速くなる\n"
                                                 "ことがありますが、壊れる\n"
                                                 "ゲームもあります。",

                                                 "本体設定のバージョン表示に\n"
                                                 "現在のNAND名を表示します。\n\n"
                                                 "Sys  = SysNAND\n"
                                                 "Emu  = EmuNAND 1\n"
                                                 "EmuX = EmuNAND X\n\n"
                                                 "任意の文字列も設定できます。",

                                                 "GBAゲーム起動時に\n"
                                                 "GBAの起動画面を表示します。",

                                                 "eショップ本体とmint\n"
                                                 "アプレットの起動を止め、\n"
                                                 "HOMEのアイコンも非表示に\n"
                                                 "します(全リージョン)。\n\n"
                                                 "ゲーム内のショップやDLC\n"
                                                 "購入画面も止まります。\n"
                                                 "再起動後に反映されます。\n"
                                                 "オフに戻して再起動すると\n"
                                                 "元に戻ります。",

                                                 "「安全に使用するために」の\n"
                                                 "アイコンをHOMEから非表示\n"
                                                 "にします(全リージョン)。\n\n"
                                                 "消すのではなく非表示に\n"
                                                 "するだけです。注入された\n"
                                                 "FBIなども見えなくなります。\n"
                                                 "起動自体は止めません。\n"
                                                 "再起動後に反映され、オフに\n"
                                                 "戻して再起動すると元に\n"
                                                 "戻ります。",

                                                 "ダウンロード済みの本体更新\n"
                                                 "待機データを、起動後と定期\n"
                                                 "的に自動で消します。\n\n"
                                                 "更新をすすめる表示が出なく\n"
                                                 "なります。ゲーム本体や\n"
                                                 "セーブは消しません。",

                                                 "更新チェックをするnimを\n"
                                                 "起動させず、更新サーバーや\n"
                                                 "eショップへそもそも接続\n"
                                                 "させません。\n\n"
                                                 "ソフト更新のおしらせ自体が\n"
                                                 "来なくなります。eショップ\n"
                                                 "からのダウンロードや本体\n"
                                                 "更新もできなくなります。\n"
                                                 "再起動後に反映されます。",

                                                 "L+十字キー下+STARTで画面\n"
                                                 "録画の開始/停止ができます。\n\n"
                                                 "動画はSDカード直下のvideo\n"
                                                 "フォルダに保存されます。\n"
                                                 "録画中は上画面右上に小さい\n"
                                                 "赤マークが出ます(動画には\n"
                                                 "入りません)。音声なし。",

                                                 "画面フィルター(色温度・\n"
                                                 "ガンマ)を起動時に適用\n"
                                                 "します。既定はオフです。\n\n"
                                                 "オフの間はフィルター値が\n"
                                                 "残っていても適用されず、\n"
                                                 "起動時の固まり・白飛びを\n"
                                                 "なくなります。",

                                                // Should always be the last 2 entries
                                                "チェインローダーの\n"
                                                "メニューを開きます。",

                                                 "変更を保存して終了します。\n"
                                                 "破棄する場合は電源ボタンを\n"
                                                 "押してください。\n"
                                                 "STARTボタンでも保存できます。"
                                               };

    FirmwareSource nandType = FIRMWARE_SYSNAND;
    if(isSdMode)
    {
        // Check if there is at least one emuNAND
        u32 emuIndex = 0;
        nandType = FIRMWARE_EMUNAND;
        locateEmuNand(&nandType, &emuIndex, false);
    }

    struct multiOption {
        u32 posXs[4];
        u32 posY;
        u32 enabled;
        bool visible;
    } multiOptions[] = {
        { .visible = nandType == FIRMWARE_EMUNAND },
        { .visible = true },
        { .visible = true },
        { .visible = true },
        { .visible = ISN3DS },
        { .visible = true },
    };

    // Luma+: menu index -> config bit mapping is explicit, because the
    // Luma+ options live at bits 10/11, not at their menu indexes.
    // -1 = action entries (chainloader / save), not config bits.
    struct singleOption {
        u32 posY;
        bool enabled;
        bool visible;
        s32 bit;
    } singleOptions[] = {
        { .visible = nandType == FIRMWARE_EMUNAND, .bit = AUTOBOOTEMU },
        { .visible = true, .bit = LOADEXTFIRMSANDMODULES },
        { .visible = true, .bit = PATCHGAMES },
        { .visible = ISN3DS, .bit = REDIRECTAPPTHREADS },
        { .visible = true, .bit = PATCHVERSTRING },
        { .visible = true, .bit = SHOWGBABOOT },
        { .visible = true, .bit = DISABLEESHOP },
        { .visible = true, .bit = HIDEHEALTHANDSAFETY },
        { .visible = true, .bit = AUTODELETEUPDATE },
        { .visible = true, .bit = BLOCKUPDATENOTIFY },
        { .visible = true, .bit = ENABLECAPTURE },
        { .visible = true, .bit = ENABLESCREENFILTER },
        { .visible = true, .bit = -1 },
        { .visible = true, .bit = -1 },
    };

    //Calculate the amount of the various kinds of options and pre-select the first single one
    u32 multiOptionsAmount = sizeof(multiOptions) / sizeof(struct multiOption),
        singleOptionsAmount = sizeof(singleOptions) / sizeof(struct singleOption),
        totalIndexes = multiOptionsAmount + singleOptionsAmount - 1,
        selectedOption = 0,
        singleSelected = 0;
    bool isMultiOption = false;

    //Parse the existing options
    for(u32 i = 0; i < multiOptionsAmount; i++)
    {
        //Detect the positions where the "x" should go
        u32 optionNum = 0;
        // Luma+: posXs are in 6px cells, not bytes (Japanese = 2 cells)
        for(u32 j = 0, cell = 0; optionNum < 4 && multiOptionsText[i][j] != 0; )
        {
            u8 c = (u8)multiOptionsText[i][j];
            if(c == '(') multiOptions[i].posXs[optionNum++] = cell + 1;
            if(c >= 0xF0) { j += 4; cell += 2; }
            else if(c >= 0xE0) { j += 3; cell += 2; }
            else if(c >= 0xC0) { j += 2; cell += 2; }
            else { j += 1; cell += 1; }
        }
        while(optionNum < 4) multiOptions[i].posXs[optionNum++] = 0;

        multiOptions[i].enabled = MULTICONFIG(i);
    }
    for(u32 i = 0; i < singleOptionsAmount; i++)
        singleOptions[i].enabled = singleOptions[i].bit >= 0 && CONFIG(singleOptions[i].bit);

    initScreens();

    static const char *bootTypes[] = { "B9S",
                                       "B9S (ntrboot)",
                                       "FIRM0",
                                       "FIRM1" };

    drawString(true, 10, 10, COLOR_TITLE, CONFIG_TITLE);
    drawString(true, 10, 10 + SPACING_Y, COLOR_TITLE, "十字キーとAボタンで設定を変更");
    drawFormattedString(false, 10, SCREEN_HEIGHT - 2 * SPACING_Y, COLOR_YELLOW, "起動元: %s (%s)", isSdMode ? "SD" : "CTRNAND", bootTypes[(u32)bootType]);

    //Character to display a selected option
    char selected = 'x';

    u32 endPos = 10 + 2 * SPACING_Y;

    //Display all the multiple choice options in white
    for(u32 i = 0; i < multiOptionsAmount; i++)
    {
        if(!multiOptions[i].visible) continue;

        multiOptions[i].posY = endPos + SPACING_Y;
        endPos = drawString(true, 10, multiOptions[i].posY, COLOR_WHITE, multiOptionsText[i]);
        drawCharacter(true, 10 + multiOptions[i].posXs[multiOptions[i].enabled] * SPACING_X, multiOptions[i].posY, COLOR_WHITE, selected);
    }

    endPos += SPACING_Y / 2;

    //Display all the normal options in white except for the first one
    for(u32 i = 0, color = COLOR_RED; i < singleOptionsAmount; i++)
    {
        if(!singleOptions[i].visible) continue;

        singleOptions[i].posY = endPos + SPACING_Y;
        endPos = drawString(true, 10, singleOptions[i].posY, color, singleOptionsText[i]);
        if(singleOptions[i].enabled && singleOptionsText[i][0] == '(') drawCharacter(true, 10 + SPACING_X, singleOptions[i].posY, color, selected);

        if(color == COLOR_RED)
        {
            singleSelected = i;
            selectedOption = i + multiOptionsAmount;
            color = COLOR_WHITE;
        }
    }

    drawString(false, 10, 10, COLOR_WHITE, optionsDescription[selectedOption]);

    bool startPressed = false;
    //Boring configuration menu
    while(true)
    {
        u32 pressed = 0;
        if (!startPressed)
        do
        {
            pressed = waitInput(true) & MENU_BUTTONS;
        }
        while(!pressed);

        // Force the selection of "save and exit" and trigger it.
        if(pressed & BUTTON_START)
        {
            startPressed = true;
            // This moves the cursor to the last entry
            pressed = BUTTON_RIGHT;
        }

        if(pressed & DPAD_BUTTONS)
        {
            //Remember the previously selected option
            u32 oldSelectedOption = selectedOption;

            while(true)
            {
                switch(pressed & DPAD_BUTTONS)
                {
                    case BUTTON_UP:
                        selectedOption = !selectedOption ? totalIndexes : selectedOption - 1;
                        break;
                    case BUTTON_DOWN:
                        selectedOption = selectedOption == totalIndexes ? 0 : selectedOption + 1;
                        break;
                    case BUTTON_LEFT:
                        pressed = BUTTON_DOWN;
                        selectedOption = 0;
                        break;
                    case BUTTON_RIGHT:
                        pressed = BUTTON_UP;
                        selectedOption = totalIndexes;
                        break;
                    default:
                        break;
                }

                if(selectedOption < multiOptionsAmount)
                {
                    if(!multiOptions[selectedOption].visible) continue;

                    isMultiOption = true;
                    break;
                }
                else
                {
                    singleSelected = selectedOption - multiOptionsAmount;

                    if(!singleOptions[singleSelected].visible) continue;

                    isMultiOption = false;
                    break;
                }
            }

            if(selectedOption == oldSelectedOption && !startPressed) continue;

            //The user moved to a different option, print the old option in white and the new one in red. Only print 'x's if necessary
            if(oldSelectedOption < multiOptionsAmount)
            {
                drawString(true, 10, multiOptions[oldSelectedOption].posY, COLOR_WHITE, multiOptionsText[oldSelectedOption]);
                drawCharacter(true, 10 + multiOptions[oldSelectedOption].posXs[multiOptions[oldSelectedOption].enabled] * SPACING_X, multiOptions[oldSelectedOption].posY, COLOR_WHITE, selected);
            }
            else
            {
                u32 singleOldSelected = oldSelectedOption - multiOptionsAmount;
                drawString(true, 10, singleOptions[singleOldSelected].posY, COLOR_WHITE, singleOptionsText[singleOldSelected]);
                if(singleOptions[singleOldSelected].enabled) drawCharacter(true, 10 + SPACING_X, singleOptions[singleOldSelected].posY, COLOR_WHITE, selected);
            }

            if(isMultiOption) drawString(true, 10, multiOptions[selectedOption].posY, COLOR_RED, multiOptionsText[selectedOption]);
            else drawString(true, 10, singleOptions[singleSelected].posY, COLOR_RED, singleOptionsText[singleSelected]);

            drawString(false, 10, 10, COLOR_BLACK, optionsDescription[oldSelectedOption]);
            drawString(false, 10, 10, COLOR_WHITE, optionsDescription[selectedOption]);
        }
        else if (pressed & BUTTON_A || startPressed)
        {
            //The selected option's status changed, print the 'x's accordingly
            if(isMultiOption)
            {
                u32 oldEnabled = multiOptions[selectedOption].enabled;
                drawCharacter(true, 10 + multiOptions[selectedOption].posXs[oldEnabled] * SPACING_X, multiOptions[selectedOption].posY, COLOR_BLACK, selected);
                multiOptions[selectedOption].enabled = (oldEnabled == 3 || !multiOptions[selectedOption].posXs[oldEnabled + 1]) ? 0 : oldEnabled + 1;

                if(selectedOption == BRIGHTNESS) updateBrightness(multiOptions[BRIGHTNESS].enabled);
            }
            else
            {
                // Save and exit was selected.
                if (singleSelected == singleOptionsAmount - 1)
                {
                    drawString(true, 10, singleOptions[singleSelected].posY, COLOR_GREEN, singleOptionsText[singleSelected]);
                    startPressed = false;
                    break;
                }
                else if (singleSelected == singleOptionsAmount - 2) {
                    loadHomebrewFirm(0);
                    break;
                }
                else
                {
                    bool oldEnabled = singleOptions[singleSelected].enabled;
                    singleOptions[singleSelected].enabled = !oldEnabled;
                    if(oldEnabled) drawCharacter(true, 10 + SPACING_X, singleOptions[singleSelected].posY, COLOR_BLACK, selected);
                }
            }
        }

        //In any case, if the current option is enabled (or a multiple choice option is selected) we must display a red 'x'
        if(isMultiOption) drawCharacter(true, 10 + multiOptions[selectedOption].posXs[multiOptions[selectedOption].enabled] * SPACING_X, multiOptions[selectedOption].posY, COLOR_RED, selected);
        else if(singleOptions[singleSelected].enabled && singleOptionsText[singleSelected][0] == '(') drawCharacter(true, 10 + SPACING_X, singleOptions[singleSelected].posY, COLOR_RED, selected);
    }

    //Parse and write the new configuration
    configData.multiConfig = 0;
    for(u32 i = 0; i < multiOptionsAmount; i++)
        configData.multiConfig |= multiOptions[i].enabled << (i * 2);

    // Clear only the bits shown in this menu; misc bits (6-9) are preserved.
    for(u32 i = 0; i < singleOptionsAmount; i++)
    {
        if(singleOptions[i].bit < 0) continue;
        if(singleOptions[i].enabled) configData.config |= 1u << singleOptions[i].bit;
        else configData.config &= ~(1u << singleOptions[i].bit);
    }

    writeConfig(true);

    u32 newPinMode = MULTICONFIG(PIN);

    if(newPinMode != 0) newPin(oldPinStatus && newPinMode == oldPinMode, newPinMode);
    else if(oldPinStatus)
    {
        // Delete both the Japanese-folder PIN and any legacy one, so the
        // PIN cannot come back through the dual-read fallback.
        bool pinDeleted = fileDelete(PIN_FILE);
        if (isSdMode) pinDeleted = fileDelete("/luma/" PIN_FILE) || pinDeleted;
        if(!pinDeleted && !sdWritesBlocked())
            error("PINファイルを削除できませんでした");
    }

    while(HID_PAD & PIN_BUTTONS);
    wait(200ULL); // Luma+: was 2s
}
