#include "CTRPluginFrameworkImpl/System/RomFS.hpp"
#include "CTRPluginFrameworkImpl/System/FSPath.hpp"
#include "CTRPluginFramework/System/File.hpp"
#include "CTRPluginFramework/System/Lock.hpp"

#include "3ds.h"

#include <cstdlib>
#include <cstring>

namespace CTRPluginFramework
{
    // Level 3 RomFS parser (libctru's romfs_header, romfs_dir and romfs_file).
    static Handle           g_handle = 0;
    static u64              g_fileDataOffset = 0;
    static u8               *g_dirTable = nullptr;
    static u8               *g_fileTable = nullptr;
    static u32              g_dirTableSize = 0;
    static u32              g_fileTableSize = 0;

    static const char       g_prefix[] = "romfs:";
    static constexpr u32    g_prefixLength = sizeof(g_prefix) - 1;
    static constexpr u32    g_none = ~0U;

    template <typename T>
    static const T  *GetEntry(const u8 *table, u32 tableSize, u32 offset)
    {
        if (offset >= tableSize || tableSize - offset < sizeof(T))
            return nullptr;

        const T *entry = reinterpret_cast<const T *>(table + offset);

        return entry->nameLen <= tableSize - offset - sizeof(T) ? entry : nullptr;
    }

    static const romfs_dir  *GetDir(u32 offset)
    {
        return GetEntry<romfs_dir>(g_dirTable, g_dirTableSize, offset);
    }

    static const romfs_file *GetFile(u32 offset)
    {
        return GetEntry<romfs_file>(g_fileTable, g_fileTableSize, offset);
    }

    // Compare a UTF-16 entry name with a UTF-8 path component
    static bool     NameEquals(const u16 *name, u32 nameLength, const char *component, u32 length)
    {
        const u16   *nameEnd = name + nameLength / 2;
        const u8    *str = reinterpret_cast<const u8 *>(component);
        const u8    *strEnd = str + length;

        while (name < nameEnd && str < strEnd)
        {
            u32     a, b;
            ssize_t units = decode_utf16(&a, name);

            if (units <= 0)
                return false;
            name += units;
            units = decode_utf8(&b, str);
            if (units <= 0 || a != b)
                return false;
            str += units;
        }
        return name == nameEnd && str == strEnd;
    }

    static void     NameToUTF8(std::string &out, const u16 *name, u32 nameLength)
    {
        const u16   *nameEnd = name + nameLength / 2;
        u8          buffer[4];

        while (name < nameEnd)
        {
            u32     code;
            ssize_t units = decode_utf16(&code, name);

            if (units <= 0)
                break;
            name += units;
            units = encode_utf8(buffer, code);
            if (units <= 0)
                break;
            out.append(reinterpret_cast<char *>(buffer), units);
        }
    }

    // Find the entry at path. Returns 0 if there's none, 1 for a file, 2 for a directory.
    static int      Find(const char *path, const romfs_dir *&dir, const romfs_file *&file)
    {
        const romfs_dir *current = GetDir(0);

        while (current != nullptr && *path)
        {
            const char  *slash = std::strchr(path, '/');
            u32         length = slash ? slash - path : std::strlen(path);
            const char  *next = slash ? slash + 1 : path + length;

            if (length == 2 && path[0] == '.' && path[1] == '.')
                current = GetDir(current->parent);
            else if (length != 1 || path[0] != '.')
            {
                const romfs_dir *found = nullptr;

                for (u32 offset = current->childDir; offset != g_none;)
                {
                    const romfs_dir *child = GetDir(offset);

                    if (child == nullptr)
                        break;
                    if (NameEquals(child->name, child->nameLen, path, length))
                    {
                        found = child;
                        break;
                    }
                    offset = child->sibling;
                }

                if (found == nullptr)
                {
                    if (*next)
                        return 0;

                    for (u32 offset = current->childFile; offset != g_none;)
                    {
                        const romfs_file *entry = GetFile(offset);

                        if (entry == nullptr)
                            return 0;
                        if (NameEquals(entry->name, entry->nameLen, path, length))
                        {
                            file = entry;
                            return 1;
                        }
                        offset = entry->sibling;
                    }
                    return 0;
                }
                current = found;
            }
            path = next;
        }

        dir = current;
        return current != nullptr ? 2 : 0;
    }

    static int      Find(const std::string &path, const romfs_dir *&dir, const romfs_file *&file)
    {
        return Find(path.c_str() + g_prefixLength + 1, dir, file);
    }

    void    RomFS::Initialize(Handle handle)
    {
        romfs_header    header;
        u32             read = 0;

        if (handle == 0
            || R_FAILED(FSFILE_Read(handle, &read, 0, &header, sizeof(header))) || read != sizeof(header)
            || header.headerSize != sizeof(header))
            return;

        u8  *dirTable = static_cast<u8 *>(::malloc(header.dirTableSize));
        u8  *fileTable = static_cast<u8 *>(::malloc(header.fileTableSize));

        if (dirTable == nullptr || fileTable == nullptr
            || R_FAILED(FSFILE_Read(handle, &read, header.dirTableOff, dirTable, header.dirTableSize)) || read != header.dirTableSize
            || R_FAILED(FSFILE_Read(handle, &read, header.fileTableOff, fileTable, header.fileTableSize)) || read != header.fileTableSize)
        {
            ::free(dirTable);
            ::free(fileTable);
            return;
        }

        g_dirTable = dirTable;
        g_fileTable = fileTable;
        g_dirTableSize = header.dirTableSize;
        g_fileTableSize = header.fileTableSize;
        g_fileDataOffset = header.fileDataOff;
        g_handle = handle;
    }

    bool    RomFS::IsMounted(void)
    {
        return g_handle != 0;
    }

    bool    RomFS::ResolvePath(const std::string &path, std::string &out)
    {
        if (g_handle == 0)
            return false;

        const char  *rest;
        std::string relative;

        if (path.compare(0, g_prefixLength, g_prefix) == 0)
            rest = path.c_str() + g_prefixLength;
        else
        {
            // Handle working directory cases
            if (path.empty() || path[0] == '/' || path.find(':') != std::string::npos)
                return false;

            Lock    lock(FSPath::FSMutex);

            const std::string &cwd = FSPath::CurrentWorkingDirectory;

            if (cwd.compare(0, g_prefixLength, g_prefix) != 0)
                return false;
            relative = cwd.substr(g_prefixLength) + "/" + path;
            rest = relative.c_str();
        }

        // Remove repeated '/' (and a trailing one)
        out = "romfs:/";
        for (; *rest; ++rest)
        {
            if (*rest != '/' || out.back() != '/')
                out += *rest;
        }
        if (out.size() > g_prefixLength + 1 && out.back() == '/')
            out.pop_back();
        return true;
    }

    int     RomFS::OpenFile(const std::string &path, u64 &offset, u64 &size)
    {
        const romfs_dir     *dir;
        const romfs_file    *file;

        if (Find(path, dir, file) != 1)
            return File::INVALID_PATH;

        offset = g_fileDataOffset + file->dataOff;
        size = file->dataSize;
        return File::SUCCESS;
    }

    int     RomFS::ReadFile(u64 dataOffset, u64 dataSize, u64 offset, void *buffer, u32 length, u32 &read)
    {
        read = 0;
        if (offset >= dataSize)
            return File::SUCCESS;
        if (length > dataSize - offset)
            length = dataSize - offset;

        return FSFILE_Read(g_handle, &read, dataOffset + offset, buffer, length);
    }

    int     RomFS::Stat(const std::string &path)
    {
        const romfs_dir     *dir;
        const romfs_file    *file;

        return Find(path, dir, file);
    }

    int     RomFS::ListDirectory(const std::string &path, std::vector<Entry> &entries)
    {
        const romfs_dir     *dir;
        const romfs_file    *file;

        if (Find(path, dir, file) != 2)
            return -1;

        for (u32 offset = dir->childDir; offset != g_none;)
        {
            const romfs_dir *child = GetDir(offset);

            if (child == nullptr)
                break;
            entries.push_back(Entry{ true, "" });
            NameToUTF8(entries.back().name, child->name, child->nameLen);
            offset = child->sibling;
        }

        for (u32 offset = dir->childFile; offset != g_none;)
        {
            const romfs_file *child = GetFile(offset);

            if (child == nullptr)
                break;
            entries.push_back(Entry{ false, "" });
            NameToUTF8(entries.back().name, child->name, child->nameLen);
            offset = child->sibling;
        }
        return 0;
    }
}
