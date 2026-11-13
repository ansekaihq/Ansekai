#include "anteiku/plugins/physics.hpp"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <utility>

/**
 * Usings
 */
using anteiku::plugins::physics::Host;
using anteiku::plugins::physics::Paying;

namespace
{
    // Every block starts with this, so a free knows which machine paid for it
    struct alignas(16) Header
    {
        void *base;
        std::atomic<int64_t> *owner;
        std::size_t size;
    };

    // The machine whose call runs on this thread, blocks made outside of a call belong to nobody
    thread_local Host *current = nullptr;
} // namespace

/**
 * Set the machine that pays for the blocks of a call
 */
Paying::Paying(Host &host) : before_(std::exchange(current, &host))
{
}

/**
 * Give the thread back to the machine before
 */
Paying::~Paying()
{
    current = before_;
}

/**
 * Get a block for a physics engine
 */
void *anteiku::plugins::physics::allocate(std::size_t size, std::size_t alignment)
{
    alignment = std::max<std::size_t>(alignment, alignof(Header));

    std::size_t total = size + alignment + sizeof(Header);
    void *base = std::malloc(total);

    if (base == nullptr)
    {
        return nullptr;
    }

    auto start = reinterpret_cast<std::uintptr_t>(base) + sizeof(Header);
    auto aligned = (start + alignment - 1) & ~(alignment - 1);
    auto *header = reinterpret_cast<Header *>(aligned) - 1;

    header->base = base;
    header->owner = current != nullptr ? &current->bytes : nullptr;
    header->size = total;

    if (header->owner != nullptr)
    {
        *header->owner += static_cast<int64_t>(total);
    }

    return reinterpret_cast<void *>(aligned);
}

/**
 * Give a block back
 */
void anteiku::plugins::physics::release(void *block)
{
    if (block == nullptr)
    {
        return;
    }

    auto *header = static_cast<Header *>(block) - 1;

    if (header->owner != nullptr)
    {
        *header->owner -= static_cast<int64_t>(header->size);
    }

    std::free(header->base);
}
