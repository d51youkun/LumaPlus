#ifndef CTRPLUGINFRAMEWORKIMPL_SYSTEM_ROMFS_HPP
#define CTRPLUGINFRAMEWORKIMPL_SYSTEM_ROMFS_HPP

#include "types.h"
#include "CTRPluginFrameworkImpl/Config.hpp"

#include <string>
#include <vector>

namespace CTRPluginFramework
{
    class RomFS
    {
    public:
        struct Entry
        {
            bool        isDirectory;
            std::string name;
        };

    #if CTRPF_FEATURE_ROMFS
        // Mount the RomFS in the file behind handle (0: nothing to mount)
        static void     Initialize(Handle handle);

        static bool     IsMounted(void);

        // Whether path is in the RomFS (always false when it isn't mounted). out is then the normalized absolute
        // path ("romfs:/dir/file", no repeated or trailing '/').
        static bool     ResolvePath(const std::string &path, std::string &out);

        // Find a file (a path from ResolvePath), its data's offset in the handle and its size. Returns a File::OPResult.
        static int      OpenFile(const std::string &path, u64 &offset, u64 &size);
        // Read from a file's data (offset and size from OpenFile), up to its end. Returns 0 or an error from FS.
        static int      ReadFile(u64 dataOffset, u64 dataSize, u64 offset, void *buffer, u32 length, u32 &read);

        // Stat the path, 0: doesn't exist, 1: file, 2: directory
        static int      Stat(const std::string &path);
        // Get children of a directory. Returns 0 or Directory::INVALID_PATH.
        static int      ListDirectory(const std::string &path, std::vector<Entry> &entries);
    #else
        static void     Initialize(Handle handle) { (void)handle; }
        static bool     IsMounted(void) { return false; }
        static bool     ResolvePath(const std::string &, std::string &) { return false; }
        static int      OpenFile(const std::string &, u64 &, u64 &) { return -1; }
        static int      ReadFile(u64, u64, u64, void *, u32, u32 &read) { read = 0; return -5; }
        static int      Stat(const std::string &) { return 0; }
        static int      ListDirectory(const std::string &, std::vector<Entry> &) { return -1; }
    #endif
    };
}

#endif
