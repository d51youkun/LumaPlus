#ifndef CTRPLUGINFRAMEWORKIMPL_CONFIG_HPP
#define CTRPLUGINFRAMEWORKIMPL_CONFIG_HPP

/*
** Build configuration of the library
**
** The Makefile passes every value below on the command line. Its defaults are the ones here, and a fork overrides
** them in Library/config.mk (see the Makefile). The defaults here only matter for builds without the Makefile.
**
** Features: 1 builds the feature, 0 leaves it out. A feature left out is not compiled (its source files are not
** built either), its menu entries and buttons are removed or locked, and the public functions that belong to it
** keep their signature but do nothing. The public headers never depend on these values.
**
** This header only uses the preprocessor, so that it can be included from C as well.
*/

// Action Replay: the code handler, the code editor, cheats.txt, and the "Action Replay" menu. Needs the hex editor.
#ifndef CTRPF_FEATURE_ACTION_REPLAY
#define CTRPF_FEATURE_ACTION_REPLAY 1
#endif

// Search: the RAM search engine and its menu. Needs the hex editor.
#ifndef CTRPF_FEATURE_SEARCH
#define CTRPF_FEATURE_SEARCH 1
#endif

// Hex editor (with the ARM disassembler): the Tools entry and Utils::OpenInHexEditor.
#ifndef CTRPF_FEATURE_HEX_EDITOR
#define CTRPF_FEATURE_HEX_EDITOR 1
#endif

// Game guide: the reader of the guide folder, and its home menu button.
#ifndef CTRPF_FEATURE_GAME_GUIDE
#define CTRPF_FEATURE_GAME_GUIDE 1
#endif

// Gateway RAM dumper: the Tools entry. Needs search (for the list of memory regions).
#ifndef CTRPF_FEATURE_RAM_DUMPER
#define CTRPF_FEATURE_RAM_DUMPER 1
#endif

// Screenshots: the screenshot hotkey (and its /Screenshots folder), the Tools submenu and the PluginMenu
// screenshot functions.
#ifndef CTRPF_FEATURE_SCREENSHOTS
#define CTRPF_FEATURE_SCREENSHOTS 1
#endif

// Tools > Miscellaneous: display or log the files the game opens, touch cursor and coordinates, FPS counters.
#ifndef CTRPF_FEATURE_TOOLS_MISC
#define CTRPF_FEATURE_TOOLS_MISC 1
#endif

// Tools > Settings: backlight, floating button, auto-save and auto-load of enabled entries and favorites. Without
// it, "Change menu hotkeys" is in the main Tools menu, and the settings it held keep their default (off).
#ifndef CTRPF_FEATURE_TOOLS_SETTINGS
#define CTRPF_FEATURE_TOOLS_SETTINGS 1
#endif

// Floating button: a touch button that opens the menu (enabled from Tools > Settings).
#ifndef CTRPF_FEATURE_FLOATING_BUTTON
#define CTRPF_FEATURE_FLOATING_BUTTON 1
#endif

// Backgrounds: TopBackground.bmp and BottomBackground.bmp drawn behind the menu windows.
#ifndef CTRPF_FEATURE_BACKGROUNDS
#define CTRPF_FEATURE_BACKGROUNDS 1
#endif

// Favorites: starring entries, the "Favorite" home menu button, and saving them.
#ifndef CTRPF_FEATURE_FAVORITES
#define CTRPF_FEATURE_FAVORITES 1
#endif

// Hotkeys settings: changing an entry's hotkeys from the home menu (the controller button), and saving them. Entries
// keep their hotkeys (MenuEntry::Hotkeys) either way.
#ifndef CTRPF_FEATURE_HOTKEYS_SETTINGS
#define CTRPF_FEATURE_HOTKEYS_SETTINGS 1
#endif

// Default home menu layout (PluginMenu's menuType 0): the mode buttons (Favorite, Game Guide, Search, Action Replay)
// and the entry buttons (favorite, info, keyboard, hotkeys) on the bottom screen. Without it every menu uses the
// layout of menuType 1 (the note of the selected entry on the bottom screen, and the Tools button), whatever menuType
// the plugin passes, favorites, the game guide, search, Action Replay and the hotkeys settings can't be opened then.
#ifndef CTRPF_FEATURE_HOME_TYPE0_LAYOUT
#define CTRPF_FEATURE_HOME_TYPE0_LAYOUT 1
#endif

// CRO hook: a hook on the game's CRO loading function (found by a pattern at boot), which runs the enabled entries
// and Action Replay codes when the game loads a CRO.
#ifndef CTRPF_FEATURE_CRO_HOOK
#define CTRPF_FEATURE_CRO_HOOK 1
#endif

// Built-in RomFS: when the plugin loader passes a file with the plugin's built-in data
// (PluginHeader::builtinDataFileHandle), mount it and serve the "romfs:" paths of File and
// Directory from it (read-only).
#ifndef CTRPF_FEATURE_ROMFS
#define CTRPF_FEATURE_ROMFS 1
#endif

/*
** Settings
*/

// Task scheduler layout. 0: workers on every core (two on the application core, one on the system core, one on the
// New 3DS' third core), each task runs on the cores its affinity allows. 1: two workers on the application core
// only, at CTRPF_SCHEDULER_APPCORE_PRIORITY, and every task runs there whatever its affinity.
#ifndef CTRPF_SCHEDULER_APPCORE_ONLY
#define CTRPF_SCHEDULER_APPCORE_ONLY 0
#endif

// Priority of the workers with CTRPF_SCHEDULER_APPCORE_ONLY.
#ifndef CTRPF_SCHEDULER_APPCORE_PRIORITY
#define CTRPF_SCHEDULER_APPCORE_PRIORITY 0x20
#endif

// Stack size of each worker, unless the plugin defines GetTaskWorkerStackSize.
#ifndef CTRPF_SCHEDULER_STACK_SIZE
#define CTRPF_SCHEDULER_STACK_SIZE 0x1000
#endif

// Affinity of the library's own threads (the plugin's main thread and the GSP interrupt receiver):
// -1 any core, -2 the process' default core.
#ifndef CTRPF_INTERNAL_THREAD_AFFINITY
#define CTRPF_INTERNAL_THREAD_AFFINITY -1
#endif

// Notify (OSD) when the settings file (CTRPFData.bin) has another version and the defaults are used instead.
#ifndef CTRPF_CONFIG_MISMATCH_NOTIFY
#define CTRPF_CONFIG_MISMATCH_NOTIFY 1
#endif

// Size of the pool behind System::Heap (Heap::Alloc), taken from the plugin's heap at boot. Search uses most of it.
// 0: no pool, Heap::Alloc uses the plugin's heap (malloc) directly.
#ifndef CTRPF_SYSTEM_HEAP_SIZE
#define CTRPF_SYSTEM_HEAP_SIZE 0x100000
#endif

/*
** Dependencies
*/

#if CTRPF_FEATURE_ACTION_REPLAY && !CTRPF_FEATURE_HEX_EDITOR
#error "CTRPF_FEATURE_ACTION_REPLAY needs CTRPF_FEATURE_HEX_EDITOR (the code editor opens it)"
#endif

#if CTRPF_FEATURE_SEARCH && !CTRPF_FEATURE_HEX_EDITOR
#error "CTRPF_FEATURE_SEARCH needs CTRPF_FEATURE_HEX_EDITOR (the results open in it)"
#endif

#if CTRPF_FEATURE_RAM_DUMPER && !CTRPF_FEATURE_SEARCH
#error "CTRPF_FEATURE_RAM_DUMPER needs CTRPF_FEATURE_SEARCH (it lists the memory regions)"
#endif

#endif
