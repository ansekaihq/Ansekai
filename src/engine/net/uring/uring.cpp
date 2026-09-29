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

    unsigned int flags = 0;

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

    if (!success && thread_->GetThreadId() == 0)
        fmt::println("{} Zero Copy RX uring can't run on this machine, switching fallback (Read Fixed).",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName));

    if (!success)
    {
        // I should adjust size according to ram (Fix After)
        size_t buffer_size = 4096;
        size_t buffer_count = 100000;
        size_t total_pool_size = buffer_size * buffer_count;

        void *area = Mmap::CreateMmap(total_pool_size, false);

        char *base_ptr = static_cast<char *>(area);

        std::vector<struct iovec> iovecs(buffer_count);
        for (size_t i = 0; i < buffer_count; ++i)
        {
            iovecs[i].iov_base = base_ptr + (i * buffer_size);
            iovecs[i].iov_len = buffer_size;
        }

        io_uring_register_buffers(&uring_, iovecs.data(), buffer_count);
    }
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
    ssize_t size = (1024 * 1024 * 256); // I should adjust size according to ram (Fix After)

    void *area = Mmap::CreateMmap(size, true);

    struct io_uring_zcrx_area_reg area_reg = {
        .addr = (__u64)(uintptr_t)area,
        .len = size,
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

        munmap(area, size);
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