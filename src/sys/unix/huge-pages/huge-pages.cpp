#include "sys/unix/huge-pages/huge-pages.hpp"

/**
 * Usings
 */
using HugePages = sys::unix::huge_pages::HugePages;

int HugePages::NrHugePages()
{
    std::ifstream nr_free_hugepages("/sys/kernel/mm/hugepages/hugepages-2048kB/free_hugepages");
    if (nr_free_hugepages.is_open())
    {
        // Number Free Huge Pages
        long nr_fgp = 0;
        nr_free_hugepages >> nr_fgp;

        return nr_fgp;
    }

    return 0;
}