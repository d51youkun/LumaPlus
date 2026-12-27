// 更新ブロックDNS (DnsBlock) for Luma+
// ac:i サービスでWiFi設定3スロット全部のDNSを90DNSに書き換え、
// ソフト更新のおしらせを止める。nim遮断と違い本体が固まらない。
// A: 90DNSに変更 / Y: 自動取得に戻す / X: ブロック確認 / START: 終了
//
// ライセンス: GPL-3.0-or-later (Luma+本体と同一)

#include <3ds.h>
#include <citro2d.h>

#include <arpa/inet.h>
#include <malloc.h>
#include <netdb.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>

#define APP_VERSION "1.0.4"

// 90DNS (任天堂サーバーをブロックする公開DNS)
static const u8 DNS_PRIMARY[4]   = {163, 172, 141, 219};
static const u8 DNS_SECONDARY[4] = {207, 246, 121, 77};

// ac:i コマンド (3dbrew AC Services)
#define ACI_LOAD        0x04010040
#define ACI_UPDATE      0x04020040
#define ACI_FLUSH       0x04040000
#define ACI_GET_AUTODNS 0x04490000
#define ACI_SET_AUTODNS 0x044A0040
#define ACI_GET_PRIMARY 0x04510000
#define ACI_SET_PRIMARY 0x04520002
#define ACI_GET_SECOND  0x04530000
#define ACI_SET_SECOND  0x04540002

static Handle aciHandle = 0;
static bool aciOk = false;
static bool socOk = false;
static char statusLine[256] = "";
static bool statusIsError = false;

// スロット情報
typedef struct {
    bool valid;
    char ssid[33];
    u32 autoDns;
    u8 primary[4];
    u8 secondary[4];
} SlotInfo;
static SlotInfo slots[3];

static C3D_RenderTarget *top, *bottom;
static C2D_Font font;
static C2D_TextBuf textBuf;
static u32 frameCount = 0;

#define COL_BG     C2D_Color32(0x14, 0x1B, 0x2E, 0xFF)
#define COL_BG2    C2D_Color32(0x0E, 0x13, 0x20, 0xFF)
#define COL_HEAD   C2D_Color32(0x1D, 0x2A, 0x47, 0xFF)
#define COL_ACCENT C2D_Color32(0x7F, 0xC8, 0xFF, 0xFF)
#define COL_TEXT   C2D_Color32(0xFF, 0xFF, 0xFF, 0xFF)
#define COL_GRAY   C2D_Color32(0xAA, 0xBB, 0xCC, 0xFF)
#define COL_YELLOW C2D_Color32(0xFF, 0xE0, 0x8A, 0xFF)
#define COL_GREEN  C2D_Color32(0x8A, 0xE8, 0x9A, 0xFF)
#define COL_RED    C2D_Color32(0xFF, 0x8A, 0x8A, 0xFF)

static void draw_text(float x, float y, float scale, u32 color, const char *str) {
    if (!str || !str[0]) return;
    C2D_Text text;
    C2D_TextFontParse(&text, font, textBuf, str);
    C2D_TextOptimize(&text);
    C2D_DrawText(&text, C2D_WithColor, x, y, 0.5f, scale, scale, color);
}

static float text_width(float scale, const char *str) {
    C2D_Text text;
    C2D_TextFontParse(&text, font, textBuf, str);
    float w = 0, h = 0;
    C2D_TextGetDimensions(&text, scale, scale, &w, &h);
    return w;
}

static void set_status(bool isError, const char *fmt, ...) {
    va_list ap; va_start(ap, fmt);
    vsnprintf(statusLine, sizeof(statusLine), fmt, ap);
    va_end(ap);
    statusIsError = isError;
}

// ---- ac:i IPC ----
static Result aci_cmd_u32(u32 header, u32 arg, u32 *out) {
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = header;
    cmd[1] = arg;
    Result rc = svcSendSyncRequest(aciHandle);
    if (R_SUCCEEDED(rc)) rc = (Result)cmd[1];
    if (out) *out = cmd[2];
    return rc;
}

// ac:iのgetterは返信を静的バッファで返す(SSID取得と同じ方式)。
// 静的バッファを用意しないとac側がsvcBreakしてカーネルパニックになる(v1.0.0実機)。
static Result aci_get_u32(u32 header, u32 *out) {
    u32 *cmd = getThreadCommandBuffer();
    u32 *staticBufs = getThreadStaticBuffers();
    static u32 recvBuf __attribute__((aligned(4)));
    u32 savedDesc = staticBufs[0];
    u32 savedPtr = staticBufs[1];
    recvBuf = 0;
    staticBufs[0] = IPC_Desc_StaticBuffer(sizeof(recvBuf), 0);
    staticBufs[1] = (u32)&recvBuf;
    cmd[0] = header;
    Result rc = svcSendSyncRequest(aciHandle);
    staticBufs[0] = savedDesc;
    staticBufs[1] = savedPtr;
    if (R_SUCCEEDED(rc)) rc = (Result)cmd[1];
    // スカラー値は通常パラメータ(cmd[2])、IPは静的バッファで返る。
    // どちらで返っても拾えるよう両方見る(静的バッファ記述子そのものは除く)。
    if (out) *out = recvBuf ? recvBuf
                  : (cmd[2] != IPC_Desc_StaticBuffer(sizeof(recvBuf), 0) ? cmd[2] : 0);
    return rc;
}

// IPアドレス取得: 返信の通常パラメータにu32で入る想定
static Result aci_get_ip(u32 header, u8 ip[4]) {
    u32 v = 0;
    Result rc = aci_get_u32(header, &v);
    if (R_SUCCEEDED(rc)) memcpy(ip, &v, 4);
    return rc;
}

// IPアドレス設定。0xD9001830 (InvalidBufferDescriptor) が
// 静的バッファ記述子(v1.0.2)でもマップドバッファR(v1.0.3)でも出たため、
// 記述子の形式を順に試し、getterで読み戻して一致した形式だけ成功とする。
static char lastSetForm[32] = "";
static Result aci_set_ip_form(u32 header, const u8 ip[4], int form) {
    static u8 buf[64] __attribute__((aligned(64)));
    memset(buf, 0, sizeof(buf));
    memcpy(buf, ip, 4);
    u32 *cmd = getThreadCommandBuffer();
    cmd[0] = header;
    switch (form) {
    case 0: cmd[1] = IPC_Desc_StaticBuffer(4, 0); break;
    case 1: cmd[1] = IPC_Desc_Buffer(4, IPC_BUFFER_RW); break;
    case 2: cmd[1] = IPC_Desc_StaticBuffer(32, 0); break;
    case 3: cmd[1] = IPC_Desc_Buffer(32, IPC_BUFFER_RW); break;
    default: cmd[1] = IPC_Desc_Buffer(4, IPC_BUFFER_R); break;
    }
    cmd[2] = (u32)buf;
    Result rc = svcSendSyncRequest(aciHandle);
    if (R_SUCCEEDED(rc)) rc = (Result)cmd[1];
    return rc;
}
static const char *const SET_FORM_NAMES[] = {
    "静的4", "マップRW4", "静的32", "マップRW32", "マップR4",
};
static Result aci_set_ip(u32 header, u32 getHeader, const u8 ip[4]) {
    Result lastRc = 0;
    for (int form = 0; form < 5; form++) {
        Result rc = aci_set_ip_form(header, ip, form);
        if (R_FAILED(rc)) { lastRc = rc; continue; }
        u8 back[4] = {0};
        if (R_SUCCEEDED(aci_get_ip(getHeader, back)) &&
            memcmp(back, ip, 4) == 0) {
            snprintf(lastSetForm, sizeof(lastSetForm), "%s", SET_FORM_NAMES[form]);
            return 0;
        }
        lastRc = rc;
    }
    return lastRc ? lastRc : (Result)0xD9001830;
}

static void refresh_slots(void) {
    memset(slots, 0, sizeof(slots));
    if (!aciOk) return;
    for (int i = 0; i < 3; i++) {
        if (R_FAILED(aci_cmd_u32(ACI_LOAD, i, NULL))) continue;
        char ssid[32] = {0};
        if (R_FAILED(ACI_GetNetworkWirelessEssidSecuritySsid(ssid))) continue;
        if (!ssid[0]) continue;
        slots[i].valid = true;
        memcpy(slots[i].ssid, ssid, 32);
        slots[i].ssid[32] = '\0';
        aci_get_u32(ACI_GET_AUTODNS, &slots[i].autoDns);
        aci_get_ip(ACI_GET_PRIMARY, slots[i].primary);
        aci_get_ip(ACI_GET_SECOND, slots[i].secondary);
    }
}

// 書き換え前バックアップ: sdmc:/DnsBlock/backup.txt (既存があれば上書きしない)
#define BACKUP_PATH "sdmc:/DnsBlock/backup.txt"
static bool backup_exists(void) {
    FILE *f = fopen(BACKUP_PATH, "r");
    if (f) { fclose(f); return true; }
    return false;
}
static void save_backup(void) {
    if (backup_exists()) return;
    mkdir("sdmc:/DnsBlock", 0777);
    FILE *f = fopen(BACKUP_PATH, "w");
    if (!f) return;
    for (int i = 0; i < 3; i++) {
        if (!slots[i].valid) continue;
        fprintf(f, "%d %lu %u.%u.%u.%u %u.%u.%u.%u\n", i,
                (unsigned long)slots[i].autoDns,
                slots[i].primary[0], slots[i].primary[1],
                slots[i].primary[2], slots[i].primary[3],
                slots[i].secondary[0], slots[i].secondary[1],
                slots[i].secondary[2], slots[i].secondary[3]);
    }
    fclose(f);
}
// バックアップから復元。読めたらtrue
static bool load_backup(SlotInfo out[3]) {
    FILE *f = fopen(BACKUP_PATH, "r");
    if (!f) return false;
    memset(out, 0, sizeof(SlotInfo) * 3);
    int idx; unsigned long autoDns;
    unsigned p[4], s[4];
    bool any = false;
    while (fscanf(f, "%d %lu %u.%u.%u.%u %u.%u.%u.%u",
                  &idx, &autoDns, &p[0], &p[1], &p[2], &p[3],
                  &s[0], &s[1], &s[2], &s[3]) == 10) {
        if (idx < 0 || idx > 2) continue;
        out[idx].valid = true;
        out[idx].autoDns = (u32)autoDns;
        for (int k = 0; k < 4; k++) {
            out[idx].primary[k] = (u8)p[k];
            out[idx].secondary[k] = (u8)s[k];
        }
        any = true;
    }
    fclose(f);
    return any;
}

// 全スロットのDNSを変更する。toAuto=trueでバックアップ(無ければ自動取得)に戻す
static void apply_dns(bool toAuto) {
    if (!aciOk) { set_status(true, "ac:iに接続できませんでした"); return; }
    refresh_slots();
    SlotInfo restore[3];
    bool haveBackup = false;
    if (!toAuto) save_backup();
    else haveBackup = load_backup(restore);
    int done = 0, failed = 0;
    Result lastRc = 0;
    char failStep[96] = "";
    for (int i = 0; i < 3; i++) {
        if (!slots[i].valid) continue;
        Result rc = aci_cmd_u32(ACI_LOAD, i, NULL);
        if (R_SUCCEEDED(rc) && !toAuto) {
            rc = aci_cmd_u32(ACI_SET_AUTODNS, 0, NULL); if (R_FAILED(rc)) snprintf(failStep, sizeof(failStep), "接続先%d 自動DNS設定", i + 1);
            if (R_SUCCEEDED(rc)) { rc = aci_set_ip(ACI_SET_PRIMARY, ACI_GET_PRIMARY, DNS_PRIMARY); if (R_FAILED(rc)) snprintf(failStep, sizeof(failStep), "接続先%d 優先DNS設定", i + 1); }
            if (R_SUCCEEDED(rc)) { rc = aci_set_ip(ACI_SET_SECOND, ACI_GET_SECOND, DNS_SECONDARY); if (R_FAILED(rc)) snprintf(failStep, sizeof(failStep), "接続先%d 代替DNS設定", i + 1); }
        } else if (R_SUCCEEDED(rc) && toAuto && haveBackup && restore[i].valid) {
            rc = aci_cmd_u32(ACI_SET_AUTODNS, restore[i].autoDns ? 1 : 0, NULL);
            if (R_SUCCEEDED(rc) && !restore[i].autoDns) {
                rc = aci_set_ip(ACI_SET_PRIMARY, ACI_GET_PRIMARY, restore[i].primary);
                if (R_SUCCEEDED(rc)) rc = aci_set_ip(ACI_SET_SECOND, ACI_GET_SECOND, restore[i].secondary);
            }
        } else if (R_SUCCEEDED(rc) && toAuto) {
            rc = aci_cmd_u32(ACI_SET_AUTODNS, 1, NULL);
        }
        if (R_SUCCEEDED(rc)) { rc = aci_cmd_u32(ACI_UPDATE, i, NULL); if (R_FAILED(rc)) snprintf(failStep, sizeof(failStep), "接続先%d 保存", i + 1); }
        if (R_SUCCEEDED(rc)) done++;
        else {
            failed++; lastRc = rc;
            // 手動DNSのまま0.0.0.0で残さない: 自動取得へ戻す
            if (!toAuto && slots[i].autoDns) aci_cmd_u32(ACI_SET_AUTODNS, 1, NULL);
        }
    }
    if (done > 0) {
        Result rc = aci_cmd_u32(ACI_FLUSH, 0, NULL);
        if (R_FAILED(rc)) { failed++; lastRc = rc; }
    }
    refresh_slots();
    if (failed == 0 && done > 0 && !toAuto) {
        // 読み戻し検証: 優先DNSが90DNSになっていなければ失敗として表示
        for (int i = 0; i < 3; i++) {
            if (!slots[i].valid) continue;
            if (slots[i].autoDns || memcmp(slots[i].primary, DNS_PRIMARY, 4) != 0) {
                set_status(true, "接続先%dに反映されていません (自動=%lu %u.%u.%u.%u)",
                           i + 1, (unsigned long)slots[i].autoDns,
                           slots[i].primary[0], slots[i].primary[1],
                           slots[i].primary[2], slots[i].primary[3]);
                return;
            }
        }
    }
    if (failed == 0 && done > 0 && !toAuto)
        set_status(false, "90DNSに変更しました(%s)。再起動してください", lastSetForm);
    else if (failed == 0 && done > 0)
        set_status(false, "元のDNSに戻しました。再起動してください");
    else if (done == 0)
        set_status(true, "%sで失敗 (0x%08lX)", failStep[0] ? failStep : "変更", (unsigned long)lastRc);
    else
        set_status(true, "一部失敗: %s (0x%08lX)", failStep, (unsigned long)lastRc);
}

// ---- ブロック確認 ----
static const char *TEST_HOSTS[] = {
    "nus.cdn.c.shop.nintendowifi.net",
    "ccs.cdn.c.shop.nintendowifi.net",
    "example.com",
};
#define TEST_COUNT 3
typedef enum { TEST_IDLE, TEST_RUNNING, TEST_DONE } TestState;
static volatile int testState = TEST_IDLE;
static Thread testThread = NULL;
static char testResult[TEST_COUNT][128];
static volatile int testOk[TEST_COUNT];

static void test_thread(void *arg) {
    (void)arg;
    for (int i = 0; i < TEST_COUNT; i++) {
        struct addrinfo hints, *res = NULL;
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        int rc = getaddrinfo(TEST_HOSTS[i], "443", &hints, &res);
        if (rc == 0 && res) {
            char ip[64] = "";
            struct sockaddr_in *sin = (struct sockaddr_in *)res->ai_addr;
            inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip));
            if (strcmp(ip, "0.0.0.0") == 0 || strcmp(ip, "127.0.0.1") == 0) {
                testOk[i] = 0;
                snprintf(testResult[i], sizeof(testResult[i]), "ブロック中 (%s)", ip);
            } else {
                testOk[i] = 1;
                snprintf(testResult[i], sizeof(testResult[i]), "解決できた (%s)", ip);
            }
            freeaddrinfo(res);
        } else {
            testOk[i] = 0;
            snprintf(testResult[i], sizeof(testResult[i]), "解決できない=ブロック中");
        }
    }
    testState = TEST_DONE;
}

static void start_test(void) {
    if (!socOk || testState == TEST_RUNNING) return;
    if (testThread) { threadJoin(testThread, U64_MAX); threadFree(testThread); testThread = NULL; }
    testState = TEST_RUNNING;
    s32 prio = 0x30;
    svcGetThreadPriority(&prio, CUR_THREAD_HANDLE);
    testThread = threadCreate(test_thread, NULL, 0x8000, prio + 1, -2, false);
    if (!testThread) testState = TEST_IDLE;
}

static void draw(void) {
    C2D_TextBufClear(textBuf);
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    char line[256];

    C2D_TargetClear(top, COL_BG);
    C2D_SceneBegin(top);
    C2D_DrawRectSolid(0, 0, 0, 400, 34, COL_HEAD);
    draw_text(12, 6, 0.62f, COL_TEXT, "更新ブロックDNS");
    snprintf(line, sizeof(line), "v%s", APP_VERSION);
    draw_text(400 - 12 - text_width(0.45f, line), 10, 0.45f, COL_GRAY, line);

    float y = 46;
    if (!aciOk) {
        draw_text(12, y, 0.55f, COL_RED, "ac:iに接続できませんでした");
    } else {
        for (int i = 0; i < 3; i++) {
            if (!slots[i].valid) {
                snprintf(line, sizeof(line), "接続先%d: (未設定)", i + 1);
                draw_text(12, y, 0.52f, COL_GRAY, line);
                y += 52;
                continue;
            }
            snprintf(line, sizeof(line), "接続先%d: %s", i + 1, slots[i].ssid);
            draw_text(12, y, 0.52f, COL_TEXT, line); y += 25;
            if (slots[i].autoDns) {
                draw_text(24, y, 0.5f, COL_YELLOW, "DNS: 自動取得 (更新が来る)");
            } else {
                snprintf(line, sizeof(line), "DNS: %u.%u.%u.%u / %u.%u.%u.%u",
                         slots[i].primary[0], slots[i].primary[1],
                         slots[i].primary[2], slots[i].primary[3],
                         slots[i].secondary[0], slots[i].secondary[1],
                         slots[i].secondary[2], slots[i].secondary[3]);
                bool is90 = memcmp(slots[i].primary, DNS_PRIMARY, 4) == 0;
                draw_text(24, y, 0.5f, is90 ? COL_GREEN : COL_ACCENT, line);
            }
            y += 27;
        }
    }
    draw_text(12, 214, 0.45f, COL_GRAY, "90DNSにするとeShop・オンラインも止まる");

    C2D_TargetClear(bottom, COL_BG2);
    C2D_SceneBegin(bottom);
    draw_text(10, 8, 0.5f, statusIsError ? COL_RED : COL_ACCENT, statusLine);
    y = 40;
    if (testState == TEST_RUNNING) {
        int dots = (frameCount / 20) % 4;
        snprintf(line, sizeof(line), "確認中%.*s", dots, "...");
        draw_text(10, y, 0.52f, COL_YELLOW, line); y += 26;
    } else if (testState == TEST_DONE) {
        for (int i = 0; i < TEST_COUNT; i++) {
            bool isNormal = (i == TEST_COUNT - 1);
            bool good = isNormal ? testOk[i] : !testOk[i];
            draw_text(10, y, 0.42f, COL_GRAY, TEST_HOSTS[i]); y += 18;
            draw_text(10, y, 0.48f, good ? COL_GREEN : COL_RED, testResult[i]); y += 23;
        }
    }
    draw_text(10, 168, 0.55f, COL_TEXT, "A: 90DNSに変更 (更新を止める)");
    draw_text(10, 194, 0.55f, COL_TEXT, "Y: 自動取得に戻す   X: 確認");
    draw_text(10, 220, 0.5f, COL_GRAY, "START: 終了");

    C3D_FrameEnd(0);
}

int main(void) {
    gfxInitDefault();
    C3D_Init(C3D_DEFAULT_CMDBUF_SIZE);
    C2D_Init(C2D_DEFAULT_MAX_OBJECTS);
    C2D_Prepare();
    top = C2D_CreateScreenTarget(GFX_TOP, GFX_LEFT);
    bottom = C2D_CreateScreenTarget(GFX_BOTTOM, GFX_LEFT);
    font = C2D_FontLoadSystem(CFG_REGION_JPN);
    textBuf = C2D_TextBufNew(32768);

    acInit();
    if (R_SUCCEEDED(srvGetServiceHandle(&aciHandle, "ac:i"))) aciOk = true;

    u32 *socBuffer = (u32 *)memalign(0x1000, 0x100000);
    if (socBuffer && R_SUCCEEDED(socInit(socBuffer, 0x100000))) socOk = true;

    refresh_slots();
    if (aciOk) set_status(false, "Aボタンで全接続先を90DNSに変更します");
    else set_status(true, "ac:iに接続できませんでした");
    if (socOk) start_test();

    while (aptMainLoop()) {
        hidScanInput();
        u32 down = hidKeysDown();
        if (down & KEY_START) break;
        if (down & KEY_A) apply_dns(false);
        if (down & KEY_Y) apply_dns(true);
        if (down & KEY_X) start_test();
        draw();
        frameCount++;
    }

    if (testThread) { threadJoin(testThread, U64_MAX); threadFree(testThread); }
    if (socOk) socExit();
    free(socBuffer);
    if (aciOk) svcCloseHandle(aciHandle);
    acExit();
    C2D_TextBufDelete(textBuf);
    C2D_FontFree(font);
    C2D_Fini();
    C3D_Fini();
    gfxExit();
    return 0;
}
