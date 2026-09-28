#include "engine/net/uring/uring.hpp"

/**
 * Usings
 */
using Config = config::Config;
using Uring = engine::net::uring::Uring;

/**
 * Constructor
 */
Uring::Uring()
{
    int ret = io_uring_queue_init(
        Config::GetQueueDepth(),
        &uring_,
        IORING_SETUP_SINGLE_ISSUER | IORING_SETUP_DEFER_TASKRUN); // Fix After

    /**
     * Fix After
     */
    void *area = mmap(NULL, (1024 * 1024 * 8),
                      PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS | MAP_HUGETLB,
                      -1, 0);

    if (area == MAP_FAILED)
        fmt::println("err map"); // Fix After

    /**
     * Fix After
     */
    struct io_uring_zcrx_area_reg area_reg = {
        .addr = (__u64)(uintptr_t)area,
        .len = (1024 * 1024 * 8),
        .rq_area_token = 0,
        .flags = 0};

    /**
     * Fix After
     */
    struct io_uring_zcrx_ifq_reg ifq_reg = {
        .if_idx = if_nametoindex("eth0"), // Interface Name, I should take it automatically, Fix After
        .rq_entries = Config::GetQueueDepth(),
        .flags = 0,
        .area_ptr = (__u64)(uintptr_t)&area};

    /**
     * Fix After
     */
    if (ifq_reg.if_idx == 0)
    {
        fmt::println("interface cannot found");
        goto cleanup;
    }

    if (ret < 0)
        fmt::println("{} An error occurred while setting up uring: {}",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName),
                     std::strerror(-ret));

    /**
     * Fix After
     */
    ret = syscall(__NR_io_uring_register,
                  &uring_,
                  IORING_REGISTER_ZCRX_IFQ,
                  &ifq_reg,
                  1);

    if (ret < 0)
        fmt::println("{} An error occurred while register io uring: {}",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName),
                     std::strerror(-ret));

// Fix After
cleanup:
    munmap(area, 1024 * 1024 * 8);
    io_uring_queue_exit(&uring_);
}

/**
 * Get IO Uring
 */
struct io_uring *Uring::GetUring()
{
    return &uring_;
}