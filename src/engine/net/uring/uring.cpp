#include "engine/net/uring/uring.hpp"

/**
 * Usings
 */
using Config = config::Config;
using Uring = engine::net::uring::Uring;
using Mmap = sys::unix::mmap::Mmap;
using Nic = sys::unix::Nic;
using HugePages = sys::unix::huge_pages::HugePages;
using IndexRing = data::structures::ring::IndexRing;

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

    if (HugePages::NrHugePages() == 0)
        buffer_count_ = ((Config::GetRam() / 6) / buffer_size_) * Config::GetMultiplier() / Config::GetConcurrentThreadCount();
    else
        buffer_count_ = (HugePages::NrHugePages()) * ((2ULL << 20) / buffer_size_) / Config::GetConcurrentThreadCount();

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
    {
        fmt::println("{} An error occurred while setting up uring: {}",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName),
                     std::strerror(-ret));
        return;
    }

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
        area_ = Mmap::CreateMmap(total_pool_size);

        if (ret < 0 || area_ == nullptr)
        {
            fmt::println("{} mmap cannot be created. Error: {}",
                         fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName),
                         std::strerror(-ret));
            return;
        }

        size_t chunk_size = 1ULL << 30;
        size_t num_chunks = total_pool_size / chunk_size;

        std::vector<struct iovec> iovs(num_chunks);
        char *current_ptr = static_cast<char *>(area_);

        // Every iov can be 1 GB max
        // And iov vector list can be 1024 element max
        for (size_t i = 0; i < num_chunks; ++i)
        {
            iovs[i].iov_base = current_ptr;
            iovs[i].iov_len = chunk_size;
            current_ptr += chunk_size;
        }

        /**
         * This will not work on servers with more than (GetRam() / ThreadCount()) > 1 TB of RAM.
         * For this, we need to set up a thread structure that automatically splits threads in the future if (GetRam() / ThreadCount()) exceeds 1 TB.
         */
        if (iovs.size() > 1024)
        {
            fmt::println("{} An IOV vector can consist of up to 1,024 elements (up to 1,024 GB of RAM); please check your multiplier setting and make sure that HugePages does not exceed 1,024 GB.",
                         fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName));
            return;
        }

        ret = io_uring_register_buffers(&uring_, iovs.data(), iovs.size());
        if (ret < 0)
        {
            fmt::println("{} mmap iovecs cannot be registered. Error: {}",
                         fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName),
                         std::strerror(-ret));
            return;
        }
    }

    rx_pool_ = new IndexRing(buffer_count_);
    fmt::println("{} RX Pool Successfully initialized for thread {}.",
                 fmt::format(fg(fmt::color::green) | fmt::emphasis::bold, "{}", kName),
                 fmt::format(fg(fmt::color::cornsilk) | fmt::emphasis::bold, "{}", thread_->GetThreadId()));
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
        munmap(area_, size);
        return false;
    }

    return true;
}

/**
 * Get Area
 */
void *Uring::GetArea()
{
    return area_;
}

size_t Uring::GetBufferSize()
{
    return buffer_size_;
}

size_t Uring::GetBufferCount()
{
    return buffer_count_;
}

/**
 * RX Pool
 */
IndexRing *Uring::GetRXPool()
{
    return rx_pool_;
}