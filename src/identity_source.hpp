#pragma once
#include <atomic>
#include <cstdint>
namespace nf
{
class IdentitySource
{
    std::atomic<uint64_t> next_;

  public:
    explicit IdentitySource(uint64_t first = 1) noexcept : next_(first) {}
    bool take(uint64_t &out) noexcept
    {
        out = 0;
        auto current = next_.load(std::memory_order_relaxed);
        for (;;)
        {
            if (!current || current == UINT64_MAX)
                return false;
            if (next_.compare_exchange_weak(current, current + 1, std::memory_order_relaxed))
            {
                out = current;
                return true;
            }
        }
    }
};
} // namespace nf
