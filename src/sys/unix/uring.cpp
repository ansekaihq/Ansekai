#include "sys/unix/uring.hpp"

/**
 * Usings
 */
using Uring = sys::unix::Uring;

bool Uring::CheckKernelSupportedUringCalls()
{
    /**
     * Init ring
     */
    struct io_uring ring;
    int res = io_uring_queue_init(8, &ring, 0);

    if (res < 0)
    {
        fmt::println("{} Your Kernel is not support io_uring interface.",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName));

        return false;
    }

    /**
     * Close the ring
     */
    io_uring_queue_exit(&ring);

    return true;
}