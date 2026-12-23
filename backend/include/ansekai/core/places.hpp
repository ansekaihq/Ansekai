#pragma once

#include <cstddef>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace ansekai::core
{
    // Places that connections take: one address has only some of them, and all of them together have a limit.
    // An IPv6 line counts as one address, a connection gives its place back when it goes
    class Places
    {
    public:
        class Place
        {
        public:
            Place(Place &&other) noexcept;
            Place &operator=(Place &&other) noexcept;
            Place(const Place &) = delete;
            Place &operator=(const Place &) = delete;

            // Destructor, gives the place back
            ~Place();

        private:
            friend class Places;

            struct Counts;

            Place(std::shared_ptr<Counts> counts, std::string address);

            void give_back();

            std::shared_ptr<Counts> counts_;
            std::string address_;
        };

        Places(std::size_t of_address, std::size_t total);

        // Take a place, empty when the address or everyone together has no more. An address that isn't counted only takes one of all
        std::optional<Place> take(std::string_view ip, bool counted = true);

    private:
        std::shared_ptr<Place::Counts> counts_;
        std::size_t of_address_;
        std::size_t total_;
    };

    // Connections this process can have at once: most of the descriptors the system gives it, files and databases need the rest.
    // The ports of HTTP and the one of the link take half of them each
    std::size_t descriptors_for_connections();
} // namespace ansekai::core
