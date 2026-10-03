#include "data/structures/ring/index_ring.hpp"

/**
 * Usings
 */
using IndexRing = data::structures::ring::IndexRing;

/**
 * Constructor
 */
IndexRing::IndexRing(int64_t capacity) : capacity_(capacity), count_(capacity), list_(capacity), head_(0), tail_(0)
{
    Setup();
}

int64_t IndexRing::Acquire()
{
    if (count_ == 0)
        return -1;

    int64_t idx = list_[head_];
    list_[head_] = -1;

    head_ = (head_ + 1) % capacity_;
    count_--;

    return idx;
}

void IndexRing::Release(int64_t idx)
{
    if (count_ == capacity_)
        return;

    list_[tail_] = idx;
    tail_ = (tail_ + 1) % capacity_;
    count_++;
}

/**
 * ===================================================
 * ================ PRIVATE FUNCTIONS ================
 * ===================================================
 */
void IndexRing::Setup() // Setup IndexRing
{
    if (capacity_ <= 0)
        return;

    for (int64_t i = 0; i < capacity_; ++i)
    {
        list_[i] = i;
    }
}