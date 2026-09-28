#include "engine/net/uring/uring.hpp"

/**
 * Usings
 */
using Config = config::Config;
using Uring = engine::net::uring::Uring;
using Mmap = sys::unix::mmap::Mmap;
using Nic = sys::unix::Nic;

/**
 * Constructor
 */
Uring::Uring(engine::thread::Thread *thread)
{
    thread_ = thread;

    unsigned int flags;

    if (Config::GetZeroCopyRX())
    {
        flags = IORING_SETUP_SINGLE_ISSUER | IORING_SETUP_DEFER_TASKRUN;
    }

    int ret = io_uring_queue_init(
        Config::GetQueueDepth(),
        &uring_,
        flags); // Fix After

    if (ret < 0)
        fmt::println("{} An error occurred while setting up uring: {}",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName),
                     std::strerror(-ret));

    bool success = false;

    if (Config::GetZeroCopyRX())
    {
        if (SetupZCRX())
            success = true;
    }
    else
    {

        success = true;
    }

    if (success && thread_->GetThreadId() == 0)
        fmt::println("{} Zero Copy RX uring can't run on this machine, trying fallback (Read Fixed).",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName));
}

/**
 * Get IO Uring
 */
struct io_uring *Uring::GetUring()
{
    return &uring_;
}

// =============================
// ========== PRIVATE ==========
// =============================
bool Uring::SetupZCRX()
{
    void *area = Mmap::CreateMmap();

    struct io_uring_zcrx_area_reg area_reg = {
        .addr = (__u64)(uintptr_t)area,
        .len = (1024 * 1024 * 8),
        .rq_area_token = 0,
        .flags = 0};

    struct io_uring_zcrx_ifq_reg ifq_reg = {
        .if_idx = if_nametoindex(Nic::GetDefaultInterface().data()),
        .rq_entries = Config::GetQueueDepth(),
        .flags = 0,
        .area_ptr = (__u64)(uintptr_t)&area_reg};

    if (ifq_reg.if_idx == 0)
    {
        fmt::println("{} Anteiku is can't found an valid network interface on your machine!",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName));

        munmap(&area, (1024 * 1024 * 8));
        io_uring_queue_exit(&uring_);

        return false;
    }

    int ret = syscall(__NR_io_uring_register,
                      uring_.ring_fd,
                      IORING_REGISTER_ZCRX_IFQ,
                      &ifq_reg,
                      1);

    if (ret < 0)
    {
        fmt::println("{} An error occurred while register io uring: {}",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName),
                     std::strerror(-ret));

        return false;
    }

    return true;
}