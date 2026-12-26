// Luma+ default plugin (default.3gx)
//
// Written for Luma+ from scratch; it only links against libctrpf
// (CTRPluginFramework, The Pixellizer Group - see the LICENSE.txt in
// ../libctrpf, which is kept unchanged). No BlankTemplate code is used.
//
// What it does: opens the CTRPF menu (SELECT by default). Cheat codes
// come from the Action Replay engine in libctrpf, which reads, in order:
//   1. /チート/<TitleID>.txt
//   2. /cheats/<TitleID>.txt
//   3. cheats.txt next to the plugin data (ActionReplay/<TitleID>/)
// Cheat files must be UTF-8 (a BOM is tolerated). Japanese cheat and
// folder names are drawn with the console's shared system font.

#include <3ds.h>
#include "csvc.h"
#include <CTRPluginFramework.hpp>

#include <vector>

namespace CTRPluginFramework
{
    namespace
    {
        // Some games disable the touchscreen while scanning amiibo over
        // NFC, which also blocks the plugin menu. Find the instruction
        // sequence that does it in the NFC system module and NOP the
        // call out; running this a second time restores the original
        // instruction. The byte pattern is the well-known one used for
        // this patch; the surrounding code is written for Luma+.
        u32 *g_nfcPatchAddress = nullptr;
        u32  g_nfcOriginal     = 0;

        void ToggleNfcTouchscreenPatch(void)
        {
            if (g_nfcPatchAddress != nullptr && g_nfcOriginal != 0)
            {
                *g_nfcPatchAddress = g_nfcOriginal;
                return;
            }

            static const std::vector<u32> pattern =
            {
                0xE59F10C0, 0xE5840004, 0xE5841000, 0xE5DD0000,
                0xE5C40008, 0xE28DD03C, 0xE8BD80F0, 0xE5D51001,
                0xE1D400D4, 0xE3510003, 0x159F0034, 0x1A000003
            };

            Handle process = 0;
            if (R_FAILED(svcOpenProcess(&process, 16))) // NFC process
                return;

            s64 textSize = 0;
            s64 textAddr = 0;
            svcGetProcessInfo(&textSize, process, 0x10002);
            svcGetProcessInfo(&textAddr, process, 0x10005);

            if (R_SUCCEEDED(svcMapProcessMemoryEx(CUR_PROCESS_HANDLE, 0x14000000,
                                                  process, static_cast<u32>(textAddr),
                                                  static_cast<u32>(textSize), static_cast<MapExFlags>(0))))
            {
                u32 *found = reinterpret_cast<u32 *>(
                    Utils::Search<u32>(0x14000000, static_cast<u32>(textSize), pattern));
                if (found != nullptr)
                {
                    g_nfcOriginal     = found[13];
                    g_nfcPatchAddress = reinterpret_cast<u32 *>(PA_FROM_VA(found + 13));
                    found[13]         = 0xE1A00000; // NOP
                }
                svcUnmapProcessMemoryEx(CUR_PROCESS_HANDLE, 0x14000000,
                                        static_cast<u32>(textSize));
            }
            svcCloseHandle(process);
        }
    }

    // Called by libctrpf before the game starts.
    void PatchProcess(FwkSettings &settings)
    {
        (void)settings;
        ToggleNfcTouchscreenPatch();
    }

    int main(void)
    {
        // Version must match lumaplus.plgInfo (1.1.0).
        PluginMenu *menu = new PluginMenu(
            "アクションリプレイ", 1, 1, 0,
            "Luma+ 標準プラグイン 1.1.0\n"
            "\n"
            "ゲーム起動時に /チート/<ゲーム名> <タイトルID>/ フォルダが\n"
            "自動で作られます。そこにチートのtxtを入れると\n"
            "最優先で読み込まれます。\n"
            "\n"
            "チートコードは次の順で読み込まれます。\n"
            "1. /チート/<ゲーム名> <タイトルID>/ 内のtxt\n"
            "2. /チート/<タイトルID>.txt\n"
            "3. /cheats/<タイトルID>.txt\n"
            "4. プラグインデータ内の cheats.txt\n"
            "\n"
            "チートファイルはUTF-8で書いてください。\n"
            "日本語のチート名・フォルダ名が使えます。\n"
            "\n"
            "Powered by CTRPluginFramework\n"
            "Copyright (c) The Pixellizer Group");

        menu->SynchronizeWithFrame(true);
        menu->Run();

        // Note: libctrpf frees the menu itself when Run() returns;
        // deleting it here again would double-free.
        return 0;
    }
}
