#include "sys/unix/mmap/mmap.hpp"

/**
 * Usings
 */
using Mmap = sys::unix::mmap::Mmap;
using HugePages = sys::unix::huge_pages::HugePages;

void *Mmap::CreateMmap(ssize_t size)
{
    int flags = MAP_PRIVATE | MAP_ANONYMOUS;

    if (HugePages::NrHugePages() > 0)
        flags |= MAP_HUGETLB | MAP_HUGE_2MB;

    void *area = ::mmap(NULL, size,
                        PROT_READ | PROT_WRITE,
                        flags,
                        -1, 0);

    if (area == MAP_FAILED)
    {
        fmt::println("err map");
        return nullptr;
    }

    return area;
}