/* Luma+: dummy NIM services.
 *
 * When "block_update_notification" is ON, pm prevents the nim title
 * from launching so it cannot contact the update server. On its own
 * that made NS/HOME stall for ~10s at boot: they wait for the nim
 * services (nim:aoc / nim:ndm / nim:s / nim:u) to be registered and
 * only give up after a long timeout (the "freeze" reported on
 * device). Registering stub services here makes those lookups and
 * commands complete immediately: update-availability queries answer
 * "no update", everything else fails fast with an error instead of
 * hanging. eShop downloads therefore do not work while the option
 * is ON; turning it OFF and rebooting restores the real nim.
 */
#include <3ds.h>
#include <string.h>
#include "MyThread.h"
#include "luma_config.h"
#include "nim_stub.h"

static MyThread nimStubThread;
static u8 nimStubThreadStack[0x2000] __attribute__((aligned(8)));

static bool nimBlockEnabled(void)
{
    s64 out = 0;
    if (R_FAILED(svcGetSystemInfo(&out, 0x10000, 3)))
        return false;
    return ((u32)out >> BLOCKUPDATENOTIFY) & 1;
}

static void nimStubThreadMain(void)
{
    static const char *names[] = { "nim:aoc", "nim:ndm", "nim:s", "nim:u" };
    enum { NUM_SERVICES = 4, MAX_SESSIONS = 16 };
    Handle handles[NUM_SERVICES + MAX_SESSIONS];
    u32 numHandles = 0;

    for (u32 i = 0; i < NUM_SERVICES; i++) {
        Handle port = 0;
        if (R_SUCCEEDED(srvRegisterService(&port, names[i], MAX_SESSIONS)))
            handles[numHandles++] = port;
    }
    if (numHandles == 0)
        return;
    u32 numPorts = numHandles;

    Handle replyTarget = 0;
    u32 *cmdbuf = getThreadCommandBuffer();

    for (;;) {
        if (replyTarget == 0)
            cmdbuf[0] = 0xFFFF0000;

        s32 id = -1;
        Result res = svcReplyAndReceive(&id, handles, numHandles, replyTarget);

        if (res == (Result)0xC920181A) {
            // Session closed: drop it from the wait list.
            u32 idx = (u32)id;
            if (id == -1) {
                for (idx = numPorts; idx < numHandles && handles[idx] != replyTarget; idx++);
            }
            if (idx >= numPorts && idx < numHandles) {
                svcCloseHandle(handles[idx]);
                handles[idx] = handles[--numHandles];
            }
            replyTarget = 0;
            continue;
        }
        if (R_FAILED(res)) {
            replyTarget = 0;
            svcSleepThread(10 * 1000 * 1000LL);
            continue;
        }

        if ((u32)id < numPorts) {
            // New session.
            Handle session = 0;
            if (R_SUCCEEDED(svcAcceptSession(&session, handles[id])) && numHandles < NUM_SERVICES + MAX_SESSIONS)
                handles[numHandles++] = session;
            else if (session != 0)
                svcCloseHandle(session);
            replyTarget = 0;
        } else {
            // Command: answer immediately, never block the caller.
            u32 cmdId = cmdbuf[0] >> 16;
            u32 header = cmdbuf[0];
            memset(cmdbuf, 0, 0x40);
            cmdbuf[0] = header;
            if (cmdId == 0x002A || cmdId == 0x0009) {
                // IsSystemUpdateAvailable / IsCommittableAllSystemTitles:
                // success, "no update".
                cmdbuf[1] = 0;
                cmdbuf[2] = 0;
            } else {
                // Everything else (downloads etc.) fails fast.
                cmdbuf[1] = 0xD8A0C046; // generic NIM failure
            }
            replyTarget = handles[id];
        }
    }
}

void NimStub_Init(void)
{
    if (!nimBlockEnabled())
        return;
    MyThread_Create(&nimStubThread, nimStubThreadMain, nimStubThreadStack,
                    sizeof(nimStubThreadStack), 18, 0);
}
