// Luma+ modification: see LUMAPLUS_CHANGES.md in the libctrpf root.
#include <3ds.h>
#include "ctrulibExtension.h"
#include "CTRPluginFrameworkImpl.hpp"
#include "CTRPluginFramework.hpp"
#include "CTRPluginFrameworkImpl/Graphics/Font.hpp"
#include "CTRPluginFrameworkImpl/System/Screenshot.hpp"
#include "CTRPluginFrameworkImpl/System/HookManager.hpp"
#include "CTRPluginFrameworkImpl/System/Services/Gsp.hpp"
#include "CTRPluginFrameworkImpl/Sound.hpp"
#include "csvc.h"
#include "plgldr.h"
#include "CTRPluginFrameworkImpl/Config.hpp"
#include "CTRPluginFrameworkImpl/System/RomFS.hpp"
#include <algorithm> // Luma+
#include <cstring> // Luma+
#include <cctype> // Luma+

#define PA_PTR(addr)            (void *)((u32)(addr) | 1 << 31)
#define REG32(addr)             (*(vu32 *)(PA_PTR(addr)))

extern "C"
{
    u32     g_gspEventThreadPriority;
    void*   g_temporaryInitLibStack;

#if CTRPF_FEATURE_CRO_HOOK
    void    LoadCROHooked(void);
    void    OnLoadCro(void);
#endif
    void    abort(void);
    void    initSystem(void);
    void    initLib(void);
    void    __ctru_exit(int rc);
    Result  __sync_init(void);
    void    __system_initSyscalls(void);

    s32     PLGLDR__FetchEvent(void);
    void    PLGLDR__Reply(s32 event);

    void hidInitFake();
    void hidExitFake();
    void hidSetSharedMem(vu32* sharedMem);

    extern u32 __ctru_heap;
    extern u32 __ctru_heap_size;
}

using CTRPluginFramework::Hook;
using namespace CTRPluginFrameworkImpl::Services;

namespace CTRPluginFramework
{
    // Threads stacks
    static u8  keepThreadStack[0x1000] ALIGN(8) = {0};

    // Some globals
    FS_Archive  _sdmcArchive;
    Handle      g_continueGameEvent = 0;
    Handle      g_keepThreadHandle;
    Handle      g_keepEvent = 0;
    Handle      g_resumeEvent = 0;

    void    MainThreadInit(void *arg);
    void    MainThreadExit(void);
    void    InstallOSD(void); ///< OSDImpl
    void    InitializeRandomEngine(void);
    static ThreadEx g_mainThread(MainThreadInit, 0x4000, 0x19, CTRPF_INTERNAL_THREAD_AFFINITY);

    // From main.cpp
    int     main(void);
}

namespace Kernel
{
    void    Initialize(void);
}

#if CTRPF_FEATURE_CRO_HOOK
static Hook         g_onLoadCroHook;
static LightLock    g_onLoadCroLock;
#endif
static Hook         g_onSharedMemMapHook;

void abort(void)
{
    void* lr = __builtin_return_address(0);

    if (CTRPluginFramework::System::OnAbort)
        CTRPluginFramework::System::OnAbort();

    PLGLDR__DisplayErrMessage("Fatal plugin error", "abort() called from the following location:", (u32)lr);
    svcSleepThread(500000000ULL);

    svcBreak(USERBREAK_PANIC);
    while (true);
}

#if CTRPF_FEATURE_CRO_HOOK
static void    ExecuteLoopOnEvent(void)
{
    using CTRPluginFramework::PluginMenuExecuteLoop;

#if CTRPF_FEATURE_ACTION_REPLAY
    // Execute AR codes
    PluginMenuExecuteLoop::ExecuteAR();
#endif

    // Execute builtin codes
    PluginMenuExecuteLoop::ExecuteBuiltin();
}

void     OnLoadCro(void)
{
    LightLock_Lock(&g_onLoadCroLock);
    ExecuteLoopOnEvent();
    LightLock_Unlock(&g_onLoadCroLock);
}
#endif

Result     OnSharedMemMap(Handle handle, void* sharedMem, MemPerm myPerm, MemPerm otherPerm)
{
    Result res = svcMapMemoryBlock(handle, (u32)sharedMem, myPerm, otherPerm);
    if (R_SUCCEEDED(res) && sharedMem && CTRPluginFramework::FwkSettings::Get().UseGameHidMemory)
    {
        u64 firstSysTick = reinterpret_cast<vu64*>(sharedMem)[0];
        u32 arrayIndex = reinterpret_cast<vu32*>(sharedMem)[4];

        u32 sharedMemTouchScreen = (u32)sharedMem + 0xA8;
        u64 firstSysTickTS = reinterpret_cast<vu64*>(sharedMemTouchScreen)[0];
        u32 arrayIndexTS = reinterpret_cast<vu32*>(sharedMemTouchScreen)[4];

        u64 currSysTick = svcGetSystemTick();

        // VERY HACKY VERIFICATION THIS IS HID SHARED MEM!!!
        // Probably breaks if hid thread is paused just here, but the likelyness of this
        // happening is very low, so I guess it's good enough...
        if (llabs(currSysTick - firstSysTick) < 1000000000ULL && llabs(currSysTick - firstSysTickTS) < 1000000000ULL &&
        arrayIndex < 8 && arrayIndexTS < 8)
            hidSetSharedMem((vu32*)sharedMem);
    }
    return res;
}

#ifdef _MSC_VER
#define WEAK_SYMBOL
#else
#define WEAK_SYMBOL __attribute__((weak))
#endif

namespace CTRPluginFramework
{
    void WEAK_SYMBOL    PatchProcess(FwkSettings& settings) {}
    void WEAK_SYMBOL    EarlyCallback(u32* savedInstructions);
    void WEAK_SYMBOL    UseGameStackToInit();

    namespace Heap
    {
        extern u8* __ctrpf_heap;
        extern u32 __ctrpf_heap_size;
    }

    static void InitFS(void)
    {
        // Init sdmcArchive
        {
            FS_Path sdmcPath = { PATH_EMPTY, 1, (u8*)"" };
            FSUSER_OpenArchive(&_sdmcArchive, ARCHIVE_SDMC, sdmcPath);
        }

        // Mount the plugin's romfs
        RomFS::Initialize(FwkSettings::Header->builtinDataFileHandle);

        // Set current working directory
        // Luma+: derive the data directory from the plugin's own path
        // (reported by the loader) instead of hard-coding
        // /luma/plugins/ActionReplay, so a default plugin placed in
        // /Luma+/プラグイン/ keeps its data (CTRPFData.bin, AR.temp,
        // backgrounds, sounds) next to itself. Paths are UTF-8 here and
        // converted to UTF-16 by FSPath, so Japanese folders are fine.
        // Falls back to the legacy location if the loader reports no path.
        {
            char rawPath[255] = {0};
            PLGLDR__GetPluginPath(rawPath);
            std::string pluginPath(rawPath);
            std::string pluginDir;
            std::string::size_type slash = pluginPath.rfind('/');
            if (slash != std::string::npos && slash > 0)
                pluginDir = pluginPath.substr(0, slash);

            if (FwkSettings::Header->isDefaultPlugin)
            {
                std::string path = pluginDir.empty() ? "/luma/plugins/ActionReplay"
                                                     : pluginDir + "/ActionReplay";
                Preferences::ActionReplayDir = path + "/";

                if (!Directory::IsExists(path))
                    Directory::Create(path);

                path += Utils::Format("/%016llX", Process::GetTitleID());

                if (!Directory::IsExists(path))
                    Directory::Create(path);

                Directory::ChangeWorkingDirectory(path + "/");
            }
            else
            {
                Preferences::ActionReplayDir = pluginDir.empty() ? "/" : pluginDir + "/";
                Directory::ChangeWorkingDirectory(pluginDir.empty() ? "/" : pluginDir);
            }
        }
    }

    static void     InitHeap(void)
    {
    #if CTRPF_SYSTEM_HEAP_SIZE
        u32         size = CTRPF_SYSTEM_HEAP_SIZE; ///< Mostly used for Search

        // Init System::Heap
        Heap::__ctrpf_heap_size = size;
        Heap::__ctrpf_heap = static_cast<u8 *>(::operator new(size));
    #endif
    }

    void NORETURN KeepThreadMain(void *arg UNUSED)
    {
        // Initialize the synchronization subsystem
        __sync_init();

        // Initialize newlib's syscalls
        __system_initSyscalls();

        // Init heap and newlib's syscalls
        initLib();

        // Initialize services
        srvInit();
        acInit();
        amInit();
        fsInit();
        hidInitFake();
        cfguInit();
        ncsndInit(false);
        plgLdrInit();

        // Set cwav VA to PA function
        SoundEngineImpl::Initializelibcwav();
        SoundEngineImpl::SetVaToPaConvFunction([](const void* addr) {return svcConvertVAToPA(addr, false);});

        // Initialize Kernel stuff
        Kernel::Initialize();

        // Init Framework's system constants
        SystemImpl::Initialize();

        // Init Process info
        ProcessImpl::Initialize();

        // Init Screen
        ScreenImpl::Initialize();

        // Init default settings
        FwkSettings &settings = FwkSettings::Get();

        settings.ThreadPriority = 0x30;
        settings.AllowActionReplay = true;
        settings.AllowSearchEngine = true;
        settings.WaitTimeToBoot = Seconds(5.f);
        settings.AreN3DSButtonsAvailable = true;
        settings.TryLoadSDSounds = true;
        settings.CloseMenuWithB = false;

        // Set default theme
        FwkSettings::SetThemeDefault();

        // Init scheduler
        Scheduler::Initialize();

        // Init OSD hook
        OSDImpl::_Initialize();

    #if CTRPF_FEATURE_CRO_HOOK
        // Install CRO hook
        {
            const std::vector<u32> LoadCroPattern =
            {
                0xE92D5FFF, 0xE28D4038, 0xE89407E0, 0xE28D4054,
                0xE8944800, 0xEE1D4F70, 0xE59FC058, 0xE3A00000,
                0xE5A4C080, 0xE284C028, 0xE584500C, 0xE584A020
            };

            /*const std::vector<u32> UnloadCroPattern =
            {
                0xE92D4070, 0xEE1D4F70, 0xE59F502C, 0xE3A0C000,
                0xE5A45080, 0xE2846004, 0xE5840014, 0xE59F001C,
                0xE886100E, 0xE5900000, 0xEF000032, 0xE2001102
            };*/

            // TODO: the new plugin system make this useless
            u32     loadCroAddress = Utils::Search<u32>(0x00100000, Process::GetTextSize(), LoadCroPattern);

            if (loadCroAddress)
            {
                LightLock_Init(&g_onLoadCroLock);
                g_onLoadCroHook.Initialize(loadCroAddress, (u32)LoadCROHooked);
                g_onLoadCroHook.Enable();
            }
        }
    #endif

        // Install svcMapMemoryBlock hook
        {
            u32 svcMapMemoryBlockAddr = 0x00100000 - 4;
            do
            {
                svcMapMemoryBlockAddr = Utils::Search<u32>(svcMapMemoryBlockAddr + 4, Process::GetTextSize(), {0xEF00001F});
                if (svcMapMemoryBlockAddr)
                {
                    for (int i = 0; i > -10; i--)
                    {
                        if (reinterpret_cast<u32*>(svcMapMemoryBlockAddr)[i] == 0xE3A03201) // MOV R3, #0x10000000
                        {
                            g_onSharedMemMapHook.Initialize(svcMapMemoryBlockAddr, (u32)OnSharedMemMap);
                            g_onSharedMemMapHook.SetFlags(USE_LR_TO_RETURN);
                            g_onSharedMemMapHook.Enable();
                            svcMapMemoryBlockAddr = 0; // Exit condition for while
                            break;
                        }
                    }
                }
            } while (svcMapMemoryBlockAddr);
        }

        // Init sdmc & paths
        InitFS();

        // Init System::Heap
        InitHeap();

        // Initialize radom engine
        InitializeRandomEngine();

        // Patch process before it starts & let the dev init some settings
        PatchProcess(settings);

        // Init hid properly depending on the settings
        if (settings.UseGameHidMemory)
        {
            // Check the svcMapMemoryBlock hook was installed properly
            if (!g_onSharedMemMapHook.IsEnabled())
                abort();
        } else {
            hidExitFake();
            hidInit();
        }

        // Init menu sounds.
        SoundEngineImpl::InitializeMenuSounds();

        // Load settings
        Preferences::LoadSettings();

        // Continue game
        svcSignalEvent(g_continueGameEvent);

        // Check threads priorities
        settings.ThreadPriority = std::min(settings.ThreadPriority, (u32)0x3E);

        if (GSP::Initialize())
        {
            ScreenImpl::Top->Flash((Color&)Color::Yellow);
            abort();
        }

        // Wait for the required time
        Sleep(settings.WaitTimeToBoot);

        svcCreateEvent(&g_keepEvent, RESET_ONESHOT);

        // Create plugin's main thread
        g_mainThread.Start(nullptr);

        // Reduce priority
        if (R_FAILED(svcSetThreadPriority(g_keepThreadHandle, settings.ThreadPriority - 1)))
            abort();

        // Wait until Main Thread finished all it's initializing
        svcWaitSynchronization(g_keepEvent, U64_MAX);
        svcCloseHandle(g_keepEvent);

        Handle memLayoutChanged;
        bool isSleeping = false;
        bool ncsndInitialised = true;

        s32 event;
        svcControlProcess(CUR_PROCESS_HANDLE, PROCESSOP_GET_ON_MEMORY_CHANGE_EVENT, (u32)&memLayoutChanged, 0);
        while (true)
        {
            if (svcWaitSynchronization(memLayoutChanged, 250000000ULL) == 0x09401BFE) // 0.25s
            {
                event = PLGLDR__FetchEvent();

                if (event == PLG_SLEEP_ENTRY || event == PLG_HOME_ENTER)
                {
                    ProcessImpl::UserProcessEventCallback(event == PLG_SLEEP_ENTRY ? Process::Event::SLEEP_ENTER : Process::Event::HOME_ENTER);
                    if (!isSleeping) {
                        SystemImpl::AptStatus |= BIT(6);
                        SoundEngineImpl::NotifyAptEvent(event == PLG_SLEEP_ENTRY ? APT_HookType::APTHOOK_ONSLEEP : APT_HookType::APTHOOK_ONSUSPEND);
                        if (ncsndInitialised) {
                            ncsndInitialised = false;
                            ncsndExit();
                        }
                        isSleeping = true;
                    }
                    PLGLDR__Reply(event);
                }
                else if (event == PLG_SLEEP_EXIT || event == PLG_HOME_EXIT)
                {
                    ProcessImpl::UserProcessEventCallback(event == PLG_SLEEP_EXIT ? Process::Event::SLEEP_EXIT : Process::Event::HOME_EXIT);
                    if (isSleeping) {
                        SystemImpl::WakeUpFromSleep();
                        if (!ncsndInitialised) {
                            ncsndInitialised = true;
                            ncsndInit(false);
                        }
                        SoundEngineImpl::NotifyAptEvent(event == PLG_SLEEP_EXIT ? APT_HookType::APTHOOK_ONWAKEUP : APT_HookType::APTHOOK_ONRESTORE);
                        isSleeping = false;
                    }
                    PLGLDR__Reply(event);
                }
                else if (event == PLG_ABOUT_TO_SWAP)
                {
                    ProcessImpl::UserProcessEventCallback(Process::Event::SWAP_ENTER);

                    SoundEngineImpl::NotifyAptEvent(APT_HookType::APTHOOK_ONSUSPEND);

                    // Close csnd as it may be needed by other processes (4 sessions max.)
                    if (ncsndInitialised) {
                        ncsndInitialised = false;
                        ncsndExit();
                    }

                    // Un-map hook memory
                    HookManager::Lock();
                    HookManager::PrepareToUnmapMemory();
                    svcUnmapProcessMemoryEx(CUR_PROCESS_HANDLE, 0x01E80000, 0x2000);

                    // Reply and wait
                    PLGLDR__Reply(event);

                    // Re-map hook memory
                    svcMapProcessMemoryEx(CUR_PROCESS_HANDLE, 0x1E80000, CUR_PROCESS_HANDLE,
                        __ctru_heap + __ctru_heap_size, 0x2000, static_cast<MapExFlags>(0));

                    HookManager::RecoverFromUnmapMemory();
                    HookManager::Unlock();

                    // Init csnd again.
                    if (!ncsndInitialised) {
                        ncsndInitialised = true;
                        ncsndInit(false);
                    }

                    SoundEngineImpl::NotifyAptEvent(APT_HookType::APTHOOK_ONRESTORE);

                    ProcessImpl::UserProcessEventCallback(Process::Event::SWAP_EXIT);
                }
                else if (event == PLG_ABOUT_TO_EXIT)
                {
                    if (isSleeping)
                    {
                        SystemImpl::WakeUpFromSleep();
                        isSleeping = false;
                    }
                    break;
                }
                continue;
            }
            // Memory layout changed, update memory
            ProcessImpl::UpdateMemRegions();
        }

        // exit
        ProcessImpl::UserProcessEventCallback(Process::Event::EXIT);
        ProcessImpl::SignalExit();

        SoundEngineImpl::NotifyAptEvent(APT_HookType::APTHOOK_ONEXIT);
        SoundEngineImpl::ClearMenuSounds();

        SystemImpl::AptStatus |= BIT(3);
        Scheduler::Exit();

        // Close PluginMenu to quit main thread
        PluginMenuImpl::ForceExit();
        g_mainThread.JoinTimeout(true, 1000000000ULL);

        // Close some handles
        if (ncsndInitialised) {
            ncsndInitialised = false;
            ncsndExit();
        }
        if (settings.UseGameHidMemory)
            hidExitFake();
        else
            hidExit();

        // Un-map hook wrapper memory
        HookManager::Lock();
        HookManager::PrepareToUnmapMemory();
        svcUnmapProcessMemoryEx(CUR_PROCESS_HANDLE, 0x01E80000, 0x2000);

        ProcessImpl::DisableExceptionHandlers();

        __ctru_exit(0);

        // This function does not return and exit the thread
        PLGLDR__Reply(event);
        for(;;);
    }


#if CTRPF_FEATURE_ACTION_REPLAY
    // Luma+ v1.1.0: per-game cheat folder.
    // When the plugin starts in a game it makes sure
    //   /チート/<game title name> <TitleID>/
    // exists (e.g. /チート/マリオカート7 0004000000030600/), so the user
    // can just drop a cheat txt in there. A txt inside that folder is
    // loaded with top priority; the older locations stay as fallback.
    // Every step is best-effort: any failure falls back to the previous
    // behaviour and never stops the plugin.

    // First line of the auto-generated template cheats.txt. A cheats.txt
    // that still contains only the template (no [cheat] lines) is treated
    // as "no cheat file yet" so it cannot shadow a real cheat file in
    // one of the legacy locations.
    static const char *kCheatTemplateMarker = "// Luma+ チートテンプレート";

    // Turn an SMDH UTF-16 title into a folder-name-safe UTF-8 string:
    // characters FAT cannot store become '_', line breaks become spaces,
    // runs of spaces collapse, leading/trailing spaces and dots go away.
    static std::string SanitizeTitleName(const char16_t *src, size_t maxUnits)
    {
        char16_t buf[64];
        size_t n = 0;
        for (; n < maxUnits && n < 48 && src[n]; ++n)
        {
            char16_t c = src[n];
            if (c == u'\n' || c == u'\r' || c == u'\t')
                c = u' ';
            else if (c < 0x20 || c == 0x7F || c == u'\\' || c == u'/' || c == u':'
                     || c == u'*' || c == u'?' || c == u'"' || c == u'<'
                     || c == u'>' || c == u'|')
                c = u'_';
            buf[n] = c;
        }
        buf[n] = 0;

        std::string out;
        Utils::ConvertUTF16ToUTF8(out, buf);

        std::string cleaned;
        bool lastSpace = true; // also trims leading spaces
        for (char c : out)
        {
            if (c == ' ')
            {
                if (lastSpace)
                    continue;
                lastSpace = true;
            }
            else
                lastSpace = false;
            cleaned += c;
        }
        while (!cleaned.empty() && (cleaned.back() == ' ' || cleaned.back() == '.'))
            cleaned.pop_back();
        return cleaned;
    }

    // Read the game's SMDH (ExeFS "icon") through the
    // savedata-and-content archive and return its title name,
    // Japanese first, then English, then any other language.
    // Returns an empty string when the name cannot be obtained.
    static std::string ReadGameTitleName(u64 titleId)
    {
        // SMDH: magic "SMDH", then 16 language entries at 0x08, each
        // 0x200 bytes: short title (0x80 UTF-16), long title (0x100),
        // publisher (0x80). Language 0 = Japanese, 1 = English.
        static u8 smdh[0x08 + 16 * 0x200];
        const u32 mediaTypes[3] = { MEDIATYPE_SD, MEDIATYPE_GAME_CARD, MEDIATYPE_NAND };
        const char *iconPaths[2] = { "/icon", "icon" };
        bool loaded = false;

        for (int m = 0; m < 3 && !loaded; ++m)
        {
            u32 archivePath[3] = { mediaTypes[m], (u32)titleId, (u32)(titleId >> 32) };
            FS_Path path = { PATH_BINARY, sizeof(archivePath), archivePath };
            FS_Archive archive;
            if (R_FAILED(FSUSER_OpenArchive(&archive, ARCHIVE_SAVEDATA_AND_CONTENT, path)))
                continue;
            for (int i = 0; i < 2 && !loaded; ++i)
            {
                Handle file;
                if (R_FAILED(FSUSER_OpenFile(&file, archive,
                                             fsMakePath(PATH_ASCII, iconPaths[i]),
                                             FS_OPEN_READ, 0)))
                    continue;
                u32 bytesRead = 0;
                Result res = FSFILE_Read(file, &bytesRead, 0, smdh, sizeof(smdh));
                FSFILE_Close(file);
                if (R_SUCCEEDED(res) && bytesRead >= 0x08 + 0x200
                    && std::memcmp(smdh, "SMDH", 4) == 0)
                    loaded = true;
            }
            FSUSER_CloseArchive(archive);
        }
        if (!loaded)
            return std::string();

        // Short title first (the HOME-menu name), long title as backup.
        for (int field = 0; field < 2; ++field)
        {
            for (int lang = 0; lang < 16; ++lang)
            {
                const u8 *entry = smdh + 0x08 + lang * 0x200;
                const char16_t *name = reinterpret_cast<const char16_t *>(
                    entry + (field == 0 ? 0x00 : 0x80));
                std::string cleaned = SanitizeTitleName(name, field == 0 ? 64 : 128);
                if (!cleaned.empty())
                    return cleaned;
            }
        }
        return std::string();
    }

    // True when the file is still just our auto-generated template.
    static bool IsTemplateOnlyFile(const std::string &path)
    {
        File file;
        if (File::Open(file, path, File::READ) != File::SUCCESS || !file.IsOpen())
            return false;
        u64 size = file.GetSize();
        if (size == 0 || size > 8192)
            return false;
        std::string content(size, '\0');
        if (file.Read(&content[0], (u32)size) != File::SUCCESS)
            return false;
        file.Close();

        size_t pos = 0;
        if (content.size() >= 3
            && static_cast<unsigned char>(content[0]) == 0xEF
            && static_cast<unsigned char>(content[1]) == 0xBB
            && static_cast<unsigned char>(content[2]) == 0xBF)
            pos = 3;
        const size_t markerLen = std::strlen(kCheatTemplateMarker);
        if (content.compare(pos, markerLen, kCheatTemplateMarker) != 0)
            return false;
        // Any [cheat] / [++folder++] line means the user added real
        // codes below the template; then it is a real cheat file.
        for (size_t i = 0; i < content.size(); ++i)
        {
            if (i == 0 || content[i - 1] == '\n')
            {
                size_t j = i;
                while (j < content.size() && (content[j] == ' ' || content[j] == '\t'))
                    ++j;
                if (j < content.size() && content[j] == '[')
                    return false;
            }
        }
        return true;
    }

    static bool HasTxtExtension(const std::string &name)
    {
        if (name.size() < 4)
            return false;
        std::string ext = name.substr(name.size() - 4);
        for (char &c : ext)
            c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        return ext == ".txt";
    }

    // Make sure /チート/<title name> <TitleID>/ exists and return its
    // path (no trailing slash), or "" on failure. An existing folder
    // whose name already ends with this TitleID is reused as-is, so
    // renaming the folder (or a name change between versions) does not
    // create a second folder.
    static std::string EnsureGameCheatFolder(const std::string &tid)
    {
        if (!Directory::IsExists("/チート"))
            Directory::Create("/チート");

        std::string titleName = ReadGameTitleName(Process::GetTitleID());
        std::string wanted = titleName.empty() ? tid : titleName + " " + tid;

        std::vector<std::string> dirs;
        Directory dir;
        if (Directory::Open(dir, "/チート") == Directory::SUCCESS)
        {
            dir.ListDirectories(dirs);
            dir.Close();
        }
        std::vector<std::string> matches;
        for (const std::string &name : dirs)
        {
            if (name == tid
                || (name.size() > tid.size() + 1
                    && name.compare(name.size() - tid.size() - 1,
                                    tid.size() + 1, " " + tid) == 0))
                matches.push_back(name);
        }
        if (!matches.empty())
        {
            std::sort(matches.begin(), matches.end());
            for (const std::string &name : matches)
                if (name == wanted)
                    return "/チート/" + name;
            return "/チート/" + matches[0];
        }

        if (Directory::Create("/チート/" + wanted) == Directory::SUCCESS
            && Directory::IsExists("/チート/" + wanted))
            return "/チート/" + wanted;
        // Title name may still be unusable on this card; ID-only folder.
        if (wanted != tid
            && Directory::Create("/チート/" + tid) == Directory::SUCCESS
            && Directory::IsExists("/チート/" + tid))
            return "/チート/" + tid;
        return std::string();
    }

    // Pick the cheat txt inside the per-game folder: cheats.txt first,
    // then any other .txt in name order. A template-only cheats.txt is
    // skipped (reported via templateOnly) so legacy files still win.
    static std::string PickFolderCheatFile(const std::string &folder, bool &templateOnly)
    {
        templateOnly = false;
        std::vector<std::string> files;
        Directory dir;
        if (Directory::Open(dir, folder) != Directory::SUCCESS)
            return std::string();
        dir.ListFiles(files);
        dir.Close();

        std::vector<std::string> txts;
        for (const std::string &name : files)
            if (HasTxtExtension(name))
                txts.push_back(name);
        std::sort(txts.begin(), txts.end());

        for (const std::string &name : txts)
        {
            std::string lower = name;
            for (char &c : lower)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (lower == "cheats.txt")
            {
                if (IsTemplateOnlyFile(folder + "/" + name))
                    templateOnly = true;
                else
                    return folder + "/" + name;
            }
        }
        for (const std::string &name : txts)
        {
            std::string lower = name;
            for (char &c : lower)
                c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (lower != "cheats.txt")
                return folder + "/" + name;
        }
        return std::string();
    }

    static void WriteCheatTemplate(const std::string &path)
    {
        std::string text =
            "// Luma+ チートテンプレート\n"
            "// このファイルは、ゲーム起動時に Luma+ が自動で作りました。\n"
            "//\n"
            "// 使い方:\n"
            "//   このフォルダにチートのtxtファイルを入れると、\n"
            "//   次にゲームを起動したときに最優先で読み込まれます。\n"
            "//   この cheats.txt に直接書いてもOKです。\n"
            "//\n"
            "// 書き方(UTF-8で保存してください):\n"
            "//   [チート名]\n"
            "//   01234567 89ABCDEF\n"
            "//\n"
            "//   [++フォルダ名++]\n"
            "//   [チート名]\n"
            "//   01234567 89ABCDEF\n"
            "//   [--]\n"
            "//\n"
            "// 空行でチートが区切られます。// から始まる行はコメントです。\n"
            "// メニューでチートを作成・編集すると、このファイルに保存されます。\n";
        File file;
        if (File::Open(file, path, File::WRITE | File::CREATE | File::SYNC) == File::SUCCESS
            && file.IsOpen())
        {
            file.Write(text.c_str(), text.size());
            file.Close();
        }
    }
#endif

    // Initialize most subsystem / Global variables
    void    Initialize(void)
    {
        // Init sysfont
        Font::Initialize();
    #if CTRPF_FEATURE_ACTION_REPLAY
        // Luma+: cheat txt lookup order (first existing file wins, and
        // edits are saved back to that same file):
        //   1. /チート/<game title name> <TitleID>/cheats.txt
        //      (or any other .txt in that per-game folder; the folder
        //      is created automatically when the plugin starts)
        //   2. /チート/<TitleID>.txt   (Luma+ Japanese folder)
        //   3. /cheats/<TitleID>.txt   (legacy)
        //   4. cheats.txt in the working directory
        //      (ActionReplay/<TitleID>/cheats.txt for a default plugin)
        // If none exists, a template cheats.txt is placed in the
        // per-game folder and new codes are saved there. The template
        // is only written when no cheat file exists anywhere, and a
        // template-only cheats.txt never shadows a legacy cheat file.
        {
            const std::string tid = Utils::Format("%016llX", Process::GetTitleID());
            const std::string jpPath = "/チート/" + tid + ".txt";
            const std::string legacyPath = "/cheats/" + tid + ".txt";

            const std::string gameFolder = EnsureGameCheatFolder(tid);
            bool templateOnly = false;
            std::string folderFile;
            if (!gameFolder.empty())
                folderFile = PickFolderCheatFile(gameFolder, templateOnly);

            if (!folderFile.empty())
                Preferences::CheatsFile = folderFile;
            else if (File::Exists(jpPath))
                Preferences::CheatsFile = jpPath;
            else if (File::Exists(legacyPath))
                Preferences::CheatsFile = legacyPath;
            else if (File::Exists("cheats.txt"))
                Preferences::CheatsFile = "cheats.txt";
            else if (!gameFolder.empty())
            {
                Preferences::CheatsFile = gameFolder + "/cheats.txt";
                if (!templateOnly)
                    WriteCheatTemplate(Preferences::CheatsFile);
            }
            else
            {
                if (!Directory::IsExists("/チート"))
                    Directory::Create("/チート");
                Preferences::CheatsFile = jpPath;
            }
        }
    #endif

    #if CTRPF_FEATURE_SCREENSHOTS
        {
            // If /Screenshots/ doesn't exists, create it
            const char *dirpath = "/Screenshots";
            if (!Directory::IsExists(dirpath))
                Directory::Create(dirpath);

            // Set default screenshot path
            Screenshot::Path = dirpath;
            Screenshot::Path.append("/");

            // Set default screenshot prefix
            Screenshot::Prefix = "[";
            Process::GetName(Screenshot::Prefix);
            Screenshot::Prefix += Utils::Format(" - %08X] - Screenshot", (u32)Process::GetTitleID());
            Screenshot::Initialize();
        }
    #endif
    }

    // Main thread's start
    void  MainThreadInit(void *arg)
    {
        Initialize();

        // Wake up init thread
        svcSignalEvent(g_keepEvent);

        // Reduce thread priority
        svcSetThreadPriority(threadGetHandle(threadGetCurrent()), FwkSettings::Get().ThreadPriority);

        // Update memory layout
        ProcessImpl::UpdateMemRegions();

        // Start plugin
        main();

        MainThreadExit();
    }

    void  MainThreadExit(void)
    {
        // ## Main Thread ##

        // Remove the OSD Hook
        OSDImpl::OSDHook.Disable();

        // Release process in case it's currently paused
        ProcessImpl::IsPaused = std::min((u32)ProcessImpl::IsPaused, (u32)1);
        ProcessImpl::Play(true);

        // Exit services
        gspExit();

        g_mainThread.Exit(1);
        return;
    }

    extern "C"
    int   __entrypoint(int arg, void* temporaryStack)
    {
        // Store temporary stack to use by initlib
        g_temporaryInitLibStack = UseGameStackToInit ? temporaryStack : nullptr;

        // Set ProcessImpl::MainThreadTls
        ProcessImpl::MainThreadTls = (u32)getThreadLocalStorage();

        // Call early callback, with pointer to the 2 saved instructions
        if (EarlyCallback)
            EarlyCallback((u32*)arg);

        // Set exception handlers
        ProcessImpl::EnableExceptionHandlers();
        // Check if we are on citra
        SystemImpl::CheckCitra();

        // Populate manifest
        {
            volatile PluginHeader* header = (volatile PluginHeader*)PA_FROM_VA_PTR(FwkSettings::Header);
            header->notifyHomeEvent = true;
        }

        // Create event
        svcCreateEvent(&g_continueGameEvent, RESET_ONESHOT);
        // Start ctrpf's primary thread
        svcCreateThread(&g_keepThreadHandle, KeepThreadMain, arg, (u32 *)&keepThreadStack[0x1000], 0x1A, 0);
        // Wait until basic initialization has been made before returning to game
        svcWaitSynchronization(g_continueGameEvent, U64_MAX);
        // Close the event
        svcCloseHandle(g_continueGameEvent);

        return 0;
    }
}
