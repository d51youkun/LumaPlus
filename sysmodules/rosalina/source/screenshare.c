/* Luma+ screen share & web control (see screenshare.h).
 *
 * The menu thread grabs both framebuffers (raw column copy via
 * kernel backdoor, same as recording) at ~6 fps; a low-priority
 * thread converts + JPEG-encodes and POSTs each frame over plain
 * HTTP to the relay Worker (3dsweb.by-youhei.workers.dev). The
 * POST response carries the current browser input state, which is
 * fed into the existing InputRedirection HID/IR patches, so any
 * title (HOME, games) can be operated from the browser.
 * Passwordless per user request; sharing only runs while toggled
 * on and auto-stops after 30 minutes (Worker free-quota guard:
 * ~6 requests/sec while sharing).
 *
 * GPL-3.0-or-later, same as the rest of Luma+.
 */

#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include <arpa/inet.h>
#include "screenshare.h"
#include "capture_jpeg.h"
#include "draw.h"
#include "fmt.h"
#include "input_redirection.h"
#include "menu.h"
#include "minisoc.h"
#include "MyThread.h"
#include "qrcodegen.h"
#include "sock_util.h"
#include "utils.h"

#define SS_WIDTH     400
#define SS_HEIGHT    480
#define SS_QUALITY   80
#define SS_INTERVAL_MS 167
#define SS_MAX_MS    (30 * 60 * 1000)
#define SS_COMBO     (KEY_L | KEY_X | KEY_DDOWN)
#define SS_HOST      "3dsweb.by-youhei.workers.dev"
#define SS_URL       "https://3dsweb.by-youhei.workers.dev/"

#define SS_RAW_TOP   (400 * 240 * 4)
#define SS_RAW_SIZE  ((400 + 320) * 240 * 4)
#define SS_RGB_SIZE  (SS_WIDTH * SS_HEIGHT * 3)
#define SS_JPG_CAP   (256 * 1024)
// System-region memory like capture (0x0E000000); 0x0F000000 is free.
#define SS_MEM_ADDR  0x0F000000
#define SS_MEM_SIZE  ((2 * SS_RAW_SIZE + SS_RGB_SIZE + 2 * SS_JPG_CAP + SS_AUDIO_RING * 4 + 0xFFF) & ~0xFFFu)

static u8 *ssRaw, *ssRgb, *ssJpg;
static u8 *ssPrevRaw, *ssPrevJpg;
static u32 ssPrevJpgSize = 0;
static u32 ssPrevFormat[2];
static bool ssPrevValid = false;
static bool ssMemReady = false;
static volatile bool ssActive = false;
static volatile int ssSlotState = 0; // 0 free, 1 ready, 2 sending
static u32 ssSlotFormat[2];
static volatile u32 ssFramesSent = 0;
static volatile u32 ssErrors = 0;
static char ssStatus[96] = "";
static bool ssInfoRequested = false;
static bool ssWeStartedInput = false;
static u64 ssStartMs = 0;
static u64 ssNextGrabMs = 0;
static bool ssComboWasHeld = false;
static u32 ssComboHeldSince = 0;
static u32 ssRelayIp = 0; // network byte order, 0 = unresolved
static int ssConsecFails = 0;

// DSP final-mix audio (same source as screen recording):
// 160 stereo samples per 4.889 ms tick at 32728 Hz in shared
// memory. A low-priority thread copies new frames into a ring;
// each frame POST appends the PCM collected since the last one.
#define SS_AUDIO_RING 65536
#define SS_DSP_REGION0 0x1FF50000
#define SS_DSP_REGION1 0x1FF70000
#define SS_DSP_FINAL_MIX_OFF 0xA80
#define SS_DSP_COUNTER_OFF 0x7FFE
static s16 *ssAudioRing;
static volatile u32 ssAudioWrite = 0;
static u32 ssAudioRead = 0;
static u16 ssDspCounter[2];
static MyThread ssAudioThread;
static u8 CTR_ALIGN(0x1000) ssAudioThreadStack[0x2000];

static u16 ssDspCounterRead(int region)
{
    u32 pa = (region ? SS_DSP_REGION1 : SS_DSP_REGION0) + SS_DSP_COUNTER_OFF;
    return *(vu16 *)PA_PTR(pa);
}

static void ssAudioThreadMain(void)
{
    while (!preTerminationRequested)
    {
        if (!ssActive || !ssAudioRing)
        {
            svcSleepThread(100 * 1000 * 1000LL);
            continue;
        }
        for (int region = 0; region < 2; region++)
        {
            u16 counter = ssDspCounterRead(region);
            if (counter == ssDspCounter[region])
                continue;
            ssDspCounter[region] = counter;
            u32 pa = (region ? SS_DSP_REGION1 : SS_DSP_REGION0) + SS_DSP_FINAL_MIX_OFF;
            const s16 *src = (const s16 *)PA_PTR(pa);
            u32 writePos = ssAudioWrite % SS_AUDIO_RING;
            u32 first = SS_AUDIO_RING - writePos;
            if (first > 160)
                first = 160;
            memcpy(ssAudioRing + writePos * 2, src, first * 4);
            if (first < 160)
                memcpy(ssAudioRing, src + first * 2, (160 - first) * 4);
            ssAudioWrite += 160;
        }
        svcSleepThread(3 * 1000 * 1000LL);
    }
}

static MyThread ssThread;
static u8 CTR_ALIGN(0x1000) ssThreadStack[0x8000];
static bool ssThreadStarted = false;
static Handle ssWakeEvent = 0;

static u64 ssNowMs(void)
{
    return svcGetSystemTick() / (SYSCLOCK_ARM11 / 1000);
}

bool ScreenShare_IsActive(void) { return ssActive; }

bool ScreenShare_InfoRequested(void)
{
    bool r = ssInfoRequested;
    ssInfoRequested = false;
    return r;
}

// ---------- framebuffer grab (kernel backdoor, like capture) ----------

#define KERNPA2VA(a) ((a) + (GET_VERSION_MINOR(osGetKernelVersion()) < 44 ? 0xD0000000 : 0xC0000000))
static const u8 ssFormatSizes[5] = { 4, 3, 2, 2, 2 };

typedef struct { u8 *raw; u32 format[2]; } SsKernelArgs;

static void ssCopyScreenRaw(u8 *raw, bool top, int width, u32 *formatOut)
{
    u32 format = (top ? GPU_FB_TOP_FMT : GPU_FB_BOTTOM_FMT) & 7;
    u32 stride = top ? GPU_FB_TOP_STRIDE : GPU_FB_BOTTOM_STRIDE;
    u32 pa = Draw_GetCurrentFramebufferAddress(top, true);
    const u8 *base = (const u8 *)KERNPA2VA(pa);
    u32 bpp = ssFormatSizes[format];
    *formatOut = format;
    for (int x = 0; x < width; x++)
        memcpy(raw + x * 240 * 4, base + x * stride, 240 * bpp);
}

static void ssKernelMain(SsKernelArgs *args)
{
    ssCopyScreenRaw(args->raw, true, 400, &args->format[0]);
    ssCopyScreenRaw(args->raw + SS_RAW_TOP, false, 320, &args->format[1]);
}

static void ssConvertPixel(u8 *dst, const u8 *src, u32 format)
{
    switch (format)
    {
        case 0: dst[0] = src[3]; dst[1] = src[2]; dst[2] = src[1]; break;
        case 1: dst[0] = src[2]; dst[1] = src[1]; dst[2] = src[0]; break;
        case 2:
        {
            u16 c = src[0] | (src[1] << 8);
            u32 r = (c >> 11) & 0x1F, g = (c >> 5) & 0x3F, b = c & 0x1F;
            dst[0] = (r << 3) | (r >> 2); dst[1] = (g << 2) | (g >> 4);
            dst[2] = (b << 3) | (b >> 2);
            break;
        }
        case 3:
        {
            u16 c = src[0] | (src[1] << 8);
            u32 r = (c >> 11) & 0x1F, g = (c >> 6) & 0x1F, b = (c >> 1) & 0x1F;
            dst[0] = (r << 3) | (r >> 2); dst[1] = (g << 3) | (g >> 2);
            dst[2] = (b << 3) | (b >> 2);
            break;
        }
        default:
        {
            u16 c = src[0] | (src[1] << 8);
            u32 r = (c >> 12) & 0xF, g = (c >> 8) & 0xF, b = (c >> 4) & 0xF;
            dst[0] = (r << 4) | r; dst[1] = (g << 4) | g; dst[2] = (b << 4) | b;
            break;
        }
    }
}

static void ssConvertRawScreen(u8 *rgb, const u8 *raw, u32 format,
                               int width, int dstX, int dstY)
{
    u32 bpp = ssFormatSizes[format];
    // 16-column tiles (same as recording): row-wise writes keep
    // both raw reads and RGB writes cache-friendly; the old
    // column-at-a-time version wrote with a 1200-byte stride.
    for (int x0 = 0; x0 < width; x0 += 16)
    {
        int tw = width - x0 < 16 ? width - x0 : 16;
        for (int y = 0; y < 240; y++)
        {
            u8 *dst = rgb + ((dstY + y) * SS_WIDTH + dstX + x0) * 3;
            for (int x = 0; x < tw; x++, dst += 3)
                ssConvertPixel(dst,
                    raw + (x0 + x) * 240 * 4 + (239 - y) * bpp, format);
        }
    }
}

static void ssConvertRawFrame(u8 *rgb, const u8 *raw, const u32 format[2])
{
    for (int y = 240; y < SS_HEIGHT; y++)
    {
        memset(rgb + (y * SS_WIDTH) * 3, 0, 40 * 3);
        memset(rgb + (y * SS_WIDTH + 360) * 3, 0, 40 * 3);
    }
    ssConvertRawScreen(rgb, raw, format[0], 400, 0, 0);
    ssConvertRawScreen(rgb, raw + SS_RAW_TOP, format[1], 320, 40, 240);
}

// ---------- DNS (minimal A query; minisoc has no gethostbyname) ----------

// Skip a DNS name (labels and/or a compression pointer). Returns the
// offset just past the name, or n on truncation. The old inline code
// stepped one byte too far after a compression pointer (the usual
// answer form), so type/rdlen were misread and resolution always
// failed -> no frames ever reached the relay.
static int ssSkipDnsName(const u8 *resp, int n, int off)
{
    while (off < n)
    {
        u8 len = resp[off];
        if (len == 0)
            return off + 1;
        if ((len & 0xC0) == 0xC0)
            return off + 2 <= n ? off + 2 : n;
        off += len + 1;
    }
    return n;
}

static u32 ssResolve(const char *host)
{
    static const u32 resolvers[3] = { 0x01010101, 0x08080808, 0x09090909 }; // 1.1.1.1, 8.8.8.8, 9.9.9.9
    u8 query[512];
    int qlen = 0;
    u16 id = (u16)(svcGetSystemTick() & 0xFFFF);
    query[qlen++] = id >> 8; query[qlen++] = id & 0xFF;
    query[qlen++] = 0x01; query[qlen++] = 0x00; // RD
    query[qlen++] = 0; query[qlen++] = 1;       // QDCOUNT
    query[qlen++] = 0; query[qlen++] = 0;
    query[qlen++] = 0; query[qlen++] = 0;
    query[qlen++] = 0; query[qlen++] = 0;
    const char *p = host;
    while (*p)
    {
        const char *dot = strchr(p, '.');
        int len = dot ? (int)(dot - p) : (int)strlen(p);
        query[qlen++] = (u8)len;
        memcpy(query + qlen, p, len); qlen += len;
        p += len + (dot ? 1 : 0);
    }
    query[qlen++] = 0;
    query[qlen++] = 0; query[qlen++] = 1; // A
    query[qlen++] = 0; query[qlen++] = 1; // IN

    for (int r = 0; r < 6; r++)
    {
        int sock = socSocket(AF_INET, SOCK_DGRAM, 0);
        if (sock < 0)
            continue;
        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons(53);
        addr.sin_addr.s_addr = htonl(resolvers[r % 3]);
        u32 result = 0;
        if (socSendto(sock, query, qlen, 0, (struct sockaddr *)&addr, sizeof(addr)) == qlen)
        {
            struct pollfd pfd = { .fd = sock, .events = POLLIN };
            if (socPoll(&pfd, 1, 2000) > 0 && (pfd.revents & POLLIN))
            {
                u8 resp[512];
                int n = socRecvfrom(sock, resp, sizeof(resp), 0, NULL, 0);
                if (n > 12)
                {
                    int qd = (resp[4] << 8) | resp[5];
                    int an = (resp[6] << 8) | resp[7];
                    int off = 12;
                    for (int i = 0; i < qd && off < n; i++)
                    {
                        off = ssSkipDnsName(resp, n, off);
                        off += 4;
                    }
                    for (int i = 0; i < an && off + 10 <= n; i++)
                    {
                        off = ssSkipDnsName(resp, n, off);
                        if (off + 10 > n) break;
                        int type = (resp[off] << 8) | resp[off + 1];
                        int rdlen = (resp[off + 8] << 8) | resp[off + 9];
                        off += 10;
                        if (type == 1 && rdlen == 4 && off + 4 <= n)
                        {
                            memcpy(&result, resp + off, 4);
                            break;
                        }
                        off += rdlen;
                    }
                }
            }
        }
        socClose(sock);
        if (result)
            return result;
    }
    return 0;
}

// ---------- relay HTTP ----------

static bool ssSendAll(int fd, const void *buf, u32 len)
{
    const u8 *p = buf;
    while (len)
    {
        u32 chunk = len > 4096 ? 4096 : len;
        ssize_t n = socSend(fd, p, chunk, 0);
        if (n <= 0)
            return false;
        p += n; len -= n;
    }
    return true;
}

static int ssJsonInt(const char *json, const char *key, int fallback)
{
    const char *p = strstr(json, key);
    if (!p)
        return fallback;
    p = strchr(p, ':');
    if (!p)
        return fallback;
    p++;
    while (*p == ' ') p++;
    int sign = 1, val = 0;
    if (*p == '-') { sign = -1; p++; }
    if (*p < '0' || *p > '9')
        return fallback;
    while (*p >= '0' && *p <= '9')
        val = val * 10 + (*p++ - '0');
    return sign * val;
}

// POST one JPEG; on success apply input from the JSON response.
static bool ssPostFrame(const u8 *jpg, u32 jpgSize)
{
    if (!ssRelayIp)
        ssRelayIp = ssResolve(SS_HOST);
    if (!ssRelayIp)
    {
        strcpy(ssStatus, "中継の名前解決に失敗(Wi-Fi/DNS確認)");
        return false;
    }
    int sock = socSocket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0)
        return false;
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(80);
    addr.sin_addr.s_addr = ssRelayIp;
    bool ok = false;
    if (socConnect(sock, (struct sockaddr *)&addr, sizeof(addr)) == 0)
    {
        // Drain audio collected since the last frame (cap ~0.5 s;
        // older audio is dropped rather than building up delay).
        u32 avail = ssAudioWrite - ssAudioRead;
        if (avail > 8192)
        {
            ssAudioRead += avail - 8192;
            avail = 8192;
        }
        u32 audioBytes = avail * 4;
        char hdr[320];
        int hlen = sprintf(hdr,
            "POST /api/frame HTTP/1.1\r\nHost: %s\r\n"
            "Content-Type: image/jpeg\r\nContent-Length: %lu\r\n"
            "X-Audio-Bytes: %lu\r\nX-Audio-Rate: 32728\r\n"
            "Connection: close\r\n\r\n", SS_HOST,
            (unsigned long)(jpgSize + audioBytes),
            (unsigned long)audioBytes);
        bool sent = ssSendAll(sock, hdr, hlen) && ssSendAll(sock, jpg, jpgSize);
        u32 done = 0;
        while (sent && done < avail)
        {
            u32 readPos = ssAudioRead % SS_AUDIO_RING;
            u32 chunk = SS_AUDIO_RING - readPos;
            if (chunk > avail - done)
                chunk = avail - done;
            sent = ssSendAll(sock, ssAudioRing + readPos * 2, chunk * 4);
            ssAudioRead += chunk;
            done += chunk;
        }
        if (sent)
        {
            char resp[1024];
            int total = 0;
            while (total < (int)sizeof(resp) - 1)
            {
                struct pollfd pfd = { .fd = sock, .events = POLLIN };
                if (socPoll(&pfd, 1, 1500) <= 0)
                    break;
                ssize_t n = socRecv(sock, resp + total, sizeof(resp) - 1 - total, 0);
                if (n <= 0)
                    break;
                total += n;
                resp[total] = 0;
                if (strstr(resp, "\r\n\r\n") && strchr(resp, '}'))
                    break;
            }
            resp[total] = 0;
            const char *body = strstr(resp, "\r\n\r\n");
            if (body && strstr(resp, " 200"))
            {
                int b = ssJsonInt(body, "\"b\"", 0);
                int cx = ssJsonInt(body, "\"cx\"", 0);
                int cy = ssJsonInt(body, "\"cy\"", 0);
                int tx = ssJsonInt(body, "\"tx\"", -1);
                int ty = ssJsonInt(body, "\"ty\"", -1);
                InputRedirection_SetRemote((u32)b, cx, cy, tx, ty);
                ok = true;
            }
        }
    }
    socClose(sock);
    if (!ok && ++ssConsecFails >= 5)
    {
        ssRelayIp = 0; // re-resolve after repeated failures
        ssConsecFails = 0;
    }
    if (ok)
        ssConsecFails = 0;
    return ok;
}

static void ssThreadMain(void)
{
    while (!preTerminationRequested)
    {
        if (!ssActive)
        {
            svcSleepThread(100 * 1000 * 1000LL);
            continue;
        }
        svcWaitSynchronization(ssWakeEvent, 500 * 1000 * 1000LL);
        svcClearEvent(ssWakeEvent);
        if (!ssActive || ssSlotState != 1)
            continue;
        ssSlotState = 2;
        u32 jpgSize;
        if (ssPrevValid && ssPrevJpgSize &&
            ssSlotFormat[0] == ssPrevFormat[0] &&
            ssSlotFormat[1] == ssPrevFormat[1] &&
            memcmp(ssRaw, ssPrevRaw, SS_RAW_SIZE) == 0)
        {
            // Unchanged screen: reuse the previous JPEG (still POST
            // it so browser input keeps flowing) and skip the
            // convert+encode entirely.
            memcpy(ssJpg, ssPrevJpg, ssPrevJpgSize);
            jpgSize = ssPrevJpgSize;
        }
        else
        {
            ssConvertRawFrame(ssRgb, ssRaw, ssSlotFormat);
            jpgSize = CaptureJpeg_Encode(ssRgb, SS_WIDTH, SS_HEIGHT,
                                         SS_QUALITY, ssJpg, SS_JPG_CAP);
            if (jpgSize)
            {
                memcpy(ssPrevJpg, ssJpg, jpgSize);
                ssPrevJpgSize = jpgSize;
                memcpy(ssPrevRaw, ssRaw, SS_RAW_SIZE);
                ssPrevFormat[0] = ssSlotFormat[0];
                ssPrevFormat[1] = ssSlotFormat[1];
                ssPrevValid = true;
            }
            // Yield a slice to the foreground title after encoding.
            svcSleepThread(2 * 1000 * 1000LL);
        }
        ssSlotState = 0;
        if (jpgSize && ssActive)
        {
            if (ssPostFrame(ssJpg, jpgSize))
            {
                ssFramesSent++;
                strcpy(ssStatus, "共有中");
            }
            else
            {
                ssErrors++;
                if (strncmp(ssStatus, "中継の名前解決", 21) != 0)
                    strcpy(ssStatus, "中継に接続できません(Wi-Fi確認)");
                svcSleepThread(1000 * 1000 * 1000LL);
            }
        }
    }
}

// ---------- start / stop ----------

static bool ssAllocMem(void)
{
    if (ssMemReady)
        return true;
    u32 tmp;
    Result res = svcControlMemoryEx(&tmp, SS_MEM_ADDR, 0, SS_MEM_SIZE,
                                    MEMOP_ALLOC | MEMOP_REGION_SYSTEM,
                                    MEMPERM_READWRITE, true);
    if (R_FAILED(res))
        return false;
    ssRaw = (u8 *)SS_MEM_ADDR;
    ssPrevRaw = ssRaw + SS_RAW_SIZE;
    ssRgb = ssPrevRaw + SS_RAW_SIZE;
    ssJpg = ssRgb + SS_RGB_SIZE;
    ssPrevJpg = ssJpg + SS_JPG_CAP;
    ssAudioRing = (s16 *)(ssPrevJpg + SS_JPG_CAP);
    ssMemReady = true;
    return true;
}

static bool ssStartInput(void)
{
    if (inputRedirectionEnabled)
    {
        ssWeStartedInput = false;
        return true;
    }
    s64 dummy;
    bool isN3DS = svcGetSystemInfo(&dummy, 0x10001, 0) == 0;
    bool reg;
    if (R_FAILED(srvIsServiceRegistered(&reg, "soc:U")) || !reg)
        return false;
    if (isN3DS && (R_FAILED(srvIsServiceRegistered(&reg, "ir:rst")) || !reg))
        return false;
    Result res = InputRedirection_DoOrUndoPatches();
    if (R_FAILED(res))
        return false;
    res = svcCreateEvent(&inputRedirectionThreadStartedEvent, RESET_STICKY);
    if (R_SUCCEEDED(res))
    {
        inputRedirectionCreateThread();
        res = svcWaitSynchronization(inputRedirectionThreadStartedEvent,
                                     10 * 1000 * 1000 * 1000LL);
        if (res == 0)
            res = (Result)inputRedirectionStartResult;
        inputRedirectionStartResult = 0;
    }
    if (res != 0)
    {
        svcCloseHandle(inputRedirectionThreadStartedEvent);
        InputRedirection_DoOrUndoPatches();
        inputRedirectionEnabled = false;
        return false;
    }
    ssWeStartedInput = true;
    return true;
}

static void ssStop(void)
{
    ssActive = false;
    InputRedirection_ClearRemote();
    if (ssWeStartedInput)
    {
        InputRedirection_Disable(5 * 1000 * 1000 * 1000LL);
        ssWeStartedInput = false;
    }
    strcpy(ssStatus, "停止中");
}

static bool ssStart(void)
{
    if (!Wifi__IsConnected())
    {
        strcpy(ssStatus, "Wi-Fiに接続してください");
        return false;
    }
    if (!ssAllocMem())
    {
        strcpy(ssStatus, "メモリを確保できませんでした");
        return false;
    }
    if (R_FAILED(miniSocInit()))
    {
        strcpy(ssStatus, "通信を開始できませんでした");
        return false;
    }
    if (!ssStartInput())
    {
        strcpy(ssStatus, "入力リダイレクトを開始できませんでした");
        return false;
    }
    ssFramesSent = 0;
    ssErrors = 0;
    ssSlotState = 0;
    ssPrevValid = false;
    ssPrevJpgSize = 0;
    ssAudioWrite = 0;
    ssAudioRead = 0;
    ssDspCounter[0] = ssDspCounterRead(0);
    ssDspCounter[1] = ssDspCounterRead(1);
    ssStartMs = ssNowMs();
    ssNextGrabMs = 0;
    strcpy(ssStatus, "接続中…");
    ssActive = true;
    return true;
}

void ScreenShare_Init(void)
{
    if (R_FAILED(svcCreateEvent(&ssWakeEvent, RESET_STICKY)))
        return;
    if (R_SUCCEEDED(MyThread_Create(&ssThread, ssThreadMain, ssThreadStack,
                                    sizeof(ssThreadStack), 0x3C, CORE_SYSTEM)))
        ssThreadStarted = true;
    MyThread_Create(&ssAudioThread, ssAudioThreadMain, ssAudioThreadStack,
                    sizeof(ssAudioThreadStack), 0x3E, CORE_SYSTEM);
}

static void ssGrabIfDue(u64 now);

void ScreenShare_Poll(u32 keysHeld)
{
    if (!ssThreadStarted)
        return;
    bool comboHeld = (keysHeld & SS_COMBO) == SS_COMBO;
    u64 now = ssNowMs();
    if (comboHeld && !ssComboWasHeld && now - ssComboHeldSince > 500)
    {
        ssComboHeldSince = (u32)now;
        if (ssActive)
            ssStop();
        else if (ssStart())
            ssInfoRequested = true;
        else
            ssInfoRequested = true; // show the failure reason too
    }
    ssComboWasHeld = comboHeld;

    if (!ssActive)
        return;
    if (now - ssStartMs > SS_MAX_MS)
    {
        ssStop();
        strcpy(ssStatus, "30分経過で自動停止しました");
        return;
    }
    ssGrabIfDue(now);
}

// Grab one frame if due. Also called from the info screen loop:
// while the info screen is open the menu thread is blocked inside
// ScreenShare_ShowInfo, so without this no frames were grabbed at
// all until the user closed it with B (web page stayed blank).
static void ssGrabIfDue(u64 now)
{
    if (!ssActive || now < ssNextGrabMs || ssSlotState != 0)
        return;
    ssNextGrabMs = now + SS_INTERVAL_MS;
    SsKernelArgs args;
    args.raw = ssRaw;
    svcCustomBackdoor(ssKernelMain, &args);
    ssSlotFormat[0] = args.format[0];
    ssSlotFormat[1] = args.format[1];
    ssSlotState = 1;
    svcSignalEvent(ssWakeEvent);
}

// ---------- info screen ----------

static void ssDrawQr(const char *url)
{
    static u8 qr[qrcodegen_BUFFER_LEN_MAX];
    static u8 tmp[qrcodegen_BUFFER_LEN_MAX];
    if (!qrcodegen_encodeText(url, tmp, qr, qrcodegen_Ecc_MEDIUM,
            qrcodegen_VERSION_MIN, qrcodegen_VERSION_MAX, qrcodegen_Mask_AUTO, true))
        return;
    int size = qrcodegen_getSize(qr);
    int scale = 200 / (size + 8);
    if (scale < 2) scale = 2;
    int dim = (size + 8) * scale;
    int ox = 320 - dim - 4, oy = (240 - dim) / 2;
    u16 *fb = (u16 *)FB_BOTTOM_VRAM_ADDR;
    for (int y = 0; y < dim; y++)
        for (int x = 0; x < dim; x++)
        {
            int mx = x / scale - 4, my = y / scale - 4;
            bool black = mx >= 0 && my >= 0 && mx < size && my < size
                && qrcodegen_getModule(qr, mx, my);
            fb[(ox + x) * SCREEN_BOT_HEIGHT + (SCREEN_BOT_HEIGHT - 1 - (oy + y))] =
                black ? COLOR_BLACK : COLOR_WHITE;
        }
}

void ScreenShare_ShowInfo(void)
{
    // The start combo is L+X+down, so X may still be held on entry;
    // only treat X as "stop" after it has been released once.
    bool xReleased = false;
    while (!menuShouldExit)
    {
        Draw_Lock();
        Draw_ClearFramebuffer();
        u32 y = Draw_DrawString(10, 10, COLOR_TITLE, "画面共有(WEB操作)");
        y = Draw_DrawFormattedString(10, y + SPACING_Y * 2, COLOR_WHITE,
            "ブラウザで開いてください:\n%s", SS_URL);
        y = Draw_DrawString(10, y + SPACING_Y * 2, COLOR_WHITE,
            "パスワードはありません。\nJoy-Con・キーボード・\nタッチで操作できます。");
        y = Draw_DrawFormattedString(10, y + SPACING_Y * 2, COLOR_WHITE,
            "状態: %s\n送信フレーム: %lu 失敗: %lu", ssStatus,
            (unsigned long)ssFramesSent, (unsigned long)ssErrors);
        Draw_DrawString(10, 220, COLOR_WHITE, "B: 閉じる(共有は続く)  X: 停止\n開始/停止: L+X+十字キー下");
        ssDrawQr(SS_URL);
        Draw_FlushFramebuffer();
        Draw_Unlock();
        u32 pressed = waitInputWithTimeout(50);
        ssGrabIfDue(ssNowMs());
        if (!(hidKeysHeld() & KEY_X))
            xReleased = true;
        if (pressed & KEY_B)
            break;
        if (xReleased && (pressed & KEY_X))
        {
            if (ssActive)
                ssStop();
            break;
        }
    }
}

void ScreenShare_MenuToggle(void)
{
    if (!ssActive)
        ssStart();
    ScreenShare_ShowInfo();
}
