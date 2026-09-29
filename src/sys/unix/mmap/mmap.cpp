#include "sys/unix/mmap/mmap.hpp"

/**
 * Usings
 */
using Mmap = sys::unix::mmap::Mmap;

void *Mmap::CreateMmap(ssize_t size, bool on_ram)
{
    /**
     * Mmap will run on filesystem
     */
    if (!on_ram)
    {
        int fd = open("/dev/shm/anteiku-rx.stream", O_RDWR | O_CREAT | O_TRUNC, 0644);
        if (fd == -1)
        {
            fmt::println("err"); // Fix After
            return nullptr;
        }

        if (ftruncate(fd, size) == -1)
        {
            fmt::println("err 2"); // Fix After
            close(fd);
            return nullptr;
        }

        void *area = ::mmap(NULL, size,
                            PROT_READ | PROT_WRITE,
                            MAP_SHARED,
                            fd, 0);

        return area;
    }

    /**
     * Fix After
     */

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