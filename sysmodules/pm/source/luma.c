#include <3ds.h>
#include <string.h>
#include <assert.h>
#include "luma.h"
#include "util.h"

u32 config, multiConfig, bootConfig;

void readLumaConfig(void)
{
    s64 out = 0;
    bool isLumaWithKext = svcGetSystemInfo(&out, 0x20000, 0) == 1;
    if (isLumaWithKext)
    {
        svcGetSystemInfo(&out, 0x10000, 3);
        config = (u32)out;
        svcGetSystemInfo(&out, 0x10000, 4);
        multiConfig = (u32)out;
        svcGetSystemInfo(&out, 0x10000, 5);
        bootConfig = (u32)out;
    }
}

bool hasKExt(void)
{
    s64 val;
    return svcGetSystemInfo(&val, 0x20000, 0) == 1;
}

u32 getKExtSize(void)
{
    s64 val;
    svcGetSystemInfo(&val, 0x10000, 0x300);
    return (u32)val;
}

u32 getStolenSystemMemRegionSize(void)
{
    s64 val;
    svcGetSystemInfo(&val, 0x10000, 0x301);
    return (u32)val;
}

bool isTitleLaunchPrevented(u64 titleId)
{
    s64 numKips = 0;

    svcGetSystemInfo(&numKips, 26, 0);
    return numKips >= 6 && (titleId & ~(N3DS_TID_MASK | 1)) == 0x0004003000008A02ULL; // ErrDisp
}

// Luma+: eShop (tiger) + mint applet launch block, all regions except CHN
// (CHN has no eShop). The titles stay installed; only launching is blocked,
// so turning the option off and rebooting fully restores them.
bool isEShopLaunchPrevented(u64 titleId)
{
    static const u64 eshopTitleIds[] = {
        0x0004001000020900ULL, // tiger JPN
        0x0004001000021900ULL, // tiger USA
        0x0004001000022900ULL, // tiger EUR
        0x0004001000027900ULL, // tiger KOR
        0x0004001000028900ULL, // tiger TWN
        0x000400300000C602ULL, // mint JPN
        0x000400300000CE02ULL, // mint USA
        0x000400300000D602ULL, // mint EUR
        0x000400300000E302ULL, // mint KOR
        0x000400300000E902ULL, // mint TWN
    };

    if (!CONFIG(DISABLEESHOP))
        return false;

    // Drop N3DS bits and the variation LSB (e.g. SAFE_MODE variants), same
    // normalisation as the ErrDisp check above.
    u64 normalized = titleId & ~(N3DS_TID_MASK | 1ULL);
    for (size_t i = 0; i < sizeof(eshopTitleIds) / sizeof(eshopTitleIds[0]); i++)
        if (normalized == eshopTitleIds[i])
            return true;
    return false;
}


// Luma+: software-update notification block. nim (0004013000002C02) is
// the sysmodule that contacts the update/eShop servers, downloads
// system-update pending titles and generates the "software update"
// notice. When the option is on, nim is never started, so the console
// does not contact those servers at all. This is separate from the
// eShop launch block above: that one stops the eShop app/applet, this
// one stops the background update checker. Side effects while on:
// eShop downloads, title seed downloads and system updates do not
// work. Turning it off and rebooting fully restores nim.
bool isUpdateNotifyLaunchPrevented(u64 titleId)
{
    if (!CONFIG(BLOCKUPDATENOTIFY))
        return false;

    u64 normalized = titleId & ~(N3DS_TID_MASK | 1ULL);
    return normalized == 0x0004013000002C02ULL; // nim
}

// Luma+: HOME Menu icon hiding (eShop / Health & Safety).
//
// No code patch is applied to the HOME Menu (menu) title itself: without a
// menu binary to analyse, a pattern patch there could stop HOME from
// starting at all. Instead, right before pm launches menu, we sync the
// SMDH "visibility" flag (bit 0 of the flags word at SMDH+0x2028, the flag
// HOME Menu requires for a title to be shown) inside menu's own SD extdata
// icon cache (/user/Cache.dat index + /user/CacheD.dat SMDH copies).
// The titles themselves are untouched: turning the option off and
// rebooting sets the flag back before menu starts, fully restoring the
// icon. Every step is best-effort: any failure (no SD, no cache yet,
// unexpected format, FS error) silently leaves the icon visible, and the
// eShop launch block above still applies. Nothing here may panic or fail
// the menu launch.
//
// Cache format (3dbrew "Home Menu"): Cache.dat is 0x1688 bytes: an 8-byte
// header followed by up to 360 16-byte entries (u64 titleId + 8 unknown
// bytes; unused entries are 0xFF). CacheD.dat holds one 0x36C0-byte SMDH
// per entry, in the same order.
#define ICON_CACHE_MAX_ENTRIES 360
#define ICON_CACHE_INDEX_SIZE  0x1688
#define ICON_CACHE_SMDH_SIZE   0x36C0
#define SMDH_FLAGS_OFFSET      0x2028
#define SMDH_FLAG_VISIBLE      0x0001

typedef struct {
    const u64 *titleIds;
    size_t count;
    bool hide;
} IconVisibilityGroup;

static u8 iconCacheIndex[ICON_CACHE_INDEX_SIZE];
static volatile int iconSyncLock = 0;
static bool iconSyncFsReady = false;

static void syncOneIconGroup(Handle cacheData, const IconVisibilityGroup *group)
{
    for (u32 i = 0; i < ICON_CACHE_MAX_ENTRIES; i++) {
        u64 entryTitleId;
        memcpy(&entryTitleId, iconCacheIndex + 8 + i * 0x10, sizeof(entryTitleId));
        u64 normalized = entryTitleId & ~(N3DS_TID_MASK | 1ULL);

        bool match = false;
        for (size_t j = 0; j < group->count; j++)
            if (normalized == group->titleIds[j])
                match = true;
        if (!match)
            continue;

        u64 smdhOffset = (u64)i * ICON_CACHE_SMDH_SIZE;
        char magic[4];
        u32 bytesRead = 0;
        if (R_FAILED(FSFILE_Read(cacheData, &bytesRead, smdhOffset, magic, sizeof(magic))) ||
            bytesRead != sizeof(magic) || memcmp(magic, "SMDH", 4) != 0)
            continue;

        u32 flags = 0;
        bytesRead = 0;
        if (R_FAILED(FSFILE_Read(cacheData, &bytesRead, smdhOffset + SMDH_FLAGS_OFFSET, &flags, sizeof(flags))) ||
            bytesRead != sizeof(flags))
            continue;

        u32 desired = group->hide ? (flags & ~SMDH_FLAG_VISIBLE) : (flags | SMDH_FLAG_VISIBLE);
        if (desired == flags)
            continue; // already in the wanted state: do not write at all

        u32 bytesWritten = 0;
        (void)FSFILE_Write(cacheData, &bytesWritten, smdhOffset + SMDH_FLAGS_OFFSET,
                           &desired, sizeof(desired), 0); // Luma+ 1.5.3: no FLUSH on HOME launch path; close flushes
    }
}

void syncHomeIconVisibility(u64 menuTitleId)
{
    // HOME Menu (menu) title IDs per region; the SD extdata ID is the
    // title's unique ID (JPN 0x82, USA 0x8F, EUR 0x98, CHN 0xA1,
    // KOR 0xA9, TWN 0xB1).
    static const u64 menuTitleIds[] = {
        0x0004003000008202ULL, // JPN
        0x0004003000008F02ULL, // USA
        0x0004003000009802ULL, // EUR
        0x000400300000A102ULL, // CHN
        0x000400300000A902ULL, // KOR
        0x000400300000B102ULL, // TWN
    };
    bool isMenu = false;
    for (size_t i = 0; i < sizeof(menuTitleIds) / sizeof(menuTitleIds[0]); i++)
        if (menuTitleId == menuTitleIds[i])
            isMenu = true;
    if (!isMenu)
        return;

    // Luma+ boot speed: icon visibility only depends on two config bits;
    // syncing once per boot is enough (HOME relaunches must not rescan SD).
    static int lastSyncedState = -1;
    int syncState = (CONFIG(DISABLEESHOP) ? 1 : 0) | (CONFIG(HIDEHEALTHANDSAFETY) ? 2 : 0);
    if (syncState == lastSyncedState)
        return;
    lastSyncedState = syncState;

    static const u64 eshopIconTitleIds[] = {
        0x0004001000020900ULL, // tiger JPN
        0x0004001000021900ULL, // tiger USA
        0x0004001000022900ULL, // tiger EUR
        0x0004001000027900ULL, // tiger KOR
        0x0004001000028900ULL, // tiger TWN
        // CHN has no eShop. mint is an applet and has no HOME icon.
    };
    static const u64 healthAndSafetyTitleIds[] = {
        0x0004001000020300ULL, // JPN
        0x0004001000021300ULL, // USA
        0x0004001000022300ULL, // EUR
        0x0004001000026300ULL, // CHN
        0x0004001000027300ULL, // KOR
        0x0004001000028300ULL, // TWN
    };
    const IconVisibilityGroup groups[] = {
        { eshopIconTitleIds, sizeof(eshopIconTitleIds) / sizeof(eshopIconTitleIds[0]), CONFIG(DISABLEESHOP) },
        { healthAndSafetyTitleIds, sizeof(healthAndSafetyTitleIds) / sizeof(healthAndSafetyTitleIds[0]), CONFIG(HIDEHEALTHANDSAFETY) },
    };

    // Menu launches are effectively serialised by NS, but guard the shared
    // static buffer anyway; a duplicate sync would write the same value.
    while (__sync_lock_test_and_set(&iconSyncLock, 1))
        svcSleepThread(100 * 1000LL);

    if (!iconSyncFsReady)
        iconSyncFsReady = R_SUCCEEDED(fsInit());
    if (!iconSyncFsReady)
        goto unlock;

    {
        u32 archivePath[3] = { MEDIATYPE_SD, (u32)((menuTitleId >> 8) & 0xFFFFF), 0 };
        FS_Path archiveFsPath = { PATH_BINARY, sizeof(archivePath), archivePath };
        FS_Archive archive = 0;
        if (R_FAILED(FSUSER_OpenArchive(&archive, ARCHIVE_EXTDATA, archiveFsPath)))
            goto unlock;

        Handle cacheIndex = 0, cacheData = 0;
        u64 fileSize = 0;
        u32 bytesRead = 0;
        if (R_SUCCEEDED(FSUSER_OpenFile(&cacheIndex, archive, fsMakePath(PATH_UTF16, u"/user/Cache.dat"), FS_OPEN_READ, 0)) &&
            R_SUCCEEDED(FSFILE_GetSize(cacheIndex, &fileSize)) && fileSize == ICON_CACHE_INDEX_SIZE &&
            R_SUCCEEDED(FSFILE_Read(cacheIndex, &bytesRead, 0, iconCacheIndex, sizeof(iconCacheIndex))) &&
            bytesRead == sizeof(iconCacheIndex) &&
            R_SUCCEEDED(FSUSER_OpenFile(&cacheData, archive, fsMakePath(PATH_UTF16, u"/user/CacheD.dat"),
                                        FS_OPEN_READ | FS_OPEN_WRITE, 0)) &&
            R_SUCCEEDED(FSFILE_GetSize(cacheData, &fileSize)) &&
            fileSize == (u64)ICON_CACHE_MAX_ENTRIES * ICON_CACHE_SMDH_SIZE)
        {
            for (size_t i = 0; i < sizeof(groups) / sizeof(groups[0]); i++)
                syncOneIconGroup(cacheData, &groups[i]);
        }

        if (cacheData != 0)
            FSFILE_Close(cacheData);
        if (cacheIndex != 0)
            FSFILE_Close(cacheIndex);
        FSUSER_CloseArchive(archive);
    }

unlock:
    __sync_lock_release(&iconSyncLock);
}


////////////////////////////////

u32 crc32(const void *data, size_t size, u32 initialValue)
{
    static const u32 lut[256] = {
        0x00000000,0x77073096,0xEE0E612C,0x990951BA,0x076DC419,0x706AF48F,0xE963A535,0x9E6495A3,
        0x0EDB8832,0x79DCB8A4,0xE0D5E91E,0x97D2D988,0x09B64C2B,0x7EB17CBD,0xE7B82D07,0x90BF1D91,
        0x1DB71064,0x6AB020F2,0xF3B97148,0x84BE41DE,0x1ADAD47D,0x6DDDE4EB,0xF4D4B551,0x83D385C7,
        0x136C9856,0x646BA8C0,0xFD62F97A,0x8A65C9EC,0x14015C4F,0x63066CD9,0xFA0F3D63,0x8D080DF5,
        0x3B6E20C8,0x4C69105E,0xD56041E4,0xA2677172,0x3C03E4D1,0x4B04D447,0xD20D85FD,0xA50AB56B,
        0x35B5A8FA,0x42B2986C,0xDBBBC9D6,0xACBCF940,0x32D86CE3,0x45DF5C75,0xDCD60DCF,0xABD13D59,
        0x26D930AC,0x51DE003A,0xC8D75180,0xBFD06116,0x21B4F4B5,0x56B3C423,0xCFBA9599,0xB8BDA50F,
        0x2802B89E,0x5F058808,0xC60CD9B2,0xB10BE924,0x2F6F7C87,0x58684C11,0xC1611DAB,0xB6662D3D,
        0x76DC4190,0x01DB7106,0x98D220BC,0xEFD5102A,0x71B18589,0x06B6B51F,0x9FBFE4A5,0xE8B8D433,
        0x7807C9A2,0x0F00F934,0x9609A88E,0xE10E9818,0x7F6A0DBB,0x086D3D2D,0x91646C97,0xE6635C01,
        0x6B6B51F4,0x1C6C6162,0x856530D8,0xF262004E,0x6C0695ED,0x1B01A57B,0x8208F4C1,0xF50FC457,
        0x65B0D9C6,0x12B7E950,0x8BBEB8EA,0xFCB9887C,0x62DD1DDF,0x15DA2D49,0x8CD37CF3,0xFBD44C65,
        0x4DB26158,0x3AB551CE,0xA3BC0074,0xD4BB30E2,0x4ADFA541,0x3DD895D7,0xA4D1C46D,0xD3D6F4FB,
        0x4369E96A,0x346ED9FC,0xAD678846,0xDA60B8D0,0x44042D73,0x33031DE5,0xAA0A4C5F,0xDD0D7CC9,
        0x5005713C,0x270241AA,0xBE0B1010,0xC90C2086,0x5768B525,0x206F85B3,0xB966D409,0xCE61E49F,
        0x5EDEF90E,0x29D9C998,0xB0D09822,0xC7D7A8B4,0x59B33D17,0x2EB40D81,0xB7BD5C3B,0xC0BA6CAD,
        0xEDB88320,0x9ABFB3B6,0x03B6E20C,0x74B1D29A,0xEAD54739,0x9DD277AF,0x04DB2615,0x73DC1683,
        0xE3630B12,0x94643B84,0x0D6D6A3E,0x7A6A5AA8,0xE40ECF0B,0x9309FF9D,0x0A00AE27,0x7D079EB1,
        0xF00F9344,0x8708A3D2,0x1E01F268,0x6906C2FE,0xF762575D,0x806567CB,0x196C3671,0x6E6B06E7,
        0xFED41B76,0x89D32BE0,0x10DA7A5A,0x67DD4ACC,0xF9B9DF6F,0x8EBEEFF9,0x17B7BE43,0x60B08ED5,
        0xD6D6A3E8,0xA1D1937E,0x38D8C2C4,0x4FDFF252,0xD1BB67F1,0xA6BC5767,0x3FB506DD,0x48B2364B,
        0xD80D2BDA,0xAF0A1B4C,0x36034AF6,0x41047A60,0xDF60EFC3,0xA867DF55,0x316E8EEF,0x4669BE79,
        0xCB61B38C,0xBC66831A,0x256FD2A0,0x5268E236,0xCC0C7795,0xBB0B4703,0x220216B9,0x5505262F,
        0xC5BA3BBE,0xB2BD0B28,0x2BB45A92,0x5CB36A04,0xC2D7FFA7,0xB5D0CF31,0x2CD99E8B,0x5BDEAE1D,
        0x9B64C2B0,0xEC63F226,0x756AA39C,0x026D930A,0x9C0906A9,0xEB0E363F,0x72076785,0x05005713,
        0x95BF4A82,0xE2B87A14,0x7BB12BAE,0x0CB61B38,0x92D28E9B,0xE5D5BE0D,0x7CDCEFB7,0x0BDBDF21,
        0x86D3D2D4,0xF1D4E242,0x68DDB3F8,0x1FDA836E,0x81BE16CD,0xF6B9265B,0x6FB077E1,0x18B74777,
        0x88085AE6,0xFF0F6A70,0x66063BCA,0x11010B5C,0x8F659EFF,0xF862AE69,0x616BFFD3,0x166CCF45,
        0xA00AE278,0xD70DD2EE,0x4E048354,0x3903B3C2,0xA7672661,0xD06016F7,0x4969474D,0x3E6E77DB,
        0xAED16A4A,0xD9D65ADC,0x40DF0B66,0x37D83BF0,0xA9BCAE53,0xDEBB9EC5,0x47B2CF7F,0x30B5FFE9,
        0xBDBDF21C,0xCABAC28A,0x53B39330,0x24B4A3A6,0xBAD03605,0xCDD70693,0x54DE5729,0x23D967BF,
        0xB3667A2E,0xC4614AB8,0x5D681B02,0x2A6F2B94,0xB40BBE37,0xC30C8EA1,0x5A05DF1B,0x2D02EF8D,
    };

    u32 r = initialValue;
    const u8 *data8 = (const u8 *)data;
    for (size_t i = 0; i < size; i++)
        r = (r >> 8) ^ lut[(r ^ data8[i]) & 0xFF];

    return ~r;
}

typedef struct LumaReservedCfg {
    u32 magic; // "LUMA"
    u32 version;
    u32 crc;
    u32 _reserved; // mainly for padding here

    // @ 0x10
    struct {
        // Needed for 3D. PTM uploads volume slider cal to MCU on cold boot,
        // so we don't actually need that one though
        u8 slidersCal[0x08];

        // Ditto, though always the same on all units, unless manually modified
        u8 stereoDisplayCal[0x20];

        // Also for 3D stuff, especially calibrated the center position
        u8 qtmCal[0x18];
        u8 qtmStatusCfg[0x04];

        u8 gyroCal[0x12];
        u8 accelCal[0x0C];

        u8 _padding[2];

        // Size may change.
        // We'll potentially use all the reserved space in DeliverArg
        // (firmlaunch params) in the future
    } data;
} LumaReservedCfg;


void injectLumaReservedFirmlaunchParams(void *params)
{
    LumaReservedCfg p = {};
    static_assert(sizeof(p.data) == 100);

    memcpy(&p.magic, "LUMA", 4);
    p.version = 1;

    assertSuccess(cfguInit()); // get cfg:s or cfg:i

    // Get slider calibration from CFG
    assertSuccess(CFG_GetConfigInfoBlk8(sizeof(p.data.slidersCal), 0x00120000, &p.data.slidersCal));
    assertSuccess(CFG_GetConfigInfoBlk8(sizeof(p.data.stereoDisplayCal), 0x00050005, &p.data.stereoDisplayCal));

    // Get QTM status and calibration from CFG
    if (IS_N3DS) {
        assertSuccess(CFG_GetConfigInfoBlk8(sizeof(p.data.qtmStatusCfg), 0x00180000, &p.data.qtmStatusCfg));
        assertSuccess(CFG_GetConfigInfoBlk8(sizeof(p.data.qtmCal), 0x00180001, &p.data.qtmCal));
    }

    assertSuccess(CFG_GetConfigInfoBlk8(sizeof(p.data.gyroCal), 0x00040002, &p.data.gyroCal));
    assertSuccess(CFG_GetConfigInfoBlk8(sizeof(p.data.accelCal), 0x00040003, &p.data.accelCal));

    cfguExit();

    p.crc = crc32(&p.data, sizeof(p.data), 0xFFFFFFFF);

    // Up to +0x950
    memcpy((u8 *)params + 0x540, &p, sizeof(p));
}
