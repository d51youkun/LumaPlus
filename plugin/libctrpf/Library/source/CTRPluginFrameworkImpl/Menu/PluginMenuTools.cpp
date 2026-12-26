// Luma+ modification: Japanese UI strings (see LUMAPLUS_CHANGES.md in the libctrpf root).
#include "CTRPluginFrameworkImpl/Menu/HotkeysModifier.hpp"
#include "CTRPluginFrameworkImpl/Menu/PluginMenuTools.hpp"
#include "CTRPluginFrameworkImpl/Menu/MenuEntryTools.hpp"
#include "CTRPluginFrameworkImpl/Menu/PluginMenuExecuteLoop.hpp"
#include "CTRPluginFrameworkImpl/System/Screenshot.hpp"
#include "CTRPluginFrameworkImpl/Preferences.hpp"

#include "CTRPluginFramework/Graphics/OSD.hpp"
#include "CTRPluginFramework/Menu/MessageBox.hpp"
#include "CTRPluginFramework/Menu/PluginMenu.hpp"
#include "CTRPluginFramework/System/Directory.hpp"
#include "CTRPluginFramework/System/System.hpp"
#include "CTRPluginFramework/System/Hook.hpp"
#include "CTRPluginFramework/System/Sleep.hpp"
#include "CTRPluginFramework/System/Process.hpp"
#include "CTRPluginFramework/Utils/StringExtensions.hpp"
#include "CTRPluginFramework/Utils/Utils.hpp"

#include <3ds.h>

#include <ctime>
#include <cstring>
#include <cstdio>

#define ALPHA 0

#define TAG_VERSION CTRPF_VERSION_MAJOR "." CTRPF_VERSION_MINOR "." CTRPF_VERSION_BUILD

// Maybe add branch as metadata ?
#if ALPHA
#define VersionStr "CTRPluginFramework Alpha V.0.6.0"
#else
#define VersionStr "CTRPluginFramework Beta V" TAG_VERSION
#endif

namespace CTRPluginFramework
{
    enum Mode
    {
        NORMAL = 0,
        ABOUT,
        HEXEDITOR,
        GWRAMDUMP,
        SCREENSHOT,
        MISCELLANEOUS,
        SETTINGS,
    };

    static int  g_mode = NORMAL;

    // DO NOT REMOVE THIS COPYRIGHT NOTICE
    static const char g_ctrpfText[] = "Powered by CTRPluginFramework";
    static const char g_copyrightText[] = "Copyright (c) The Pixellizer Group";
    static u32 g_textXpos[2] = { 0 };

#if CTRPF_FEATURE_HEX_EDITOR
    PluginMenuTools::PluginMenuTools(std::string &about, HexEditor &hexEditor) :
#else
    PluginMenuTools::PluginMenuTools(std::string &about) :
#endif
        _about(about),
        _mainMenu("ツール"),
    #if CTRPF_FEATURE_TOOLS_MISC
        _miscellaneousMenu("その他"),
    #endif
    #if CTRPF_FEATURE_SCREENSHOTS
        _screenshotMenu("スクリーンショット"),
    #endif
    #if CTRPF_FEATURE_TOOLS_SETTINGS
        _settingsMenu("設定"),
    #endif
    #if CTRPF_FEATURE_HEX_EDITOR
        _hexEditorEntry(nullptr),
        _hexEditor(hexEditor),
    #endif
        _menu(&_mainMenu, nullptr, false),
        _abouttb("このプラグインについて", _about, IntRect(30, 20, 340, 200)),
        _exit(false)
    {
        InitMenu();
    }

    static void    MenuHotkeyModifier(void)
    {
        u32 keys = Preferences::MenuHotkeys;

        (HotkeysModifier(keys, "メニューを開くキーの組み合わせを選んでください。"))();

        if (keys != 0)
            Preferences::MenuHotkeys = keys;
    }

    void    PluginMenuTools::UpdateSettings(void)
    {
        //using MenuItemIter =  MenuFolderImpl::MenuItemIter;

    #if CTRPF_FEATURE_TOOLS_SETTINGS
        // Settings
        auto item = _settingsMenu.begin() + 2;

    #if CTRPF_FEATURE_FLOATING_BUTTON
        if (Preferences::IsEnabled(Preferences::UseFloatingBtn)) (*item++)->AsMenuEntryImpl().Enable();
        else (*item++)->AsMenuEntryImpl().Disable();
    #endif

        if (Preferences::IsEnabled(Preferences::AutoSaveCheats)) (*item++)->AsMenuEntryImpl().Enable();
        else (*item++)->AsMenuEntryImpl().Disable();

    #if CTRPF_FEATURE_FAVORITES
        if (Preferences::IsEnabled(Preferences::AutoSaveFavorites)) (*item++)->AsMenuEntryImpl().Enable();
        else (*item++)->AsMenuEntryImpl().Disable();
    #endif

        if (Preferences::IsEnabled(Preferences::AutoLoadCheats)) (*item++)->AsMenuEntryImpl().Enable();
        else (*item++)->AsMenuEntryImpl().Disable();

    #if CTRPF_FEATURE_FAVORITES
        if (Preferences::IsEnabled(Preferences::AutoLoadFavorites)) (*item)->AsMenuEntryImpl().Enable();
        else (*item)->AsMenuEntryImpl().Disable();
    #endif
    #endif

    #if CTRPF_FEATURE_TOOLS_MISC
        auto miscItem = _miscellaneousMenu.begin();

        // Misc.


        if (Preferences::IsEnabled(Preferences::DisplayLoadedFiles)) (*miscItem++)->AsMenuEntryTools().Enable();
        else (*miscItem++)->AsMenuEntryTools().Disable();

        if (Preferences::IsEnabled(Preferences::WriteLoadedFiles)) (*miscItem++)->AsMenuEntryTools().Enable();
        else (*miscItem++)->AsMenuEntryTools().Disable();

        if (Preferences::IsEnabled(Preferences::DrawTouchCursor)) (*miscItem++)->AsMenuEntryTools().Enable();
        else (*miscItem++)->AsMenuEntryTools().Disable();

        if (Preferences::IsEnabled(Preferences::DrawTouchPosition)) (*miscItem++)->AsMenuEntryTools().Enable();
        else (*miscItem++)->AsMenuEntryTools().Disable();

        if (Preferences::IsEnabled(Preferences::ShowTopFps)) (*miscItem++)->AsMenuEntryTools().Enable();
        else (*miscItem++)->AsMenuEntryTools().Disable();

        if (Preferences::IsEnabled(Preferences::ShowBottomFps)) (*miscItem)->AsMenuEntryTools().Enable();
        else (*miscItem)->AsMenuEntryTools().Disable();
    #endif
    }

#if CTRPF_FEATURE_TOOLS_MISC

    using   FsTryOpenFileType = u32(*)(u32, u16*, u32);

    enum HookFilesMode
    {
        NONE = 0,
        OSD = 1,
        FILE = 2
    };
    static Hook         g_FsTryOpenFileHook;
    static u32          g_HookMode = NONE;
    //static u32          g_returncode[4];
    static File         g_hookExportFile;
    u32                 g_FsTryOpenFileAddress = 0;
    static LightLock    g_OpenFileLock;

    static u32      FindNearestSTMFD(u32 addr)
    {
        for (u32 i = 0; i < 1024; i++)
        {
            addr -= 4;
            if (*(u16 *)(addr + 2) == 0xE92D)
                return addr;
        }
        return (0);
    }

    static void      FindFunction(u32 &FsTryOpenFile)
    {
        const u8 tryOpenFilePat1[] = { 0x0D, 0x10, 0xA0, 0xE1, 0x00, 0xC0, 0x90, 0xE5, 0x04, 0x00, 0xA0, 0xE1, 0x3C, 0xFF, 0x2F, 0xE1 };
        const u8 tryOpenFilePat2[] = { 0x10, 0x10, 0x8D, 0xE2, 0x00, 0xC0, 0x90, 0xE5, 0x05, 0x00, 0xA0, 0xE1, 0x3C, 0xFF, 0x2F, 0xE1 };

        u32    *addr = (u32 *)0x00100000;
        u32    *maxAddress = (u32 *)(Process::GetTextSize() + 0x00100000);

        while (addr < maxAddress)
        {
            if (!memcmp(addr, tryOpenFilePat1, sizeof(tryOpenFilePat1)) || !memcmp(addr, tryOpenFilePat2, sizeof(tryOpenFilePat2)))
            {
                FsTryOpenFile = FindNearestSTMFD((u32)addr);
                break;
            }
            addr++;
        }
    }

    // TODO: clean this whole code
    static u32      FsTryOpenFileCallback(u32 a1, char16_t *fileName, u32 mode);
    static bool     InitFsTryOpenFileHook(void)
    {
        static bool isInitialized = false;

        if (isInitialized)
            return isInitialized;

        /*auto  createReturncode = [](u32 address, u32 *buf)
        {
            Process::CopyMemory(buf, (void *)address, 8);
            buf[2] = 0xE51FF004;
            buf[3] = address + 8;
        };*/

        // Hook on OpenFile
        u32     FsTryOpenFileAddress = 0;

        FindFunction(FsTryOpenFileAddress);

        // Check that we found the function
        if (FsTryOpenFileAddress != 0)
        {
            // Create lock
            LightLock_Init(&g_OpenFileLock);

            // Initialize the return code
            //createReturncode(FsTryOpenFileAddress, g_returncode);

            // Initialize the hook
            g_FsTryOpenFileHook.InitializeForMitm(FsTryOpenFileAddress, (u32)FsTryOpenFileCallback);
            g_FsTryOpenFileAddress = FsTryOpenFileAddress;
            isInitialized = true;
        }
        else
        {
            OSD::Notify("エラー: OpenFile関数が見つかりません");
            // Disable the option
            Preferences::Clear(Preferences::DisplayLoadedFiles);
        }

        return isInitialized;
    }

    static u32      FsTryOpenFileCallback(u32 a1, char16_t *fileName, u32 mode)
    {
        std::string str;

        LightLock_Lock(&g_OpenFileLock);

        if (g_HookMode & OSD)
        {
            // Convert utf16 to utf8
            Utils::ConvertUTF16ToUTF8(str, fileName);
            OSD::Notify(str);
        }

        if (g_HookMode & FILE)
        {
            // Convert utf16 to utf8 if necessary
            if (str.empty())
            {
                Utils::ConvertUTF16ToUTF8(str, fileName);
            }

            // If string isn't empty, write to file
            if (!str.empty())
            {
                g_hookExportFile.WriteLine(str);
            }
        }

        LightLock_Unlock(&g_OpenFileLock);

        return HookContext::GetCurrent().OriginalFunction<u32>(a1, fileName, mode);
    }

    static void    _DisplayLoadedFiles(MenuEntryTools *entry)
    {
        // If we must enable the hook
        if (entry->WasJustActivated())
        {
            // Initialize hook
            if (!InitFsTryOpenFileHook())
                entry->Disable(); ///< Hook failed

            // Enable the hook
            Preferences::Set(Preferences::DisplayLoadedFiles);
            g_HookMode |= OSD;
            g_FsTryOpenFileHook.Enable();
            return;
        }
        if (!entry->IsActivated())
        {
            // Disable OSD
            Preferences::Clear(Preferences::DisplayLoadedFiles);
            g_HookMode &= ~OSD;

            // If there's no task to do on the hook, disable it
            if (g_HookMode == 0)
                g_FsTryOpenFileHook.Disable();
        }
    }

    static void    _WriteLoadedFiles(MenuEntryTools *entry)
    {
        // If we must enable the hook
        if (entry->WasJustActivated())
        {
            // Initialize hook
            if (!InitFsTryOpenFileHook())
                entry->Disable(); ///< Hook failed

            // Open the file
            int     mode = File::READ | File::WRITE | File::CREATE | File::APPEND;
            std::string filename = Utils::Format("[%016llX] - LoadedFiles.txt", Process::GetTitleID());

            if (File::Open(g_hookExportFile, filename, mode) != 0)
            {
                OSD::Notify(std::string("Error: couldn't open \"").append(filename).append("\""), Color::Red, Color::White);
                entry->Disable(); ///< Disable the entry
                return;
            }

            static bool firstActivation = true;

            if (firstActivation)
            {
                g_hookExportFile.WriteLine("\r\n\r\n### New log ###\r\n");
                firstActivation = false;
            }

            // Enable the hook
            g_HookMode |= FILE;
            g_FsTryOpenFileHook.Enable();

            return;
        }

        if (!entry->IsActivated())
        {
            // Disable File exporting
            g_HookMode &= ~FILE;
            g_hookExportFile.Flush();
            g_hookExportFile.Close();

            // If there's no task to do on the hook, disable it
            if (g_HookMode == 0)
                g_FsTryOpenFileHook.Disable();
        }
    }

#endif

    static bool     ConfirmBeforeProceed(const std::string &task)
    {
        std::string msg = Color::Yellow << "警告\n\n" << ResetColor() << "本当に" + task + "?";
        MessageBox  msgBox(msg, DialogType::DialogYesNo);

        return (msgBox());
    }

    static void     Shutdown(void)
    {
        if (ConfirmBeforeProceed("電源を切りますか"))
        {
            srvPublishToSubscriber(0x203, 0);
            ProcessImpl::UnlockGameThreads();
            svcExitThread();
        }
    }

    static void     Reboot(void)
    {
        if (ConfirmBeforeProceed("再起動しますか"))
        {
            svcKernelSetState(7);
            svcExitThread();
        }
    }

#if CTRPF_FEATURE_SCREENSHOTS
    static MenuEntryTools    *g_screenshotEntry;

    static void      GetScreenShotMode(void)
    {
        Keyboard    kb(Color::LimeGreen << "スクリーンショット設定\x18\n\n どの画面を撮影しますか?", {"上画面", "下画面", "両画面"});

        int mode = kb.Open();
        if (mode != -1)
            Screenshot::Screens = mode + 1;
    }

    std::string     KeysToString(u32 keys);
    bool            stou32(std::string &input, u32 &res);

    static bool g_manualScreenshotTrigger = false;
    static void Screenshot_Enabler(MenuEntryTools *entry)
    {
        if (!g_manualScreenshotTrigger)
            Screenshot::IsEnabled = !Screenshot::IsEnabled;
    }

    static void     UpdateScreenshotText(void) {
        // Update entry
        const char *screens[3] = {"上画面", "下画面", "両画面"};

        g_screenshotEntry->name = ("スクリーンショット: " << Color::LimeGreen).append(KeysToString(Screenshot::Hotkeys));
        g_screenshotEntry->name += "\x18, " << Color::Orange;
        g_screenshotEntry->name.append(screens[(Screenshot::Screens & SCREENSHOT_BOTH) - 1]);

        u32 time = static_cast<u32>(Screenshot::Timer.AsSeconds());

        if (time)
        {
            g_screenshotEntry->name += ("\x18, " << Color::DeepSkyBlue << time);
            Screenshot::Screens |= 4; ///< TIMED flags
        }
        g_manualScreenshotTrigger = true;

        if (Screenshot::IsEnabled)
            g_screenshotEntry->Enable();
        else
            g_screenshotEntry->Disable();

        g_manualScreenshotTrigger = false;
    }

    static void     ScreenshotMenuCallback(void)
    {
        Keyboard    kb(Color::LimeGreen << "スクリーンショット設定\x18\n\n何を変更しますか?", { "画面", "キー", "タイマー", "名前", "保存先" });

        int choice;

        do
        {
            choice = kb.Open();

            switch (choice)
            {
            case 0: ///< Screens
            {
                GetScreenShotMode();
                break;
            }

            case 1: ///< Hotkeys
            {
                u32 keys = Screenshot::Hotkeys;

                (HotkeysModifier(keys, "スクリーンショットを撮るキーの組み合わせを選んでください。"))();

                if (keys != 0)
                    Screenshot::Hotkeys = keys;
                break;
            }

            case 2: ///< Timer
            {
                u32         current = static_cast<u32>(Screenshot::Timer.AsSeconds());
                Keyboard    keyboard(Color::LimeGreen << "スクリーンショットタイマー\x18\n\n 連続撮影する秒数を入力してください。\n\n 0でタイマー無効。\n\n"
                            << Color::Orange << " その間メニューは開けません。");

                keyboard.IsHexadecimal(false);
                keyboard.OnKeyboardEvent([](Keyboard &kb, KeyboardEvent &event)
                {
                    if (event.type == KeyboardEvent::CharacterAdded)
                    {
                        std::string &input = kb.GetInput();
                        u32  value;
                        stou32(input, value);

                        if (value > 120)
                            input = "120";
                    }
                });

                if (keyboard.Open(current, current) != -1)
                    Screenshot::Timer = Seconds(static_cast<float>(current));

                break;
            }

            case 3: ///< Name
            {
                Keyboard    nameKb(Color::LimeGreen << "スクリーンショット名\x18\n\n ファイル名を入力してください");
                std::string out;

                if (nameKb.Open(out, Screenshot::Prefix) != -1)
                     Screenshot::Prefix = out;
                break;
            }

            case 4: ///< Directory
            {
                std::string out;

                if (Utils::DirectoryPicker(out) == -1)
                    break;

                Screenshot::Path = std::move(out);
                if (Screenshot::Path[Screenshot::Path.size() - 1] != '/')
                    Screenshot::Path += '/';
                break;
            }

            default:
                break;
            }
        } while (choice != -1);

        UpdateScreenshotText();

        // Update file count
        Screenshot::UpdateFileCount();
    }
#endif

#if CTRPF_FEATURE_TOOLS_SETTINGS
    static void EditBacklight(MenuEntryTools *entry)
    {
        using LCDBacklight = Preferences::LCDBacklight;

        int             userchoice;
        u16             backlight;
        ScreenImpl *    screen;
        Keyboard        kb;
        std::string     triggerTop;
        std::string     triggerBottom;
        std::string&    message = kb.GetMessage();

        kb.DisplayTopScreen = true;
        while (true)
        {
            triggerTop = Preferences::Backlights[0].isEnabled ?
                            Color::Red << "上画面を無効化"
                          : Color::LimeGreen << "上画面を有効化";
            triggerBottom = Preferences::Backlights[1].isEnabled ?
                            Color::Red << "下画面を無効化"
                          : Color::LimeGreen << "下画面を有効化";

            message = "バックライト設定\n\n" \
                      " 設定する画面を選んでください\n\n" \
                      "  - 上画面: " + std::to_string(Preferences::Backlights[0].value) + ", " + (Preferences::Backlights[0].isEnabled ?
                            (std::string)Color::LimeGreen + "有効\n"
                          : (std::string)Color::Red + "無効\n") + ResetColor();

            message += "  - 下画面: " + std::to_string(Preferences::Backlights[1].value) + ", " + (Preferences::Backlights[1].isEnabled ?
                            (std::string)Color::LimeGreen + "有効\n"
                          : (std::string)Color::Red + "無効\n") + ResetColor();
            message += "\n\n \uE073HOMEメニューの「明るさ自動調整」を\n オフにしてください。";

            kb.Populate({triggerTop, "上画面", triggerBottom, "下画面"});
            userchoice = kb.Open();
            if (userchoice == -1)
                return;

            if (userchoice == 0 || userchoice == 2)
            {
                LCDBacklight *  backlights = Preferences::Backlights;

                backlights += userchoice == 2;
                backlights->isEnabled = !backlights->isEnabled;
                continue;
            }

            screen = userchoice == 3 ? ScreenImpl::Bottom : ScreenImpl::Top;
            backlight = screen->GetBacklight();
            kb.IsHexadecimal(false);
            message = "バックライト設定\n\n2〜1023の値を入力\n\n現在の値: ";
            message += Color::LimeGreen << backlight;

            if (kb.Open(backlight, backlight) != -1)
            {
                backlight = std::max(backlight, static_cast<u16>(2));
                backlight = std::min(backlight, static_cast<u16>(0x3FF));
                Preferences::Backlights[userchoice == 3].value = backlight;
            }
        }
    }
#endif

    void    PluginMenuTools::InitMenu(void)
    {
        // Main menu
        _mainMenu.Append(new MenuEntryTools("このプラグインについて", [] { g_mode = ABOUT; }, Icon::DrawAbout));

    #if CTRPF_FEATURE_HEX_EDITOR
        _hexEditorEntry = new MenuEntryTools("16進エディタ", [] { g_mode = HEXEDITOR; }, Icon::DrawGrid);
        _mainMenu.Append(_hexEditorEntry);
    #endif
    #if CTRPF_FEATURE_RAM_DUMPER
        _mainMenu.Append(new MenuEntryTools("RAMダンプ", [] { g_mode = GWRAMDUMP; }, Icon::DrawRAM));
    #endif
    #if CTRPF_FEATURE_SCREENSHOTS
        _mainMenu.Append(new MenuEntryTools("スクリーンショット", nullptr, Icon::DrawUnsplash, new u32(SCREENSHOT)));
    #endif
    #if CTRPF_FEATURE_TOOLS_MISC
        _mainMenu.Append(new MenuEntryTools("その他", nullptr, Icon::DrawMore, new u32(MISCELLANEOUS)));
    #endif
    #if CTRPF_FEATURE_TOOLS_SETTINGS
        _mainMenu.Append(new MenuEntryTools("設定", nullptr, Icon::DrawSettings, this));
    #else
        // Without the settings menu, its only remaining entry goes to the main menu
        _mainMenu.Append(new MenuEntryTools("メニューキーを変更", MenuHotkeyModifier, Icon::DrawGameController));
    #endif
        _mainMenu.Append(new MenuEntryTools("3DSの電源を切る", Shutdown, Icon::DrawShutdown));
        _mainMenu.Append(new MenuEntryTools("3DSを再起動", Reboot, Icon::DrawRestart));

    #if CTRPF_FEATURE_SCREENSHOTS
        // Screenshots menu
        _screenshotMenu.Append(new MenuEntryTools("スクリーンショット設定を変更", ScreenshotMenuCallback, Icon::DrawSettings));
        _screenshotMenu.Append((g_screenshotEntry = new MenuEntryTools( "スクリーンショット: " << Color::LimeGreen << KeysToString(Screenshot::Hotkeys)
                                << "\x18, " << Color::Orange << "両画面", Screenshot_Enabler, true)));
    #endif

    #if CTRPF_FEATURE_TOOLS_MISC
        // Miscellaneous menu
        _miscellaneousMenu.Append(new MenuEntryTools("読み込んだファイルを表示", _DisplayLoadedFiles, true));
        _miscellaneousMenu.Append(new MenuEntryTools("読み込んだファイルを書き出す", _WriteLoadedFiles, true));
        _miscellaneousMenu.Append(new MenuEntryTools("タッチカーソルを表示", [] { Preferences::Toggle(Preferences::DrawTouchCursor); }, true, Preferences::IsEnabled(Preferences::DrawTouchCursor)));
        _miscellaneousMenu.Append(new MenuEntryTools("タッチ座標を表示", [] { Preferences::Toggle(Preferences::DrawTouchPosition); }, true, Preferences::IsEnabled(Preferences::DrawTouchPosition)));
        _miscellaneousMenu.Append(new MenuEntryTools("上画面のFPSを表示", [] { Preferences::Toggle(Preferences::ShowTopFps); }, true, Preferences::IsEnabled(Preferences::ShowTopFps)));
        _miscellaneousMenu.Append(new MenuEntryTools("下画面のFPSを表示", [] { Preferences::Toggle(Preferences::ShowBottomFps); }, true, Preferences::IsEnabled(Preferences::ShowBottomFps)));
    #endif

    #if CTRPF_FEATURE_TOOLS_SETTINGS
        // Settings menu (UpdateSettings relies on the order of the entries)
        _settingsMenu.Append(new MenuEntryTools("メニューキーを変更", MenuHotkeyModifier, Icon::DrawGameController));

        _settingsMenu.Append(new MenuEntryTools("バックライト設定(実験的)", EditBacklight, false, false));
    #if CTRPF_FEATURE_FLOATING_BUTTON
        _settingsMenu.Append(new MenuEntryTools("フローティングボタンを使う", [] { Preferences::Toggle(Preferences::UseFloatingBtn); }, true, Preferences::IsEnabled(Preferences::UseFloatingBtn)));
    #endif

        _settingsMenu.Append(new MenuEntryTools("有効なコードを自動保存", [] { Preferences::Toggle(Preferences::AutoSaveCheats); }, true, Preferences::IsEnabled(Preferences::AutoSaveCheats)));
    #if CTRPF_FEATURE_FAVORITES
        _settingsMenu.Append(new MenuEntryTools("お気に入りを自動保存", [] { Preferences::Toggle(Preferences::AutoSaveFavorites); }, true, Preferences::IsEnabled(Preferences::AutoSaveFavorites)));
    #endif
        _settingsMenu.Append(new MenuEntryTools("起動時に有効なコードを自動読み込み", [] { Preferences::Toggle(Preferences::AutoLoadCheats); }, true, Preferences::IsEnabled(Preferences::AutoLoadCheats)));
    #if CTRPF_FEATURE_FAVORITES
        _settingsMenu.Append(new MenuEntryTools("起動時にお気に入りを自動読み込み", [] { Preferences::Toggle(Preferences::AutoLoadFavorites); }, true, Preferences::IsEnabled(Preferences::AutoSaveFavorites)));
    #endif
        _settingsMenu.Append(new MenuEntryTools("有効なコードを今読み込む", [] { Preferences::LoadSavedEnabledCheats(); }, nullptr));
    #if CTRPF_FEATURE_FAVORITES
        _settingsMenu.Append(new MenuEntryTools("お気に入りを今読み込む", [] { Preferences::LoadSavedFavorites(); }, nullptr));
    #endif
    #endif

        // Get strings x position
        g_textXpos[0] = (320 - Renderer::LinuxFontSize(g_ctrpfText)) / 2;
        g_textXpos[1] = (320 - Renderer::LinuxFontSize(g_copyrightText)) / 2;
    }

    bool    PluginMenuTools::operator()(EventList &eventList, Time &delta)
    {
    #if CTRPF_FEATURE_HEX_EDITOR
        if (g_mode == HEXEDITOR)
        {
            if (_hexEditor(eventList))
                g_mode = NORMAL;
            return (false);
        }
    #endif
        //u32 i = Preferences::IsEnabled(Preferences::UseFloatingBtn);
        if (g_mode == ABOUT)
        {
            if (!_abouttb.IsOpen())
                _abouttb.Open();
            else
                g_mode = NORMAL;
        }

    #if CTRPF_FEATURE_RAM_DUMPER
        if (g_mode == GWRAMDUMP)
        {
            _gatewayRamDumper();
            g_mode = NORMAL;
            return (false);
        }
    #endif

        // Process Event
        for (size_t i = 0; i < eventList.size(); i++)
            _ProcessEvent(eventList[i]);

        // Update
        _Update(delta);

        static Task task([](void *arg) -> s32
        {
            static_cast<PluginMenuTools *>(arg)->_RenderTop();
            return 0;
        }, static_cast<void *>(this), Task::AppCores);

        // Render Top
        //_RenderTop();
        task.Start();

        // Render Bottom
        _RenderBottom();

        task.Wait();

        // Check buttons
        bool exit = _exit || Window::BottomWindow.MustClose();
        _exit = false;
        return (exit);
    }

    void PluginMenuTools::TriggerHexEditor(bool isEnabled) const
    {
    #if CTRPF_FEATURE_HEX_EDITOR
        if (!isEnabled)
        {
            _hexEditorEntry->Hide();
        }
        else
            _hexEditorEntry->Show();
    #endif
    }

    /*
    ** Process Event
    *****************/
    void    PluginMenuTools::_ProcessEvent(Event &event)
    {
        if (_abouttb.IsOpen())
        {
            _abouttb.ProcessEvent(event);
            if (!_abouttb.IsOpen())
                SoundEngine::PlayMenuSound(SoundEngine::Event::CANCEL);
            return;
        }

        MenuItem    *item = nullptr;
        static int  selector = -1;

        int ret = _menu.ProcessEvent(event, &item);

    #if CTRPF_FEATURE_TOOLS_SETTINGS || CTRPF_FEATURE_TOOLS_MISC || CTRPF_FEATURE_SCREENSHOTS
        // Open a submenu
        if (ret == EntrySelected && item != nullptr)
        {
            void *arg = ((MenuEntryTools *)item)->GetArg();

            if (false) {}
        #if CTRPF_FEATURE_TOOLS_SETTINGS
            else if (arg == this)
            {
                selector = _menu._selector;
                _menu.Open(&_settingsMenu);
            }
        #endif
        #if CTRPF_FEATURE_TOOLS_MISC
            else if (arg != nullptr && *(u32 *)arg == MISCELLANEOUS)
            {
                selector = _menu._selector;
                _menu.Open(&_miscellaneousMenu);
            }
        #endif
        #if CTRPF_FEATURE_SCREENSHOTS
            else if (arg != nullptr &&  *(u32 *)arg == SCREENSHOT)
            {
                selector = _menu._selector;
                UpdateScreenshotText();
                _menu.Open(&_screenshotMenu);
            }
        #endif
        }
    #endif

        if (ret == MenuClose)
        {
            //MenuFolderImpl *cur = _menu.GetFolder();

            if (_menu.GetFolder() == &_mainMenu)
            {
                _exit = true;
                _menu.Open(&_mainMenu, selector);
            }
            else
                _menu.Open(&_mainMenu, selector);
        }
    }

    void PluginMenuTools::_RenderTopMenu(void)
    {

    }

    /*
    ** Render Top
    **************/

    void    PluginMenuTools::_RenderTop(void)
    {
        // Enable renderer
        Renderer::SetTarget(TOP);

        if(_abouttb.IsOpen())
        {
            _abouttb.Draw();
            return;
        }

      /*  // Window
        Window::TopWindow.Draw();

        // Title
        int posY = 25;
        int xx = Renderer::DrawSysString("ツール", 40, posY, 330, Color::Blank);
        Renderer::DrawLine(40, posY, xx, Color::Blank);*/

        _menu.Draw();
    }

    /*
    ** Render Bottom
    *****************/
    void    PluginMenuTools::_RenderBottom(void)
    {
        //const Color    &black = Color::Black;
        const Color    &blank = Color::White;
        //const Color    &dimGrey = Color::BlackGrey;

        // Enable renderer
        Renderer::SetTarget(BOTTOM);

        // Window
        Window::BottomWindow.Draw();

        // Draw Framework version
        {
            //static const char *version = VersionStr;
            static const char *tagVersion = TAG_VERSION;
            static const char *commit = COMMIT_HASH;
            static const char *compilationDate = COMPILE_DATE;

            int posY = 30, posYY = 50;
            Renderer::DrawString("CTRPluginFramework ビルド:",  30, posY, blank);
            Renderer::DrawLine(30, posY, 25 * 6, blank); posY += 10;
            Renderer::DrawString("バージョン: ",  30, posY, blank);    Renderer::DrawString(tagVersion,  100, posYY, blank);
            Renderer::DrawString("コミット: ",  30, posY, blank);     Renderer::DrawString(commit,  100, posYY, blank);
            Renderer::DrawString("ビルド日時: ",  30, posY, blank);   Renderer::DrawString(compilationDate,  100, posYY, blank);


            posY = 195;
            Renderer::DrawString(g_ctrpfText, g_textXpos[0], posY, Color::White);
            Renderer::DrawString(g_copyrightText, g_textXpos[1], posY, Color::White);
        }
    }

    /*
    ** Update
    ************/
    void    PluginMenuTools::_Update(Time delta)
    {
        /*
        ** Buttons
        *************/
        bool        isTouched = Touch::IsDown();
        IntVector   touchPos(Touch::GetPosition());

        Window::BottomWindow.Update(isTouched, touchPos);
    }
}
