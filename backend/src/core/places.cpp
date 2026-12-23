#include "ansekai/core/places.hpp"

#include "ansekai/limits/limits.hpp"

#include <sys/resource.h>

#include <algorithm>
#include <utility>

/**
 * Usings
 */
using ansekai::core::Places;

/**
 * Constants
 */
constexpr std::size_t kFewDescriptors = 1024;
constexpr std::size_t kMostConnections = 500000;

struct Places::Place::Counts
{
    std::mutex mutex;
    std::unordered_map<std::string, std::size_t> of;
    std::size_t taken = 0;
};

Places::Place::Place(std::shared_ptr<Counts> counts, std::string address) : counts_(std::move(counts)), address_(std::move(address))
{
}

Places::Place::Place(Place &&other) noexcept : counts_(std::exchange(other.counts_, nullptr)), address_(std::move(other.address_))
{
}

Places::Place &Places::Place::operator=(Place &&other) noexcept
{
    if (this != &other)
    {
        give_back();
        counts_ = std::exchange(other.counts_, nullptr);
        address_ = std::move(other.address_);
    }

    return *this;
}

Places::Place::~Place()
{
    give_back();
}

/**
 * Give a place back
 */
void Places::Place::give_back()
{
    if (!counts_)
    {
        return;
    }

    std::scoped_lock lock(counts_->mutex);

    counts_->taken--;

    if (auto found = counts_->of.find(address_); found != counts_->of.end() && --found->second == 0)
    {
        counts_->of.erase(found);
    }
}

Places::Places(std::size_t of_address, std::size_t total) : counts_(std::make_shared<Place::Counts>()), of_address_(of_address), total_(total)
{
}

/**
 * Take a place
 */
std::optional<Places::Place> Places::take(std::string_view ip, bool counted)
{
    std::string address = counted ? ansekai::limits::source_of(ip) : "";
    std::scoped_lock lock(counts_->mutex);

    if (counts_->taken >= total_)
    {
        return std::nullopt;
    }

    if (counted)
    {
        std::size_t &held = counts_->of[address];

        if (held >= of_address_)
        {
            return std::nullopt;
        }

        held++;
    }

    counts_->taken++;

    return Place(counts_, std::move(address));
}

/**
 * Connections this process can have
 */
std::size_t ansekai::core::descriptors_for_connections()
{
    rlimit limit{};

    if (getrlimit(RLIMIT_NOFILE, &limit) != 0 || limit.rlim_cur == RLIM_INFINITY)
    {
        return kMostConnections;
    }

    // A small limit is one of a developer or a test, it keeps what it had
    auto descriptors = static_cast<std::size_t>(limit.rlim_cur);

    return descriptors <= kFewDescriptors ? descriptors : std::min(descriptors / 10 * 8, kMostConnections);
}
