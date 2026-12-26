#pragma once

#include <optional>
#include <string.h>

extern "C"
{
#include <3ds/result.h>
#include <3ds/services/fs.h>
#include <3ds/svc.h>
#include <3ds/types.h>
#include <3ds/util/utf.h>
}

namespace util
{
// Luma+: UTF-8 path -> PATH_UTF16 in caller-provided storage, so Japanese
// folder names work (PATH_ASCII would mangle them).
inline bool MakePath(const char *path, u16 *storage, std::size_t storageUnits, FS_Path &out)
{
    ssize_t units = utf8_to_utf16(storage, reinterpret_cast<const uint8_t *>(path), storageUnits - 1);
    if(units < 0 || units > static_cast<ssize_t>(storageUnits - 1))
        return false;
    storage[units] = 0;
    out = fsMakePath(PATH_UTF16, storage);
    return true;
}

// A small wrapper to make forgetting to close a file and
// to check read lengths impossible.
class File
{
public:
    File() = default;
    File(const File &other) = delete;
    File &operator=(const File &) = delete;
    File(File &&other) { *this = std::move(other); }
    File &operator=(File &&other)
    {
        std::swap(m_handle, other.m_handle);
        return *this;
    }

    ~File() { Close(); }

    bool Close()
    {
        const bool ok = !m_handle || R_SUCCEEDED(FSFILE_Close(*m_handle));
        if(ok)
            m_handle = std::nullopt;
        return ok;
    }

    bool Open(const char *path, int open_flags, FS_ArchiveID archive_id = ARCHIVE_SDMC)
    {
        const FS_Path archive_path = {PATH_EMPTY, 1, ""};
        u16 storage[256];
        FS_Path file_path;
        if(!MakePath(path, storage, sizeof(storage) / sizeof(storage[0]), file_path))
            return false;
        Handle handle;
        const bool ok = R_SUCCEEDED(FSUSER_OpenFileDirectly(&handle, archive_id, archive_path,
                                                            file_path, open_flags, 0));
        if(ok)
            m_handle = handle;
        return ok;
    }

    bool Read(void *buffer, u32 size, u64 offset)
    {
        u32 bytes_read = 0;
        const Result res = FSFILE_Read(*m_handle, &bytes_read, offset, buffer, size);
        return R_SUCCEEDED(res) && bytes_read == size;
    }

    std::optional<u64> GetSize() const
    {
        u64 size;
        if(!R_SUCCEEDED(FSFILE_GetSize(*m_handle, &size)))
            return std::nullopt;
        return size;
    }

private:
    std::optional<Handle> m_handle;
};

}  // namespace util
