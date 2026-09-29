#include "engine/net/uring/uring.hpp"

/**
 * Usings
 */
using Config = config::Config;
using Uring = engine::net::uring::Uring;
using Filesystem = sys::unix::filesystem::Filesystem;
using Mmap = sys::unix::mmap::Mmap;
using Nic = sys::unix::Nic;

/**
 * Constructor
 */
Uring::Uring(engine::thread::Thread *thread)
{
    thread_ = thread;

    buffer_size_ = 4096;
    buffer_count_ = (Filesystem::Get("/dev/shm/").GetFreeSize() / 8) / buffer_size_;

    if (buffer_count_ > 1)
    {
        int leading_zeros = __builtin_clzll(buffer_count_);
        buffer_count_ = 1ULL << (63 - leading_zeros);
    }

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
        size_t total_pool_size = buffer_size_ * buffer_count_;

        void *area = Mmap::CreateMmap(total_pool_size, false);
        int ret = madvise(area, total_pool_size, MADV_HUGEPAGE);

        if (ret < 0)
            fmt::println("err");
        else
            fmt::println("success");

        struct iovec iov;
        iov.iov_base = area;
        iov.iov_len = total_pool_size;

        ret = io_uring_register_buffers(&uring_, &iov, 1);
        if (ret < 0)
        {
            fmt::println("err 2");
            return;
        }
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

    area_ = Mmap::CreateMmap(size, true);

    struct io_uring_zcrx_area_reg area_reg = {
        .addr = (__u64)(uintptr_t)area_,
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

        munmap(area_, size);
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