#include "sys/unix/nic.hpp"

/**
 * Usings
 */
using Nic = sys::unix::Nic;

std::string Nic::GetDefaultInterface()
{
    std::ifstream file("/proc/net/route");
    std::string line;

    if (!std::getline(file, line))
        return "";

    while (std::getline(file, line))
    {
        std::istringstream iss(line);
        std::string iface, destination;
        iss >> iface >> destination;

        if (destination == "00000000")
        {
            return iface;
        }
    }

    return "";
}

bool Nic::CheckNICIsSupportedZCRX()
{
    /**
     * Init ring
     */
    struct io_uring ring;
    io_uring_queue_init(8, &ring, 0);

    /**
     * Create an sqe
     */
    struct io_uring_sqe *sqe = io_uring_get_sqe(&ring);

    /**
     * Prepare an Zero Copy RX Call for Nic driver is support or not
     */
    io_uring_prep_rw(IORING_OP_RECV_ZC, sqe, 2, NULL, 0, 0);
    io_uring_submit(&ring);

    /**
     * Wait new Completion and take Completion
     */
    struct io_uring_cqe *cqe;
    io_uring_wait_cqe(&ring, &cqe);

    int res = cqe->res;

    /**
     * Close the ring
     */
    io_uring_queue_exit(&ring);

    if (res == -22)
    {
        fmt::println("{} Your NIC Driver is not support Zero Copy RX (Recv/Read), using fallback (Read Fixed).",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName));
        return false;
    }

    return true;
}