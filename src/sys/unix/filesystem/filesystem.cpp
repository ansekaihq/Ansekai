#include "sys/unix/filesystem/filesystem.hpp"

/**
 * Usings
 */
using Filesystem = sys::unix::filesystem::Filesystem;

/**
 * Create Filesystem
 */
Filesystem Filesystem::Get(std::string_view path)
{
    Filesystem fs;

    std::error_code ec;
    auto info = std::filesystem::space(path.data(), ec);

    if (ec)
    {
        return fs;
    }

    fs.total_size_ = info.available;
    fs.free_size_ = info.free;

    return fs;
}

/**
 * Base Functions
 * Get Total Disk Size
 */
double Filesystem::GetTotalSize()
{
    return total_size_;
}

/**
 * Get Free Size on the Disk
 */
double Filesystem::GetFreeSize()
{
    return free_size_;
}