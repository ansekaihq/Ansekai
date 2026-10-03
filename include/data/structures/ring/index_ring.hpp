#pragma once

/**
 * Sys modules
 */
#include <cstdint>
#include <vector>

/**
 * Internal Anteiku modules
 */

namespace data::structures::ring
{
    class IndexRing
    {
    public:
        IndexRing(int64_t capacity);

        int64_t Acquire();
        void Release(int64_t idx);

    private:
        void Setup();

        int64_t head_ = 0;
        int64_t tail_ = 0;
        int64_t count_ = 0;
        int64_t capacity_ = 0;

        std::vector<int64_t> list_;
    };
}
