/* Luma+ built-in screen recording.
 *
 * L + DPadDown + START toggles recording in any title, without the
 * plugin loader. Both screens are stacked (top 400x240 over bottom
 * 320x240 centered) into a 400x480 MJPEG AVI at 15 fps (no audio),
 * saved to sdmc:/video/rec_<datetime>.avi. While recording, a small
 * red mark blinks at the top-right of the top screen; it is drawn
 * after each frame grab (and the original pixels are restored before
 * the next grab), so it does not end up in the video.
 *
 * Based on the Luma+ capture plugin (capture/Sources/main.cpp).
 * GPL-3.0-or-later, same as the rest of Luma+.
 */

#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include "capture.h"
#include "capture_jpeg.h"
#include "draw.h"
#include "ifile.h"
#include "luma_config.h"
#include "lumaplus_paths.h"
#include "menu.h"
#include "MyThread.h"
#include "utils.h"

#define CAP_WIDTH       400
#define CAP_HEIGHT      480
#define CAP_FPS         15
#define CAP_RGB_SIZE    (CAP_WIDTH * CAP_HEIGHT * 3)
#define CAP_JPG_CAP     (256 * 1024)
#define CAP_INDEX_MAX   (15 * 60 * 60) // 1 hour of index entries
#define CAP_COMBO       (KEY_L | KEY_DDOWN | KEY_START)

// Buffers live in system-region memory allocated on first use, like
// the screenshot framebuffer cache (0x0D000000). 0x0E000000 is unused
// by Rosalina (minisoc: 0x08000000, draw cache: 0x0D000000,
// self-screenshot: 0x0D800000).
#define CAP_MEM_ADDR    0x0E000000
#define CAP_MEM_SIZE    ((2 * CAP_RGB_SIZE + CAP_JPG_CAP + CAP_INDEX_MAX * 8 + 0xFFF) & ~0xFFFu)

static u8 *capRgb[2];        // double-buffered RGB frames
static u8 *capJpg;           // JPEG output
static u32 *capIndex;        // AVI idx1 entries (offset,size pairs)
static bool capMemReady = false;

static volatile bool capRecording = false;
static volatile bool capStopRequested = false;
static volatile int capSlotState[2]; // 0 free, 1 ready, 2 encoding
static int capGrabSlot = 0;

static IFile capFile;
static bool capFileOpen = false;
static u32 capFramesWritten = 0;
static u32 capMoviDataSize = 0;

static MyThread capThread;
static u8 CTR_ALIGN(0x1000) capThreadStack[0x8000];
static Handle capWakeEvent = 0;
static bool capThreadStarted = false;

static u32 capComboHeldSince = 0; // tick count (ms-ish) for debounce
static bool capComboWasHeld = false;
static u64 capLastGrabTick = 0;
static u64 capLastMarkTick = 0;

// Indicator mark: 8x8 red circle-ish block at top-right (x 386..393,
// y 6..13). Original pixels are saved before drawing and restored
// before the next grab so the mark stays out of the video.
#define MARK_X 386
#define MARK_Y 6
#define MARK_SIZE 8
static u8 capMarkSaved[MARK_SIZE * MARK_SIZE * 4];
static u32 capMarkPa = 0;
static u32 capMarkStride = 0;
static u32 capMarkFormat = 0;
static bool capMarkDrawn = false;

static bool captureEnabled(void)
{
    s64 out = 0;
    if (R_FAILED(svcGetSystemInfo(&out, 0x10000, 3)))
        return false;
    return ((u32)out >> ENABLECAPTURE) & 1;
}

bool Capture_IsRecording(void)
{
    return capRecording;
}

// ---------- framebuffer access (kernel backdoor, like screenshots) ----------

#define KERNPA2VA(a) ((a) + (GET_VERSION_MINOR(osGetKernelVersion()) < 44 ? 0xD0000000 : 0xC0000000))

typedef struct
{
    u8 *rgb;          // destination RGB frame, or NULL for mark-only
    bool drawMark;    // draw the red mark after grabbing
    bool restoreMark; // restore saved pixels before grabbing
    // mark state, updated by the kernel-side function
    u8 *markSaved;
    u32 markPa;
    u32 markStride;
    u32 markFormat;
    bool markDrawn;
} CaptureKernelArgs;

static const u8 capFormatSizes[5] = { 4, 3, 2, 2, 2 };

static void captureConvertPixel(u8 *dst, const u8 *src, u32 format)
{
    switch (format)
    {
        case 0: // RGBA8: bytes A,B,G,R
            dst[0] = src[3]; dst[1] = src[2]; dst[2] = src[1];
            break;
        case 1: // BGR8
            dst[0] = src[2]; dst[1] = src[1]; dst[2] = src[0];
            break;
        case 2: // RGB565
        {
            u16 c = src[0] | (src[1] << 8);
            dst[0] = ((c >> 11) & 0x1F) << 3;
            dst[1] = ((c >> 5) & 0x3F) << 2;
            dst[2] = (c & 0x1F) << 3;
            break;
        }
        case 3: // RGB5A1
        {
            u16 c = src[0] | (src[1] << 8);
            dst[0] = ((c >> 11) & 0x1F) << 3;
            dst[1] = ((c >> 6) & 0x1F) << 3;
            dst[2] = ((c >> 1) & 0x1F) << 3;
            break;
        }
        default: // RGBA4
        {
            u16 c = src[0] | (src[1] << 8);
            dst[0] = ((c >> 12) & 0xF) << 4;
            dst[1] = ((c >> 8) & 0xF) << 4;
            dst[2] = ((c >> 4) & 0xF) << 4;
            break;
        }
    }
}

// Framebuffers are rotated: pixel(x,y) at base + x*stride + (239-y)*bpp.
static void captureConvertScreen(u8 *rgb, bool top, int width, int dstX, int dstY)
{
    u32 format = (top ? GPU_FB_TOP_FMT : GPU_FB_BOTTOM_FMT) & 7;
    u32 stride = top ? GPU_FB_TOP_STRIDE : GPU_FB_BOTTOM_STRIDE;
    u32 pa = Draw_GetCurrentFramebufferAddress(top, true);
    const u8 *base = (const u8 *)KERNPA2VA(pa);
    u32 bpp = capFormatSizes[format];

    for (int y = 0; y < 240; y++)
    {
        u8 *dst = rgb + ((dstY + y) * CAP_WIDTH + dstX) * 3;
        const u8 *col = base + (239 - y) * bpp;
        for (int x = 0; x < width; x++, dst += 3)
            captureConvertPixel(dst, col + x * stride, format);
    }
}

static void captureMarkPixels(u8 *saved, u32 pa, u32 stride, u32 format, bool draw)
{
    u8 *base = (u8 *)KERNPA2VA(pa);
    u32 bpp = capFormatSizes[format];
    static const u8 circle[MARK_SIZE] = {
        0x3C, 0x7E, 0xFF, 0xFF, 0xFF, 0xFF, 0x7E, 0x3C
    };

    for (int y = 0; y < MARK_SIZE; y++)
        for (int x = 0; x < MARK_SIZE; x++)
        {
            u8 *p = base + (MARK_X + x) * stride + (239 - (MARK_Y + y)) * bpp;
            u8 *s = saved + (y * MARK_SIZE + x) * 4;
            if (draw)
            {
                memcpy(s, p, bpp);
                if (circle[y] & (0x80 >> x))
                {
                    // pure red in each format
                    switch (format)
                    {
                        case 0: p[0] = 0xFF; p[1] = 0; p[2] = 0; p[3] = 0xFF; break;
                        case 1: p[0] = 0; p[1] = 0; p[2] = 0xFF; break;
                        case 2: p[0] = 0x00; p[1] = 0xF8; break;
                        case 3: p[0] = 0x01; p[1] = 0xF8; break;
                        default: p[0] = 0x00; p[1] = 0xF0; break;
                    }
                }
            }
            else
                memcpy(p, s, bpp);
        }
}

static void captureKernelMain(CaptureKernelArgs *args)
{
    if (args->restoreMark && args->markDrawn)
    {
        // Only restore if the same buffer is still displayed;
        // otherwise the game has already overwritten it.
        if (Draw_GetCurrentFramebufferAddress(true, true) == args->markPa)
            captureMarkPixels(args->markSaved, args->markPa,
                              args->markStride, args->markFormat, false);
        args->markDrawn = false;
    }

    if (args->rgb != NULL)
    {
        memset(args->rgb, 0, CAP_RGB_SIZE);
        captureConvertScreen(args->rgb, true, 400, 0, 0);
        captureConvertScreen(args->rgb, false, 320, 40, 240);
    }

    if (args->drawMark)
    {
        args->markPa = Draw_GetCurrentFramebufferAddress(true, true);
        args->markStride = GPU_FB_TOP_STRIDE;
        args->markFormat = GPU_FB_TOP_FMT & 7;
        captureMarkPixels(args->markSaved, args->markPa,
                          args->markStride, args->markFormat, true);
        args->markDrawn = true;
    }
}

static void captureBackdoor(u8 *rgb, bool drawMark)
{
    CaptureKernelArgs args;
    args.rgb = rgb;
    args.drawMark = drawMark;
    args.restoreMark = true;
    args.markSaved = capMarkSaved;
    args.markPa = capMarkPa;
    args.markStride = capMarkStride;
    args.markFormat = capMarkFormat;
    args.markDrawn = capMarkDrawn;
    svcCustomBackdoor(captureKernelMain, &args);
    capMarkPa = args.markPa;
    capMarkStride = args.markStride;
    capMarkFormat = args.markFormat;
    capMarkDrawn = args.markDrawn;
}

// ---------- AVI writing (encoder thread) ----------

static Result capWrite(const void *buf, u32 len)
{
    u64 total = 0;
    Result res = IFile_Write(&capFile, &total, buf, len, 0);
    if (R_SUCCEEDED(res) && total != len)
        res = -1;
    return res;
}

static void capPutU32(u32 v) { capWrite(&v, 4); }
static void capPutU16(u16 v) { capWrite(&v, 2); }
static void capPutTag(const char *t) { capWrite(t, 4); }

// Header size is fixed; totals patched on stop.
// Layout offsets: RIFF size@4, avih totalFrames@48, strh length@140,
// movi list size@216, movi data starts@224.
static void capWriteAviHeader(void)
{
    capPutTag("RIFF"); capPutU32(0); capPutTag("AVI ");
    capPutTag("LIST"); capPutU32(192); capPutTag("hdrl");
    capPutTag("avih"); capPutU32(56);
    capPutU32(1000000 / CAP_FPS);
    capPutU32(0); capPutU32(0); capPutU32(0x10);
    capPutU32(0); // total frames (patch)
    capPutU32(0); capPutU32(1); capPutU32(0);
    capPutU32(CAP_WIDTH); capPutU32(CAP_HEIGHT);
    capPutU32(0); capPutU32(0); capPutU32(0); capPutU32(0);
    capPutTag("LIST"); capPutU32(116); capPutTag("strl");
    capPutTag("strh"); capPutU32(56);
    capPutTag("vids"); capPutTag("MJPG");
    capPutU32(0); capPutU32(0); capPutU32(0);
    capPutU32(1); capPutU32(CAP_FPS); capPutU32(0);
    capPutU32(0); // length (patch)
    capPutU32(0); capPutU32(0xFFFFFFFF); capPutU32(0);
    capPutU16(0); capPutU16(0); capPutU16(CAP_WIDTH); capPutU16(CAP_HEIGHT);
    capPutTag("strf"); capPutU32(40);
    capPutU32(40); capPutU32(CAP_WIDTH); capPutU32(CAP_HEIGHT);
    capPutU16(1); capPutU16(24);
    capPutTag("MJPG");
    capPutU32(CAP_WIDTH * CAP_HEIGHT * 3);
    capPutU32(0); capPutU32(0); capPutU32(0); capPutU32(0);
    capPutTag("LIST"); capPutU32(0); capPutTag("movi"); // size patched
}

static void capPatchU32(u64 offset, u32 v)
{
    u64 saved = capFile.pos;
    capFile.pos = offset;
    capWrite(&v, 4);
    capFile.pos = saved;
}

static void capFinishFile(void)
{
    if (!capFileOpen)
        return;
    capPutTag("idx1");
    capPutU32(capFramesWritten * 16);
    for (u32 i = 0; i < capFramesWritten; i++)
    {
        capPutTag("00dc");
        capPutU32(0x10); // keyframe
        capPutU32(capIndex[i * 2]);
        capPutU32(capIndex[i * 2 + 1]);
    }
    u64 fileSize = capFile.pos;
    capPatchU32(4, (u32)fileSize - 8);
    capPatchU32(48, capFramesWritten);
    capPatchU32(140, capFramesWritten);
    capPatchU32(216, capMoviDataSize + 4);
    IFile_Flush(&capFile);
    IFile_Close(&capFile);
    capFileOpen = false;
}

static void captureEncoderThreadMain(void)
{
    while (true)
    {
        svcWaitSynchronization(capWakeEvent, -1LL);
        svcClearEvent(capWakeEvent);

        while (true)
        {
            int slot = -1;
            for (int i = 0; i < 2; i++)
                if (capSlotState[i] == 1) { slot = i; break; }
            if (slot < 0)
                break;
            capSlotState[slot] = 2;

            if (capFileOpen && capFramesWritten < CAP_INDEX_MAX)
            {
                u32 jpgSize = CaptureJpeg_Encode(capRgb[slot], CAP_WIDTH,
                                                 CAP_HEIGHT, 75, capJpg, CAP_JPG_CAP);
                if (jpgSize != 0)
                {
                    u32 padded = (jpgSize + 1) & ~1u;
                    capIndex[capFramesWritten * 2] = capMoviDataSize + 4;
                    capIndex[capFramesWritten * 2 + 1] = jpgSize;
                    capPutTag("00dc");
                    capPutU32(jpgSize);
                    capWrite(capJpg, jpgSize);
                    if (padded != jpgSize)
                    {
                        u8 zero = 0;
                        capWrite(&zero, 1);
                    }
                    capMoviDataSize += 8 + padded;
                    capFramesWritten++;
                }
            }
            capSlotState[slot] = 0;
        }

        if (capStopRequested)
        {
            capFinishFile();
            capStopRequested = false;
        }
    }
}

// ---------- start / stop (menu thread) ----------

static bool captureAllocMem(void)
{
    if (capMemReady)
        return true;
    u32 tmp;
    Result res = svcControlMemoryEx(&tmp, CAP_MEM_ADDR, 0, CAP_MEM_SIZE,
                                    MEMOP_ALLOC | MEMOP_REGION_SYSTEM,
                                    MEMPERM_READWRITE, true);
    if (R_FAILED(res))
        return false;
    u8 *base = (u8 *)CAP_MEM_ADDR;
    capRgb[0] = base;
    capRgb[1] = base + CAP_RGB_SIZE;
    capJpg = base + 2 * CAP_RGB_SIZE;
    capIndex = (u32 *)(base + 2 * CAP_RGB_SIZE + CAP_JPG_CAP);
    capMemReady = true;
    return true;
}

// Luma+ 1.5.3: red LED while recording (info LED steady red +
// power LED red), restored on stop. Best-effort: LED failure must
// never affect recording. The info-LED pattern cannot be read
// back, so stop clears it to off; power LED returns to normal
// (MCU-managed battery state).
static void captureSetLed(bool recording)
{
    if (R_FAILED(mcuHwcInit()))
        return;
    InfoLedPattern pattern;
    memset(&pattern, 0, sizeof(pattern));
    if (recording)
    {
        pattern.delay = 0x10;
        pattern.smoothing = 0;
        pattern.loopDelay = 0;
        pattern.blinkSpeed = 0;
        memset(pattern.redPattern, 0xFF, sizeof(pattern.redPattern));
    }
    else
    {
        pattern.delay = 0x10;
        pattern.loopDelay = 0xFF; // play once (all zero = off)
    }
    (void)MCUHWC_SetInfoLedPattern(&pattern);
    (void)MCUHWC_SetPowerLedState(recording ? LED_RED : LED_NORMAL);
    mcuHwcExit();
}

static bool captureStart(void)
{
    if (!captureAllocMem())
        return false;

    FS_Archive archive;
    Result res = FSUSER_OpenArchive(&archive, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""));
    if (R_FAILED(res))
        return false;
    res = LumaPlus_CreateDirectory(archive, "/video");
    FSUSER_CloseArchive(archive);
    if (R_FAILED(res) && (u32)res != 0xC82044BE) // already exists
        return false;

    char dateTimeStr[32];
    dateTimeToString(dateTimeStr, osGetTime(), true);
    // dateTimeStr: YYYY-MM-DD_HH-MM-SS.mmm -> rec_YYYYMMDD_HHMMSS.avi
    char name[64];
    sprintf(name, "/video/rec_%.4s%.2s%.2s_%.2s%.2s%.2s.avi",
            dateTimeStr, dateTimeStr + 5, dateTimeStr + 8,
            dateTimeStr + 11, dateTimeStr + 14, dateTimeStr + 17);

    // Avoid overwriting an existing recording from the same second.
    for (int n = 1; n < 100; n++)
    {
        IFile probe;
        if (R_FAILED(LumaPlus_OpenFile(&probe, ARCHIVE_SDMC, name, FS_OPEN_READ)))
            break;
        IFile_Close(&probe);
        sprintf(name, "/video/rec_%.4s%.2s%.2s_%.2s%.2s%.2s_%d.avi",
                dateTimeStr, dateTimeStr + 5, dateTimeStr + 8,
                dateTimeStr + 11, dateTimeStr + 14, dateTimeStr + 17, n);
    }

    memset(&capFile, 0, sizeof(capFile));
    if (R_FAILED(LumaPlus_OpenFile(&capFile, ARCHIVE_SDMC, name,
                                   FS_OPEN_CREATE | FS_OPEN_WRITE)))
        return false;
    capFileOpen = true;
    capFramesWritten = 0;
    capMoviDataSize = 0;
    capSlotState[0] = capSlotState[1] = 0;
    capGrabSlot = 0;
    capWriteAviHeader();

    capRecording = true;
    capLastGrabTick = 0;
    captureSetLed(true);
    return true;
}

static void captureStop(void)
{
    capRecording = false;
    captureSetLed(false);
    // Erase the mark right away.
    captureBackdoor(NULL, false);
    capStopRequested = true;
    svcSignalEvent(capWakeEvent);
    // The encoder thread finishes the file asynchronously; a new
    // recording can only start after the combo debounce, by which
    // time the old file is closed in practice. Guard anyway:
    while (capStopRequested)
        svcSleepThread(5 * 1000 * 1000LL);
}

void Capture_Init(void)
{
    // Luma+ 1.5.3: no thread at all when recording is disabled.
    if (capThreadStarted || !captureEnabled())
        return;
    if (R_FAILED(svcCreateEvent(&capWakeEvent, RESET_STICKY)))
        return;
    // Low priority, system core: must never disturb games or the menu.
    if (R_SUCCEEDED(MyThread_Create(&capThread, captureEncoderThreadMain,
                                    capThreadStack, sizeof(capThreadStack),
                                    0x30, CORE_SYSTEM)))
        capThreadStarted = true;
}

void Capture_Poll(u32 keysHeld)
{
    if (!capThreadStarted)
        return;

    bool comboHeld = (keysHeld & CAP_COMBO) == CAP_COMBO;
    u64 nowMs = svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000);

    if (comboHeld && !capComboWasHeld)
    {
        // Rising edge: toggle, with a short debounce.
        if (nowMs - capComboHeldSince > 500 && captureEnabled())
        {
            capComboHeldSince = (u32)nowMs;
            if (capRecording)
                captureStop();
            else
                captureStart();
        }
    }
    capComboWasHeld = comboHeld;

    if (!capRecording)
        return;

    // Grab at ~15 fps.
    if (nowMs - capLastGrabTick >= 1000 / CAP_FPS)
    {
        capLastGrabTick = nowMs;
        int slot = capGrabSlot;
        if (capSlotState[slot] == 0)
        {
            bool blinkOn = ((nowMs / 500) % 2) == 0;
            captureBackdoor(capRgb[slot], blinkOn);
            capSlotState[slot] = 1;
            capGrabSlot ^= 1;
            svcSignalEvent(capWakeEvent);
            capLastMarkTick = nowMs;
            return;
        }
        // Encoder is behind: drop this frame, still refresh the mark.
    }

    // Keep the mark visible between grabs (games redraw over it).
    if (nowMs - capLastMarkTick >= 100)
    {
        capLastMarkTick = nowMs;
        bool blinkOn = ((nowMs / 500) % 2) == 0;
        captureBackdoor(NULL, blinkOn);
    }
}
