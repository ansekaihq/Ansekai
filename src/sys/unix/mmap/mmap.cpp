#include "sys/unix/mmap/mmap.hpp"

/**
 * Usings
 */
using Mmap = sys::unix::mmap::Mmap;

void *Mmap::CreateMmap(ssize_t size)
{
    void *area = ::mmap(NULL, size,
                        PROT_READ | PROT_WRITE,
                        MAP_PRIVATE | MAP_ANONYMOUS | MAP_HUGETLB,
                        -1, 0);

    if (area == MAP_FAILED)
    {
        fmt::println("err map");
        return nullptr;
    }

    return area;
}