/* Luma+ recording -> phone transfer over LAN HTTP with QR code.
   GPL-3.0-or-later, same as the rest of Luma+.
   QR generation: Nayuki qrcodegen (MIT), see qrcodegen.c. */
#include <3ds.h>
#include <string.h>
#include <stdio.h>
#include <arpa/inet.h>
#include "menus/video_share.h"
#include "capture.h"
#include "draw.h"
#include "fmt.h"
#include "ifile.h"
#include "menu.h"
#include "minisoc.h"
#include "qrcodegen.h"
#include "sock_util.h"

static char latestName[64];
static u64 latestSize;
static u64 sentBytes;
static char statusLine[96];

static bool findLatestVideo(void)
{
    FS_Archive archive;
    Handle dir = 0;
    latestName[0] = 0;
    latestSize = 0;
    if (R_FAILED(FSUSER_OpenArchive(&archive, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""))))
        return false;
    Result res = FSUSER_OpenDirectory(&dir, archive, fsMakePath(PATH_ASCII, "/video"));
    if (R_SUCCEEDED(res))
    {
        for (;;)
        {
            FS_DirectoryEntry entry;
            u32 read = 0;
            memset(&entry, 0, sizeof(entry));
            if (R_FAILED(FSDIR_Read(dir, &read, 1, &entry)) || read == 0)
                break;
            if ((entry.attributes & FS_ATTRIBUTE_DIRECTORY) || entry.fileSize == 0)
                continue;
            char name[64];
            u32 i;
            for (i = 0; i < 63 && entry.name[i]; i++)
                name[i] = entry.name[i] < 0x80 ? (char)entry.name[i] : '?';
            name[i] = 0;
            u32 len = strlen(name);
            if (len < 9 || strncmp(name, "rec_", 4) != 0 || (strcmp(name + len - 4, ".mp4") != 0 && strcmp(name + len - 4, ".mov") != 0 && strcmp(name + len - 4, ".avi") != 0))
                continue;
            if (strcmp(name, latestName) > 0)
            {
                strcpy(latestName, name);
                latestSize = entry.fileSize;
            }
        }
        FSDIR_Close(dir);
    }
    FSUSER_CloseArchive(archive);
    return latestName[0] != 0;
}

static void drawQr(const char *url)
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

static void drawScreen(const char *url)
{
    Draw_Lock();
    Draw_ClearFramebuffer();
    u32 y = Draw_DrawString(10, 10, COLOR_TITLE, "録画をスマホへ送る");
    y = Draw_DrawFormattedString(10, y + SPACING_Y * 2, COLOR_WHITE,
        "ファイル: %s\n容量: %lu KB", latestName, (unsigned long)(latestSize / 1024));
    y = Draw_DrawString(10, y + SPACING_Y * 2, COLOR_WHITE,
        "スマホを同じWi-Fiに\n入れて、QRコードを\n読み取ってください。");
    y = Draw_DrawFormattedString(10, y + SPACING_Y * 2, COLOR_WHITE, "%s", url);
    Draw_DrawFormattedString(10, y + SPACING_Y * 2, COLOR_WHITE, "%s", statusLine);
    Draw_DrawString(10, 220, COLOR_WHITE, "Bボタンで終了");
    if (url[0])
        drawQr(url);
    Draw_FlushFramebuffer();
    Draw_Unlock();
}

static bool sendAll(int fd, const void *buf, u32 len)
{
    const u8 *p = buf;
    while (len)
    {
        u32 chunk = len > 4096 ? 4096 : len;
        ssize_t n = socSend(fd, p, chunk, 0);
        if (n <= 0)
            return false;
        p += n;
        len -= n;
    }
    return true;
}

static void serveClient(int fd, const char *token, const char *url)
{
    char req[1024];
    int total = 0;
    while (total < (int)sizeof(req) - 1)
    {
        struct pollfd pfd = { .fd = fd, .events = POLLIN };
        if (socPoll(&pfd, 1, 3000) <= 0)
            return;
        ssize_t n = socRecv(fd, req + total, sizeof(req) - 1 - total, 0);
        if (n <= 0)
            return;
        total += n;
        req[total] = 0;
        if (strstr(req, "\r\n\r\n"))
            break;
    }
    bool headOnly = strncmp(req, "HEAD ", 5) == 0;
    char path[256] = {0};
    const char *sp = strchr(req, ' ');
    if (sp)
    {
        const char *end = strchr(sp + 1, ' ');
        if (end && end - sp - 1 < (int)sizeof(path))
        {
            memcpy(path, sp + 1, end - sp - 1);
            path[end - sp - 1] = 0;
        }
    }
    if (!strstr(path, token))
    {
        const char *r = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        sendAll(fd, r, strlen(r));
        return;
    }
    const char *ext = latestName + strlen(latestName) - 4;
    bool isMp4 = strcmp(ext, ".mp4") == 0 || strcmp(ext, ".mov") == 0;
    if (strncmp(path, "/video.", 7) != 0)
    {
        char body[1024];
        int blen = sprintf(body,
            "<!doctype html><html lang=\"ja\"><head><meta charset=\"utf-8\">"
            "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
            "<title>録画を保存</title></head><body style=\"font-family:sans-serif;text-align:center\">"
            "<h1>録画をスマホへ送る</h1><p>%s<br>%lu KB</p>"
            "<p><a href=\"/video%s?t=%s\" download=\"%s\" "
            "style=\"font-size:24px\">動画を保存する</a></p>"
            "<p>mp4形式です。そのまま保存して再生できます。</p>"
            "</body></html>",
            latestName, (unsigned long)(latestSize / 1024), ext, token, latestName);
        char hdr[256];
        int hlen = sprintf(hdr,
            "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\n"
            "Content-Length: %d\r\nConnection: close\r\n\r\n", blen);
        sendAll(fd, hdr, hlen);
        if (!headOnly)
            sendAll(fd, body, blen);
        strcpy(statusLine, "スマホが接続しました。保存を押してください");
        drawScreen(url);
        return;
    }
    char fpath[96];
    sprintf(fpath, "/video/%s", latestName);
    IFile file;
    if (R_FAILED(IFile_Open(&file, ARCHIVE_SDMC, fsMakePath(PATH_EMPTY, ""),
            fsMakePath(PATH_ASCII, fpath), FS_OPEN_READ)))
    {
        const char *r = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
        sendAll(fd, r, strlen(r));
        return;
    }
    u64 size = latestSize;
    IFile_GetSize(&file, &size);
    // Safari/iOS often asks for a byte range first; honour it
    // instead of always sending the whole file from 0.
    u64 rangeStart = 0;
    const char *rangeHdr = strstr(req, "Range: bytes=");
    if (!rangeHdr)
        rangeHdr = strstr(req, "range: bytes=");
    if (rangeHdr)
    {
        const char *n = rangeHdr + 13;
        while (*n >= '0' && *n <= '9')
            rangeStart = rangeStart * 10 + (*n++ - '0');
        if (rangeStart >= size)
            rangeStart = 0;
    }
    file.pos = rangeStart;
    u64 sendSize = size - rangeStart;
    char hdr[384];
    int hlen;
    if (rangeStart)
        hlen = sprintf(hdr,
            "HTTP/1.1 206 Partial Content\r\nContent-Type: %s\r\n"
            "Content-Length: %llu\r\nContent-Range: bytes %llu-%llu/%llu\r\n"
            "Accept-Ranges: bytes\r\n"
            "Content-Disposition: attachment; filename=\"%s\"\r\n"
            "Connection: close\r\n\r\n",
            isMp4 ? "video/mp4" : "video/x-msvideo",
            (unsigned long long)sendSize,
            (unsigned long long)rangeStart,
            (unsigned long long)(size - 1),
            (unsigned long long)size, latestName);
    else
        hlen = sprintf(hdr,
            "HTTP/1.1 200 OK\r\nContent-Type: %s\r\n"
            "Content-Length: %llu\r\nAccept-Ranges: bytes\r\n"
            "Content-Disposition: attachment; filename=\"%s\"\r\n"
            "Connection: close\r\n\r\n",
            isMp4 ? "video/mp4" : "video/x-msvideo",
            (unsigned long long)size, latestName);
    if (!sendAll(fd, hdr, hlen) || headOnly)
    {
        IFile_Close(&file);
        return;
    }
    static u8 buf[16384];
    sentBytes = 0;
    u32 lastPct = 999;
    while (sentBytes < sendSize)
    {
        u64 got = 0;
        u32 want = sendSize - sentBytes > sizeof(buf) ? sizeof(buf) : (u32)(sendSize - sentBytes);
        if (R_FAILED(IFile_Read(&file, &got, buf, want)) || got == 0)
            break;
        if (!sendAll(fd, buf, got))
            break;
        sentBytes += got;
        u32 pct = sendSize ? (u32)(sentBytes * 100 / sendSize) : 100;
        if (pct != lastPct)
        {
            lastPct = pct;
            sprintf(statusLine, "転送中 %lu%% (%lu/%lu KB)",
                (unsigned long)pct, (unsigned long)(sentBytes / 1024),
                (unsigned long)(sendSize / 1024));
            drawScreen(url);
        }
    }
    IFile_Close(&file);
    strcpy(statusLine, sentBytes >= sendSize ? "転送が終わりました" : "転送が切れました");
    drawScreen(url);
}

void MiscellaneousMenu_ShareLatestVideo(void)
{
    strcpy(statusLine, "");
    if (Capture_IsRecording())
    {
        strcpy(statusLine, "録画を止めてから使ってください");
        latestName[0] = 0;
        latestSize = 0;
        drawScreen("");
        while (!(waitInput() & KEY_B) && !menuShouldExit)
            ;
        return;
    }
    if (!findLatestVideo())
    {
        strcpy(statusLine, "録画ファイルが見つかりません");
        drawScreen("");
        while (!(waitInput() & KEY_B) && !menuShouldExit)
            ;
        return;
    }
    if (R_FAILED(miniSocInit()))
    {
        strcpy(statusLine, "通信を開始できませんでした");
        drawScreen("");
        while (!(waitInput() & KEY_B) && !menuShouldExit)
            ;
        return;
    }
    long host = socGethostid();
    if (host == 0 || host == -1)
    {
        strcpy(statusLine, "Wi-Fiに接続してください");
        drawScreen("");
        while (!(waitInput() & KEY_B) && !menuShouldExit)
            ;
        return;
    }
    u8 *ip = (u8 *)&host;
    char token[16];
    sprintf(token, "%08lx", (unsigned long)(svcGetSystemTick() & 0xFFFFFFFF));
    int server = -1;
    u16 port = 0;
    const u16 ports[] = { 8080, 8000, 8888, 5000, 18080 };
    for (u32 i = 0; i < 5 && server < 0; i++)
    {
        int fd = socSocket(AF_INET, SOCK_STREAM, 0);
        if (fd < 0)
            continue;
        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons(ports[i]);
        addr.sin_addr.s_addr = (u32)host;
        int one = 1;
        socSetsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
        if (socBind(fd, (struct sockaddr *)&addr, sizeof(addr)) == 0
            && socListen(fd, 2) == 0)
        {
            server = fd;
            port = ports[i];
        }
        else
            socClose(fd);
    }
    if (server < 0)
    {
        strcpy(statusLine, "配信を開始できませんでした");
        drawScreen("");
        while (!(waitInput() & KEY_B) && !menuShouldExit)
            ;
        return;
    }
    char url[96];
    sprintf(url, "http://%u.%u.%u.%u:%u/?t=%s", ip[0], ip[1], ip[2], ip[3], port, token);
    strcpy(statusLine, "接続を待っています");
    drawScreen(url);
    while (!menuShouldExit)
    {
        if (waitInputWithTimeout(10) & KEY_B)
            break;
        struct pollfd pfd = { .fd = server, .events = POLLIN };
        if (socPoll(&pfd, 1, 100) > 0 && (pfd.revents & POLLIN))
        {
            struct sockaddr_in caddr;
            socklen_t clen = sizeof(caddr);
            int client = socAccept(server, (struct sockaddr *)&caddr, &clen);
            if (client >= 0)
            {
                serveClient(client, token, url);
                socClose(client);
            }
        }
    }
    socClose(server);
}
