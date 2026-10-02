#include "engine/net/uring/uring.hpp"

/**
 * Usings
 */
using Config = config::Config;
using Uring = engine::net::uring::Uring;
using Mmap = sys::unix::mmap::Mmap;
using Nic = sys::unix::Nic;
using HugePages = sys::unix::huge_pages::HugePages;

/**
 * Constructor
 */
Uring::Uring(engine::thread::Thread *thread)
{
    thread_ = thread;
    unsigned int flags = 0;

    /**
     * Every page is 2MB
     * Our every buffer will be 4KB
     * 2MB / 4KB = 512
     * Fill Every Page with FreePages * 512
     */
    buffer_size_ = 4096;
    buffer_count_ = (HugePages::NrHugePages() == 0
                         ? (Config::GetRam() / 6) / buffer_size_ / Config::GetConcurrentThreadCount()
                         : (HugePages::NrHugePages()) * ((2ULL << 20) / buffer_size_)) /
                    Config::GetConcurrentThreadCount();

    /**
     * Huge Page Nr = 512
     * (2ULL << 20) = 2 MB / buffer_size (4096) = 512
     * 2 MB / 4096 KB = 512
     * 512 * 512 = 262144 block (every 4096 KB)
     * 262144 * 4096 = 1 GB
     * 512 * 2 MB = 1 GB
     * So thats true
     */

    if (buffer_count_ > 1)
    {
        int leading_zeros = __builtin_clzll(buffer_count_);
        buffer_count_ = 1ULL << (63 - leading_zeros);
    }

    if (thread_->GetThreadId() == 0)
        fmt::println("{} Anteiku has allocated {} GB for RX pool.",
                     fmt::format(fg(fmt::color::green) | fmt::emphasis::bold, "{}", kName),
                     (float(buffer_count_ * buffer_size_) / (1024 * 1024 * 1024)) * Config::GetConcurrentThreadCount());

    if (Config::GetZeroCopyRX())
    {
        flags = IORING_SETUP_SINGLE_ISSUER | IORING_SETUP_DEFER_TASKRUN;
    }

    int ret = io_uring_queue_init(
        Config::GetQueueDepth(),
        &uring_,
        flags);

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
        void *area = Mmap::CreateMmap(total_pool_size);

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
            fmt::println("err 2 {}", ret);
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
    ssize_t size = buffer_count_ * buffer_size_;
    area_ = Mmap::CreateMmap(size);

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