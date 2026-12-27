/* Luma+ built-in screen recording.
 *
 * L + DPadDown + START toggles recording in any title, without the
 * plugin loader. Both screens are stacked (top 400x240 over bottom
 * 320x240 centered) into a 400x480 QuickTime MOV (Photo-JPEG video + PCM audio,
 * the same codecs as before, in a container phones and Macs
 * open natively) at 12 fps, saved to
 * sdmc:/video/rec_<datetime>.mov. There is no H.264/AAC
 * hardware encoder on the 3DS (MVD is decode-only) and a
 * software H.264+AAC encoder at this size would bring back
 * the recording lag, so the codecs stay JPEG+PCM. While recording,
 * the LEDs glow red and a small red mark blinks at the top-right
 * of the top screen; the mark is drawn after each frame grab (and
 * the original pixels are restored before the next grab), so it
 * does not end up in the video.
 *
 * Video: fast integer JPEG encoder (even/odd FDCT), 4:2:0,
 * quality 84, 12 fps. Unchanged frames reuse the previous JPEG
 * without re-encoding, and the encoder runs at the lowest
 * priority with a yield after every frame. The grab itself
 * only copies the raw framebuffers (contiguous columns); pixel
 * conversion runs in the low-priority encoder thread, and SD
 * writes are buffered, so recording stays off the foreground
 * title's way. Frames carry
 * grab timestamps; if the encoder falls behind, the previous
 * frame is duplicated in the MOV so the video keeps real-time
 * duration instead of playing back too fast.
 *
 * Audio: the DSP writes its final stereo mix (160 samples per
 * 4.889 ms tick at 32728 Hz) into shared memory regions at
 * 0x1FF50000 / 0x1FF70000 (final mix at offset 0xA80, frame
 * counter in the last u16). A dedicated thread polls the frame
 * counters and copies each new final-mix frame into a ring
 * buffer; the encoder thread muxes it as a PCM (sowt) audio track.
 * Titles using CSND instead of the DSP produce silence.
 *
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
#define CAP_FPS         12
#define CAP_QUALITY     84
#define CAP_RGB_SIZE    (CAP_WIDTH * CAP_HEIGHT * 3)
// Raw framebuffer slot: packed columns (240 px each, up to 4 B/px),
// top screen 400 columns then bottom screen 320 columns.
#define CAP_RAW_TOP     (400 * 240 * 4)
#define CAP_RAW_SIZE    ((400 + 320) * 240 * 4)
#define CAP_WRITE_BUF   (256 * 1024)
#define CAP_JPG_CAP     (256 * 1024)
#define CAP_SLOTS_MAX   4
#define CAP_FRAMES_MAX  (CAP_FPS * 60 * 30) // 30 minutes of video frames
#define CAP_INDEX_MAX   (CAP_FRAMES_MAX * 2) // video + audio chunks
#define CAP_COMBO       (KEY_L | KEY_DDOWN | KEY_START)

#define CAP_AUDIO_RATE        32728
#define CAP_AUDIO_FRAME       160 // samples per DSP tick
#define CAP_AUDIO_RING        65536 // stereo samples (~2 s)
#define CAP_DSP_REGION0       0x1FF50000
#define CAP_DSP_REGION1       0x1FF70000
#define CAP_DSP_FINAL_MIX_OFF 0xA80
#define CAP_DSP_COUNTER_OFF   0x7FFE

// Buffers live in system-region memory allocated on first use, like
// the screenshot framebuffer cache (0x0D000000). 0x0E000000 is unused
// by Rosalina (minisoc: 0x08000000, draw cache: 0x0D000000,
// self-screenshot: 0x0D800000).
#define CAP_MEM_ADDR    0x0E000000
#define CAP_MEM_SIZE(slots) \
    ((((slots) + 1) * CAP_RAW_SIZE + CAP_RGB_SIZE + CAP_WRITE_BUF + \
      2 * CAP_JPG_CAP + CAP_INDEX_MAX * 16 + \
      CAP_AUDIO_RING * 4 + 0xFFF) & ~0xFFFu)

static u8 *capRaw[CAP_SLOTS_MAX]; // ring of raw framebuffer grabs
static u8 *capPrevRaw;            // previous raw frame (duplicate skip)
static u32 capPrevFormat[2];
static bool capPrevRawValid = false;
static u8 *capRgb;                // encoder-side RGB frame
static u8 *capWriteBuf;           // buffered SD writes
static u32 capWriteBufLen = 0;
static u64 capLogicalPos = 0;     // file position incl. buffered bytes
static u8 *capJpg;                // JPEG output
static u8 *capPrevJpg;            // previous JPEG (for duplication)
static u32 *capIndex;             // MOV chunks: offset lo/hi, size, audio flag
static s16 *capAudioRing;         // stereo PCM ring
static int capSlots = 0;
static bool capMemReady = false;

static volatile bool capRecording = false;
static volatile bool capStopRequested = false;
static volatile int capSlotState[CAP_SLOTS_MAX]; // 0 free, 1 ready, 2 encoding
static u32 capSlotTickMs[CAP_SLOTS_MAX];         // grab time rel. to start
static u32 capSlotFormat[CAP_SLOTS_MAX][2];      // FB format per screen
static u64 capStartTickMs = 0;

static IFile capFile;
static bool capFileOpen = false;
static u32 capFramesWritten = 0;
static u32 capIndexEntries = 0;
static u32 capPrevJpgSize = 0;
static u32 capAudioWritten = 0; // stereo samples muxed so far

static volatile u32 capAudioRingWrite = 0; // total stereo samples captured
static u32 capAudioRingRead = 0;           // total stereo samples consumed
static u16 capDspCounter[2];

static MyThread capThread;
static u8 CTR_ALIGN(0x1000) capThreadStack[0x8000];
static Handle capWakeEvent = 0;
static bool capThreadStarted = false;

static MyThread capAudioThread;
static u8 CTR_ALIGN(0x1000) capAudioThreadStack[0x2000];
static bool capAudioThreadStarted = false;

static u32 capComboHeldSince = 0; // tick count (ms-ish) for debounce
static bool capComboWasHeld = false;
static u64 capNextGrabTick3 = 0;  // next grab time, ms*3 (250/3 ms/frame)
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

static u64 captureNowMs(void)
{
    return svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000);
}

// ---------- framebuffer access (kernel backdoor, like screenshots) ----------

#define KERNPA2VA(a) ((a) + (GET_VERSION_MINOR(osGetKernelVersion()) < 44 ? 0xD0000000 : 0xC0000000))

typedef struct
{
    u8 *raw;          // destination raw slot, or NULL for mark-only
    u32 format[2];    // FB format per screen (out)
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
        case 2: // RGB565 (bit replication to full 8-bit range)
        {
            u16 c = src[0] | (src[1] << 8);
            u32 r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
            dst[0] = (r << 3) | (r >> 2);
            dst[1] = (g << 2) | (g >> 4);
            dst[2] = (b << 3) | (b >> 2);
            break;
        }
        case 3: // RGB5A1
        {
            u16 c = src[0] | (src[1] << 8);
            u32 r = (c >> 11) & 0x1F, g = (c >> 6) & 0x1F, b = (c >> 1) & 0x1F;
            dst[0] = (r << 3) | (r >> 2);
            dst[1] = (g << 3) | (g >> 2);
            dst[2] = (b << 3) | (b >> 2);
            break;
        }
        default: // RGBA4
        {
            u16 c = src[0] | (src[1] << 8);
            u32 r = (c >> 12) & 0xF, g = (c >> 8) & 0xF, b = (c >> 4) & 0xF;
            dst[0] = (r << 4) | r;
            dst[1] = (g << 4) | g;
            dst[2] = (b << 4) | b;
            break;
        }
    }
}

// Framebuffers are rotated: pixel(x,y) at base + x*stride + (239-y)*bpp,
// so each column is contiguous. The grab (kernel backdoor, menu
// thread) only memcpy's columns into the raw slot; the per-pixel
// conversion happens later in the low-priority encoder thread.
static void captureCopyScreenRaw(u8 *raw, bool top, int width, u32 *formatOut)
{
    u32 format = (top ? GPU_FB_TOP_FMT : GPU_FB_BOTTOM_FMT) & 7;
    u32 stride = top ? GPU_FB_TOP_STRIDE : GPU_FB_BOTTOM_STRIDE;
    u32 pa = Draw_GetCurrentFramebufferAddress(top, true);
    const u8 *base = (const u8 *)KERNPA2VA(pa);
    u32 bpp = capFormatSizes[format];
    *formatOut = format;
    for (int x = 0; x < width; x++)
        memcpy(raw + x * 240 * 4, base + x * stride, 240 * bpp);
}

// Encoder thread: raw packed columns -> stacked RGB frame.
static void captureConvertRawScreen(u8 *rgb, const u8 *raw, u32 format,
                                    int width, int dstX, int dstY)
{
    u32 bpp = capFormatSizes[format];
    // 16-column tiles: writing whole rows of a tile at a time keeps
    // both the raw reads and the RGB writes cache-friendly (the
    // column-at-a-time version wrote with a 1200-byte stride).
    for (int x0 = 0; x0 < width; x0 += 16)
    {
        int tw = width - x0 < 16 ? width - x0 : 16;
        for (int y = 0; y < 240; y++)
        {
            u8 *dst = rgb + ((dstY + y) * CAP_WIDTH + dstX + x0) * 3;
            for (int x = 0; x < tw; x++, dst += 3)
                captureConvertPixel(dst,
                    raw + (x0 + x) * 240 * 4 + (239 - y) * bpp, format);
        }
    }
}

static void captureConvertRawFrame(u8 *rgb, const u8 *raw,
                                   const u32 format[2])
{
    for (int y = 240; y < CAP_HEIGHT; y++)
    {
        memset(rgb + (y * CAP_WIDTH) * 3, 0, 40 * 3);
        memset(rgb + (y * CAP_WIDTH + 360) * 3, 0, 40 * 3);
    }
    captureConvertRawScreen(rgb, raw, format[0], 400, 0, 0);
    captureConvertRawScreen(rgb, raw + CAP_RAW_TOP, format[1], 320, 40, 240);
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

    if (args->raw != NULL)
    {
        captureCopyScreenRaw(args->raw, true, 400, &args->format[0]);
        captureCopyScreenRaw(args->raw + CAP_RAW_TOP, false, 320,
                             &args->format[1]);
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

static void captureBackdoor(u8 *raw, u32 format[2], bool drawMark)
{
    CaptureKernelArgs args;
    args.raw = raw;
    args.drawMark = drawMark;
    args.restoreMark = true;
    args.markSaved = capMarkSaved;
    args.markPa = capMarkPa;
    args.markStride = capMarkStride;
    args.markFormat = capMarkFormat;
    args.markDrawn = capMarkDrawn;
    svcCustomBackdoor(captureKernelMain, &args);
    if (format != NULL)
    {
        format[0] = args.format[0];
        format[1] = args.format[1];
    }
    capMarkPa = args.markPa;
    capMarkStride = args.markStride;
    capMarkFormat = args.markFormat;
    capMarkDrawn = args.markDrawn;
}

// ---------- DSP audio capture ----------

static u16 captureDspCounter(int region)
{
    u32 pa = (region ? CAP_DSP_REGION1 : CAP_DSP_REGION0) + CAP_DSP_COUNTER_OFF;
    return *(vu16 *)PA_PTR(pa);
}

static void captureAudioThreadMain(void)
{
    while (true)
    {
        if (!capRecording)
        {
            svcSleepThread(5 * 1000 * 1000LL);
            continue;
        }
        for (int region = 0; region < 2; region++)
        {
            u16 counter = captureDspCounter(region);
            if (counter == capDspCounter[region])
                continue;
            capDspCounter[region] = counter;
            // A new final-mix frame is ready in this region.
            u32 pa = (region ? CAP_DSP_REGION1 : CAP_DSP_REGION0) + CAP_DSP_FINAL_MIX_OFF;
            const s16 *src = (const s16 *)PA_PTR(pa);
            u32 writePos = capAudioRingWrite % CAP_AUDIO_RING;
            u32 first = CAP_AUDIO_RING - writePos;
            if (first > CAP_AUDIO_FRAME)
                first = CAP_AUDIO_FRAME;
            memcpy(capAudioRing + writePos * 2, src, first * 4);
            if (first < CAP_AUDIO_FRAME)
                memcpy(capAudioRing, src + first * 2,
                       (CAP_AUDIO_FRAME - first) * 4);
            capAudioRingWrite += CAP_AUDIO_FRAME;
        }
        svcSleepThread(2 * 1000 * 1000LL);
    }
}

// ---------- MOV writing (encoder thread) ----------
//
// QuickTime container: ftyp + wide + mdat (64-bit size, patched
// at the end) + moov written on stop. Video samples are the
// JPEG frames ('jpeg' / Photo-JPEG), audio is PCM16 stereo
// ('sowt'), one chunk per video frame for both tracks. Chunk
// offsets/sizes are kept in capIndex (16 bytes per chunk) and
// turned into stco64/stsz/stsc tables in the moov. No extra
// encoding work versus the old AVI, so quality, audio and the
// lag countermeasures are unchanged.

static Result capFlushWriteBuf(void)
{
    if (capWriteBufLen == 0)
        return 0;
    u64 total = 0;
    Result res = IFile_Write(&capFile, &total, capWriteBuf,
                             capWriteBufLen, 0);
    if (R_SUCCEEDED(res) && total != capWriteBufLen)
        res = -1;
    capWriteBufLen = 0;
    return res;
}

// Buffered: JPEGs and audio accumulate and reach the SD card
// in 128 KB writes instead of many small FS calls, which keeps
// the foreground title from stalling on FS traffic.
static Result capWrite(const void *buf, u32 len)
{
    capLogicalPos += len;
    if (len >= CAP_WRITE_BUF)
    {
        Result res = capFlushWriteBuf();
        if (R_FAILED(res))
            return res;
        u64 total = 0;
        res = IFile_Write(&capFile, &total, buf, len, 0);
        if (R_SUCCEEDED(res) && total != len)
            res = -1;
        return res;
    }
    if (capWriteBufLen + len > CAP_WRITE_BUF)
    {
        Result res = capFlushWriteBuf();
        if (R_FAILED(res))
            return res;
    }
    memcpy(capWriteBuf + capWriteBufLen, buf, len);
    capWriteBufLen += len;
    return 0;
}

static void capPutBE32(u32 v)
{
    u8 b[4] = { v >> 24, v >> 16, v >> 8, v };
    capWrite(b, 4);
}
static void capPutBE64(u64 v) { capPutBE32(v >> 32); capPutBE32((u32)v); }
static void capPutBE16(u16 v)
{
    u8 b[2] = { v >> 8, v };
    capWrite(b, 2);
}
static void capPutTag(const char *t) { capWrite(t, 4); }
static void capPutZeros(u32 n)
{
    static const u8 zeros[64] = { 0 };
    while (n)
    {
        u32 chunk = n > sizeof(zeros) ? sizeof(zeros) : n;
        capWrite(zeros, chunk);
        n -= chunk;
    }
}
static void capAtom(u32 size, const char *type)
{
    capPutBE32(size);
    capPutTag(type);
}

// ftyp(20) + wide(8) + mdat header(16, 64-bit size patched on
// stop at offset 36). Sample data starts at offset 44.
#define CAP_MDAT_HEADER_OFF 28
static void capWriteMovHeader(void)
{
    capAtom(20, "ftyp");
    capPutTag("qt  "); capPutBE32(0x200); capPutTag("qt  ");
    capAtom(8, "wide");
    capPutBE32(1); capPutTag("mdat"); capPutBE64(0);
}

static void capPatchBE64(u64 offset, u64 v)
{
    capFlushWriteBuf();
    u64 saved = capFile.pos;
    capFile.pos = offset;
    u8 b[8] = { v >> 56, v >> 48, v >> 40, v >> 32,
                v >> 24, v >> 16, v >> 8, v };
    u64 total = 0;
    IFile_Write(&capFile, &total, b, 8, 0);
    capFile.pos = saved;
}

static void capAddIndex(u32 size, bool audio)
{
    if (capIndexEntries >= CAP_INDEX_MAX)
        return;
    capIndex[capIndexEntries * 4] = (u32)capLogicalPos;
    capIndex[capIndexEntries * 4 + 1] = (u32)(capLogicalPos >> 32);
    capIndex[capIndexEntries * 4 + 2] = size;
    capIndex[capIndexEntries * 4 + 3] = audio ? 1 : 0;
    capIndexEntries++;
}

// Mux the audio that belongs to the video frames written so far.
// Missing samples (DSP idle, CSND title, ring overrun) become silence
// so audio and video stay in sync.
static void capWriteAudio(void)
{
    u32 expected = (u32)(((u64)capFramesWritten * CAP_AUDIO_RATE) / CAP_FPS);
    if (expected <= capAudioWritten)
        return;
    u32 need = expected - capAudioWritten;

    // Drop audio that is too old to still be in the ring.
    u32 avail = capAudioRingWrite - capAudioRingRead;
    if (avail > CAP_AUDIO_RING)
    {
        capAudioRingRead += avail - CAP_AUDIO_RING;
        avail = CAP_AUDIO_RING;
    }
    u32 fromRing = need < avail ? need : avail;

    capAddIndex(need * 4, true);
    u32 done = 0;
    while (done < fromRing)
    {
        u32 readPos = capAudioRingRead % CAP_AUDIO_RING;
        u32 chunk = CAP_AUDIO_RING - readPos;
        if (chunk > fromRing - done)
            chunk = fromRing - done;
        capWrite(capAudioRing + readPos * 2, chunk * 4);
        capAudioRingRead += chunk;
        done += chunk;
    }
    static const u8 silence[4096] = { 0 };
    while (done < need)
    {
        u32 chunk = need - done;
        if (chunk > sizeof(silence) / 4)
            chunk = sizeof(silence) / 4;
        capWrite(silence, chunk * 4);
        done += chunk;
    }
    capAudioWritten = expected;
}

static void capWriteVideoFrame(const u8 *jpg, u32 jpgSize)
{
    capAddIndex(jpgSize, false);
    capWrite(jpg, jpgSize);
    capFramesWritten++;
    capWriteAudio();
}

// ---- moov construction (on stop) ----

static void capWriteMatrix(void)
{
    capPutBE32(0x00010000); capPutBE32(0); capPutBE32(0);
    capPutBE32(0); capPutBE32(0x00010000); capPutBE32(0);
    capPutBE32(0); capPutBE32(0); capPutBE32(0x40000000);
}

static void capWriteHdlr(const char *handler, const char *name)
{
    u32 nameLen = strlen(name);
    capAtom(8 + 4 + 4 + 4 + 12 + 1 + nameLen, "hdlr");
    capPutBE32(0);            // version/flags
    capPutTag("mhlr");
    capPutTag(handler);
    capPutZeros(12);          // reserved
    u8 len = (u8)nameLen;     // Pascal string
    capWrite(&len, 1);
    capWrite(name, nameLen);
}

static void capWriteDinf(void)
{
    capAtom(36, "dinf");
    capAtom(28, "dref");
    capPutBE32(0);            // version/flags
    capPutBE32(1);            // entry count
    capAtom(12, "url ");
    capPutBE32(1);            // self-contained
}

// Sample tables for one track. Audio samples are fixed-size
// (4 bytes, stereo frame) with a variable count per chunk;
// video samples are the JPEGs, one per chunk.
static u32 capTrackStblSize(bool audio, u32 chunks, u32 stscEntries)
{
    u32 stsd = audio ? 52 : 128;
    u32 stsz = audio ? 20 : 20 + capFramesWritten * 4;
    return 8 + stsd + 24 + (16 + stscEntries * 12) + stsz +
           (16 + chunks * 8);
}

static void capWriteStbl(bool audio, u32 chunks, u32 stscEntries)
{
    capAtom(capTrackStblSize(audio, chunks, stscEntries), "stbl");
    if (!audio)
    {
        capAtom(128, "stsd");
        capPutBE32(0); capPutBE32(1);
        capAtom(112, "jpeg");
        capPutZeros(6); capPutBE16(1);      // reserved, data ref
        capPutBE16(0); capPutBE16(0);       // version, revision
        capPutTag("Luma");                  // vendor
        capPutBE32(0);                      // temporal quality
        capPutBE32(0x00000200);             // spatial quality
        capPutBE16(CAP_WIDTH); capPutBE16(CAP_HEIGHT);
        capPutBE32(0x00480000);             // 72 dpi horizontal
        capPutBE32(0x00480000);             // 72 dpi vertical
        capPutBE32(0);                      // reserved
        capPutBE16(1);                      // frame count
        u8 name[32] = { 0 };                // compressor name
        const char *label = "Luma+ MJPEG";
        name[0] = strlen(label);
        memcpy(name + 1, label, strlen(label));
        capWrite(name, 32);
        capPutBE16(0x18);                   // depth 24
        capPutBE16(0xFFFF);                 // no color table
        capAtom(10, "fiel");                // progressive
        capPutBE16(0x0100);                 // 1 field, no ordering
        capAtom(16, "pasp");                // square pixels
        capPutBE32(1); capPutBE32(1);
    }
    else
    {
        capAtom(52, "stsd");
        capPutBE32(0); capPutBE32(1);
        capAtom(36, "sowt");
        capPutZeros(6); capPutBE16(1);      // reserved, data ref
        capPutBE16(0); capPutBE16(0);       // version, revision
        capPutZeros(4);                     // vendor
        capPutBE16(2);                      // channels
        capPutBE16(16);                     // sample size
        capPutBE16(0);                      // compression
        capPutBE16(0);                      // packet size
        capPutBE32(CAP_AUDIO_RATE << 16);   // sample rate 16.16
    }
    // stts: constant sample duration
    capAtom(24, "stts");
    capPutBE32(0); capPutBE32(1);
    capPutBE32(audio ? capAudioWritten : capFramesWritten);
    capPutBE32(1);
    // stsc
    capAtom(16 + stscEntries * 12, "stsc");
    capPutBE32(0); capPutBE32(stscEntries);
    if (!audio)
    {
        capPutBE32(1); capPutBE32(1); capPutBE32(1);
    }
    else
    {
        u32 chunkNo = 0, prevSamples = 0;
        for (u32 i = 0; i < capIndexEntries; i++)
        {
            if (!capIndex[i * 4 + 3])
                continue;
            chunkNo++;
            u32 samples = capIndex[i * 4 + 2] / 4;
            if (samples != prevSamples)
            {
                capPutBE32(chunkNo);
                capPutBE32(samples);
                capPutBE32(1);
                prevSamples = samples;
            }
        }
    }
    // stsz
    if (audio)
    {
        capAtom(20, "stsz");
        capPutBE32(0);
        capPutBE32(4);                      // fixed sample size
        capPutBE32(capAudioWritten);
    }
    else
    {
        capAtom(20 + capFramesWritten * 4, "stsz");
        capPutBE32(0);
        capPutBE32(0);                      // variable sizes
        capPutBE32(capFramesWritten);
        for (u32 i = 0; i < capIndexEntries; i++)
            if (!capIndex[i * 4 + 3])
                capPutBE32(capIndex[i * 4 + 2]);
    }
    // co64: chunk offsets
    capAtom(16 + chunks * 8, "co64");
    capPutBE32(0); capPutBE32(chunks);
    for (u32 i = 0; i < capIndexEntries; i++)
        if ((capIndex[i * 4 + 3] != 0) == audio)
            capPutBE64(capIndex[i * 4] |
                       ((u64)capIndex[i * 4 + 1] << 32));
}

static void capWriteTrak(bool audio, u32 chunks, u32 stscEntries,
                         u32 movieDurationMs)
{
    u32 minfSize = 8 + (audio ? 16 : 20) + 36 +
                   capTrackStblSize(audio, chunks, stscEntries);
    u32 mdiaSize = 8 + 32 +
                   (8 + 4 + 4 + 4 + 12 + 1 + 12) + minfSize;
    capAtom(8 + 92 + mdiaSize, "trak");
    // tkhd
    capAtom(92, "tkhd");
    capPutBE32(3);                          // version/flags: enabled+in movie
    capPutBE32(0); capPutBE32(0);           // creation, modification
    capPutBE32(audio ? 2 : 1);              // track ID
    capPutBE32(0);                          // reserved
    capPutBE32(movieDurationMs);
    capPutZeros(8);                         // reserved
    capPutBE16(0);                          // layer
    capPutBE16(audio ? 1 : 0);              // alternate group
    capPutBE16(audio ? 0x0100 : 0);         // volume
    capPutBE16(0);                          // reserved
    capWriteMatrix();
    capPutBE32(audio ? 0 : CAP_WIDTH << 16);
    capPutBE32(audio ? 0 : CAP_HEIGHT << 16);
    // mdia
    capAtom(mdiaSize, "mdia");
    capAtom(32, "mdhd");
    capPutBE32(0);                          // version/flags
    capPutBE32(0); capPutBE32(0);           // creation, modification
    capPutBE32(audio ? CAP_AUDIO_RATE : CAP_FPS); // timescale
    capPutBE32(audio ? capAudioWritten : capFramesWritten);
    capPutBE16(0x55C4);                     // language: und
    capPutBE16(0);                          // pre-defined
    capWriteHdlr(audio ? "soun" : "vide",
                 audio ? "SoundHandler" : "VideoHandler");
    // minf
    capAtom(minfSize, "minf");
    if (audio)
    {
        capAtom(16, "smhd");
        capPutBE32(0);                      // version/flags
        capPutBE16(0);                      // balance
        capPutBE16(0);                      // reserved
    }
    else
    {
        capAtom(20, "vmhd");
        capPutBE32(1);                      // version/flags
        capPutBE16(0);                      // graphics mode
        capPutBE16(0); capPutBE16(0); capPutBE16(0); // opcolor
    }
    capWriteDinf();
    capWriteStbl(audio, chunks, stscEntries);
}

static void capFinishFile(void)
{
    if (!capFileOpen)
        return;
    capWriteAudio();
    capFlushWriteBuf();
    // Patch the mdat 64-bit size now that all samples are in.
    capPatchBE64(CAP_MDAT_HEADER_OFF + 8,
                 capLogicalPos - CAP_MDAT_HEADER_OFF);

    u32 videoChunks = 0, audioChunks = 0, audioStsc = 0;
    u32 prevSamples = 0;
    for (u32 i = 0; i < capIndexEntries; i++)
    {
        if (capIndex[i * 4 + 3])
        {
            audioChunks++;
            u32 samples = capIndex[i * 4 + 2] / 4;
            if (samples != prevSamples)
            {
                audioStsc++;
                prevSamples = samples;
            }
        }
        else
            videoChunks++;
    }
    u32 movieDurationMs = (u32)(((u64)capFramesWritten * 1000) / CAP_FPS);

    u32 videoTrak = 8 + 92 + 8 + 32 + 45 +
        (8 + 20 + 36 + capTrackStblSize(false, videoChunks, 1));
    u32 audioTrak = 8 + 92 + 8 + 32 + 45 +
        (8 + 16 + 36 + capTrackStblSize(true, audioChunks, audioStsc));
    capAtom(8 + 108 + videoTrak + audioTrak, "moov");
    // mvhd
    capAtom(108, "mvhd");
    capPutBE32(0);                          // version/flags
    capPutBE32(0); capPutBE32(0);           // creation, modification
    capPutBE32(1000);                       // timescale
    capPutBE32(movieDurationMs);
    capPutBE32(0x00010000);                 // rate 1.0
    capPutBE16(0x0100);                     // volume 1.0
    capPutBE16(0);                          // reserved
    capPutZeros(8);                         // reserved
    capWriteMatrix();
    capPutZeros(24);                        // pre-defined
    capPutBE32(3);                          // next track ID
    capWriteTrak(false, videoChunks, 1, movieDurationMs);
    capWriteTrak(true, audioChunks, audioStsc, movieDurationMs);

    capFlushWriteBuf();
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
            // Oldest ready frame first.
            int slot = -1;
            for (int i = 0; i < capSlots; i++)
                if (capSlotState[i] == 1 &&
                    (slot < 0 || capSlotTickMs[i] < capSlotTickMs[slot]))
                    slot = i;
            if (slot < 0)
                break;
            capSlotState[slot] = 2;

            if (capFileOpen && capFramesWritten < CAP_FRAMES_MAX)
            {
                // Duplicate the previous frame for any intervals the
                // encoder missed, keeping real-time duration.
                u32 target = (capSlotTickMs[slot] * CAP_FPS + 500) / 1000;
                if (target > capFramesWritten + CAP_FPS * 5)
                    target = capFramesWritten + CAP_FPS * 5;
                while (capPrevJpgSize && capFramesWritten < target &&
                       capFramesWritten < CAP_FRAMES_MAX)
                    capWriteVideoFrame(capPrevJpg, capPrevJpgSize);

                // Unchanged frame (static HOME/game screen): reuse
                // the previous JPEG instead of converting+encoding
                // again. memcmp exits at the first difference, so
                // moving frames pay almost nothing for the check.
                if (capPrevRawValid && capPrevJpgSize &&
                    capSlotFormat[slot][0] == capPrevFormat[0] &&
                    capSlotFormat[slot][1] == capPrevFormat[1] &&
                    memcmp(capRaw[slot], capPrevRaw, CAP_RAW_SIZE) == 0)
                {
                    if (capFramesWritten < CAP_FRAMES_MAX)
                        capWriteVideoFrame(capPrevJpg, capPrevJpgSize);
                }
                else
                {
                    captureConvertRawFrame(capRgb, capRaw[slot],
                                           capSlotFormat[slot]);
                    u32 jpgSize = CaptureJpeg_Encode(capRgb, CAP_WIDTH,
                                                     CAP_HEIGHT, CAP_QUALITY,
                                                     capJpg, CAP_JPG_CAP);
                    if (jpgSize != 0 && capFramesWritten < CAP_FRAMES_MAX)
                    {
                        memcpy(capPrevJpg, capJpg, jpgSize);
                        capPrevJpgSize = jpgSize;
                        capWriteVideoFrame(capJpg, jpgSize);
                    }
                    // Keep this raw frame for the duplicate check by
                    // swapping buffers with the free slot (no copy).
                    u8 *swap = capPrevRaw;
                    capPrevRaw = capRaw[slot];
                    capRaw[slot] = swap;
                    capPrevFormat[0] = capSlotFormat[slot][0];
                    capPrevFormat[1] = capSlotFormat[slot][1];
                    capPrevRawValid = true;
                }
                // Yield a slice to the foreground title after every
                // frame; the timestamp duplication keeps duration
                // real-time if this makes the encoder fall behind.
                svcSleepThread(1 * 1000 * 1000LL);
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
    for (int slots = CAP_SLOTS_MAX; slots >= 2; slots--)
    {
        u32 tmp;
        Result res = svcControlMemoryEx(&tmp, CAP_MEM_ADDR, 0,
                                        CAP_MEM_SIZE(slots),
                                        MEMOP_ALLOC | MEMOP_REGION_SYSTEM,
                                        MEMPERM_READWRITE, true);
        if (R_FAILED(res))
            continue;
        u8 *base = (u8 *)CAP_MEM_ADDR;
        for (int i = 0; i < slots; i++)
            capRaw[i] = base + i * CAP_RAW_SIZE;
        capPrevRaw = base + slots * CAP_RAW_SIZE;
        capRgb = capPrevRaw + CAP_RAW_SIZE;
        capWriteBuf = capRgb + CAP_RGB_SIZE;
        capJpg = capWriteBuf + CAP_WRITE_BUF;
        capPrevJpg = capJpg + CAP_JPG_CAP;
        capIndex = (u32 *)(capPrevJpg + CAP_JPG_CAP);
        capAudioRing = (s16 *)((u8 *)capIndex + CAP_INDEX_MAX * 16);
        capSlots = slots;
        capMemReady = true;
        return true;
    }
    return false;
}

// Red LED while recording (info LED steady red + power LED red),
// restored on stop. Best-effort: LED failure must never affect
// recording. The info-LED pattern cannot be read back, so stop
// clears it to off; power LED returns to normal (MCU-managed
// battery state).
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
    // dateTimeStr: YYYY-MM-DD_HH-MM-SS.mmm -> rec_YYYYMMDD_HHMMSS.mov
    char name[64];
    sprintf(name, "/video/rec_%.4s%.2s%.2s_%.2s%.2s%.2s.mov",
            dateTimeStr, dateTimeStr + 5, dateTimeStr + 8,
            dateTimeStr + 11, dateTimeStr + 14, dateTimeStr + 17);

    // Avoid overwriting an existing recording from the same second.
    for (int n = 1; n < 100; n++)
    {
        IFile probe;
        if (R_FAILED(LumaPlus_OpenFile(&probe, ARCHIVE_SDMC, name, FS_OPEN_READ)))
            break;
        IFile_Close(&probe);
        sprintf(name, "/video/rec_%.4s%.2s%.2s_%.2s%.2s%.2s_%d.mov",
                dateTimeStr, dateTimeStr + 5, dateTimeStr + 8,
                dateTimeStr + 11, dateTimeStr + 14, dateTimeStr + 17, n);
    }

    memset(&capFile, 0, sizeof(capFile));
    if (R_FAILED(LumaPlus_OpenFile(&capFile, ARCHIVE_SDMC, name,
                                   FS_OPEN_CREATE | FS_OPEN_WRITE)))
        return false;
    capFileOpen = true;
    capWriteBufLen = 0;
    capLogicalPos = 0;
    capFramesWritten = 0;
    capIndexEntries = 0;
    capPrevJpgSize = 0;
    capPrevRawValid = false;
    capAudioWritten = 0;
    capAudioRingWrite = 0;
    capAudioRingRead = 0;
    capDspCounter[0] = captureDspCounter(0);
    capDspCounter[1] = captureDspCounter(1);
    for (int i = 0; i < CAP_SLOTS_MAX; i++)
        capSlotState[i] = 0;
    capWriteMovHeader();

    capStartTickMs = captureNowMs();
    capNextGrabTick3 = capStartTickMs * 3;
    capRecording = true;
    captureSetLed(true);
    return true;
}

static void captureStop(void)
{
    capRecording = false;
    captureSetLed(false);
    // Erase the mark right away.
    captureBackdoor(NULL, NULL, false);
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
    // No threads at all when recording is disabled.
    if (capThreadStarted || !captureEnabled())
        return;
    if (R_FAILED(svcCreateEvent(&capWakeEvent, RESET_STICKY)))
        return;
    // System core, deliberately below the menu thread (52) and
    // foreground titles: recording must never preempt the game or
    // HOME. Cheaper encoding (12 fps, 4:2:0) plus frame
    // duplication keeps the video real-time even when the encoder
    // only gets leftover cycles.
    if (R_SUCCEEDED(MyThread_Create(&capThread, captureEncoderThreadMain,
                                    capThreadStack, sizeof(capThreadStack),
                                    0x3C, CORE_SYSTEM)))
        capThreadStarted = true;
    if (capThreadStarted &&
        R_SUCCEEDED(MyThread_Create(&capAudioThread, captureAudioThreadMain,
                                    capAudioThreadStack,
                                    sizeof(capAudioThreadStack),
                                    0x3A, CORE_SYSTEM)))
        capAudioThreadStarted = true;
    (void)capAudioThreadStarted;
}

void Capture_Poll(u32 keysHeld)
{
    if (!capThreadStarted)
        return;

    bool comboHeld = (keysHeld & CAP_COMBO) == CAP_COMBO;
    u64 nowMs = captureNowMs();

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

    // Grab at 12 fps (250/3 ms interval, accumulated to avoid drift).
    if (nowMs * 3 >= capNextGrabTick3)
    {
        capNextGrabTick3 += 250;
        if (capNextGrabTick3 < nowMs * 3)
            capNextGrabTick3 = nowMs * 3 + 250;
        int slot = -1;
        for (int i = 0; i < capSlots; i++)
            if (capSlotState[i] == 0) { slot = i; break; }
        if (slot >= 0)
        {
            bool blinkOn = ((nowMs / 500) % 2) == 0;
            capSlotTickMs[slot] = (u32)(nowMs - capStartTickMs);
            captureBackdoor(capRaw[slot], capSlotFormat[slot], blinkOn);
            capSlotState[slot] = 1;
            svcSignalEvent(capWakeEvent);
            capLastMarkTick = nowMs;
            return;
        }
        // All slots busy: encoder is behind. The timestamp-based
        // duplication in the encoder keeps the duration correct.
    }

    // Keep the mark visible between grabs (games redraw over it).
    if (nowMs - capLastMarkTick >= 250)
    {
        capLastMarkTick = nowMs;
        bool blinkOn = ((nowMs / 500) % 2) == 0;
        captureBackdoor(NULL, NULL, blinkOn);
    }
}
